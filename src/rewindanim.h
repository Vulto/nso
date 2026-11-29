/* rewindanim.h - the game-rewind screen (Mednafen NES/SNES) against the reference capture
 * (59.7 fps, frames 84..111, 1280x720). Pure C, unit-tested in rewindanim_test.c.
 * Measured on the reference, per frame f:
 *   86-92   rewind pressed: the game shrinks (ease-out, 100% -> 74.9% of its width, top
 *           anchored), a gray panel (66,66,66) rises from the bottom to y=514 (71.4% of the
 *           height) while fading in, the selected thumbnail (160x124, white border, 22 px under
 *           the panel top) fades in with it.
 *   93-97   the first caption ("ZL + ZR  Suspend Menu (Press and hold to rewind)") and the black
 *           bar under the game (36 px = 5%) fade out
 *   97-102  second caption ("ZL + ZR Suspend Menu   B Back   A OK") and the bar fade in; hold
 *   103-111 rewind released: panel, thumbnail and second caption fade out, the game returns to
 *           100% (ease-in); the reference's bar stays gone.
 * NSO shows the caption bar (only with "Show controls in game") when a game starts (first caption,
 * fading in over 6 reference frames, fading out like frames 92-97) and then only while rewinding;
 * the game window is always full size, the bar is drawn over its bottom edge. */
#ifndef NSO_REWINDANIM_H
#define NSO_REWINDANIM_H
#include <math.h>
#include <stdbool.h>

#define REWIND_REF_FPS 59.7f
#define REWIND_F0 86          /* first table frame (idle look) */
#define REWIND_FHOLD 103      /* the hold ends here; released: play on to the end */
#define REWIND_FLAST 111      /* last table frame (idle look again) */
#define REWIND_FSPLIT 97      /* released before this: the enter plays backwards */
#define REWIND_FGAME_FULL 111 /* the game is back at 100%: the real window can show again */
#define REWIND_PANEL_Y 0.7139f   /* panel top / height once risen (514/720) */
#define REWIND_BAR_H 0.05f       /* black bar / height (36/720) */
#define REWIND_START_SEC 5.0f    /* the first caption stays this long after the game starts (not measured: the reference has no start) */
#define REWIND_START_FADE_IN 0.1f /* 6 reference frames (74-80) */
#define REWIND_THUMB_H 124.0f    /* selected thumbnail height at 720p */
#define REWIND_THUMB_DY 22.0f    /* thumbnail top under the panel top at 720p */
#define REWIND_GAP 16.0f         /* gap between thumbnails at 720p */
#define REWIND_PANEL_GRAY 66

typedef struct {
    float scale;        /* game width / its idle width */
    float panelTop;     /* panel top / screen height */
    float panelAlpha;
    float thumbAlpha;   /* selected thumbnail */
    float thumbScale;
    float bar;          /* black bar opacity */
    float cap1, cap2;   /* caption opacities */
} RewindLook;

enum { REWIND_N = REWIND_FLAST - REWIND_F0 + 1 };

static const RewindLook rewind_table[REWIND_N] = {
    /*      scale   top    pA    tA   tS    bar   cap1  cap2 */
    /* 86 */ {1.0000f, 0.889f, 0.00f, 0.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 87 */ {0.9817f, 0.850f, 0.32f, 0.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 88 */ {0.9360f, 0.797f, 0.41f, 0.25f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 89 */ {0.8766f, 0.769f, 0.51f, 0.45f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 90 */ {0.8126f, 0.742f, 0.65f, 0.75f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 91 */ {0.7669f, 0.721f, 0.85f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 92 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 93 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.90f, 0.98f, 0.00f},
    /* 94 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.50f, 0.78f, 0.00f},
    /* 95 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.20f, 0.52f, 0.00f},
    /* 96 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.05f, 0.30f, 0.00f},
    /* 97 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.46f},
    /* 98 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.51f},
    /* 99 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.15f, 0.00f, 0.66f},
    /*100 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.55f, 0.00f, 0.82f},
    /*101 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.88f, 0.00f, 0.95f},
    /*102 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*103 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*104 */ {0.7623f, 0.722f, 0.85f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*105 */ {0.7920f, 0.746f, 0.74f, 0.90f, 0.97f, 0.75f, 0.00f, 0.97f},
    /*106 */ {0.8377f, 0.778f, 0.51f, 0.60f, 0.93f, 0.50f, 0.00f, 0.73f},
    /*107 */ {0.8903f, 0.820f, 0.18f, 0.25f, 0.90f, 0.30f, 0.00f, 0.59f},
    /*108 */ {0.9383f, 0.860f, 0.00f, 0.00f, 0.90f, 0.05f, 0.00f, 0.28f},
    /*109 */ {0.9771f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
    /*110 */ {0.9977f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
    /*111 */ {1.0000f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
};

typedef struct {
    float f;      /* position on the reference timeline */
    int phase;    /* 0 idle, 1 rewinding (enter/hold), 2 released (exit) */
} RewindAnim;

/* Opacity of the start-of-game bar and first caption, t seconds after the game appeared:
 * fades in, holds until REWIND_START_SEC, then fades out like reference frames 92-97. */
static inline float RewindAnim_StartAlpha(float t)
{
    if (t < 0.0f) return 0.0f;
    if (t < REWIND_START_FADE_IN) return t / REWIND_START_FADE_IN;
    if (t < REWIND_START_SEC) return 1.0f;
    float f = 92.0f + (t - REWIND_START_SEC) * REWIND_REF_FPS;
    if (f >= 97.0f) return 0.0f;
    int i = (int)f;
    static const float a[6] = { 1.0f, 0.98f, 0.78f, 0.52f, 0.30f, 0.0f };   /* cap1 at 92..97 */
    float u = f - (float)i;
    return a[i - 92] + (a[i - 91] - a[i - 92]) * u;
}

static inline float rewind_lerp(float a, float b, float t) { return a + (b - a) * t; }

/* The look at timeline position f (linear between the reference's frames). */
static inline RewindLook RewindAnim_LookAt(float f)
{
    if (f <= (float)REWIND_F0) return rewind_table[0];
    if (f >= (float)REWIND_FLAST) return rewind_table[REWIND_N - 1];
    int i = (int)f;
    float t = f - (float)i;
    const RewindLook *a = &rewind_table[i - REWIND_F0], *b = &rewind_table[i + 1 - REWIND_F0];
    RewindLook r = {
        rewind_lerp(a->scale, b->scale, t), rewind_lerp(a->panelTop, b->panelTop, t),
        rewind_lerp(a->panelAlpha, b->panelAlpha, t), rewind_lerp(a->thumbAlpha, b->thumbAlpha, t),
        rewind_lerp(a->thumbScale, b->thumbScale, t), rewind_lerp(a->bar, b->bar, t),
        rewind_lerp(a->cap1, b->cap1, t), rewind_lerp(a->cap2, b->cap2, t),
    };
    return r;
}

static inline RewindLook RewindAnim_Look(const RewindAnim *a) { return RewindAnim_LookAt(a->f); }
static inline bool RewindAnim_Active(const RewindAnim *a) { return a->phase != 0; }
/* The real emulator window is hidden while this is false. */
static inline bool RewindAnim_RealWindowShows(const RewindAnim *a)
{
    return a->phase == 0 || a->f >= (float)REWIND_FGAME_FULL;
}

static inline void RewindAnim_Init(RewindAnim *a) { a->f = (float)REWIND_F0; a->phase = 0; }

/* Advance by dt seconds; rewinding = the rewind key/chord is held. */
static inline void RewindAnim_Step(RewindAnim *a, bool rewinding, float dt)
{
    float adv = dt * REWIND_REF_FPS;
    if (rewinding) {
        if (a->phase == 2) {   /* pressed again while leaving: resume from the matching enter frame */
            RewindLook now = RewindAnim_LookAt(a->f);
            float best = (float)REWIND_F0, bestd = 1e9f;
            for (int k = REWIND_F0 * 10; k <= 920; k++) {
                float d = fabsf(RewindAnim_LookAt((float)k / 10.0f).scale - now.scale);
                if (d < bestd) { bestd = d; best = (float)k / 10.0f; }
            }
            a->f = best;
        }
        a->phase = 1;
        a->f += adv;
        if (a->f > (float)REWIND_FHOLD) a->f = (float)REWIND_FHOLD;
        return;
    }
    if (a->phase == 1) {
        if (a->f >= (float)REWIND_FSPLIT) { a->phase = 2; if (a->f < (float)REWIND_FHOLD) a->f = (float)REWIND_FHOLD; }
        else a->phase = 3;   /* before the second caption: play the enter backwards */
    }
    if (a->phase == 3) {
        a->f -= adv;
        if (a->f <= (float)REWIND_F0) { a->f = (float)REWIND_F0; a->phase = 0; }
    } else if (a->phase == 2) {
        a->f += adv;
        if (a->f >= (float)REWIND_FLAST) { a->f = (float)REWIND_F0; a->phase = 0; }
    }
}

/* Thumbnail strip: the selected frame sits at cx; the thumbnail taken `slotFrame` (of `frame`
 * recorded frames, one every `stride`) lies to its left, one step (width + gap) per stride, so the
 * strip slides as the game goes back. A slot from the future (rewound past) slides on under the
 * selected frame and is gone once fully under it (REWIND_STRIP_OFF: far off screen). */
#define REWIND_STRIP_OFF (-1.0e9f)
/* A tap's one-thumbnail step: the strip moves one slot in this long, linear, like the games grid's
 * slot change (MOSAIC_SCALE_VEL 3.6/s over 1 -> 1.18 = 0.05 s), without its grow / shrink. */
#define REWIND_SNAP_SEC 0.05f
/* The frame the strip is drawn at during a step from `from` to `to`, `t` seconds in. */
static inline float RewindStrip_SnapFrame(int from, int to, float t)
{
    float u = t / REWIND_SNAP_SEC;
    if (u > 1.0f) u = 1.0f;
    return (float)from + (float)(to - from) * u;
}
static inline float RewindStrip_X(float cx, float step, float frame, int slotFrame, int stride)
{
    float d = frame - (float)slotFrame;
    if (d <= (float)-stride) return REWIND_STRIP_OFF;
    return cx - step * (1.0f + d / (float)stride);
}

/* Fast forward: the strip mirrored. A thumbnail enters `lead` steps right of cx when it is taken and
 * slides left one step per stride, on under the selected frame, gone once fully under it. */
static inline float RewindStripFF_X(float cx, float step, float frame, int slotFrame, int stride, float lead)
{
    float d = frame - (float)slotFrame;
    float p = lead - d / (float)stride;
    if (d < 0.0f || p < 0.0f) return REWIND_STRIP_OFF;
    return cx + step * p;
}

/* Paused: the selected frame and the 2 game frames on each side of it, slot `n` (-2..2) at cx + n steps,
 * moved by `shift` slots while a tap's step slides them (RewindStrip_SnapFrame(0, -/+1, t)). */
#define REWIND_NEAR_FADE 3.0f   /* thumbnails fade out over this many steps from the centre (half opaque at 2) */
static inline float RewindStrip_NearX(float cx, float step, int n, float shift)
{
    return cx + step * ((float)n + shift);
}

/* Opacity by distance from the centre: the thumbnails next to the selected frame are opaque, those
 * farther out fade, to 0 at `half` (REWIND_NEAR_FADE steps). */
static inline float RewindStrip_EdgeAlpha(float x, float cx, float step, float half)
{
    float dist = fabsf(x - cx);
    if (half <= step) return 1.0f;
    float a = 1.0f - (dist - step) / (half - step);
    return a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
}

#endif
