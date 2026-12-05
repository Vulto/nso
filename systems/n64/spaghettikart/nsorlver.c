/* systems/n64/spaghettikart/nsorlver.c - nsomod_raylib_version (systems/nsomod.h): the RAYLIB_VERSION of the
 * raylib.h this module is built against. NSO starts the module only when it equals its own, as the
 * module draws with NSO's raylib / rlgl (shared, not linked here). A file of its own, because
 * raylib.h's Image type clashes with the game's in spaghettimod.cpp. */
#if __has_include(<raylib.h>)
#include <raylib.h>
#define NSO_MK64_RAYLIB_VERSION RAYLIB_VERSION
#else
#define NSO_MK64_RAYLIB_VERSION "none"
#endif

__attribute__((visibility("default"))) const char *nsomod_raylib_version(void) { return NSO_MK64_RAYLIB_VERSION; }
