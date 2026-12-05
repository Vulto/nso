/* nsoheap.cpp - the game's heap for NSO's rewind (spaghettimod.cpp).
 *
 * SpaghettiKart keeps the race (world, actors, objects, track, cameras) in C++ heap objects. So that
 * a copy of memory can bring it back, every allocation the game's own code makes comes from one
 * region reserved here (the arena), at a fixed address when the system allows it: the game library is
 * linked with --wrap on malloc / free / operator new / delete ... (Makefile, heap.syms), which sends
 * those calls to the nso_g_* functions below (their __wrap_ names at the end). Everything the
 * allocator itself remembers (free lists, the top) lives at the start of the arena, so a copy of the
 * arena is also a copy of the allocator.
 *
 * libultraship and the rest of the process keep the normal heap. Memory can still change hands: a
 * string the game made can be freed by libstdc++ or libultraship code. So free / realloc in
 * libstdc++.so (where every operator delete ends) and in the module library are pointed at
 * nso_any_free / nso_any_realloc (their GOT entries, once at start), which hand arena blocks back
 * here and everything else to libc. Where the game gives libultraship an object to keep, the game's
 * code uses NsoHeapReal (patches/spaghettikart.patch, port/nso_heap.h): those come from the normal
 * heap. A block of the normal heap the game frees while a rewind history exists is kept
 * (NsoHeapKeepReal): an older state may still hold it. If the arena is ever full or missing the game falls back to the normal heap and
 * NsoHeapBroken() says so (rewind then stays off for the session). The fixed address is not needed
 * for rewind (one run); it keeps the door open for suspend points that outlive a run. */
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <pthread.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>

#include "nsoheap.h"

namespace {

constexpr uintptr_t kWantAt = uintptr_t(0x3e5000000000);   /* free in a 47-bit layout; restart-safe */
constexpr size_t kReserve = size_t(1) << 30;                /* 1 GB of address space, used as needed */
constexpr uint64_t kMagic = 0x3150414548534f4eull;          /* "NSOHEAP1" */
constexpr uint64_t kTagSmall = 0x5a11000000000000ull, kTagLarge = 0x1a46000000000000ull,
                   kTagAlign = 0xa119000000000000ull, kTagMask = 0xffff000000000000ull, kFreed = 0xfe00;
constexpr size_t kHdr = 16;                                  /* before every block's user memory */
constexpr size_t kPage = 4096;
constexpr int kClasses = 40;
constexpr size_t kSmallMax = 32768;                          /* bigger blocks: page multiples */

struct Head {                    /* at the arena's start */
    uint64_t magic;
    uint64_t top;                /* offset of the first byte never handed out */
    uint64_t freeSmall[kClasses];/* offsets of the first free block of each class (0 = none) */
    uint64_t freeLarge;          /* address-ordered free list of page blocks */
    uint64_t used, peak, count;
};
struct Blk { uint64_t size, tag; };   /* size: whole block, header included */
struct FreeLarge { uint64_t size, tag, next; };

uint8_t* gBase = nullptr;
bool gFixed = false;
bool gBroken = false;
pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
thread_local int tReal = 0;
bool gKeepReal = false;            /* NsoHeapKeepReal */
size_t gKeptBytes = 0, gKeptCount = 0;

using MallocFn = void* (*)(size_t);
using FreeFn = void (*)(void*);
using ReallocFn = void* (*)(void*, size_t);
using MemalignFn = void* (*)(size_t, size_t);
using UsableFn = size_t (*)(void*);
MallocFn rMalloc;
FreeFn rFree;
ReallocFn rRealloc;
MemalignFn rMemalign;
UsableFn rUsable;

size_t gClassSize[kClasses];

Head* H() { return reinterpret_cast<Head*>(gBase); }
bool In(const void* p) {
    return gBase && reinterpret_cast<const uint8_t*>(p) >= gBase && reinterpret_cast<const uint8_t*>(p) < gBase + kReserve;
}

void InitClasses() {
    size_t s = 32;
    for (int i = 0; i < kClasses; i++) {
        gClassSize[i] = s;
        s = s < 128 ? s + 16 : s < 512 ? s + 64 : (s + s / 4 + 63) / 64 * 64;
        if (s > kSmallMax) s = kSmallMax;
    }
    gClassSize[kClasses - 1] = kSmallMax;
}
int ClassFor(size_t total) {
    for (int i = 0; i < kClasses; i++)
        if (gClassSize[i] >= total) return i;
    return -1;
}

uint8_t* Carve(size_t n) {   /* from the top; lock held */
    Head* h = H();
    if (h->top + n > kReserve) return nullptr;
    uint8_t* p = gBase + h->top;
    h->top += n;
    return p;
}

void* LargeAlloc(size_t total) {   /* lock held; total is a page multiple */
    Head* h = H();
    uint64_t* link = &h->freeLarge;
    while (*link) {
        FreeLarge* f = reinterpret_cast<FreeLarge*>(gBase + *link);
        if (f->size >= total) {
            const uint64_t at = *link;
            if (f->size - total >= kPage) {   /* split: the rest stays free */
                FreeLarge* rest = reinterpret_cast<FreeLarge*>(gBase + at + total);
                rest->size = f->size - total;
                rest->tag = kTagLarge;
                rest->next = f->next;
                *link = at + total;
            } else {
                total = f->size;
                *link = f->next;
            }
            Blk* b = reinterpret_cast<Blk*>(gBase + at);
            b->size = total;
            b->tag = kTagLarge;
            return b;
        }
        link = &f->next;
    }
    h->top = (h->top + kPage - 1) / kPage * kPage;   /* page blocks start on a page */
    Blk* b = reinterpret_cast<Blk*>(Carve(total));
    if (!b) return nullptr;
    b->size = total;
    b->tag = kTagLarge;
    return b;
}

FreeLarge* FL(uint64_t off) { return reinterpret_cast<FreeLarge*>(gBase + off); }

void LargeFree(Blk* b) {   /* lock held: into the address-ordered list, merged with its neighbours */
    Head* h = H();
    uint64_t at = uint64_t(reinterpret_cast<uint8_t*>(b) - gBase), size = b->size;
    uint64_t pp = 0, prev = 0, next = h->freeLarge;
    while (next && next < at) { pp = prev; prev = next; next = FL(next)->next; }
    if (next && at + size == next) { size += FL(next)->size; next = FL(next)->next; }
    uint64_t* pred;
    if (prev && prev + FL(prev)->size == at) {
        at = prev;
        size += FL(prev)->size;
        pred = pp ? &FL(pp)->next : &h->freeLarge;
    } else {
        pred = prev ? &FL(prev)->next : &h->freeLarge;
    }
    if (!next && at + size == h->top) {   /* the last block below the top: back to the top */
        h->top = at;
        *pred = 0;
        return;
    }
    FreeLarge* f = FL(at);
    f->size = size;
    f->tag = kTagLarge;
    f->next = next;
    *pred = at;
}

void* ArenaAlloc(size_t n) {   /* user size -> user pointer (16-aligned) */
    if (n > kReserve) return nullptr;
    const size_t total = n + kHdr;
    pthread_mutex_lock(&gLock);
    void* out = nullptr;
    const int c = total <= kSmallMax ? ClassFor(total) : -1;
    if (c >= 0) {
        Head* h = H();
        Blk* b;
        if (h->freeSmall[c]) {
            b = reinterpret_cast<Blk*>(gBase + h->freeSmall[c]);
            uint64_t next;
            memcpy(&next, reinterpret_cast<uint8_t*>(b) + kHdr, 8);
            h->freeSmall[c] = next;
        } else {
            b = reinterpret_cast<Blk*>(Carve(gClassSize[c]));
        }
        if (b) {
            b->size = gClassSize[c];
            b->tag = kTagSmall | uint64_t(c);
            out = reinterpret_cast<uint8_t*>(b) + kHdr;
        }
    } else {
        Blk* b = static_cast<Blk*>(LargeAlloc((total + kPage - 1) / kPage * kPage));
        if (b) out = reinterpret_cast<uint8_t*>(b) + kHdr;
    }
    if (out) {
        Head* h = H();
        h->used += reinterpret_cast<Blk*>(static_cast<uint8_t*>(out) - kHdr)->size;
        if (h->used > h->peak) h->peak = h->used;
        h->count++;
    }
    pthread_mutex_unlock(&gLock);
    return out;
}

Blk* BlockOf(void* p) {   /* an arena user pointer -> its block (aligned allocations step back) */
    Blk* b = reinterpret_cast<Blk*>(static_cast<uint8_t*>(p) - kHdr);
    if ((b->tag & kTagMask) == (kTagAlign & kTagMask)) b = reinterpret_cast<Blk*>(static_cast<uint8_t*>(p) - kHdr - b->size);
    return b;
}

size_t ArenaUsable(void* p) {
    Blk* b = BlockOf(p);
    return b->size - size_t(static_cast<uint8_t*>(p) - reinterpret_cast<uint8_t*>(b));
}

void ArenaFree(void* p) {
    Blk* b = BlockOf(p);
    pthread_mutex_lock(&gLock);
    Head* h = H();
    const uint64_t tag = b->tag & kTagMask;
    if (tag == kTagSmall) {
        const int c = int(b->tag & 0xff);
        if ((b->tag & kFreed) != kFreed && c < kClasses && b->size == gClassSize[c]) {
            h->used -= b->size;
            h->count--;
            const uint64_t next = h->freeSmall[c];
            memcpy(reinterpret_cast<uint8_t*>(b) + kHdr, &next, 8);
            b->tag = kTagSmall | kFreed | uint64_t(c);   /* freed (a second free is ignored) */
            h->freeSmall[c] = uint64_t(reinterpret_cast<uint8_t*>(b) - gBase);
        }
    } else if (tag == kTagLarge && b->size % kPage == 0 && (reinterpret_cast<uintptr_t>(b) & (kPage - 1)) == 0) {
        h->used -= b->size;
        h->count--;
        LargeFree(b);
    }
    pthread_mutex_unlock(&gLock);
}

void* ArenaAlign(size_t align, size_t n) {
    if (align <= 16) return ArenaAlloc(n);
    if (align & (align - 1)) return nullptr;
    uint8_t* raw = static_cast<uint8_t*>(ArenaAlloc(n + align + kHdr));
    if (!raw) return nullptr;
    uint8_t* p = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(raw) + kHdr + align - 1) & ~(uintptr_t(align) - 1));
    Blk* a = reinterpret_cast<Blk*>(p - kHdr);
    a->size = uint64_t(p - kHdr - (raw - kHdr));   /* back to the real block's header */
    a->tag = kTagAlign;
    return p;
}

bool UseArena() {
    if (!gBase && !gBroken) NsoHeapInit();
    return gBase && !gBroken && tReal == 0;
}

void Broke() {
    if (!gBroken) fprintf(stderr, "NSO: SpaghettiKart's heap region is full; rewind is off\n");
    gBroken = true;
}

/* ---- GOT entries of other libraries: free / realloc -> nso_any_* ---- */
struct PatchCtx { const char* const* libs; int patched; bool stdcxx; };

int PatchCb(struct dl_phdr_info* info, size_t, void* data) {
    PatchCtx* ctx = static_cast<PatchCtx*>(data);
    const char* name = info->dlpi_name ? info->dlpi_name : "";
    const char* base = strrchr(name, '/');
    base = base ? base + 1 : name;
    bool want = false;
    for (const char* const* l = ctx->libs; *l; l++)
        if (!strncmp(base, *l, strlen(*l))) want = true;
    if (!want) return 0;
    const ElfW(Dyn)* dyn = nullptr;
    uintptr_t relroLo = 0, relroHi = 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr)* ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_DYNAMIC) dyn = reinterpret_cast<const ElfW(Dyn)*>(info->dlpi_addr + ph->p_vaddr);
        if (ph->p_type == PT_GNU_RELRO) { relroLo = info->dlpi_addr + ph->p_vaddr; relroHi = relroLo + ph->p_memsz; }
    }
    if (!dyn) return 0;
    const ElfW(Sym)* sym = nullptr;
    const char* str = nullptr;
    const ElfW(Rela)* rel[2] = { nullptr, nullptr };
    size_t relsz[2] = { 0, 0 };
    auto fix = [&](uintptr_t v) { return v < info->dlpi_addr ? v + info->dlpi_addr : v; };
    for (const ElfW(Dyn)* d = dyn; d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
        case DT_SYMTAB: sym = reinterpret_cast<const ElfW(Sym)*>(fix(d->d_un.d_ptr)); break;
        case DT_STRTAB: str = reinterpret_cast<const char*>(fix(d->d_un.d_ptr)); break;
        case DT_JMPREL: rel[0] = reinterpret_cast<const ElfW(Rela)*>(fix(d->d_un.d_ptr)); break;
        case DT_PLTRELSZ: relsz[0] = d->d_un.d_val; break;
        case DT_RELA: rel[1] = reinterpret_cast<const ElfW(Rela)*>(fix(d->d_un.d_ptr)); break;
        case DT_RELASZ: relsz[1] = d->d_un.d_val; break;
        default: break;
        }
    }
    if (!sym || !str) return 0;
    for (int k = 0; k < 2; k++) {
        for (size_t i = 0; rel[k] && i < relsz[k] / sizeof(ElfW(Rela)); i++) {
            const ElfW(Rela)& r = rel[k][i];
            const unsigned type = ELF64_R_TYPE(r.r_info);
            if (type != R_X86_64_JUMP_SLOT && type != R_X86_64_GLOB_DAT) continue;
            const char* s = str + sym[ELF64_R_SYM(r.r_info)].st_name;
            void* to = !strcmp(s, "free") ? reinterpret_cast<void*>(&nso_any_free)
                     : !strcmp(s, "realloc") ? reinterpret_cast<void*>(&nso_any_realloc) : nullptr;
            if (!to) continue;
            void** slot = reinterpret_cast<void**>(info->dlpi_addr + r.r_offset);
            const uintptr_t pg = reinterpret_cast<uintptr_t>(slot) & ~uintptr_t(kPage - 1);
            const bool ro = reinterpret_cast<uintptr_t>(slot) >= relroLo && reinterpret_cast<uintptr_t>(slot) < relroHi;
            if (ro && mprotect(reinterpret_cast<void*>(pg), kPage, PROT_READ | PROT_WRITE) != 0) continue;
            __atomic_store_n(slot, to, __ATOMIC_SEQ_CST);
            if (ro) mprotect(reinterpret_cast<void*>(pg), kPage, PROT_READ);
            ctx->patched++;
            if (!strncmp(base, "libstdc++.so", 12) && !strcmp(s, "free")) ctx->stdcxx = true;
        }
    }
    return 0;
}

/* ---- for the module ---- */
pthread_once_t gOnce = PTHREAD_ONCE_INIT;
bool gInitOk = false;

/* Once, at the game's first allocation (the game library's static constructors run before the
 * module is asked for anything): free / realloc of the other libraries first, then the region.
 * Without the first, an arena block freed by libstdc++ would reach libc, so then everything keeps
 * the normal heap (broken: no rewind). */
void InitOnce() {
    rMalloc = reinterpret_cast<MallocFn>(dlsym(RTLD_DEFAULT, "malloc"));
    rFree = reinterpret_cast<FreeFn>(dlsym(RTLD_DEFAULT, "free"));
    rRealloc = reinterpret_cast<ReallocFn>(dlsym(RTLD_DEFAULT, "realloc"));
    rMemalign = reinterpret_cast<MemalignFn>(dlsym(RTLD_DEFAULT, "memalign"));
    rUsable = reinterpret_cast<UsableFn>(dlsym(RTLD_DEFAULT, "malloc_usable_size"));
    if (!rMalloc || !rFree || !rRealloc || !rMemalign || !rUsable ||
        reinterpret_cast<void*>(rFree) == reinterpret_cast<void*>(&nso_any_free)) {
        gBroken = true;
        return;
    }
    InitClasses();
    static const char* const libs[] = { "libstdc++.so", "libspaghettikartmod.so", "libspdlog.so", "libfmt.so",
                                        "libtinyxml2.so", "libzip.so", nullptr };
    PatchCtx ctx{ libs, 0, false };
    dl_iterate_phdr(PatchCb, &ctx);
    if (!ctx.stdcxx) {
        gBroken = true;
        return;
    }
    void* p = mmap(reinterpret_cast<void*>(kWantAt), kReserve, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    gFixed = p == reinterpret_cast<void*>(kWantAt);
    if (p != MAP_FAILED && !gFixed) { munmap(p, kReserve); p = MAP_FAILED; }
    if (p == MAP_FAILED)
        p = mmap(nullptr, kReserve, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) {
        gBroken = true;
        return;
    }
    Head* h = static_cast<Head*>(p);
    h->magic = kMagic;
    h->top = (sizeof(Head) + 63) / 64 * 64;
    __atomic_store_n(&gBase, static_cast<uint8_t*>(p), __ATOMIC_RELEASE);
    gInitOk = true;
}

}  // namespace

bool NsoHeapInit() {
    pthread_once(&gOnce, InitOnce);
    return gInitOk;
}

void NsoHeapKeepReal() { gKeepReal = true; }
size_t NsoHeapKept(size_t* count) {
    if (count) *count = __atomic_load_n(&gKeptCount, __ATOMIC_RELAXED);
    return __atomic_load_n(&gKeptBytes, __ATOMIC_RELAXED);
}
bool NsoHeapBroken() { return !gBase || gBroken; }
bool NsoHeapFixed() { return gFixed; }
uint8_t* NsoHeapBase() { return gBase; }
size_t NsoHeapReserve() { return kReserve; }
size_t NsoHeapTop() { return gBase ? size_t(H()->top) : 0; }
size_t NsoHeapUsed() { return gBase ? size_t(H()->used) : 0; }
void NsoHeapLock() { pthread_mutex_lock(&gLock); }
void NsoHeapUnlock() { pthread_mutex_unlock(&gLock); }
bool NsoHeapCheck() {
    if (!gBase) return false;
    const Head* h = H();
    if (h->magic != kMagic || h->top > kReserve || h->used > h->top) return false;
    for (int c = 0; c < kClasses; c++)
        if (h->freeSmall[c] >= h->top || (h->freeSmall[c] & 15)) return false;
    return h->freeLarge < h->top && (h->freeLarge & (kPage - 1)) == 0;
}

/* ---- the game's allocation calls (heap.syms) ---- */
extern "C" {
__attribute__((visibility("default"))) void NsoHeapReal(int on) { tReal += on ? 1 : -1; }

__attribute__((visibility("default"))) void* nso_g_malloc(size_t n) {
    if (UseArena()) {
        if (void* p = ArenaAlloc(n ? n : 1)) return p;
        Broke();
    }
    return rMalloc ? rMalloc(n) : nullptr;
}
__attribute__((visibility("default"))) void nso_any_free(void* p) {
    if (!p) return;
    if (!rFree) NsoHeapInit();
    if (In(p)) ArenaFree(p);
    else rFree(p);
}
/* The game's own free of a block from the normal heap (one libultraship or libfmt made and the game
 * took, a std::string it returned): while a history exists an older state may still hold it, so it
 * stays allocated (NsoHeapKeepReal). */
static void GameFree(void* p) {
    if (p && gKeepReal && !In(p)) {
        __atomic_add_fetch(&gKeptBytes, rUsable(p), __ATOMIC_RELAXED);
        __atomic_add_fetch(&gKeptCount, 1, __ATOMIC_RELAXED);
        return;
    }
    nso_any_free(p);
}
__attribute__((visibility("default"))) void nso_g_free(void* p) { GameFree(p); }
__attribute__((visibility("default"))) void* nso_g_calloc(size_t a, size_t b) {
    if (b && a > SIZE_MAX / b) return nullptr;
    void* p = nso_g_malloc(a * b);
    if (p) memset(p, 0, a * b);
    return p;
}
__attribute__((visibility("default"))) size_t nso_g_usable(void* p) {
    if (!p) return 0;
    return In(p) ? ArenaUsable(p) : rUsable(p);
}
static void* ReallocAny(void* p, size_t n, bool game) {
    if (!p) return game ? nso_g_malloc(n) : rMalloc(n);
    if (!n) {
        if (game) GameFree(p);
        else nso_any_free(p);
        return nullptr;
    }
    if (!In(p)) {
        if (!game || !UseArena()) return rRealloc(p, n);
        /* the game grows a block it got from elsewhere: move it into the arena */
        void* q = nso_g_malloc(n);
        if (!q) return nullptr;
        const size_t old = rUsable(p);
        memcpy(q, p, old < n ? old : n);
        GameFree(p);
        return q;
    }
    const size_t old = ArenaUsable(p);
    if (n <= old && n >= old / 2) return p;
    void* q = game ? nso_g_malloc(n) : rMalloc(n);
    if (!q) return nullptr;
    memcpy(q, p, old < n ? old : n);
    ArenaFree(p);
    return q;
}
__attribute__((visibility("default"))) void* nso_g_realloc(void* p, size_t n) { return ReallocAny(p, n, true); }
__attribute__((visibility("default"))) void* nso_any_realloc(void* p, size_t n) { return ReallocAny(p, n, false); }
__attribute__((visibility("default"))) void* nso_g_memalign(size_t al, size_t n) {
    if (UseArena()) {
        if (void* p = ArenaAlign(al, n ? n : 1)) return p;
        if (al & (al - 1)) return nullptr;
        Broke();
    }
    return rMemalign(al, n);
}
__attribute__((visibility("default"))) void* nso_g_aligned_alloc(size_t al, size_t n) { return nso_g_memalign(al, n); }
__attribute__((visibility("default"))) int nso_g_posix_memalign(void** out, size_t al, size_t n) {
    if (al < sizeof(void*) || (al & (al - 1))) return EINVAL;
    void* p = nso_g_memalign(al, n);
    if (!p) return ENOMEM;
    *out = p;
    return 0;
}
__attribute__((visibility("default"))) void* nso_g_valloc(size_t n) { return nso_g_memalign(kPage, n); }
__attribute__((visibility("default"))) char* nso_g_strdup(const char* s) {
    const size_t n = strlen(s) + 1;
    char* p = static_cast<char*>(nso_g_malloc(n));
    if (p) memcpy(p, s, n);
    return p;
}
__attribute__((visibility("default"))) char* nso_g_strndup(const char* s, size_t m) {
    const size_t n = strnlen(s, m);
    char* p = static_cast<char*>(nso_g_malloc(n + 1));
    if (p) { memcpy(p, s, n); p[n] = 0; }
    return p;
}

/* operator new / delete (heap.syms maps each mangled name here) */
__attribute__((visibility("default"))) void* nso_g_new(size_t n) {
    void* p = nso_g_malloc(n);
    if (!p) throw std::bad_alloc();
    return p;
}
__attribute__((visibility("default"))) void* nso_g_new_nt(size_t n, const std::nothrow_t&) noexcept { return nso_g_malloc(n); }
__attribute__((visibility("default"))) void* nso_g_new_al(size_t n, std::align_val_t al) {
    void* p = nso_g_memalign(size_t(al), n);
    if (!p) throw std::bad_alloc();
    return p;
}
__attribute__((visibility("default"))) void* nso_g_new_al_nt(size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
    return nso_g_memalign(size_t(al), n);
}
__attribute__((visibility("default"))) void nso_g_delete(void* p) noexcept { GameFree(p); }
__attribute__((visibility("default"))) void nso_g_delete_sz(void* p, size_t) noexcept { GameFree(p); }
__attribute__((visibility("default"))) void nso_g_delete_al(void* p, std::align_val_t) noexcept { GameFree(p); }
__attribute__((visibility("default"))) void nso_g_delete_sz_al(void* p, size_t, std::align_val_t) noexcept { GameFree(p); }
__attribute__((visibility("default"))) void nso_g_delete_nt(void* p, const std::nothrow_t&) noexcept { GameFree(p); }
__attribute__((visibility("default"))) void nso_g_delete_al_nt(void* p, std::align_val_t, const std::nothrow_t&) noexcept {
    GameFree(p);
}
/* --wrap (Makefile, heap.syms) points the game library's calls at __wrap_<name> */

#define NSO_WRAP(name, to) __attribute__((visibility("default"), alias(#to))) decltype(to) __wrap_##name;
NSO_WRAP(malloc, nso_g_malloc)
NSO_WRAP(calloc, nso_g_calloc)
NSO_WRAP(realloc, nso_g_realloc)
NSO_WRAP(free, nso_g_free)
NSO_WRAP(memalign, nso_g_memalign)
NSO_WRAP(aligned_alloc, nso_g_aligned_alloc)
NSO_WRAP(posix_memalign, nso_g_posix_memalign)
NSO_WRAP(valloc, nso_g_valloc)
NSO_WRAP(strdup, nso_g_strdup)
NSO_WRAP(__strdup, nso_g_strdup)
NSO_WRAP(strndup, nso_g_strndup)
NSO_WRAP(malloc_usable_size, nso_g_usable)
NSO_WRAP(_Znwm, nso_g_new)
NSO_WRAP(_Znam, nso_g_new)
NSO_WRAP(_ZnwmRKSt9nothrow_t, nso_g_new_nt)
NSO_WRAP(_ZnamRKSt9nothrow_t, nso_g_new_nt)
NSO_WRAP(_ZnwmSt11align_val_t, nso_g_new_al)
NSO_WRAP(_ZnamSt11align_val_t, nso_g_new_al)
NSO_WRAP(_ZnwmSt11align_val_tRKSt9nothrow_t, nso_g_new_al_nt)
NSO_WRAP(_ZnamSt11align_val_tRKSt9nothrow_t, nso_g_new_al_nt)
NSO_WRAP(_ZdlPv, nso_g_delete)
NSO_WRAP(_ZdaPv, nso_g_delete)
NSO_WRAP(_ZdlPvm, nso_g_delete_sz)
NSO_WRAP(_ZdaPvm, nso_g_delete_sz)
NSO_WRAP(_ZdlPvSt11align_val_t, nso_g_delete_al)
NSO_WRAP(_ZdaPvSt11align_val_t, nso_g_delete_al)
NSO_WRAP(_ZdlPvmSt11align_val_t, nso_g_delete_sz_al)
NSO_WRAP(_ZdaPvmSt11align_val_t, nso_g_delete_sz_al)
NSO_WRAP(_ZdlPvRKSt9nothrow_t, nso_g_delete_nt)
NSO_WRAP(_ZdaPvRKSt9nothrow_t, nso_g_delete_nt)
NSO_WRAP(_ZdlPvSt11align_val_tRKSt9nothrow_t, nso_g_delete_al_nt)
NSO_WRAP(_ZdaPvSt11align_val_tRKSt9nothrow_t, nso_g_delete_al_nt)
}
