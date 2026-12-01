/* spaghettimod.cpp - Mario Kart 64 (SpaghettiKart, HarbourMasters) as an NSO in-process module
 * (embed/nsomod.h), built like embed/starship: SpaghettiKart's own objects, built from its
 * official source with NSO's small patches (patches/: the NSO_BUILD switch, NsoGameInit, and
 * libultraship's frame, audio and pad hooks as weak symbols), are linked here (Makefile) in two
 * libraries, libmk64game.so (every decompiled C object) and libspaghettikartmod.so (the C++
 * engine, libultraship, the port glue and this file). libultraship runs a hidden SDL window of
 * its own; its hooks land in the functions below. SpaghettiKart keeps the race (actors, objects,
 * track, cameras) in C++ heap objects: the game library's allocations come from nsoheap.cpp's
 * region, so the library's memory and that region are the whole race, kept per frame for NSO's
 * rewind (nsomod_snapshot, below). Fast forward and rewind draw one picture per game update
 * (nsomod_skip_interp). The original game has no Rumble Pak support, so no nsomod_rumble. The Ports tab builds it on the user's machine (nso-build.sh,
 * src/portsrc.h); `make install` does it in a dev tree. */
#include <embed/nsomod.h>

#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <malloc.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#include "nsoheap.h"
#include "port/Engine.h"
#include <libultraship.h>
#include <fast/interpreter.h>   /* GetInterpreter(): port/Engine.h */

/* X11's headers #define None (libultraship has an enum of that name), so the four
 * GLX calls this file needs are declared by hand. */
typedef struct _XDisplay Display;
typedef unsigned long GLXDrawable;
typedef struct __GLXcontextRec* GLXContext;
extern "C" {
Display* glXGetCurrentDisplay(void);
GLXDrawable glXGetCurrentDrawable(void);
GLXContext glXGetCurrentContext(void);
int glXMakeCurrent(Display* dpy, GLXDrawable drawable, GLXContext ctx);
void CM_RequestReset(void);   /* port/Game.cpp (port/Game.h: C linkage) */
void gfx_texture_cache_clear(void);   /* libultraship fast/interpreter.h */
void gfx_texture_cache_prune_changed(bool (*restored)(const void* p));   /* NSO libultraship patch: drop the cached textures whose rewound source changed */
}
void NsoGameInit();   /* port/Game.cpp (patches/spaghettikart.patch): main() up to its loop */
void push_frame();    /* port/Game.cpp: one game update, drawn once per interpolated picture */

namespace {
constexpr int kW = 640, kH = 480;
constexpr int kInRate = 26800, kHostRate = 48000;   /* SpaghettiKart's audio rate (port/Engine.cpp) */
constexpr size_t kAudioCap = 32768;

struct Mod {
    std::array<uint8_t, kW * kH * 3> rgb{};
    std::deque<std::array<uint8_t, kW * kH * 3>> pics;   /* interpolated presents of one game update */

    std::deque<std::array<int16_t, 2>> audio;
    std::mutex audioMutex;
    double audioPos = 0.0;
    NsomodInput in{};
    SDL_Window* win = nullptr;
    SDL_GLContext ctx = nullptr;
    Display* hostDpy = nullptr;
    GLXDrawable hostDraw = 0;
    GLXContext hostCtx = nullptr;
    bool live = false;
    std::string path;
} M;

bool HostRestore() {
    return M.hostDpy && M.hostCtx && M.hostDraw && glXMakeCurrent(M.hostDpy, M.hostDraw, M.hostCtx) != 0;
}
void GameCurrent() {
    if (M.win && M.ctx) SDL_GL_MakeCurrent(M.win, M.ctx);
}
void GameRelease() {
    SDL_GL_MakeCurrent(nullptr, nullptr);
    HostRestore();
}
void AudioClear() {
    std::lock_guard<std::mutex> lock(M.audioMutex);
    M.audio.clear();
    M.audioPos = 0.0;
}

/* How much sound SpaghettiKart makes per game update depends on how much is still buffered
 * (port/Engine.cpp: more when below libultraship's target). Counting what NSO has really played
 * would make the game depend on timing, and a rewind or fast forward would replay differently; so
 * the count is what the game made minus what 30 updates a second play (26800 Hz), kept in the game's
 * heap region so that rewind takes it back with the race. */
struct AudioClock { int64_t made, updates; };
AudioClock* gAudioClock = nullptr;
AudioClock gAudioClockFallback{};

NsomodFrame ModFrame(const NsomodInput* in);

bool ModInit(const NsomodConfig* cfg) {
    if (!cfg || !cfg->data_path || !cfg->data_path[0]) return false;
    if (M.live) {   /* back from Game Selection (keep_loaded): the session is still there */
        if (M.path != cfg->data_path) return false;
        M.hostDpy = glXGetCurrentDisplay();
        M.hostDraw = glXGetCurrentDrawable();
        M.hostCtx = glXGetCurrentContext();
        AudioClear();   /* sound of before the pause */
        return HostRestore();
    }
    M.hostDpy = glXGetCurrentDisplay();
    M.hostDraw = glXGetCurrentDrawable();
    M.hostCtx = glXGetCurrentContext();
    if (!M.hostDpy || !M.hostCtx || !M.hostDraw) return false;
    setenv("SHIP_HOME", cfg->data_path, 1);
    {   /* mk64.o2r and spaghetti.o2r: the save folder first, else the module's own folder
         * (ports/N64/spaghettikart, where the Ports tab build puts them; patches/) */
        Dl_info di;
        std::string app = cfg->data_path;
        if (dladdr(reinterpret_cast<const void*>(&ModFrame), &di) && di.dli_fname && strchr(di.dli_fname, '/'))
            app.assign(di.dli_fname, strrchr(di.dli_fname, '/'));
        setenv("SHIP_APP_DIR", app.c_str(), 1);
    }
    setenv("NSO_EMBED_MODE", "1", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);   /* NSO plays the captured samples */
    NsoHeapInit();   /* normally done already, at the game library's first allocation */
    {
        void* p = nso_g_calloc(1, sizeof(AudioClock));   /* in the region when it is there */
        gAudioClock = p ? static_cast<AudioClock*>(p) : &gAudioClockFallback;
    }
    NsoGameInit();   /* GameEngine::Create() (window, assets, audio thread), then the game's boot */
    M.win = SDL_GL_GetCurrentWindow();
    M.ctx = SDL_GL_GetCurrentContext();
    if (!M.win || !M.ctx) { HostRestore(); return false; }
    GameRelease();
    M.path = cfg->data_path;
    M.live = true;
    return true;
}

bool gDidLogic = true;
int gSkipInterp = 0;   /* nsomod_skip_interp */

bool TexRestored(const void* p);   /* below: an address a rewind brings back */
bool gTexClear = false;   /* after a rewind: textures the game writes (kart sprites...) may be older in memory
                           * than in libultraship's texture cache; only those are dropped (one whose source is
                           * unchanged stays as imported, so the picture matches the first time through) */

NsomodFrame ModFrame(const NsomodInput* in) {
    M.in = in ? *in : NsomodInput{};
    gDidLogic = false;
    if (M.live) {
        if (M.pics.empty()) {
            /* NSO rewind / fast forward: one game update per call, drawn once (the game's own 30
             * a second for this frame only, not saved, which also skips the interpolation
             * recording), so fast forward is 4x at every FPS setting. */
            const bool once = gSkipInterp != 0;
            const int fps = CVarGetInteger("gInterpolationFPS", 30), match = CVarGetInteger("gMatchRefreshRate", 0);
            if (once) {
                CVarSetInteger("gInterpolationFPS", 30);
                if (match) CVarSetInteger("gMatchRefreshRate", 0);
            }
            GameCurrent();
            if (gTexClear) {
                gfx_texture_cache_prune_changed(TexRestored);
                gTexClear = false;
            }
            WindowIsRunning();
            gAudioClock->updates++;
            push_frame();   /* may capture several interpolated pictures into M.pics */
            GameRelease();
            if (once) {
                CVarSetInteger("gInterpolationFPS", fps);
                if (match) CVarSetInteger("gMatchRefreshRate", match);
                while (M.pics.size() > 1) M.pics.pop_front();   /* only the update's last picture */
            }
            gDidLogic = true;
        }
        if (!M.pics.empty()) {
            M.rgb = M.pics.front();
            M.pics.pop_front();
        }
    }
    return { M.rgb.data(), kW, kH };
}

size_t ModAudioPull(int16_t* out, size_t max) {
    std::lock_guard<std::mutex> lock(M.audioMutex);
    size_t n = 0;
    const double step = double(kInRate) / kHostRate;
    while (n < max) {
        const size_t i = size_t(M.audioPos);
        if (i + 1 >= M.audio.size()) break;
        const double f = M.audioPos - double(i);
        for (int c = 0; c < 2; ++c) {
            const double s = M.audio[i][c] + (M.audio[i + 1][c] - M.audio[i][c]) * f;
            out[n * 2 + c] = int16_t(std::clamp(s, -32768.0, 32767.0));
        }
        ++n;
        M.audioPos += step;
    }
    const size_t used = size_t(M.audioPos);
    for (size_t i = 0; i < used && !M.audio.empty(); ++i) M.audio.pop_front();
    M.audioPos -= double(used);
    return n;
}

/* ---- rewind history (nsomod_snapshot: NSO's rewind screen, src/rewind.h local mode) ----
 * The state is the game library's .data / .bss (with the 256 MB sMemoryPool) and the region of
 * nsoheap.cpp, where all of the game's own C++ objects live (the Makefile renames the game's
 * allocation calls). What NSO keeps per frame is a 16-byte ticket and the states stay here, as in
 * embed/starship: `shadow` is a copy of the state at the newest ticket (a sparse mapping: only
 * pages the game ever used take memory); each ticket after the oldest keeps the bytes it changed,
 * as they were before (64-byte pieces), so going back puts those bytes back one ticket at a time.
 * The anonymous parts (the .bss, the region) are watched by the kernel (userfaultfd
 * write-protect, async, and PAGEMAP_SCAN, Linux 6.7+), so only pages written since the last
 * ticket are compared; the rest (.data, a few pages) is compared each time. Without that kernel
 * support, or once the region is full (nsoheap.cpp falls back to the normal heap), there is no
 * history and NSO's rewind stays empty. Within one run the libraries, libultraship's resources and
 * the region do not move, so nothing is relocated. NSO asks between two frames, when
 * libultraship's audio thread waits for the next one. */
constexpr size_t kRwPage = 4096, kRwPiece = 64;
constexpr int kRwKeep = 640;                       /* tickets kept: more than NSO's 600 frames */
constexpr size_t kRwBudget = size_t(256) << 20;    /* bytes of history kept at most (the oldest go first) */

struct RwTicket { uint64_t run, seq; };   /* run 0 = no state */
struct RwRegion { uintptr_t lo, hi; size_t base; };
struct RwRange { uintptr_t lo, hi; };     /* page aligned, inside a region, watched by the kernel */

struct Rw {
    bool on = false;
    RwRegion reg[6] = {};
    unsigned n = 0;
    size_t total = 0;
    uint8_t* shadow = nullptr;
    size_t shadowLen = 0;
    std::vector<uintptr_t> plain;          /* pages not watched: compared each time */
    RwRange trk[6] = {};
    unsigned ntrk = 0;
    std::vector<uintptr_t> dirty;          /* pages to look at this time */
    std::vector<uint8_t> tmp;
    uint64_t run = 0, top = 0;
    int nrec = 0;
    size_t kept = 0;
    std::vector<uint8_t> rec[kRwKeep];     /* by seq % kRwKeep: runs of { uint32 off, uint32 len, len old bytes } */
    int uffd = -1, pagemap = -1;
    std::vector<page_region> wr;
    ~Rw() {
        if (uffd >= 0) close(uffd);        /* unregisters the ranges */
        if (pagemap >= 0) close(pagemap);
        if (shadow) munmap(shadow, shadowLen);
    }
} *RW = nullptr;
uint64_t gRwRuns = 0;
bool gRwFailed = false;   /* a restore found the heap damaged: no rewind for this session */

/* The game library's writable memory after RELRO. */
int GameRwCb(struct dl_phdr_info* info, size_t, void* data) {
    Rw* rw = static_cast<Rw*>(data);
    const char* name = info->dlpi_name ? info->dlpi_name : "";
    const char* base = strrchr(name, '/');
    if (strcmp(base ? base + 1 : name, "libmk64game.so") != 0) return 0;
    uintptr_t relroLo = 0, relroHi = 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_GNU_RELRO) { relroLo = info->dlpi_addr + ph->p_vaddr; relroHi = relroLo + ph->p_memsz; }
    }
    for (int i = 0; i < info->dlpi_phnum && rw->n < 4; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W)) continue;
        uintptr_t a = info->dlpi_addr + ph->p_vaddr;
        const uintptr_t b = a + ph->p_memsz;
        if (relroHi > a && relroHi <= b && relroLo <= a) a = relroHi;   /* RELRO opens the segment */
        if (a < b) rw->reg[rw->n++] = { a, b, 0 };
    }
    return 1;
}

size_t RwOff(uintptr_t p) {   /* an address in the state -> its place in shadow (SIZE_MAX: none) */
    for (unsigned r = 0; r < RW->n; r++)
        if (p >= RW->reg[r].lo && p < RW->reg[r].hi) return RW->reg[r].base + (p - RW->reg[r].lo);
    return SIZE_MAX;
}

/* The anonymous mappings inside the state, watched by the kernel from now on. */
bool RwTrackStart() {
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return false;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        unsigned long a, b, ino;
        char perm[8];
        int path = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %lu %n", &a, &b, perm, &ino, &path) < 4 || ino != 0 || perm[1] != 'w')
            continue;
        if (path > 0 && line[path] && line[path] != '\n') continue;   /* [heap], [stack]... */
        for (unsigned r = 0; r < RW->n; r++) {
            const uintptr_t lo = std::max<uintptr_t>(a, (RW->reg[r].lo + kRwPage - 1) / kRwPage * kRwPage);
            const uintptr_t hi = std::min<uintptr_t>(b, RW->reg[r].hi / kRwPage * kRwPage);
            if (hi > lo && hi - lo >= 16 * kRwPage && RW->ntrk < 6) RW->trk[RW->ntrk++] = { lo, hi };
        }
    }
    fclose(f);
    if (!RW->ntrk) return false;
    RW->uffd = int(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY));
    if (RW->uffd < 0) return false;
    uffdio_api api{};
    api.api = UFFD_API;
    api.features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED;
    RW->pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (RW->pagemap < 0 || ioctl(RW->uffd, UFFDIO_API, &api) != 0) return false;
    for (unsigned k = 0; k < RW->ntrk; k++) {
        uffdio_register reg{};
        reg.range = { RW->trk[k].lo, RW->trk[k].hi - RW->trk[k].lo };
        reg.mode = UFFDIO_REGISTER_MODE_WP;
        uffdio_writeprotect wp{};
        wp.range = reg.range;
        wp.mode = UFFDIO_WRITEPROTECT_MODE_WP;
        if (ioctl(RW->uffd, UFFDIO_REGISTER, &reg) != 0 || ioctl(RW->uffd, UFFDIO_WRITEPROTECT, &wp) != 0) return false;
    }
    return true;
}

/* Adds the watched pages written since the last call to dirty (and write-protects them again). */
bool RwTrackScan() {
    RW->wr.resize(512);
    for (unsigned k = 0; k < RW->ntrk; k++)
        for (uintptr_t at = RW->trk[k].lo; at < RW->trk[k].hi;) {
            pm_scan_arg a{};
            a.size = sizeof a;
            a.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
            a.start = at;
            a.end = RW->trk[k].hi;
            a.vec = reinterpret_cast<uintptr_t>(RW->wr.data());
            a.vec_len = RW->wr.size();
            a.category_mask = PAGE_IS_WRITTEN;
            a.return_mask = PAGE_IS_WRITTEN;
            const long n = ioctl(RW->pagemap, PAGEMAP_SCAN, &a);
            if (n < 0 || a.walk_end <= at) return false;
            for (long i = 0; i < n; i++)
                for (uintptr_t p = RW->wr[i].start; p < RW->wr[i].end; p += kRwPage) RW->dirty.push_back(p);
            at = a.walk_end;   /* the vector was full: on from where the walk stopped */
        }
    return true;
}

/* [a, b): the part of page p inside the state */
bool RwSpan(uintptr_t p, uintptr_t* a, uintptr_t* b) {
    for (unsigned r = 0; r < RW->n; r++)
        if (p + kRwPage > RW->reg[r].lo && p < RW->reg[r].hi) {
            *a = std::max(p, RW->reg[r].lo);
            *b = std::min(p + kRwPage, RW->reg[r].hi);
            return true;
        }
    return false;
}

void RwStop() {
    if (!RW) return;
    delete RW;
    RW = nullptr;
    malloc_trim(0);   /* the history's pages back to the system */
}

bool TexRestored(const void* p) {   /* textures elsewhere (libultraship's resources) stay as cached: a rewind
                                       * leaves them as they are, and so does a continuous run */
    return RW != nullptr && p != nullptr && RwOff(reinterpret_cast<uintptr_t>(p)) != SIZE_MAX;
}

bool RwStart() {
    RwStop();
    if (gRwFailed || NsoHeapBroken()) return false;
    RW = new (std::nothrow) Rw;
    if (!RW) return false;
    dl_iterate_phdr(GameRwCb, RW);
    if (!RW->n) { RwStop(); return false; }
    RW->reg[RW->n++] = { reinterpret_cast<uintptr_t>(NsoHeapBase()), reinterpret_cast<uintptr_t>(NsoHeapBase()) + NsoHeapReserve(), 0 };
    for (unsigned r = 0; r < RW->n; r++) {
        RW->reg[r].base = RW->total;
        RW->total += RW->reg[r].hi - RW->reg[r].lo;
    }
    if (RW->total >= (size_t(1) << 32) || !RwTrackStart()) { RwStop(); return false; }   /* offsets are 32-bit */
    RW->shadowLen = (RW->total + kRwPage - 1) / kRwPage * kRwPage;
    void* sh = mmap(nullptr, RW->shadowLen, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (sh == MAP_FAILED) { RW->shadowLen = 0; RwStop(); return false; }
    RW->shadow = static_cast<uint8_t*>(sh);
    try {
        RW->dirty.reserve(4096);
        for (unsigned r = 0; r < RW->n; r++)   /* the pages the kernel does not watch */
            for (uintptr_t p = RW->reg[r].lo / kRwPage * kRwPage; p < RW->reg[r].hi; p += kRwPage) {
                bool w = false;
                for (unsigned k = 0; k < RW->ntrk && !w; k++) w = p >= RW->trk[k].lo && p < RW->trk[k].hi;
                if (!w) RW->plain.push_back(p);
            }
        /* the first copy: watched pages that hold anything (present or swapped), every other one */
        std::vector<uint64_t> pm(4096);
        for (unsigned k = 0; k < RW->ntrk; k++)
            for (uintptr_t at = RW->trk[k].lo; at < RW->trk[k].hi;) {
                const size_t cnt = std::min<size_t>(pm.size(), (RW->trk[k].hi - at) / kRwPage);
                const ssize_t got = pread(RW->pagemap, pm.data(), cnt * 8, off_t(at / kRwPage * 8));
                if (got != ssize_t(cnt * 8)) { RwStop(); return false; }
                for (size_t i = 0; i < cnt; i++)
                    if (pm[i] & (uint64_t(3) << 62)) {   /* present or swapped (the kernel's write-protect
                                                          * markers of untouched pages look swapped) */
                        const uintptr_t p = at + i * kRwPage;
                        const uint64_t* w = reinterpret_cast<const uint64_t*>(p);
                        bool zero = true;
                        for (size_t k = 0; k < kRwPage / 8 && zero; k++) zero = w[k] == 0;
                        if (!zero) memcpy(RW->shadow + RwOff(p), w, kRwPage);   /* shadow pages start as zero */
                    }
                at += cnt * kRwPage;
            }
    } catch (...) { RwStop(); return false; }
    for (uintptr_t p : RW->plain) {
        uintptr_t a, b;
        if (RwSpan(p, &a, &b)) memcpy(RW->shadow + RwOff(a), reinterpret_cast<const void*>(a), b - a);
    }
    NsoHeapKeepReal();
    RW->run = ++gRwRuns;
    RW->top = 1;
    RW->on = true;
    return true;
}

void RwDropOldest() {
    std::vector<uint8_t>& r = RW->rec[(RW->top - uint64_t(RW->nrec) + 1) % kRwKeep];
    RW->kept -= r.size();
    std::vector<uint8_t>().swap(r);
    RW->nrec--;
}

/* Pages that may differ from shadow: the watched ones written since the last call and all others. */
bool RwDirty() {
    RW->dirty.clear();
    if (!RwTrackScan()) return false;
    RW->dirty.insert(RW->dirty.end(), RW->plain.begin(), RW->plain.end());
    return true;
}

/* The state now becomes ticket top + 1: what changed since top, its older bytes kept. */
bool RwNext() {
    std::vector<uint8_t>& t = RW->tmp;
    t.clear();
    size_t runAt = 0, runEnd = 0;   /* the open run: its header in tmp, its end in shadow */
    bool open_ = false;
    try {
        if (!RwDirty()) { RwStop(); return false; }
        for (uintptr_t p : RW->dirty) {
            uintptr_t a, b;
            if (!RwSpan(p, &a, &b)) continue;
            const size_t off = RwOff(a), len = b - a;
            uint8_t *mem = reinterpret_cast<uint8_t*>(a), *sh = RW->shadow + off;
            if (!memcmp(mem, sh, len)) continue;
            for (size_t c = 0; c < len; c += kRwPiece) {
                const size_t n = std::min(kRwPiece, len - c);
                if (!memcmp(mem + c, sh + c, n)) continue;
                if (!open_ || runEnd != off + c) {
                    const uint32_t hd[2] = { uint32_t(off + c), 0 };
                    runAt = t.size();
                    t.insert(t.end(), reinterpret_cast<const uint8_t*>(hd), reinterpret_cast<const uint8_t*>(hd) + 8);
                    open_ = true;
                }
                t.insert(t.end(), sh + c, sh + c + n);
                uint32_t l;
                memcpy(&l, t.data() + runAt + 4, 4);
                l += uint32_t(n);
                memcpy(t.data() + runAt + 4, &l, 4);
                runEnd = off + c + n;
                memcpy(sh + c, mem + c, n);
            }
        }
    } catch (...) { RwStop(); return false; }   /* shadow is half updated: start over */
    if (RW->nrec == kRwKeep - 1) RwDropOldest();
    while (RW->nrec > 0 && RW->kept + t.size() > kRwBudget) RwDropOldest();
    RW->top++;
    std::vector<uint8_t>& slot = RW->rec[RW->top % kRwKeep];
    try { slot.assign(t.begin(), t.end()); } catch (...) { RwStop(); return false; }
    slot.shrink_to_fit();
    RW->kept += slot.size();
    RW->nrec++;
    if (t.capacity() > (size_t(8) << 20)) std::vector<uint8_t>().swap(t);   /* a one-off big frame */
    return true;
}

/* shadow bytes [off, off + len) into the game's memory */
void RwPut(size_t off, size_t len) {
    for (unsigned r = 0; r < RW->n && len; r++) {
        const size_t rl = RW->reg[r].hi - RW->reg[r].lo;
        if (off < RW->reg[r].base || off >= RW->reg[r].base + rl) continue;
        const size_t n = std::min(RW->reg[r].base + rl - off, len);
        memcpy(reinterpret_cast<void*>(RW->reg[r].lo + (off - RW->reg[r].base)), RW->shadow + off, n);
        off += n;
        len -= n;
    }
}

/* The renderer's RSP / RDP state (render modes, colours, matrices, lights, tiles...) carries over from
 * one picture to the next, as on the console, and the game relies on it; it lives outside the game's
 * memory (as are the segment table and the s2dex marker), so each ticket keeps a copy and a load puts back the copy of the ticket it goes to.
 * A missing copy (never expected) leaves the state as it is. */
struct GfxKept {
    uint64_t run = 0, seq = ~uint64_t(0);
    Fast::RSP rsp;
    Fast::RDP rdp;
    uintptr_t seg[Fast::MAX_SEGMENT_POINTERS];   /* gSPSegment: the game sets some only now and then */
    bool marker;
};
std::vector<GfxKept>* gGfxKept = nullptr;

void GfxKeep(uint64_t run, uint64_t seq) {
    Fast::Interpreter* g = GetInterpreter();
    if (!g || !g->mRsp || !g->mRdp) return;
    if (!gGfxKept) gGfxKept = new std::vector<GfxKept>(kRwKeep);
    GfxKept& k = (*gGfxKept)[seq % kRwKeep];
    k.run = run;
    k.seq = seq;
    k.rsp = *g->mRsp;
    k.rdp = *g->mRdp;
    memcpy(k.seg, g->mSegmentPointers, sizeof k.seg);
    k.marker = g->mMarkerOn;
}

void GfxBack(uint64_t run, uint64_t seq) {
    Fast::Interpreter* g = GetInterpreter();
    if (!g || !g->mRsp || !g->mRdp) return;
    if (gGfxKept) {
        const GfxKept& k = (*gGfxKept)[seq % kRwKeep];
        if (k.run == run && k.seq == seq) {
            void* const zbuf = g->mRdp->z_buf_address;   /* tied to the renderer's current target */
            void* const cimg = g->mRdp->color_image_address;
            *g->mRsp = k.rsp;
            *g->mRdp = k.rdp;
            g->mRdp->z_buf_address = zbuf;
            g->mRdp->color_image_address = cimg;
            memcpy(g->mSegmentPointers, k.seg, sizeof k.seg);
            g->mMarkerOn = k.marker;
        }
    }
    g->mRsp->lights_changed = true;   /* derived state the renderer rebuilds */
    g->mRdp->textures_changed[0] = g->mRdp->textures_changed[1] = true;
    g->mRdp->viewport_or_scissor_changed = true;
}

void GfxForget() { delete gGfxKept; gGfxKept = nullptr; }

bool SnapSave(void* buf) {
    RwTicket t{ 0, 0 };
    bool ok = false;
    if (M.live && !gRwFailed && !NsoHeapBroken()) {
        NsoHeapLock();
        ok = RW && RW->on ? RwNext() : RwStart();
        NsoHeapUnlock();
    } else {
        RwStop();
    }
    if (ok) t = RwTicket{ RW->run, RW->top };
    if (ok) GfxKeep(RW->run, RW->top);
    memcpy(buf, &t, sizeof t);
    return ok;
}

bool SnapLoad(const void* buf) {
    RwTicket t;
    memcpy(&t, buf, sizeof t);
    if (!M.live || gRwFailed || !RW || !RW->on || t.run != RW->run || t.seq > RW->top ||
        t.seq < RW->top - uint64_t(RW->nrec))
        return false;
    NsoHeapLock();
    bool ok = true;
    try {
        ok = RwDirty();
    } catch (...) { ok = false; }
    if (!ok) {   /* the kernel could not say what changed: the game is as it was, no history */
        NsoHeapUnlock();
        RwStop();
        return false;
    }
    for (uintptr_t p : RW->dirty) {   /* back to shadow (the newest ticket) where the game wrote since */
        uintptr_t a, b;
        if (!RwSpan(p, &a, &b)) continue;
        const uint8_t* sh = RW->shadow + RwOff(a);
        if (memcmp(reinterpret_cast<void*>(a), sh, b - a)) memcpy(reinterpret_cast<void*>(a), sh, b - a);
    }
    for (; RW->top > t.seq; RW->top--, RW->nrec--) {   /* then one ticket back at a time */
        std::vector<uint8_t>& r = RW->rec[RW->top % kRwKeep];
        const uint8_t *p = r.data(), *end = p + r.size();
        while (p + 8 <= end) {
            uint32_t off, len;
            memcpy(&off, p, 4);
            memcpy(&len, p + 4, 4);
            if (size_t(off) + len > RW->total || p + 8 + len > end) break;
            memcpy(RW->shadow + off, p + 8, len);
            RwPut(off, len);
            p += 8 + len;
        }
        RW->kept -= r.size();
        std::vector<uint8_t>().swap(r);
    }
    const bool heapOk = NsoHeapCheck();
    NsoHeapUnlock();
    if (!heapOk) {   /* never expected; the race goes back to the title rather than crash later */
        fprintf(stderr, "NSO: SpaghettiKart rewind found its heap damaged; rewind is off, the game restarts\n");
        gRwFailed = true;
        RwStop();
        CM_RequestReset();
    }
    if (heapOk) GfxBack(t.run, t.seq);
    M.pics.clear();
    gTexClear = true;
    std::lock_guard<std::mutex> lock(M.audioMutex);   /* the newer position's sound */
    M.audio.clear();
    M.audioPos = 0.0;
    return heapOk;
}

const NsomodSnapshot kSnap = { sizeof(RwTicket), SnapSave, SnapLoad };

/* Reset Game, or the module being replaced by another one. libultraship cannot be torn down
 * and built again inside one process and the libraries never unload (see the Makefile), so the
 * session stays and the game goes back to its first screen: SpaghettiKart's own reset
 * (CM_RequestReset, applied at the top of the next game frame). */
void ModShutdown() {
    if (!M.live) return;
    CM_RequestReset();
    RwStop();
    GfxForget();
    M.pics.clear();
    AudioClear();
}

const NsomodApi kApi = {
    NSOMOD_API_VERSION, kW, kH, 30.0, 2, ModInit, ModFrame, ModAudioPull, nullptr, nullptr, ModShutdown, true,
};
}  // namespace

extern "C" const NsomodApi* nsomod_get_api(void) { return &kApi; }
extern "C" __attribute__((visibility("default"))) const NsomodSnapshot* nsomod_snapshot(void) { return &kSnap; }

static int CvarGetI(const char* name, int def) { return CVarGetInteger(name, def); }
static float CvarGetF(const char* name, float def) { return CVarGetFloat(name, def); }
static void CvarSetI(const char* name, int val) { CVarSetInteger(name, val); }
static void CvarSetF(const char* name, float val) { CVarSetFloat(name, val); }
static void CvarSaveFn(void) { CVarSave(); }
static void CvarApply(const char* name)
{
    if (!name || !Ship::Context::GetRawInstance() || !Ship::Context::GetRawInstance()->GetWindow()) return;
    auto wnd = Ship::Context::GetRawInstance()->GetWindow();
    if (strcmp(name, "gMSAAValue") == 0)
        wnd->SetMsaaLevel(CVarGetInteger("gMSAAValue", 1));
    if (strcmp(name, "gInternalResolution") == 0)
        wnd->SetResolutionMultiplier(CVarGetFloat("gInternalResolution", 1.0f));
}
static const NsomodCvar kCvar = {
    NSOMOD_CVAR_VERSION, CvarGetI, CvarSetI, CvarGetF, CvarSetF, CvarSaveFn, CvarApply,
};
extern "C" __attribute__((visibility("default"))) const NsomodCvar* nsomod_cvar(void) { return &kCvar; }

extern "C" __attribute__((visibility("default"))) double nsomod_present_fps(void)
{
    /* What SpaghettiKart really draws per game update (30 a second): the FPS setting, capped at
     * the display's refresh rate while its vsync setting is on (GameEngine::GetInterpolationFPS),
     * in steps of 30. */
    if (!M.live) return 30.0;
    const unsigned v = GameEngine::GetInterpolationFPS();
    return v <= 30 ? 30.0 : 30.0 * double((v + 29) / 30);
}
extern "C" __attribute__((visibility("default"))) bool nsomod_did_logic(void) { return gDidLogic; }
extern "C" __attribute__((visibility("default"))) bool nsomod_will_logic(void) { return M.pics.empty(); }
extern "C" __attribute__((visibility("default"))) void nsomod_skip_interp(bool on)
{
    gSkipInterp = on ? 1 : 0;
    if (on) M.pics.clear();   /* leftover interpolated presents would delay logic frames */
}

/* libultraship hooks (weak references in the patched tree) */
static void CaptureRgb(std::array<uint8_t, kW * kH * 3>& dst, const uint8_t* rgba, int width, int height)
{
    for (int y = 0; y < kH; ++y) {
        const int sy = height - 1 - (y * height / kH);   /* GL rows go bottom-up */
        for (int x = 0; x < kW; ++x) {
            const size_t s = (size_t(sy) * width + size_t(x * width / kW)) * 4;
            const size_t t = (size_t(y) * kW + x) * 3;
            dst[t] = rgba[s];
            dst[t + 1] = rgba[s + 1];
            dst[t + 2] = rgba[s + 2];
        }
    }
}

extern "C" void NsoLusCaptureFrame(const uint8_t* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return;
    std::array<uint8_t, kW * kH * 3> pic{};
    CaptureRgb(pic, rgba, width, height);
    M.rgb = pic;
    M.pics.push_back(pic);
}

/* The game's clock (osGetCount: sound randomness, frame time, Controller Pak ids; osGetTime: the
 * profiler; heap.syms points the game library's calls here) counts game updates, 30 a second,
 * instead of real time, so a rewound or fast-forwarded stretch plays out exactly as the first time. */
extern "C" __attribute__((visibility("default"))) uint64_t __wrap_osGetTime(void) {
    return 0x100000 + uint64_t(gAudioClock ? gAudioClock->updates : 0) * (46875000 / 30);
}
extern "C" __attribute__((visibility("default"))) uint32_t __wrap_osGetCount(void) { return uint32_t(__wrap_osGetTime()); }

/* The renderer's noise (dither) pattern follows the game update and the picture within it, not a
 * count of every picture drawn, so a rewound or fast-forwarded stretch draws the same noise. */
extern "C" bool NsoLusNoiseFrame(uint32_t* frame) {
    if (!frame || !gAudioClock) return false;
    *frame = uint32_t(gAudioClock->updates) * 16u + uint32_t(M.pics.size() & 15);
    return true;
}

extern "C" int NsoLusAudioBuffered(void) {
    if (!gAudioClock) return 0;
    const int64_t left = gAudioClock->made - gAudioClock->updates * kInRate / 30;
    return int(std::clamp<int64_t>(left, 0, 1 << 20));
}

extern "C" bool NsoLusCaptureAudio(const uint8_t* bytes, size_t length) {
    if (!bytes || length < sizeof(int16_t) * 2) return false;
    const int16_t* s = reinterpret_cast<const int16_t*>(bytes);
    const size_t frames = length / (sizeof(int16_t) * 2);
    if (gAudioClock) gAudioClock->made += int64_t(frames);
    std::lock_guard<std::mutex> lock(M.audioMutex);
    for (size_t i = 0; i < frames; ++i) {
        if (M.audio.size() >= kAudioCap) {
            M.audio.pop_front();
            M.audioPos = std::max(0.0, M.audioPos - 1.0);
        }
        M.audio.push_back({ s[i * 2], s[i * 2 + 1] });
    }
    return true;
}

extern "C" bool NsoLusWriteControllerInput(OSContPad* pad) {
    if (!pad) return false;
    const NsomodInput& p = M.in;
    auto axis = [](float v, bool neg, bool pos) -> int8_t {
        if (v > 0.15f || v < -0.15f) return int8_t(std::clamp(v * 80.0f, -80.0f, 80.0f));
        return int8_t(pos ? 80 : neg ? -80 : 0);
    };
    const bool analog = p.lx > 0.15f || p.lx < -0.15f || p.ly > 0.15f || p.ly < -0.15f;
    memset(pad, 0, sizeof(OSContPad));
    pad->button = uint16_t((p.a ? A_BUTTON : 0) | (p.b ? B_BUTTON : 0) | (p.z ? Z_TRIG : 0) |
                           (p.start ? START_BUTTON : 0) | (p.l ? L_TRIG : 0) | (p.r ? R_TRIG : 0) |
                           (p.ry < -0.5f ? U_CBUTTONS : 0) | (p.ry > 0.5f ? D_CBUTTONS : 0) |
                           (p.rx < -0.5f ? L_CBUTTONS : 0) | (p.rx > 0.5f ? R_CBUTTONS : 0));
    pad->stick_x = analog ? axis(p.lx, false, false) : axis(0, p.left, p.right);
    pad->stick_y = analog ? axis(-p.ly, false, false) : axis(0, p.down, p.up);   /* N64 y is up */
    return true;
}
