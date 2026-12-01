/* nsoheap.h - the game's heap region (nsoheap.cpp) for spaghettimod.cpp */
#pragma once
#include <cstddef>
#include <cstdint>

bool NsoHeapInit();        /* reserve the region, point libstdc++'s free / realloc here; before the game starts */
bool NsoHeapBroken();      /* the region is missing or was full once: the game's heap is not all in it */
bool NsoHeapFixed();       /* the region sits at its fixed address (the same in every run) */
bool NsoHeapCheck();       /* the allocator's own header looks sane (after a restore) */
uint8_t* NsoHeapBase();
size_t NsoHeapReserve();   /* bytes reserved */
size_t NsoHeapTop();       /* bytes from the start that were ever handed out (the rest is untouched) */
size_t NsoHeapUsed();
void NsoHeapKeepReal();    /* from now on the game's frees of normal-heap blocks keep them (a rewind may bring back
                            * a state that holds one) */
size_t NsoHeapKept(size_t* count);   /* bytes (and blocks) kept so */
void NsoHeapLock();        /* no allocation while the region is copied back */
void NsoHeapUnlock();

extern "C" {
void NsoHeapReal(int on);
void nso_any_free(void* p);
void* nso_any_realloc(void* p, size_t n);
void* nso_g_calloc(size_t a, size_t b);   /* the game's calloc: the region while it works */
}
