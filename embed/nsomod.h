/* nsomod.h - the one API every in-process game module exports to NSO
 * (src/embed.h dlopen()s embed/<game>/build/lib<game>mod.so and calls
 * nsomod_get_api()). Each module wraps one native port, untouched:
 * embed/smb (SMB Vanilla, NES), embed/mm3 (Megaman3NESRecomp, NES), embed/smw
 * (snesrev smw, SNES), embed/starfox (StarFoxSNESRecomp, SNES), embed/sm64
 * (sm64ex, N64).
 *  - no user-facing window or menu; NSO owns the controller overlay and pause UI;
 *  - the host calls frame() at fps and audio_pull() on its audio path;
 *  - API calls are serialized by NSO. A port may own worker threads internally,
 *    but shutdown() must stop/join work that can access the module. */
#ifndef NSOMOD_H
#define NSOMOD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NSOMOD_API_VERSION 2

typedef struct NsomodInput {        /* SNES pad; NES games ignore x, y, l, r */
    bool up, down, left, right;
    bool a, b, x, y, l, r, select, start;
    float lx, ly, rx, ry;           /* N64: sticks, -1..1, y down; right = C buttons */
    bool z;                         /* N64 Z trigger */
} NsomodInput;

typedef struct NsomodConfig {
    const char *data_path;          /* the user's game data, read in place: a ROM
                                       file (SMB, MM3), the port's directory (SMW) or
                                       its save directory (SM64) */
    int sample_rate;                /* e.g. 48000; 0 = no audio */
} NsomodConfig;

typedef struct NsomodFrame {
    const uint8_t *rgb24;           /* width*height*3, RGB24, rows packed */
    int width, height;
} NsomodFrame;

typedef struct NsomodApi {
    int version;
    int fb_w, fb_h;                 /* frame size (fixed per module) */
    double fps;                     /* console frame rate */
    int channels;                   /* audio_pull: 1 = mono, 2 = interleaved stereo */
    bool (*init)(const NsomodConfig *cfg);
    NsomodFrame (*frame)(const NsomodInput *p1);
    /* Copies up to max sample frames (channels int16 each) made since the last call. */
    size_t (*audio_pull)(int16_t *out, size_t max);
    /* The port's own save-state files; NULL = not offered. */
    bool (*state_save)(const char *path);
    bool (*state_load)(const char *path);
    void (*shutdown)(void);
    /* Preserve a live session at Game Selection. NSO does not call shutdown
       on exit and invokes init again on re-entry; explicit Restart still
       calls shutdown/init. */
    bool keep_loaded;
} NsomodApi;

#define NSOMOD_ENTRY "nsomod_get_api"
typedef const NsomodApi *(*nsomod_get_api_fn)(void);
const NsomodApi *nsomod_get_api(void);

/* Optional export (looked up with dlsym, so the API above is unchanged): the
 * Rumble Pak motor after the last frame(), 0 = off .. 1 = full. NSO plays it on
 * the pad (src/n64pad.h) when the system's Rumble setting is on. */
#define NSOMOD_RUMBLE_ENTRY "nsomod_rumble"
typedef float (*nsomod_rumble_fn)(void);

/* Optional export: the game's state in memory, for NSO's rewind (src/rewind.h local mode). save()
 * writes `size` bytes; load() restores them before the next frame(). */
typedef struct NsomodSnapshot {
    size_t size;
    bool (*save)(void *buf);
    bool (*load)(const void *buf);
} NsomodSnapshot;
#define NSOMOD_SNAPSHOT_ENTRY "nsomod_snapshot"
typedef const NsomodSnapshot *(*nsomod_snapshot_fn)(void);


/* Optional: CVars for the per-port settings page (src/portset.h, src/embed.h). */
#define NSOMOD_CVAR_ENTRY "nsomod_cvar"
#define NSOMOD_CVAR_VERSION 1
typedef struct NsomodCvar {
    int version;
    int (*get_int)(const char *name, int def);
    void (*set_int)(const char *name, int val);
    float (*get_float)(const char *name, float def);
    void (*set_float)(const char *name, float val);
    void (*save)(void);
    void (*apply)(const char *name);   /* live apply after a set; NULL = none extra */
} NsomodCvar;
typedef const NsomodCvar *(*nsomod_cvar_fn)(void);

/* Optional: pictures per second NSO should show (interpolation). 0 or missing =
 * use NsomodApi.fps (the game's own rate). */
#define NSOMOD_PRESENT_FPS_ENTRY "nsomod_present_fps"
typedef double (*nsomod_present_fps_fn)(void);

/* Optional: true if the last frame() advanced game logic (not just an
 * interpolated picture). Missing: every frame() is a logic frame. */
#define NSOMOD_DID_LOGIC_ENTRY "nsomod_did_logic"
typedef bool (*nsomod_did_logic_fn)(void);

/* Optional: true if the next frame() will advance game logic (no leftover
 * interpolated picture). Missing: every frame() advances logic. */
#define NSOMOD_WILL_LOGIC_ENTRY "nsomod_will_logic"
typedef bool (*nsomod_will_logic_fn)(void);

/* Optional: during rewind / fast forward, skip interpolation recording. */
#define NSOMOD_SKIP_INTERP_ENTRY "nsomod_skip_interp"
typedef void (*nsomod_skip_interp_fn)(bool on);

#ifdef __cplusplus
}
#endif
#endif
