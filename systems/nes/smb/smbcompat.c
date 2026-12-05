/* smbcompat.c - libnsosmb.so: NSO's compatibility layer for the official SMB Vanilla
 * Linux release (codeberg.org/dannysp/SMB-Vanilla, v0.1.0, smbvanilla), which NSO downloads
 * from its own release page and runs unchanged. This file is all NSO's own code; it holds
 * nothing of SMB Vanilla (no source, no build of it).
 *
 * One file, two roles:
 *  - In NSO (dlopen'ed by src/embed.h as a nsomod module, systems/nsomod.h): init() starts
 *    the official `smbvanilla <user's ROM>` with this same file in LD_PRELOAD, an SDL dummy
 *    video/audio driver and a shared memory block; frame(), the snapshots and the suspend
 *    points are requests over that block, one frame at a time (lockstep).
 *  - In smbvanilla (LD_PRELOAD): replaces the few SDL3 calls of its software renderer path
 *    (keyboard events, the 256x240 blit, the window update, the audio queue, the delay), so
 *    each frame is handed to NSO and the game waits for the next request in between.
 *    The game's state lives in its SMB_STATE (symbols read from the binary's own symbol
 *    table; the layout is that of the v0.1.0 build, checked by its GNU build ID).
 *
 * Built by systems/nes/smb/Makefile; shipped as the NSO release asset nso-compat-smb-linux-x86_64.tar.gz
 * (make port-assets). Linux only. */
#define _GNU_SOURCE
#include "../../nsomod.h"

#include <SDL3/SDL.h>

#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))

/* ---- the official binary NSO runs (portget.h downloads and checks the tarball) ---- */
#define SMBV_DIR      "smb-vanilla-linux-x64_0.1.0"
#define SMBV_BIN      SMBV_DIR "/smbvanilla"
#define SMBV_BUILD_ID "c44d6fc5c765da4746367b12c7558373aadfd051"
/* struct SMB_state of that build (its DWARF): */
#define ST_SIZE       90264u
#define ST_RAM        0u        /* rammem[0x10000]; CPU RAM is the first 0x800 */
#define ST_PPURAM     73728u    /* ppuram[0x4000] */
#define ST_RESET      90116u    /* bool reset_occurred */
#define ST_USERDATA   90120u    /* callbacks.userdata */
#define ST_PPU        90224u    /* ppu_state: u16 scroll_x, u16 scroll_y, bool screen_on */

#define FB_W 256
#define FB_H 240
#define NES_FPS (1789773.0 / 29780.5)
#define AUD_MAX 8192            /* mono samples per frame, far more than one frame makes */

/* Suspend point / snapshot: the RAM, PPU RAM and PPU flags (as NSO's earlier SMB module). */
#define SNAP_MAGIC "NSOSMB1\x01"
typedef struct {
    char magic[8];
    uint8_t ram[0x800], ppuram[0x4000];
    uint16_t scroll_x, scroll_y;
    uint8_t screen_on;
} SmbSnap;

enum { CMD_NONE, CMD_FRAME, CMD_SAVE, CMD_LOAD, CMD_QUIT };
enum { IN_UP = 1, IN_DOWN = 2, IN_LEFT = 4, IN_RIGHT = 8, IN_SELECT = 16, IN_START = 32, IN_B = 64, IN_A = 128 };
#define SHM_MAGIC 0x4e534f53u   /* "NSOS" */
#define SHM_VERSION 1

typedef struct {
    uint32_t magic, version;
    sem_t cmd, done;            /* process-shared */
    int32_t command, result;    /* result: 1 ok, 0 failed */
    int32_t error;              /* the game side could not attach: 1 symbols, 2 build ID */
    uint32_t input;             /* IN_* for the next frame */
    uint32_t frames;
    uint32_t aud_n;             /* samples in aud since NSO last took them */
    int16_t aud[AUD_MAX];
    uint8_t rgb[FB_W * FB_H * 3];
    SmbSnap snap;
} Shm;

/* The ini written next to the game's run directory: software renderer, no scaling, NSO's
 * sample rate, and fixed keys that the shim presses for NSO's pad. */
static const SDL_Scancode KEYS[8] = {   /* order of IN_* bits */
    SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_TAB, SDL_SCANCODE_RETURN, SDL_SCANCODE_Z, SDL_SCANCODE_X,
};
static const char *const KEY_NAMES = "Up, Down, Left, Right, Tab, Return, Z, X";

/* =====================================================================================
 * Game side: inside smbvanilla
 * ===================================================================================== */
static Shm *G;                  /* non-NULL only inside smbvanilla */
static uint8_t **gStatePtr;     /* &SMB_STATE */
static void (*gFinishWrite)(void *state);
static void (*gUpdatePalette)(void *userdata, const uint8_t *idx);
static uint32_t gHeld;          /* keys the game has seen down */

/* Value of a symbol in the executable's .symtab (it is not stripped), 0 if absent.
 * Also checks its GNU build ID. */
static int Self_Symbols(void)
{
    int rc = 1;
    int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(Elf64_Ehdr)) { if (fd >= 0) close(fd); return 1; }
    uint8_t *f = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (f == MAP_FAILED) return 1;
    size_t sz = (size_t)st.st_size;
    const Elf64_Ehdr *eh = (const void *)f;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64
        || eh->e_shoff == 0 || eh->e_shoff + (size_t)eh->e_shnum * sizeof(Elf64_Shdr) > sz) goto out;
    const Elf64_Shdr *sh = (const void *)(f + eh->e_shoff);
    bool idOk = false;
    uintptr_t aState = 0, aFinish = 0, aPalette = 0, aSize = 0;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_offset + sh[i].sh_size > sz) continue;
        if (sh[i].sh_type == SHT_NOTE) {
            const uint8_t *p = f + sh[i].sh_offset, *end = p + sh[i].sh_size;
            while (p + sizeof(Elf64_Nhdr) <= end) {
                const Elf64_Nhdr *nh = (const void *)p;
                const uint8_t *name = p + sizeof(*nh), *desc = name + ((nh->n_namesz + 3) & ~3u);
                if (desc + nh->n_descsz > end) break;
                if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && memcmp(name, "GNU", 4) == 0) {
                    char hex[2 * 64 + 1] = "";
                    for (unsigned k = 0; k < nh->n_descsz && k < 64; k++) snprintf(hex + 2 * k, 3, "%02x", desc[k]);
                    idOk = strcmp(hex, SMBV_BUILD_ID) == 0;
                }
                p = desc + ((nh->n_descsz + 3) & ~3u);
            }
        }
        if (sh[i].sh_type != SHT_SYMTAB || sh[i].sh_link >= eh->e_shnum) continue;
        const Elf64_Shdr *strs = &sh[sh[i].sh_link];
        if (strs->sh_offset + strs->sh_size > sz) continue;
        const Elf64_Sym *sym = (const void *)(f + sh[i].sh_offset);
        size_t n = sh[i].sh_size / sizeof(Elf64_Sym);
        const char *names = (const char *)(f + strs->sh_offset);
        for (size_t k = 0; k < n; k++) {
            if (sym[k].st_name >= strs->sh_size) continue;
            const char *nm = names + sym[k].st_name;
            if (strcmp(nm, "SMB_STATE") == 0) aState = sym[k].st_value;
            else if (strcmp(nm, "SMB_ram_finishwrite") == 0) aFinish = sym[k].st_value;
            else if (strcmp(nm, "update_palette") == 0) aPalette = sym[k].st_value;
            else if (strcmp(nm, "SMB_state_size") == 0) aSize = sym[k].st_value;
        }
    }
    if (!idOk) { rc = 2; goto out; }
    if (eh->e_type != ET_EXEC || !aState || !aFinish || !aPalette || !aSize) goto out;   /* fixed addresses */
    if (((size_t (*)(void))aSize)() != ST_SIZE) goto out;
    gStatePtr = (uint8_t **)aState;
    gFinishWrite = (void (*)(void *))aFinish;
    gUpdatePalette = (void (*)(void *, const uint8_t *))aPalette;
    rc = 0;
out:
    munmap(f, sz);
    return rc;
}

static bool Game_Save(SmbSnap *s)
{
    uint8_t *st = gStatePtr ? *gStatePtr : NULL;
    if (!st) return false;
    memcpy(s->magic, SNAP_MAGIC, sizeof s->magic);
    memcpy(s->ram, st + ST_RAM, sizeof s->ram);
    memcpy(s->ppuram, st + ST_PPURAM, sizeof s->ppuram);
    memcpy(&s->scroll_x, st + ST_PPU, 2);
    memcpy(&s->scroll_y, st + ST_PPU + 2, 2);
    s->screen_on = st[ST_PPU + 4] != 0;
    return true;
}

static bool Game_Load(const SmbSnap *s)
{
    uint8_t *st = gStatePtr ? *gStatePtr : NULL;
    if (!st || memcmp(s->magic, SNAP_MAGIC, sizeof s->magic) != 0) return false;
    memcpy(st + ST_RAM, s->ram, sizeof s->ram);
    memcpy(st + ST_PPURAM, s->ppuram, sizeof s->ppuram);
    memcpy(st + ST_PPU, &s->scroll_x, 2);
    memcpy(st + ST_PPU + 2, &s->scroll_y, 2);
    st[ST_PPU + 4] = s->screen_on != 0;
    st[ST_RESET] = 1;                 /* no reset over the loaded state */
    gFinishWrite(st);                 /* the game rebuilds the rest from RAM */
    void *userdata;
    memcpy(&userdata, st + ST_USERDATA, sizeof userdata);
    gUpdatePalette(userdata, st + ST_PPURAM + 0x3F00);   /* the renderer's palette, as after a tick */
    return true;
}

static void Game_Post(int result)
{
    G->result = result;
    sem_post(&G->done);
}

/* Between two frames: hand the frame over, then serve NSO until it asks for the next one. */
static void Game_Wait(void)
{
    G->frames++;
    Game_Post(1);
    for (;;) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += 1;
        if (sem_timedwait(&G->cmd, &ts) != 0) {
            if (getppid() == 1) _exit(0);   /* NSO is gone */
            continue;
        }
        switch (G->command) {
        case CMD_FRAME: return;
        case CMD_SAVE: Game_Post(Game_Save(&G->snap)); break;
        case CMD_LOAD: Game_Post(Game_Load(&G->snap)); break;
        case CMD_QUIT: _exit(0);
        default: Game_Post(0); break;
        }
    }
}

#define REAL(ret, name, args) \
    static ret (*real_##name) args; \
    if (!real_##name) real_##name = (ret (*) args)dlsym(RTLD_NEXT, #name)

EXPORT bool SDL_PollEvent(SDL_Event *e)
{
    REAL(bool, SDL_PollEvent, (SDL_Event *));
    if (!G) return real_SDL_PollEvent ? real_SDL_PollEvent(e) : false;
    SDL_Event drop;
    while (real_SDL_PollEvent && real_SDL_PollEvent(&drop)) {}   /* the hidden window's own events */
    uint32_t diff = (G->input & 0xff) ^ gHeld;
    for (int k = 0; k < 8; k++) {
        uint32_t bit = 1u << k;
        if (!(diff & bit)) continue;
        bool down = (G->input & bit) != 0;
        gHeld ^= bit;
        memset(e, 0, sizeof *e);
        e->key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e->key.scancode = KEYS[k];
        e->key.down = down;
        return true;
    }
    return false;
}

EXPORT bool SDL_BlitSurfaceScaled(SDL_Surface *src, const SDL_Rect *srcrect, SDL_Surface *dst,
                                  const SDL_Rect *dstrect, SDL_ScaleMode mode)
{
    REAL(bool, SDL_BlitSurfaceScaled, (SDL_Surface *, const SDL_Rect *, SDL_Surface *, const SDL_Rect *, SDL_ScaleMode));
    if (!G) return real_SDL_BlitSurfaceScaled ? real_SDL_BlitSurfaceScaled(src, srcrect, dst, dstrect, mode) : false;
    if (src && src->pixels && src->format == SDL_PIXELFORMAT_RGB24 && src->w >= FB_W && src->h >= FB_H)
        for (int y = 0; y < FB_H; y++)
            memcpy(G->rgb + (size_t)y * FB_W * 3, (const uint8_t *)src->pixels + (size_t)y * (size_t)src->pitch, FB_W * 3);
    return true;
}

EXPORT bool SDL_UpdateWindowSurface(SDL_Window *w)
{
    REAL(bool, SDL_UpdateWindowSurface, (SDL_Window *));
    if (!G) return real_SDL_UpdateWindowSurface ? real_SDL_UpdateWindowSurface(w) : false;
    Game_Wait();
    return true;
}

EXPORT bool SDL_PutAudioStreamData(SDL_AudioStream *s, const void *buf, int len)
{
    REAL(bool, SDL_PutAudioStreamData, (SDL_AudioStream *, const void *, int));
    if (!G) return real_SDL_PutAudioStreamData ? real_SDL_PutAudioStreamData(s, buf, len) : false;
    size_t n = len > 0 ? (size_t)len / 2 : 0;
    if (n > AUD_MAX - G->aud_n) n = AUD_MAX - G->aud_n;
    memcpy(G->aud + G->aud_n, buf, n * 2);
    G->aud_n += (uint32_t)n;
    return true;
}

EXPORT int SDL_GetAudioStreamQueued(SDL_AudioStream *s)
{
    REAL(int, SDL_GetAudioStreamQueued, (SDL_AudioStream *));
    if (!G) return real_SDL_GetAudioStreamQueued ? real_SDL_GetAudioStreamQueued(s) : -1;
    return 0;   /* NSO plays the samples; the game always queues them */
}

EXPORT void SDL_Delay(Uint32 ms)
{
    REAL(void, SDL_Delay, (Uint32));
    if (!G) { if (real_SDL_Delay) real_SDL_Delay(ms); return; }
    /* NSO paces the frames */
}

EXPORT SDL_Window *SDL_CreateWindow(const char *title, int w, int h, SDL_WindowFlags flags)
{
    REAL(SDL_Window *, SDL_CreateWindow, (const char *, int, int, SDL_WindowFlags));
    if (!real_SDL_CreateWindow) return NULL;
    if (G) flags = (flags | SDL_WINDOW_HIDDEN) & ~(SDL_WindowFlags)SDL_WINDOW_OPENGL;
    return real_SDL_CreateWindow(title, w, h, flags);
}

EXPORT SDL_GLContext SDL_GL_CreateContext(SDL_Window *w)
{
    REAL(SDL_GLContext, SDL_GL_CreateContext, (SDL_Window *));
    if (G) return NULL;   /* the software renderer, whose frame the shim reads */
    return real_SDL_GL_CreateContext ? real_SDL_GL_CreateContext(w) : NULL;
}

__attribute__((constructor))
static void Game_Attach(void)
{
    const char *fdText = getenv("NSO_SMB_SHM");
    if (!fdText) return;   /* loaded by NSO itself, or run some other way */
    int fd = atoi(fdText);
    unsetenv("NSO_SMB_SHM");
    unsetenv("LD_PRELOAD");
    Shm *m = mmap(NULL, sizeof(Shm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED || m->magic != SHM_MAGIC || m->version != SHM_VERSION) _exit(3);
    int rc = Self_Symbols();
    if (rc != 0) {
        m->error = rc;
        sem_post(&m->done);
        _exit(3);
    }
    G = m;
}

/* =====================================================================================
 * NSO side: the nsomod module
 * ===================================================================================== */
static struct {
    bool live;
    Shm *m;
    pid_t pid;
    int16_t fifo[48000];        /* ~1 s of mono samples, oldest dropped on overrun */
    size_t fifoN;
    uint8_t fb[FB_W * FB_H * 3];
} N;

static void Nso_Kill(void)
{
    if (N.pid > 0) {
        for (int i = 0; i < 100; i++) {   /* up to 1 s after QUIT */
            if (waitpid(N.pid, NULL, WNOHANG) == N.pid) { N.pid = 0; break; }
            struct timespec ts = { 0, 10 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
        if (N.pid > 0) { kill(N.pid, SIGKILL); waitpid(N.pid, NULL, 0); N.pid = 0; }
    }
    if (N.m) {
        sem_destroy(&N.m->cmd);
        sem_destroy(&N.m->done);
        munmap(N.m, sizeof(Shm));
        N.m = NULL;
    }
    N.live = false;
}

/* Waits for the game's answer; false if it died or did not answer within ms. */
static bool Nso_WaitDone(int ms)
{
    for (int waited = 0; waited <= ms; waited += 20) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 20 * 1000 * 1000;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        int r;
        do r = sem_timedwait(&N.m->done, &ts); while (r != 0 && errno == EINTR);
        if (r == 0) return true;
        if (N.pid > 0 && waitpid(N.pid, NULL, WNOHANG) == N.pid) { N.pid = 0; return sem_trywait(&N.m->done) == 0; }
    }
    return false;
}

static bool Nso_Request(int command, int ms)
{
    if (!N.live) return false;
    N.m->command = command;
    sem_post(&N.m->cmd);
    if (!Nso_WaitDone(ms)) { N.live = false; return false; }
    return N.m->result == 1;
}

static void Nso_TakeAudio(void)
{
    size_t n = N.m->aud_n;
    if (n > AUD_MAX) n = AUD_MAX;
    size_t cap = sizeof N.fifo / sizeof N.fifo[0];
    if (N.fifoN + n > cap) {   /* overrun: drop the oldest */
        size_t drop = N.fifoN + n - cap;
        if (drop > N.fifoN) drop = N.fifoN;
        memmove(N.fifo, N.fifo + drop, (N.fifoN - drop) * sizeof N.fifo[0]);
        N.fifoN -= drop;
    }
    if (n > cap) n = cap;
    memcpy(N.fifo + N.fifoN, N.m->aud, n * sizeof N.fifo[0]);
    N.fifoN += n;
    N.m->aud_n = 0;
}

static bool Nso_DirOfSelf(char *dir, size_t n)
{
    Dl_info info;
    if (!dladdr((void *)&Nso_DirOfSelf, &info) || !info.dli_fname) return false;
    char real[PATH_MAX];
    if (!realpath(info.dli_fname, real)) return false;
    char *slash = strrchr(real, '/');
    if (!slash) return false;
    *slash = '\0';
    return snprintf(dir, n, "%s", real) < (int)n;
}

static void Nso_Shutdown(void);

static bool Nso_Init(const NsomodConfig *cfg)
{
    char dir[PATH_MAX], self[PATH_MAX + 32], bin[PATH_MAX + 64], run[PATH_MAX + 16], ini[PATH_MAX + 64], log[PATH_MAX + 64];
    if (N.live || !cfg || !cfg->data_path || !Nso_DirOfSelf(dir, sizeof dir)) return false;
    memset(&N, 0, sizeof N);
    snprintf(self, sizeof self, "%s/libnsosmb.so", dir);
    snprintf(bin, sizeof bin, "%s/" SMBV_BIN, dir);
    snprintf(run, sizeof run, "%s/run", dir);
    snprintf(ini, sizeof ini, "%s/smbvanilla.ini", run);
    snprintf(log, sizeof log, "%s/smbvanilla.log", run);
    if (access(bin, X_OK) != 0 || access(self, R_OK) != 0 || access(cfg->data_path, R_OK) != 0) return false;
    if (mkdir(run, 0755) != 0 && errno != EEXIST) return false;

    /* The game's settings (its own ini format), in NSO's run folder. */
    FILE *f = fopen(ini, "w");
    if (!f) return false;
    fprintf(f, "# Written by NSO for its SMB Vanilla session; rewritten at each start.\n"
               "[graphics]\nopengl = false\nsoftware = true\nvideo_scale = 1\n\n"
               "[audio]\nenabled = %s\nsamplerate = %d\nmaxlatency_ms = 100\n\n"
               "[bindings]\nkeys = %s\n",
            cfg->sample_rate > 0 ? "true" : "false", cfg->sample_rate > 0 ? cfg->sample_rate : 48000, KEY_NAMES);
    if (fclose(f) != 0) return false;

    int fd = memfd_create("nso-smb", MFD_CLOEXEC);
    if (fd < 0) return false;
    if (ftruncate(fd, sizeof(Shm)) != 0) { close(fd); return false; }
    N.m = mmap(NULL, sizeof(Shm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (N.m == MAP_FAILED) { N.m = NULL; close(fd); return false; }
    memset(N.m, 0, sizeof(Shm));
    N.m->magic = SHM_MAGIC;
    N.m->version = SHM_VERSION;
    if (sem_init(&N.m->cmd, 1, 0) != 0 || sem_init(&N.m->done, 1, 0) != 0) { close(fd); Nso_Kill(); return false; }

    /* Everything the child needs is made before fork (only async-signal-safe calls after). */
    enum { CHILD_FD = 198 };
    char fdEnv[32], preload[PATH_MAX + 48];
    snprintf(fdEnv, sizeof fdEnv, "NSO_SMB_SHM=%d", CHILD_FD);
    snprintf(preload, sizeof preload, "LD_PRELOAD=%s", self);
    extern char **environ;
    size_t envN = 0;
    while (environ[envN]) envN++;
    char **envp = calloc(envN + 8, sizeof *envp);
    if (!envp) { close(fd); Nso_Kill(); return false; }
    size_t e = 0;
    for (size_t i = 0; i < envN; i++)
        if (strncmp(environ[i], "LD_PRELOAD=", 11) != 0 && strncmp(environ[i], "SDL_VIDEO_DRIVER=", 17) != 0
            && strncmp(environ[i], "SDL_AUDIO_DRIVER=", 17) != 0 && strncmp(environ[i], "NSO_SMB_SHM=", 12) != 0)
            envp[e++] = environ[i];
    envp[e++] = preload;
    envp[e++] = fdEnv;
    envp[e++] = "SDL_VIDEO_DRIVER=dummy";
    envp[e++] = "SDL_AUDIO_DRIVER=dummy";
    envp[e] = NULL;
    char *argv[] = { bin, (char *)cfg->data_path, NULL };
    pid_t parent = getpid();

    pid_t pid = fork();
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (getppid() != parent) _exit(127);
        if (dup2(fd, CHILD_FD) < 0) _exit(127);   /* dup2 clears close-on-exec */
        int lf = open(log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        int nul = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (nul >= 0) dup2(nul, 0);
        if (lf >= 0) { dup2(lf, 1); dup2(lf, 2); }
        if (chdir(run) != 0) _exit(127);
        execve(bin, argv, envp);
        _exit(127);
    }
    free(envp);
    close(fd);
    if (pid < 0) { Nso_Kill(); return false; }
    N.pid = pid;
    N.live = true;

    /* The game's first frame (or its refusal). */
    if (!Nso_WaitDone(10000) || N.m->error != 0) {
        if (N.m->error) fprintf(stderr, "NSO: SMB Vanilla is not the expected release (%d)\n", N.m->error);
        Nso_Kill();
        return false;
    }
    N.m->aud_n = 0;
    memcpy(N.fb, N.m->rgb, sizeof N.fb);
    return true;
}

static NsomodFrame Nso_Frame(const NsomodInput *p1)
{
    NsomodFrame fr = { N.fb, FB_W, FB_H, 0, 0 };
    if (!N.live) return fr;
    uint32_t in = 0;
    if (p1) {
        in |= p1->up ? IN_UP : 0;       in |= p1->down ? IN_DOWN : 0;
        in |= p1->left ? IN_LEFT : 0;   in |= p1->right ? IN_RIGHT : 0;
        in |= p1->select ? IN_SELECT : 0; in |= p1->start ? IN_START : 0;
        in |= p1->b ? IN_B : 0;         in |= p1->a ? IN_A : 0;
    }
    N.m->input = in;
    if (Nso_Request(CMD_FRAME, 2000)) {
        Nso_TakeAudio();
        memcpy(N.fb, N.m->rgb, sizeof N.fb);
    }
    return fr;
}

static size_t Nso_AudioPull(int16_t *out, size_t max)
{
    size_t n = N.fifoN < max ? N.fifoN : max;
    if (!out || n == 0) return 0;
    memcpy(out, N.fifo, n * sizeof N.fifo[0]);
    memmove(N.fifo, N.fifo + n, (N.fifoN - n) * sizeof N.fifo[0]);
    N.fifoN -= n;
    return n;
}

static bool Nso_SnapSave(void *buf)
{
    if (!buf || !Nso_Request(CMD_SAVE, 2000)) return false;
    memcpy(buf, &N.m->snap, sizeof(SmbSnap));
    return true;
}

static bool Nso_SnapLoad(const void *buf)
{
    if (!buf || !N.live) return false;
    memcpy(&N.m->snap, buf, sizeof(SmbSnap));
    return Nso_Request(CMD_LOAD, 2000);
}

static bool Nso_StateSave(const char *path)
{
    static SmbSnap s;
    if (!path || !Nso_SnapSave(&s)) return false;
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(&s, sizeof s, 1, f) == 1;
    return fclose(f) == 0 && ok;
}

static bool Nso_StateLoad(const char *path)
{
    static SmbSnap s;
    if (!path || !N.live) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(&s, sizeof s, 1, f) == 1 && fgetc(f) == EOF;
    fclose(f);
    if (!ok || !Nso_SnapLoad(&s)) return false;
    N.fifoN = 0;
    return true;
}

static void Nso_Shutdown(void)
{
    if (N.m && N.live) {
        N.m->command = CMD_QUIT;
        sem_post(&N.m->cmd);
    }
    Nso_Kill();
    N.fifoN = 0;
}

static const NsomodApi API = {
    NSOMOD_API_VERSION, FB_W, FB_H, NES_FPS, 1,
    Nso_Init, Nso_Frame, Nso_AudioPull, Nso_StateSave, Nso_StateLoad, Nso_Shutdown,
    false,
};
EXPORT const NsomodApi *nsomod_get_api(void) { return &API; }

static const NsomodSnapshot SNAP = { sizeof(SmbSnap), Nso_SnapSave, Nso_SnapLoad };
EXPORT const NsomodSnapshot *nsomod_snapshot(void) { return &SNAP; }
