/* nso_noextern.h - put first in every C++ file of the SpaghettiKart build (addpic.sh): std::string's
 * members are then compiled into each object instead of taken from libstdc++.so (the same switch
 * libstdc++ uses for its own checked builds), so the game's strings allocate through the game's own
 * heap calls, which nsoheap.cpp keeps in the memory spaghettimod.cpp's rewind copies. */
#include <bits/c++config.h>
#undef _GLIBCXX_EXTERN_TEMPLATE
#define _GLIBCXX_EXTERN_TEMPLATE -1
