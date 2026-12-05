/* starshipmod.cpp - Star Fox 64 (Starship, nso-dev) as an NSO in-process module
 * (systems/nsomod.h). Starship's own objects, built from the nso-dev pin (the NSO_BUILD
 * switch, and libultraship's frame, audio and pad hooks as weak symbols, already in
 * that tree), are linked here (Makefile) in two libraries, libsf64game.so
 * (every decompiled C object: the game's variables) and libstarshipmod.so (libultraship,
 * the port glue and this file). libultraship runs a hidden SDL window of its own; its
 * hooks land in the functions below. A suspend point is the game library's .data/.bss,
 * gzip'd, with its pointers moved on load (the libraries load at another address every
 * run); rewind keeps the same memory per frame (nsomod_snapshot). The Ports tab builds it
 * on the user's machine (nso-build.sh, src/portsrc.h); `make install` does it in a dev tree. */
#include <systems/nsomod.h>

#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <zlib.h>
#include <fcntl.h>
#include <malloc.h>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "port/Engine.h"
#include "port/resource/type/audio/SoundFont.h"
#include "public/bridge/windowbridge.h"
#include <libultraship.h>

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
}

extern "C" {
void Main_SetVIMode(void);
void Main_Initialize(void);
void Main_ThreadEntry(void* arg);
void Lib_FillScreen(u8 setFill);
extern u16 gNextGameState;   /* sys.h */
}
void push_frame();   /* port/Game.cpp */

extern "C" int NsoSkipInterpolation;   /* set by nsomod_skip_interp (below) */

namespace {
constexpr int kW = 640, kH = 480;
constexpr int kInRate = 32000, kHostRate = 48000;
constexpr size_t kAudioCap = 32768;

struct Mod {
    std::vector<uint8_t> rgb;            /* current picture; size follows the captured frame */
    std::deque<std::vector<uint8_t>> pics;   /* interpolated presents of one logic frame */
    int capW = kW, capH = kH;            /* last captured size; starts at the port's native frame */
    int hostW = 0, hostH = 0;            /* NSO window, cached at start / resize */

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
std::atomic<bool> gMotorOn{false};   /* Rumble Pak motor, see __wrap___osMotorAccess */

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

NsomodFrame ModFrame(const NsomodInput* in);

bool ModInit(const NsomodConfig* cfg) {
    if (!cfg || !cfg->data_path || !cfg->data_path[0]) return false;
    if (M.live) {   /* back from Game Selection (keep_loaded): the session is still there */
        if (M.path != cfg->data_path) return false;
        M.hostDpy = glXGetCurrentDisplay();
        M.hostDraw = glXGetCurrentDrawable();
        M.hostCtx = glXGetCurrentContext();
        {
            std::lock_guard<std::mutex> lock(M.audioMutex);   /* sound of before the pause */
            M.audio.clear();
            M.audioPos = 0.0;
        }
        gMotorOn.store(false, std::memory_order_relaxed);
        if (M.win && M.hostW > 0 && M.hostH > 0) SDL_SetWindowSize(M.win, M.hostW, M.hostH);
        return HostRestore();
    }
    M.hostDpy = glXGetCurrentDisplay();
    M.hostDraw = glXGetCurrentDrawable();
    M.hostCtx = glXGetCurrentContext();
    if (!M.hostDpy || !M.hostCtx || !M.hostDraw) return false;
    setenv("SHIP_HOME", cfg->data_path, 1);
    {   /* sf64.o2r and starship.o2r: the save folder first, else the module's own folder
         * (systems/n64/starship, where the Ports tab build puts them) */
        Dl_info di;
        std::string app = cfg->data_path;
        if (dladdr(reinterpret_cast<const void*>(&ModFrame), &di) && di.dli_fname && strchr(di.dli_fname, '/'))
            app.assign(di.dli_fname, strrchr(di.dli_fname, '/'));
        setenv("SHIP_APP_DIR", app.c_str(), 1);
    }
    setenv("NSO_EMBED_MODE", "1", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);   /* NSO plays the captured samples */
    GameEngine::Create();
    /* 20 is Starship's "Original" (no interpolation). Keep a value already in the
     * port's starship.cfg.json (the settings page can raise it); only default once. */
    if (CVarGetInteger("gInterpolationFPS", -1) < 20)
        CVarSetInteger("gInterpolationFPS", 20);
    M.win = SDL_GL_GetCurrentWindow();
    M.ctx = SDL_GL_GetCurrentContext();
    if (!M.win || !M.ctx) { HostRestore(); return false; }
    if (M.hostW > 0 && M.hostH > 0) SDL_SetWindowSize(M.win, M.hostW, M.hostH);
    Main_SetVIMode();
    Lib_FillScreen(1);
    Main_Initialize();
    Main_ThreadEntry(nullptr);
    GameRelease();
    M.path = cfg->data_path;
    M.live = true;
    return true;
}

static bool gDidLogic = true;

NsomodFrame ModFrame(const NsomodInput* in) {
    M.in = in ? *in : NsomodInput{};
    gDidLogic = false;
    if (M.live) {
        if (M.pics.empty()) {
            /* NSO rewind / fast forward: one game update per call, drawn once ("Original" for
             * this frame only, not saved), so fast forward is 4x at every FPS setting. */
            const bool once = NsoSkipInterpolation != 0;
            const int fps = CVarGetInteger("gInterpolationFPS", 20), match = CVarGetInteger("gMatchRefreshRate", 0);
            if (once) {
                CVarSetInteger("gInterpolationFPS", 20);
                if (match) CVarSetInteger("gMatchRefreshRate", 0);
            }
            GameCurrent();
            WindowIsRunning();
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
    return { M.rgb.empty() ? nullptr : M.rgb.data(), M.capW, M.capH };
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

/* ---- suspend points (see the header comment) ---- */
struct Lib {
    const char* name = nullptr;
    uintptr_t lo = 0, hi = 0;
    uintptr_t rw[4][2] = {};   /* start, size */
    unsigned nrw = 0;
    uint8_t id[20] = {};
};
int LibCb(struct dl_phdr_info* info, size_t, void* data) {
    Lib* L = static_cast<Lib*>(data);
    if (!info->dlpi_name || strcmp(info->dlpi_name, L->name) != 0) return 0;
    uintptr_t relroLo = 0, relroHi = 0;
    L->lo = UINTPTR_MAX;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        const uintptr_t a = info->dlpi_addr + ph->p_vaddr;
        if (ph->p_type == PT_GNU_RELRO) { relroLo = a; relroHi = a + ph->p_memsz; }
        if (ph->p_type == PT_LOAD) {
            L->lo = std::min(L->lo, a);
            L->hi = std::max(L->hi, a + ph->p_memsz);
        }
        if (ph->p_type == PT_NOTE) {
            const uint8_t *p = reinterpret_cast<const uint8_t*>(a), *end = p + ph->p_memsz;
            while (p + sizeof(ElfW(Nhdr)) <= end) {
                const ElfW(Nhdr)* nh = reinterpret_cast<const ElfW(Nhdr)*>(p);
                const uint8_t* desc = p + sizeof *nh + ((nh->n_namesz + 3) & ~3u);
                if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && !memcmp(p + sizeof *nh, "GNU", 4))
                    memcpy(L->id, desc, nh->n_descsz < 20 ? nh->n_descsz : 20);
                p = desc + ((nh->n_descsz + 3) & ~3u);
            }
        }
    }
    for (int i = 0; i < info->dlpi_phnum && L->nrw < 4; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W)) continue;
        uintptr_t a = info->dlpi_addr + ph->p_vaddr;
        const uintptr_t b = a + ph->p_memsz;
        if (relroHi > a && relroHi <= b && relroLo <= a) a = relroHi;   /* RELRO opens the segment */
        if (a < b) { L->rw[L->nrw][0] = a; L->rw[L->nrw][1] = b - a; L->nrw++; }
    }
    return 1;
}
bool LibFind(Lib* L, const void* sym) {
    Dl_info di;
    *L = Lib{};
    if (!dladdr(sym, &di) || !di.dli_fname) return false;
    L->name = di.dli_fname;
    return dl_iterate_phdr(LibCb, L) && L->nrw > 0;
}

/* Pointers the game keeps into libultraship's heap (the data of every loaded
 * resource, GameEngine_Malloc blocks) mean nothing in another process. A state
 * remembers which words of the game's memory hold one (and which resource, by
 * path, or which block it is) and the load points them at this run's copy. The
 * game library is linked with --wrap on GameEngine_Malloc (Makefile) so its
 * blocks are known. */
struct Reg { int kind; std::string name; size_t size; };   /* kind 0 resource, 1 malloc'd block */
std::unordered_map<const void*, Reg> gReg;
std::mutex gRegMutex;

}
extern "C" void* __wrap_GameEngine_Malloc(size_t size);
namespace {
struct StateHead {
    char magic[8];
    uint8_t id[20], modId[20];
    uint32_t nrw;
    uint64_t gameLo, gameSize, modLo, modSize;
    uint64_t rw[4][2];   /* offset from gameLo, size */
};
const char kMagic[8] = "NSOSF64";

bool Head(StateHead* h, Lib* g, Lib* m) {
    if (!LibFind(g, reinterpret_cast<const void*>(&Main_Initialize)) ||
        !LibFind(m, reinterpret_cast<const void*>(&ModFrame)) || g->lo == m->lo) return false;
    memset(h, 0, sizeof *h);
    memcpy(h->magic, kMagic, 8);
    memcpy(h->id, g->id, 20);
    memcpy(h->modId, m->id, 20);
    h->nrw = g->nrw;
    h->gameLo = g->lo; h->gameSize = g->hi - g->lo;
    h->modLo = m->lo; h->modSize = m->hi - m->lo;
    for (unsigned i = 0; i < g->nrw; i++) { h->rw[i][0] = g->rw[i][0] - g->lo; h->rw[i][1] = g->rw[i][1]; }
    return true;
}

void Relocate(uint8_t* p, size_t n, const uint64_t lo[2], const uint64_t size[2], const uint64_t d[2]) {
    if (!d[0] && !d[1]) return;
    for (size_t k = 0; k + 8 <= n;) {
        uint64_t v;
        memcpy(&v, p + k, 8);
        const int i = v - lo[0] <= size[0] ? 0 : v - lo[1] <= size[1] ? 1 : -1;
        if (i < 0) { k += 4; continue; }
        v += d[i];
        memcpy(p + k, &v, 8);
        k += 8;
    }
}

/* ---- rewind history (nsomod_snapshot: NSO's rewind screen, src/rewind.h local mode) ----
 * The same game library .data / .bss as a suspend point (~10 MB), but what NSO keeps per frame is
 * a 16-byte ticket and the states stay here, as in systems/n64/sm64: `shadow` is a copy of the state at
 * the newest ticket; each ticket after the oldest keeps the bytes it changed, as they were before
 * (64-byte pieces), so going back puts those bytes back one ticket at a time. The pages the game
 * changed since the last ticket are found by comparing the state with shadow, page by page. The
 * .bss (~9 MB of the ~10) is anonymous memory: there the kernel says which pages were written
 * (userfaultfd write-protect, async, and PAGEMAP_SCAN on that range only, Linux 6.7+), so only those
 * are compared; without it (older kernel) every page is (~2.5 ms a frame). Not the kernel's
 * soft-dirty bits as systems/n64/sm64 does: resetting them (/proc/self/clear_refs) walks and
 * write-protects the whole process, which with libultraship and the GPU driver loaded, cost more
 * per frame than the comparison. Within one run the libraries and
 * libultraship's resources do not move, so nothing is relocated. NSO asks between two frames, when
 * libultraship's audio thread waits for the next one. */
constexpr size_t kRwPage = 4096, kRwPiece = 64;
constexpr int kRwKeep = 640;                  /* tickets kept: more than NSO's 600 frames */
constexpr size_t kRwBudget = size_t(192) << 20;   /* bytes of history kept at most (the oldest go first) */

struct RwTicket { uint64_t run, seq; };   /* run 0 = no state */
struct RwPage { uintptr_t a, b; size_t off; bool trk; };   /* a page's part of the state, where it sits
                                                            * in shadow, written pages known (trk) */

struct Rw {
    bool on = false;
    uintptr_t lo[4] = {}, hi[4] = {};
    size_t base[4] = {};
    unsigned n = 0;
    size_t total = 0;
    std::vector<RwPage> page;
    std::vector<uint8_t> shadow, tmp;
    uint64_t run = 0, top = 0;
    int nrec = 0;
    std::vector<uint8_t> rec[kRwKeep];   /* by seq % kRwKeep: runs of { uint32 off, uint32 len, len old bytes } */
    int uffd = -1, pagemap = -1;          /* write tracking of [tlo, thi) */
    uintptr_t tlo = 0, thi = 0;
    std::vector<uint8_t> cand;            /* per page: compare it this time */
    std::vector<page_region> wr;
    ~Rw() {
        if (uffd >= 0) close(uffd);       /* unregisters the range */
        if (pagemap >= 0) close(pagemap);
    }
} *RW = nullptr;
uint64_t gRwRuns = 0;

/* Write tracking for the largest anonymous mapping inside the state (the .bss); false = none. */
bool RwTrackStart() {
    FILE* f = fopen("/proc/self/maps", "r");
    char line[512];
    uintptr_t lo = 0, hi = 0;
    while (f && fgets(line, sizeof line, f)) {
        unsigned long a, b, ino;
        char perm[8];
        int path = 0;
        if (sscanf(line, "%lx-%lx %7s %*s %*s %lu %n", &a, &b, perm, &ino, &path) < 4 || ino != 0 || perm[1] != 'w')
            continue;
        if (path > 0 && line[path] && line[path] != '\n') continue;   /* [heap], [stack]... */
        for (unsigned r = 0; r < RW->n; r++)
            if (a >= RW->lo[r] && b <= (RW->hi[r] + kRwPage - 1) / kRwPage * kRwPage && b - a > hi - lo) { lo = a; hi = b; }
    }
    if (f) fclose(f);
    if (hi - lo < 64 * kRwPage) return false;
    RW->uffd = int(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY));
    if (RW->uffd < 0) return false;
    uffdio_api api{};
    api.api = UFFD_API;
    api.features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED;
    uffdio_register reg{};
    reg.range = { lo, hi - lo };
    reg.mode = UFFDIO_REGISTER_MODE_WP;
    uffdio_writeprotect wp{};
    wp.range = reg.range;
    wp.mode = UFFDIO_WRITEPROTECT_MODE_WP;
    RW->pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (RW->pagemap < 0 || ioctl(RW->uffd, UFFDIO_API, &api) != 0 || ioctl(RW->uffd, UFFDIO_REGISTER, &reg) != 0 ||
        ioctl(RW->uffd, UFFDIO_WRITEPROTECT, &wp) != 0) {
        close(RW->uffd);
        RW->uffd = -1;
        return false;
    }
    RW->tlo = lo;
    RW->thi = hi;
    return true;
}

/* Marks the tracked pages written since the last call (and write-protects them again); false = the
 * kernel could not say: compare them all. */
bool RwTrackScan() {
    size_t first = 0;   /* index of the page at tlo: pages are in address order, region by region */
    for (unsigned r = 0; r < RW->n; r++) {
        const uintptr_t p0 = RW->lo[r] / kRwPage, p1 = (RW->hi[r] + kRwPage - 1) / kRwPage;
        if (RW->tlo / kRwPage >= p0 && RW->tlo / kRwPage < p1) { first += RW->tlo / kRwPage - p0; break; }
        first += p1 - p0;
    }
    RW->wr.resize(256);
    for (uintptr_t at = RW->tlo; at < RW->thi;) {
        pm_scan_arg a{};
        a.size = sizeof a;
        a.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
        a.start = at;
        a.end = RW->thi;
        a.vec = reinterpret_cast<uintptr_t>(RW->wr.data());
        a.vec_len = RW->wr.size();
        a.category_mask = PAGE_IS_WRITTEN;
        a.return_mask = PAGE_IS_WRITTEN;
        const long n = ioctl(RW->pagemap, PAGEMAP_SCAN, &a);
        if (n < 0 || a.walk_end <= at) return false;
        for (long k = 0; k < n; k++)
            for (uintptr_t p = RW->wr[k].start; p < RW->wr[k].end; p += kRwPage) {
                const size_t i = first + (p - RW->tlo) / kRwPage;
                if (i < RW->cand.size()) RW->cand[i] = 1;
            }
        at = a.walk_end;   /* the vector was full: on from where the walk stopped */
    }
    return true;
}

void RwStop() {
    if (!RW) return;
    delete RW;
    RW = nullptr;
    malloc_trim(0);   /* the history's pages back to the system */
}

bool RwStart() {
    Lib g;
    RwStop();
    if (!LibFind(&g, reinterpret_cast<const void*>(&Main_Initialize))) return false;
    RW = new (std::nothrow) Rw;
    if (!RW) return false;
    size_t npages = 0;
    for (unsigned r = 0; r < g.nrw; r++) {
        RW->lo[r] = g.rw[r][0];
        RW->hi[r] = g.rw[r][0] + g.rw[r][1];
        RW->base[r] = RW->total;
        RW->total += g.rw[r][1];
        const size_t n = (RW->hi[r] + kRwPage - 1) / kRwPage - RW->lo[r] / kRwPage;
        npages += n;
    }
    RW->n = g.nrw;
    try {
        RW->page.resize(npages);
        RW->cand.resize(npages);
        RW->shadow.resize(RW->total);
    } catch (...) { RwStop(); return false; }
    const bool trk = RwTrackStart();   /* before shadow is taken: no write in between is missed */
    size_t i = 0;
    for (unsigned r = 0; r < RW->n; r++)
        for (uintptr_t p = RW->lo[r] / kRwPage * kRwPage; p < RW->hi[r]; p += kRwPage, i++) {
            RwPage& pg = RW->page[i];
            pg.a = std::max(p, RW->lo[r]);
            pg.b = std::min(p + kRwPage, RW->hi[r]);
            pg.off = RW->base[r] + (pg.a - RW->lo[r]);
            pg.trk = trk && pg.a >= RW->tlo && pg.b <= RW->thi;
        }
    for (unsigned r = 0; r < RW->n; r++)
        memcpy(RW->shadow.data() + RW->base[r], reinterpret_cast<const void*>(RW->lo[r]), RW->hi[r] - RW->lo[r]);
    RW->run = ++gRwRuns;
    RW->top = 1;
    RW->on = true;
    return true;
}

void RwDropOldest() {
    std::vector<uint8_t>& r = RW->rec[(RW->top - uint64_t(RW->nrec) + 1) % kRwKeep];
    std::vector<uint8_t>().swap(r);
    RW->nrec--;
}

/* The state now becomes ticket top + 1: what changed since top, its older bytes kept. */
bool RwNext() {
    std::vector<uint8_t>& t = RW->tmp;
    t.clear();
    size_t runAt = 0, runEnd = 0;   /* the open run: its header in tmp, its end in shadow */
    bool open_ = false;
    const bool scanned = RW->uffd >= 0 && (std::fill(RW->cand.begin(), RW->cand.end(), 0), RwTrackScan());
    try {
        for (size_t i = 0; i < RW->page.size(); i++) {
            const RwPage& pg = RW->page[i];
            if (scanned && pg.trk && !RW->cand[i]) continue;   /* not written since the last ticket */
            uint8_t *mem = reinterpret_cast<uint8_t*>(pg.a), *sh = RW->shadow.data() + pg.off;
            const size_t len = pg.b - pg.a;
            if (!memcmp(mem, sh, len)) continue;
            for (size_t c = 0; c < len; c += kRwPiece) {
                const size_t n = std::min(kRwPiece, len - c);
                if (!memcmp(mem + c, sh + c, n)) continue;
                if (!open_ || runEnd != pg.off + c) {
                    const uint32_t hd[2] = { uint32_t(pg.off + c), 0 };
                    runAt = t.size();
                    t.insert(t.end(), reinterpret_cast<const uint8_t*>(hd), reinterpret_cast<const uint8_t*>(hd) + 8);
                    open_ = true;
                }
                t.insert(t.end(), sh + c, sh + c + n);
                uint32_t l;
                memcpy(&l, t.data() + runAt + 4, 4);
                l += uint32_t(n);
                memcpy(t.data() + runAt + 4, &l, 4);
                runEnd = pg.off + c + n;
                memcpy(sh + c, mem + c, n);
            }
        }
    } catch (...) { RwStop(); return false; }   /* shadow is half updated: start over */
    if (RW->nrec == kRwKeep - 1) RwDropOldest();
    size_t kept = t.size();
    for (int k = 0; k < kRwKeep; k++) kept += RW->rec[k].size();
    while (RW->nrec > 0 && kept > kRwBudget) {
        kept -= RW->rec[(RW->top - uint64_t(RW->nrec) + 1) % kRwKeep].size();
        RwDropOldest();
    }
    RW->top++;
    std::vector<uint8_t>& slot = RW->rec[RW->top % kRwKeep];
    try { slot.assign(t.begin(), t.end()); } catch (...) { RwStop(); return false; }
    slot.shrink_to_fit();
    RW->nrec++;
    if (t.capacity() > (size_t(8) << 20)) std::vector<uint8_t>().swap(t);   /* a one-off big frame */
    return true;
}

/* shadow bytes [off, off + len) into the game's memory */
void RwPut(size_t off, size_t len) {
    for (unsigned r = 0; r < RW->n && len; r++) {
        const size_t rl = RW->hi[r] - RW->lo[r];
        if (off < RW->base[r] || off >= RW->base[r] + rl) continue;
        const size_t n = std::min(RW->base[r] + rl - off, len);
        memcpy(reinterpret_cast<void*>(RW->lo[r] + (off - RW->base[r])), RW->shadow.data() + off, n);
        off += n;
        len -= n;
    }
}

bool SnapSave(void* buf) {
    RwTicket t{ 0, 0 };
    const bool ok = M.live && (RW && RW->on ? RwNext() : RwStart());
    if (ok) t = RwTicket{ RW->run, RW->top };
    memcpy(buf, &t, sizeof t);
    return ok;
}

bool SnapLoad(const void* buf) {
    RwTicket t;
    memcpy(&t, buf, sizeof t);
    if (!M.live || !RW || !RW->on || t.run != RW->run || t.seq > RW->top || t.seq < RW->top - uint64_t(RW->nrec))
        return false;
    for (const RwPage& pg : RW->page) {   /* back to shadow (the newest ticket) where the game wrote since */
        void* mem = reinterpret_cast<void*>(pg.a);
        const uint8_t* sh = RW->shadow.data() + pg.off;
        if (memcmp(mem, sh, pg.b - pg.a)) memcpy(mem, sh, pg.b - pg.a);
    }
    for (; RW->top > t.seq; RW->top--, RW->nrec--) {   /* then one ticket back at a time */
        std::vector<uint8_t>& r = RW->rec[RW->top % kRwKeep];
        const uint8_t *p = r.data(), *end = p + r.size();
        while (p + 8 <= end) {
            uint32_t off, len;
            memcpy(&off, p, 4);
            memcpy(&len, p + 4, 4);
            memcpy(RW->shadow.data() + off, p + 8, len);
            RwPut(off, len);
            p += 8 + len;
        }
        std::vector<uint8_t>().swap(r);
    }
    std::lock_guard<std::mutex> lock(M.audioMutex);   /* the newer position's sound */
    M.audio.clear();
    M.audioPos = 0.0;
    return true;
}

const NsomodSnapshot kSnap = { sizeof(RwTicket), SnapSave, SnapLoad };

/* Where the game's memory holds a pointer into a registered heap block. */
struct Fix { uint64_t off; uint32_t reg; uint64_t delta; };

bool GzPut(gzFile z, const void* p, size_t n) { return gzwrite(z, p, unsigned(n)) == int(n); }
bool GzGet(gzFile z, void* p, size_t n) { return gzread(z, p, unsigned(n)) == int(n); }

bool ModStateSave(const char* path) {
    StateHead h;
    Lib g, m;
    if (!M.live || !path || !Head(&h, &g, &m)) return false;
    struct Range { uintptr_t lo, hi; uint32_t reg; };
    std::vector<Reg> regs;
    std::vector<Range> ranges;
    {
        std::lock_guard<std::mutex> lock(gRegMutex);
        Ship::Context::GetInstance()->GetResourceManager()->ForEachCachedResource(
            [&](const std::string& name, Ship::IResource* res) {
                void* p = res->GetRawPointer();
                if (!p) return;
                const size_t n = res->GetPointerSize();
                ranges.push_back({ reinterpret_cast<uintptr_t>(p), reinterpret_cast<uintptr_t>(p) + n, uint32_t(regs.size()) });
                regs.push_back(Reg{ 0, name, n });
                /* the game copies a font's header into its own memory, keeping the
                 * font's instrument and drum arrays (vectors inside the resource) */
                if (auto* font = dynamic_cast<SF64::SoundFont*>(res)) {
                    if (!font->mInstruments.empty())
                        regs.push_back(Reg{ 2, name, font->mInstruments.size() * sizeof(void*) }),
                        ranges.push_back({ reinterpret_cast<uintptr_t>(font->mInstruments.data()),
                            reinterpret_cast<uintptr_t>(font->mInstruments.data()) + regs.back().size, uint32_t(regs.size() - 1) });
                    if (!font->mDrums.empty())
                        regs.push_back(Reg{ 3, name, font->mDrums.size() * sizeof(void*) }),
                        ranges.push_back({ reinterpret_cast<uintptr_t>(font->mDrums.data()),
                            reinterpret_cast<uintptr_t>(font->mDrums.data()) + regs.back().size, uint32_t(regs.size() - 1) });
                }
            });
        for (auto& e : gReg) {
            Reg r = e.second;
            if (r.kind == 0) continue;
            ranges.push_back({ reinterpret_cast<uintptr_t>(e.first), reinterpret_cast<uintptr_t>(e.first) + r.size,
                               uint32_t(regs.size()) });
            regs.push_back(std::move(r));
        }
    }
    std::sort(ranges.begin(), ranges.end(), [](const Range& a, const Range& b) { return a.lo < b.lo; });
    std::vector<Fix> fixes;
    uint64_t base = 0;
    for (unsigned i = 0; i < g.nrw; i++) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(g.rw[i][0]);
        for (size_t k = 0; k + 8 <= g.rw[i][1]; k += 4) {
            uint64_t v;
            memcpy(&v, p + k, 8);
            auto it = std::upper_bound(ranges.begin(), ranges.end(), v, [](uint64_t x, const Range& r) { return x < r.lo; });
            if (it == ranges.begin()) continue;
            --it;
            if (v >= it->lo && v <= it->hi) fixes.push_back({ base + k, it->reg, v - it->lo });
        }
        base += g.rw[i][1];
    }
    gzFile z = gzopen(path, "wb1");
    if (!z) return false;
    bool ok = GzPut(z, &h, sizeof h);
    for (unsigned i = 0; ok && i < g.nrw; i++) ok = GzPut(z, reinterpret_cast<const void*>(g.rw[i][0]), g.rw[i][1]);
    const uint32_t counts[2] = { uint32_t(regs.size()), uint32_t(fixes.size()) };
    ok = ok && GzPut(z, counts, sizeof counts);
    for (const Reg& r : regs) {
        const uint32_t head[2] = { uint32_t(r.kind), uint32_t(r.name.size()) };
        const uint64_t size = r.size;
        ok = ok && GzPut(z, head, sizeof head) && GzPut(z, &size, sizeof size) && GzPut(z, r.name.data(), r.name.size());
    }
    ok = ok && (fixes.empty() || GzPut(z, fixes.data(), fixes.size() * sizeof(Fix)));
    return gzclose(z) == Z_OK && ok;
}

bool ModStateLoad(const char* path) {
    StateHead now, h;
    Lib g, m;
    if (!M.live || !path || access(path, R_OK) != 0 || !Head(&now, &g, &m)) return false;
    gzFile z = gzopen(path, "rb");
    if (!z) return false;
    bool ok = GzGet(z, &h, sizeof h) && !memcmp(h.magic, kMagic, 8) && !memcmp(h.id, now.id, 20) &&
              !memcmp(h.modId, now.modId, 20) && h.nrw == now.nrw && h.gameSize == now.gameSize &&
              h.modSize == now.modSize && !memcmp(h.rw, now.rw, sizeof h.rw);
    size_t total = 0;
    for (unsigned i = 0; ok && i < g.nrw; i++) total += g.rw[i][1];
    uint8_t* buf = ok ? static_cast<uint8_t*>(malloc(total)) : nullptr;
    size_t at = 0;
    for (unsigned i = 0; buf && i < g.nrw && ok; i++) {   /* all read before any byte of the game changes */
        ok = GzGet(z, buf + at, g.rw[i][1]);
        at += g.rw[i][1];
    }
    uint32_t counts[2] = { 0, 0 };
    std::vector<Reg> regs;
    std::vector<Fix> fixes;
    ok = ok && buf && GzGet(z, counts, sizeof counts) && counts[0] < (1u << 24) && counts[1] < (1u << 26);
    for (uint32_t i = 0; ok && i < counts[0]; i++) {
        uint32_t head[2];
        uint64_t size;
        ok = GzGet(z, head, sizeof head) && GzGet(z, &size, sizeof size) && head[1] < 4096;
        Reg r{ int(head[0]), std::string(ok ? head[1] : 0, '\0'), size_t(size) };
        ok = ok && GzGet(z, r.name.data(), head[1]);
        regs.push_back(std::move(r));
    }
    fixes.resize(ok ? counts[1] : 0);
    ok = ok && (fixes.empty() || GzGet(z, fixes.data(), fixes.size() * sizeof(Fix)));
    gzclose(z);
    if (!buf || !ok) { free(buf); return false; }
    /* this run's copy of every heap block the state points into */
    GameCurrent();
    std::vector<uint8_t*> now_at(regs.size(), nullptr);
    std::vector<char> wanted(regs.size(), 0);
    for (const Fix& f : fixes) if (f.reg < regs.size()) wanted[f.reg] = 1;
    for (size_t i = 0; ok && i < regs.size(); i++) {
        if (!wanted[i]) continue;
        if (regs[i].kind == 1) {
            now_at[i] = static_cast<uint8_t*>(__wrap_GameEngine_Malloc(regs[i].size));
        } else if (regs[i].kind == 0) {
            now_at[i] = static_cast<uint8_t*>(ResourceGetDataByName(regs[i].name.c_str()));
        } else {
            auto* font = dynamic_cast<SF64::SoundFont*>(ResourceLoad(regs[i].name.c_str()).get());
            now_at[i] = !font ? nullptr : regs[i].kind == 2 ? reinterpret_cast<uint8_t*>(font->mInstruments.data())
                                                            : reinterpret_cast<uint8_t*>(font->mDrums.data());
        }
        ok = now_at[i] != nullptr;
    }
    GameRelease();
    if (!ok) { free(buf); return false; }
    const uint64_t lo[2] = { h.gameLo, h.modLo }, size[2] = { h.gameSize, h.modSize };
    const uint64_t d[2] = { now.gameLo - h.gameLo, now.modLo - h.modLo };
    for (unsigned i = 0, off = 0; i < g.nrw; off += g.rw[i][1], i++)
        Relocate(buf + off, g.rw[i][1], lo, size, d);
    for (const Fix& f : fixes) {
        if (f.reg >= regs.size() || f.off + 8 > total) continue;
        const uint64_t v = reinterpret_cast<uint64_t>(now_at[f.reg]) + f.delta;
        memcpy(buf + f.off, &v, 8);
    }
    at = 0;
    for (unsigned i = 0; i < g.nrw; i++) {
        memcpy(reinterpret_cast<void*>(g.rw[i][0]), buf + at, g.rw[i][1]);
        at += g.rw[i][1];
    }
    free(buf);
    RwStop();   /* the history led elsewhere: the next ticket starts over */
    std::lock_guard<std::mutex> lock(M.audioMutex);   /* the old position's sound */
    M.audio.clear();
    M.audioPos = 0.0;
    return true;
}

/* Reset Game, or the module being replaced by another one. libultraship cannot be torn down
 * and built again inside one process (its Context, window and threads outlive Destroy(), and
 * a second GameEngine::Create() crashed in Fast3dWindow's destructor), and the libraries never
 * unload (see the Makefile), so the session stays and the game restarts from its boot state,
 * what the port's own F4 key does. */
void ModShutdown() {
    if (!M.live) return;
    gNextGameState = 100;   /* GSTATE_BOOT (sf64thread.h) */
    RwStop();
    std::lock_guard<std::mutex> lock(M.audioMutex);
    M.audio.clear();
    M.audioPos = 0.0;
    gMotorOn.store(false, std::memory_order_relaxed);
}

const NsomodApi kApi = {
    NSOMOD_API_VERSION, kW, kH, 30.0, 2, ModInit, ModFrame, ModAudioPull, ModStateSave, ModStateLoad, ModShutdown, true,
};
}  // namespace

extern "C" const NsomodApi* nsomod_get_api(void) { return &kApi; }
extern "C" __attribute__((visibility("default"))) const NsomodSnapshot* nsomod_snapshot(void) { return &kSnap; }

extern "C" int NsoSkipInterpolation = 0;

static int CvarGetI(const char* name, int def) { return CVarGetInteger(name, def); }
static float CvarGetF(const char* name, float def) { return CVarGetFloat(name, def); }
static void CvarSetI(const char* name, int val) { CVarSetInteger(name, val); }
static void CvarSetF(const char* name, float val) { CVarSetFloat(name, val); }
static void CvarSaveFn(void) { CVarSave(); }
static void CvarApply(const char* name)
{
    if (!name || !Ship::Context::GetInstance() || !Ship::Context::GetInstance()->GetWindow()) return;
    auto wnd = Ship::Context::GetInstance()->GetWindow();
    if (strcmp(name, "gMSAAValue") == 0)
        wnd->SetMsaaLevel(CVarGetInteger("gMSAAValue", 1));
    if (strcmp(name, "gInternalResolution") == 0) {
        float mul = CVarGetFloat("gInternalResolution", 1.0f);
        /* Once the hidden window is the NSO window, a multiplier above 1 exceeds that cap. */
        if (M.hostW > 0 && M.hostH > 0 && mul > 1.0f) {
            mul = 1.0f;
            CVarSetFloat("gInternalResolution", mul);
        }
        wnd->SetResolutionMultiplier(mul);
    }
}
static const NsomodCvar kCvar = {
    NSOMOD_CVAR_VERSION, CvarGetI, CvarSetI, CvarGetF, CvarSetF, CvarSaveFn, CvarApply,
};
extern "C" __attribute__((visibility("default"))) const NsomodCvar* nsomod_cvar(void) { return &kCvar; }

extern "C" __attribute__((visibility("default"))) double nsomod_present_fps(void)
{
    /* What Starship really draws per game update: the setting, capped at the display's refresh
     * rate while its vsync setting is on (GameEngine::GetInterpolationFPS), in steps of 30. */
    if (!M.live) return 30.0;
    const unsigned v = GameEngine::GetInterpolationFPS();
    return v <= 30 ? 30.0 : 30.0 * double((v + 29) / 30);
}
extern "C" __attribute__((visibility("default"))) bool nsomod_did_logic(void) { return gDidLogic; }
extern "C" __attribute__((visibility("default"))) bool nsomod_will_logic(void) { return M.pics.empty(); }
extern "C" __attribute__((visibility("default"))) void nsomod_skip_interp(bool on)
{
    NsoSkipInterpolation = on ? 1 : 0;
    if (on) M.pics.clear();   /* leftover interpolated presents would delay logic frames */
}


/* libultraship hooks (weak references in the checked-out tree) */
static void CaptureRgb(std::vector<uint8_t>& dst, const uint8_t* rgba, int sw, int sh, int dw, int dh)
{
    dst.resize(size_t(dw) * size_t(dh) * 3);
    for (int y = 0; y < dh; ++y) {
        const int sy = sh - 1 - (y * sh / dh);   /* GL rows go bottom-up */
        for (int x = 0; x < dw; ++x) {
            const size_t s = (size_t(sy) * sw + size_t(x * sw / dw)) * 4;
            const size_t t = (size_t(y) * dw + x) * 3;
            dst[t] = rgba[s];
            dst[t + 1] = rgba[s + 1];
            dst[t + 2] = rgba[s + 2];
        }
    }
}

extern "C" void NsoLusCaptureFrame(const uint8_t* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return;
    int dw = width, dh = height;
    if (M.hostW > 0 && dw > M.hostW) dw = M.hostW;
    if (M.hostH > 0 && dh > M.hostH) dh = M.hostH;
    std::vector<uint8_t> pic;
    CaptureRgb(pic, rgba, width, height, dw, dh);
    M.capW = dw;
    M.capH = dh;
    M.rgb = pic;
    M.pics.push_back(std::move(pic));
}

extern "C" __attribute__((visibility("default"))) void nsomod_host_size(int w, int h)
{
    if (w < 1 || h < 1) return;
    M.hostW = w;
    M.hostH = h;
    if (M.win) SDL_SetWindowSize(M.win, w, h);
    if (M.hostW > 0 && M.hostH > 0 && Ship::Context::GetInstance() && Ship::Context::GetInstance()->GetWindow()) {
        float mul = CVarGetFloat("gInternalResolution", 1.0f);
        if (mul > 1.0f) {
            mul = 1.0f;
            CVarSetFloat("gInternalResolution", mul);
        }
        Ship::Context::GetInstance()->GetWindow()->SetResolutionMultiplier(mul);
    }
}

extern "C" int NsoLusAudioBuffered(void) {
    std::lock_guard<std::mutex> lock(M.audioMutex);
    return int(M.audio.size() * sizeof(int16_t) * 2);
}

extern "C" bool NsoLusCaptureAudio(const uint8_t* bytes, size_t length) {
    if (!bytes || length < sizeof(int16_t) * 2) return false;
    const int16_t* s = reinterpret_cast<const int16_t*>(bytes);
    const size_t frames = length / (sizeof(int16_t) * 2);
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

/* The game library's calls (--wrap in the Makefile) */

/* Rumble Pak (sys_joybus.c Controller_Rumble, once per game frame): the motor goes
 * to NSO (nsomod.h), never to libultraship's own SDL rumble, so the setting rules. */
extern "C" int32_t __wrap___osMotorAccess(OSPfs* pfs, uint32_t vibrate) {
    if (pfs && pfs->channel == 0) gMotorOn.store(vibrate != 0, std::memory_order_relaxed);
    return 0;
}
extern "C" __attribute__((visibility("default"))) float nsomod_rumble(void) {
    return M.live && gMotorOn.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
}

extern "C" void* __wrap_GameEngine_Malloc(size_t size) {
    void* p = GameEngine_Malloc(size);
    std::lock_guard<std::mutex> lock(gRegMutex);
    gReg[p] = Reg{ 1, "", size };
    return p;
}
