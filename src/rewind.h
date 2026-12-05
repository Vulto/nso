/* rewind.h - Mednafen's game rewind (NES and SNES) inside NSO.
 *
 * Mednafen runs with -srwautoenable 1 (600 frames of history); its rewind, fast-forward and pause
 * commands sit on F13 / F14 / F15 (launch.h), which NSO presses with XTest. A tap of ZL or ZR on the
 * pad, or of Backspace or Insert on the keyboard (read with XQueryKeymap; the emulator does not act on
 * them), opens the rewind screen with the game paused; inside it, holding ZL / Backspace rewinds and
 * holding ZR / Insert fast-forwards, releasing pauses again; a tap steps one thumbnail back or forward
 * (to the next thumbnail's frame, at fast-forward speed, Mednafen stopping there by itself: stop_at),
 * and A (pad) closes it and
 * resumes the game once A is released. Keyboard B still closes it. Holding them during play does nothing. A tap of ZL+ZR opens
 * the Suspend Menu, as on Switch Online. A small patch in the Mednafen tree
 * (src/drivers/main.cpp, NSO_REWIND_SHM) publishes every emulated frame, the number of frames
 * that can still be rewound, whether the game is paused, and a thumbnail of the game
 * every second (60 frames) to a shared file. While the screen is open NSO hides the emulator's window
 * (X Shape: it keeps the keyboard focus), draws the live frame itself, shrunk over the gray panel
 * with the thumbnail strip, per rewindanim.h.
 * With "Show controls in game" a black caption bar is drawn over the bottom edge of the game (the
 * window stays full size): at game start for a few seconds, and while rewinding. Linux only.
 *
 * In-process games (embed.h, e.g. the SMB PC port) use the same screen in "local" mode: no file, no
 * keys sent. NSO holds the same header and frames in memory (Rewind_BeginLocal); embed.h runs the
 * game's frames as Mednafen would (paused / rewinding / fast-forwarding, Rewind_LocalCtl) from its own
 * snapshot ring and publishes each frame (Rewind_LocalPublish). */
#ifndef NSO_REWIND_H
#define NSO_REWIND_H
#include <stdbool.h>
#include "raylib.h"

/* scanlines: the Scanlines toggle (with crtgeom, the CRT shader's beam scanlines); crtgeom: draw the live
 * frame with shaders/crtgeom.glsl (crtgeom.h) like Mednafen does, so rewinding does not change the look. */
void Rewind_Begin(const char *shmPath, const char *menuDir, bool pixel, bool scanlines, bool crtgeom, bool showControls);
void Rewind_End(void);
/* Back to the plain game window at once (key released, window shown): before the Suspend Menu grabs it. */
void Rewind_Reset(void);
/* Once a frame; inGame = an external game is on screen (not its Suspend Menu). */
/* zl / zr / b: the pad's triggers and its B (Back) button. */
void Rewind_Frame(float dt, bool inGame, bool zl, bool zr, bool b);
/* True once after a tap of ZL+ZR: open the Suspend Menu. */
bool Rewind_MenuTap(void);
bool Rewind_Session(void);
/* True when the rewind panel, live frame or start-of-game caption must be drawn. */
bool Rewind_NeedsDraw(void);
/* The game's latest raw frame (what Mednafen's own shader receives), uploaded to a texture: the CRT
 * Geometry sub-screen previews on it, because the End menu's screenshot already carries the shader.
 * false while no frame was published yet. */
bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src);
void Rewind_Draw(Font font, const char *capSuspend, const char *capHold, const char *capRewind, const char *capFF,
                 const char *capBack);
/* N64 (the 8BitDo mod kit's pad), set after Rewind_Begin / Rewind_BeginLocal: Z arrives as ZL and is the
 * game's, so `zl` is the Star button instead, and only inside the screen (Star rewinds, ZR fast-forwards); a
 * tap of ZR alone opens the screen, and ZL+ZR is no Suspend Menu (the Home button opens it). */
void Rewind_SetN64(bool on);
/* Local mode, N64 PC ports: the history is one snapshot a second (embed.h), so the rewind button is a tap: each
 * tap steps back to the previous snapshot (a hold does not rewind continuously). Set after Rewind_BeginLocal. */
void Rewind_SetTap(bool on);
/* Tap mode: the oldest frame that still has a snapshot (any = false: none yet). Drops older thumbnails and sets how
 * far back the game can go. */
void Rewind_LocalSetOldest(bool any, uint32_t frame);
/* The frame a step in progress stops at (0 = none), and the game's frames per thumbnail / snapshot. */
uint32_t Rewind_LocalStopAt(void);
uint32_t Rewind_LocalStride(void);
/* The font holding nf-fa-star (U+F005), for the N64 captions' Star button. */
void Rewind_SetStarFont(Font font);
/* Local mode (in-process games): pic = where the game is drawn on screen; fw x fh = its frame size. */
void Rewind_BeginLocal(bool pixel, bool scanlines, bool crtgeom, bool showControls, Rectangle pic, int fw, int fh);
bool Rewind_IsLocal(void);
/* The rewind screen covers the game (draw it instead of the game's own picture). */
bool Rewind_HidesGame(void);
/* What the game must do now: hold still, run backwards, run fast. */
void Rewind_LocalCtl(bool *paused, bool *rewind, bool *ff);
/* How many frames can still be rewound. */
unsigned Rewind_LocalHistory(void);
/* One game frame was made (rewound: the one before the frame on display). A rewound frame may come
 * with rgb24 NULL: only counted (a game that goes back several frames at once shows the last one with
 * Rewind_LocalShow). */
void Rewind_LocalPublish(const unsigned char *rgb24, int w, int h, bool rewound);
/* A game frame without its picture (a GPU-drawn port reads one back only when Rewind_LocalPixelsDue). */
void Rewind_LocalPublishCount(void);
/* The next published frame becomes a thumbnail: give it a picture. */
bool Rewind_LocalPixelsDue(void);
/* The picture of the frame on display, without counting a frame. */
void Rewind_LocalShow(const unsigned char *rgb24, int w, int h);
/* The game's frame rate: one thumbnail per second of the game, as Mednafen's (60 frames at 60 fps). */
void Rewind_SetLocalFps(double fps);
/* The game jumped (suspend point, restart): the history no longer leads to it. */
void Rewind_LocalClear(void);

#ifdef REWIND_IMPLEMENTATION
#ifndef REWIND_IMPLEMENTATION_ONCE
#define REWIND_IMPLEMENTATION_ONCE
#include "rewindanim.h"
#include "crtgeom.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(__linux__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define Font X11Font
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/shape.h>
#undef Font

enum { RW_MAGIC = 0x3157524E, RW_FW = 256, RW_FH = 240, RW_SLOTS = 64, RW_HEAD = 4096,
       RW_FRAME_BYTES = RW_FW * RW_FH * 4, RW_HOLD_MS = 250,
       RW_KC_REWIND = 191, RW_KC_FF = 192, RW_KC_PAUSE = 193 };   /* X keycodes of F13-F15 (evdev) */
typedef struct {   /* same layout as Mednafen's NsoRwHeader */
    uint32_t magic, version, seq, enabled, w, h, rewinding, history, maxhist, frame, stride, nslots, head;
    uint32_t slot_frame[RW_SLOTS];
    uint32_t fastforward;   /* the fast-forward key is active (0 with an older Mednafen) */
    uint32_t paused;        /* Mednafen's pause (frame advance) holds the game (version 2) */
    uint32_t stop_at;       /* written by NSO: Mednafen pauses when frame reaches it (version 3) */
} RewindShm;

static struct {
    bool session, pixel, scanlines, crtgeom, showControls, texOk, hidden, injBack, injIns, injPause, menuTap, filterPoint;
    bool gestBoth;   /* ZL+ZR were down together in this press */
    bool open;       /* the rewind screen is open */
    bool holdPause;  /* closed with A: the game stays paused until the close button is released */
    int run;         /* inside the screen: 0 paused, 1 / 2 rewinding / fast-forwarding (held),
                        3 / 4 a one-thumbnail step back / forward (tapped) */
    int inDir;       /* the trigger or key pressed while paused, not yet a hold: 1 rewind, 2 fast forward */
    bool stepRan;    /* the step's game ran (Mednafen unpaused) */
    bool snap;       /* the strip is drawn at the step's snap position (stepFrom -> stepTo) */
    int stepFrom, stepTo;
    float snapT;
    float pauseCool, pauseDown, inT, stepT;
    char shmPath[1300], menuDir[1200];
    void *map;
    size_t mapSize;
    volatile RewindShm *shm;
    Display *dpy;
    Window child;
    RewindAnim anim;
    Texture2D liveTex, slotTex[RW_SLOTS];
    uint32_t slotLoaded[RW_SLOTS], seenSeq, liveW, liveH;
    float frac;      /* the strip's slide (RewindStrip_Frac): follows the game while a key is held, 1 at rest */   /* liveW / liveH: the frame in liveTex */
    float gestT, retry, startT, pressAlpha;
    int picX, picY, picW, picH;
    bool local;      /* in-process game: the header below lives in memory, keys are flags */
    Rectangle localPic;
    bool n64;        /* Rewind_SetN64 */
    bool tap, tapAny;   /* Rewind_SetTap; a snapshot exists */
    uint32_t tapOldest; /* tap mode: the oldest frame with a snapshot */
    int fw, fh;      /* the largest frame: Mednafen's RW_FW x RW_FH, or the in-process game's own */
    size_t frameBytes;
    uint8_t *upBuf;  /* Rewind_UploadLive's copy of the live frame */
} rw;

static int Rewind_XError(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
static Font rwStarFont;   /* Rewind_SetStarFont, kept across sessions */
#define RW_STAR_CP 0xF005 /* nf-fa-star */

void Rewind_SetN64(bool on) { rw.n64 = on; }
void Rewind_SetTap(bool on) { rw.tap = on; }
void Rewind_SetStarFont(Font font) { rwStarFont = font; }

bool Rewind_Session(void) { return rw.session; }
bool Rewind_NeedsDraw(void)
{
    if (!rw.session) return false;
    if (RewindAnim_Active(&rw.anim)) return true;
    if (rw.showControls && RewindAnim_StartAlpha(rw.startT) > 0.003f) return true;
    return false;
}

static void Rewind_SetHidden(bool hide)
{
    if (!rw.dpy || !rw.child || rw.hidden == hide) return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(Rewind_XError);
    if (hide) XShapeCombineRectangles(rw.dpy, rw.child, ShapeBounding, 0, 0, NULL, 0, ShapeSet, Unsorted);
    else XShapeCombineMask(rw.dpy, rw.child, ShapeBounding, 0, 0, None, ShapeSet);
    XSync(rw.dpy, False);
    XSetErrorHandler(old);
    rw.hidden = hide;
}

static void Rewind_Key(int code, bool *injected, bool down)
{
    if (rw.local) {   /* the game reads the flags; the pause key toggles, as Mednafen's does */
        if (*injected == down) return;
        *injected = down;
        if (code == RW_KC_PAUSE && down && rw.shm) rw.shm->paused = !rw.shm->paused;
        return;
    }
    if (!rw.dpy || *injected == down) return;
    XTestFakeKeyEvent(rw.dpy, (unsigned)code, down, CurrentTime);
    XSync(rw.dpy, False);
    *injected = down;
}

/* Releases the injected keys and forgets the trigger press. */
static void Rewind_KeysUp(void)
{
    Rewind_Key(RW_KC_REWIND, &rw.injBack, false);
    Rewind_Key(RW_KC_FF, &rw.injIns, false);
    Rewind_Key(RW_KC_PAUSE, &rw.injPause, false);
    rw.gestT = 0.0f;
    rw.gestBoth = false;
    rw.run = 0;
    rw.inDir = 0;
    rw.snap = false;
    if (rw.shm) rw.shm->stop_at = 0;
}

/* The physical keyboard, whatever window has the focus. */
static bool Rewind_KeyDown(const char keys[32], KeySym sym)
{
    if (rw.local)   /* NSO's own window has the keyboard */
        return IsKeyDown(sym == XK_BackSpace ? KEY_BACKSPACE : sym == XK_Insert ? KEY_INSERT : KEY_B);
    KeyCode c = rw.dpy ? XKeysymToKeycode(rw.dpy, sym) : 0;
    return c && (keys[c >> 3] & (1 << (c & 7)));
}

/* A Mednafen that publishes its pause state (shared file version 2). */
static bool Rewind_CanPause(void) { return rw.shm && rw.shm->version >= 3; }

/* Brings Mednafen's pause to `want`: one press of its pause key (held a few frames so Mednafen sees it),
 * then a wait for the shared file to show the new state before trying again. */
static void Rewind_Pause(bool want, float dt)
{
    if (rw.injPause) {
        rw.pauseDown -= dt;
        if (rw.pauseDown <= 0.0f) Rewind_Key(RW_KC_PAUSE, &rw.injPause, false);
        return;
    }
    if (rw.pauseCool > 0.0f) { rw.pauseCool -= dt; return; }
    if (!Rewind_CanPause() || (rw.shm->paused != 0) == want) return;
    Rewind_Key(RW_KC_PAUSE, &rw.injPause, true);
    rw.pauseDown = 0.05f;
    rw.pauseCool = 0.25f;
}

static void Rewind_Unload(void)
{
    if (rw.texOk) {
        UnloadTexture(rw.liveTex);
        for (int i = 0; i < RW_SLOTS; i++) UnloadTexture(rw.slotTex[i]);
        rw.texOk = false;
    }
    if (rw.upBuf) {
        free(rw.upBuf);
        rw.upBuf = NULL;
    }
}

void Rewind_End(void)
{
    if (!rw.session) return;
    Rewind_KeysUp();
    Rewind_SetHidden(false);
    Rewind_Unload();
    if (rw.map && rw.local) free(rw.map);
    else if (rw.map) munmap(rw.map, rw.mapSize);
    if (rw.dpy) XCloseDisplay(rw.dpy);
    memset(&rw, 0, sizeof(rw));
}

void Rewind_Begin(const char *shmPath, const char *menuDir, bool pixel, bool scanlines, bool crtgeom, bool showControls)
{
    Rewind_End();
    if (!shmPath || !menuDir) return;
    memset(&rw, 0, sizeof(rw));
    snprintf(rw.shmPath, sizeof(rw.shmPath), "%s", shmPath);
    snprintf(rw.menuDir, sizeof(rw.menuDir), "%s", menuDir);
    rw.fw = RW_FW;
    rw.fh = RW_FH;
    rw.frameBytes = RW_FRAME_BYTES;
    rw.pixel = pixel;
    rw.scanlines = scanlines;
    rw.crtgeom = crtgeom;
    rw.showControls = showControls;
    rw.session = true;
    rw.frac = 1.0f;
    RewindAnim_Init(&rw.anim);
}

void Rewind_Reset(void)
{
    if (!rw.session) return;
    Rewind_KeysUp();
    rw.open = false;
    RewindAnim_Init(&rw.anim);
    Rewind_SetHidden(false);
}

static void Rewind_Open(void)
{
    if (rw.local) return;
    if (!rw.map) {
        int fd = open(rw.shmPath, O_RDWR);   /* read-write: NSO sets stop_at */
        struct stat st;
        size_t want = RW_HEAD + (size_t)RW_FRAME_BYTES * (1 + RW_SLOTS);
        if (fd >= 0 && fstat(fd, &st) == 0 && (size_t)st.st_size >= want) {
            void *m = mmap(NULL, want, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (m != MAP_FAILED) {
                const RewindShm *h = m;
                if (h->magic == RW_MAGIC) { rw.map = m; rw.mapSize = want; rw.shm = m; }
                else munmap(m, want);
            }
        }
        if (fd >= 0) close(fd);
    }
    if (!rw.dpy) rw.dpy = XOpenDisplay(NULL);
    if (!rw.child) {
        char path[1300];
        snprintf(path, sizeof(path), "%s/nso-menu-window", rw.menuDir);
        FILE *f = fopen(path, "rb");
        unsigned long id = 0;
        if (f) { if (fscanf(f, "%lu", &id) != 1) id = 0; fclose(f); }
        rw.child = (Window)id;
    }
}

static void Rewind_Textures(void)
{
    if (rw.texOk) return;
    if (!rw.upBuf) rw.upBuf = malloc(rw.frameBytes);
    if (!rw.upBuf) return;
    Image img = GenImageColor(rw.fw, rw.fh, BLACK);
    rw.liveTex = LoadTextureFromImage(img);
    for (int i = 0; i < RW_SLOTS; i++) rw.slotTex[i] = LoadTextureFromImage(img);
    UnloadImage(img);
    rw.texOk = true;
    memset(rw.slotLoaded, 0, sizeof(rw.slotLoaded));
    rw.seenSeq = 0;
    rw.liveW = rw.liveH = 0;
}

/* The live frame into liveTex, unless Mednafen was writing it meanwhile (seq odd or changed: tried
 * again next frame), so a half-written picture is never shown. */
static void Rewind_UploadLive(void)
{
    uint8_t *buf = rw.upBuf;
    const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
    uint32_t seq = __atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE);
    if (seq == rw.seenSeq || (seq & 1u)) return;
    uint32_t w = rw.shm->w, h = rw.shm->h;
    if (!buf || !w || !h || w > (uint32_t)rw.fw || h > (uint32_t)rw.fh) return;
    memcpy(buf, base, (size_t)w * h * 4);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE) != seq) return;
    rw.seenSeq = seq;
    rw.liveW = w;
    rw.liveH = h;
    UpdateTextureRec(rw.liveTex, (Rectangle){ 0, 0, (float)w, (float)h }, buf);   /* packed rows of the frame's own width */
}

void Rewind_Frame(float dt, bool inGame, bool zl, bool zr, bool b)
{
    if (!rw.session) return;
    if (!inGame) {
        Rewind_KeysUp();
        rw.open = false;
        if (rw.anim.phase) RewindAnim_Init(&rw.anim);
        Rewind_SetHidden(false);
        return;
    }
    if (rw.child || rw.local) rw.startT += dt;   /* the game's window exists: the start caption's clock */
    if (!rw.local && (!rw.map || !rw.dpy || !rw.child)) {
        rw.retry -= dt;
        if (rw.retry <= 0.0f) { rw.retry = 0.25f; Rewind_Open(); }
    }
    char keys[32] = { 0 };
    if (rw.dpy) XQueryKeymap(rw.dpy, keys);
    bool kRw = Rewind_KeyDown(keys, XK_BackSpace), kFf = Rewind_KeyDown(keys, XK_Insert);
    bool back = b || Rewind_KeyDown(keys, XK_b);
    bool rwIn = zl || kRw, ffIn = zr || kFf;
    if (rw.n64 && !rw.open) rwIn = kRw;   /* N64: Star only inside the screen */
    if (!rw.open) {
        /* a tap (released before RW_HOLD_MS) of ZL, ZR, Backspace or Insert opens the screen; a longer
         * hold does nothing; ZL+ZR together = Suspend Menu when both are released */
        if (rwIn || ffIn) {
            rw.gestT += dt;
            if (zl && zr && !rw.n64) rw.gestBoth = true;
        } else if (rw.gestT > 0.0f) {
            if (rw.gestBoth) rw.menuTap = true;
            else if (rw.gestT * 1000.0f < (float)RW_HOLD_MS && Rewind_CanPause() && rw.shm->enabled) {
                rw.open = true;
                rw.run = 0;
            }
            rw.gestT = 0.0f;
            rw.gestBoth = false;
        }
    } else {
        /* inside: hold to rewind / fast-forward, release to pause; a tap steps one thumbnail; A (while
         * paused) closes */
        if (rw.snap) rw.snapT += dt;
        if (rw.run >= 3) {   /* a step: done once Mednafen paused itself at stop_at */
            rw.stepT += dt;
            /* it ran: unpaused, or already past its first frame (an in-process game can make a short
             * step, unpause to stop_at, within one NSO frame) */
            if (!rw.shm->paused || (int)rw.shm->frame != rw.stepFrom) rw.stepRan = true;
            bool stuck = rw.stepT > 2.0f || (rw.run == 3 && rw.stepRan && rw.shm->history == 0);
            if ((rw.stepRan && rw.shm->paused) || stuck) { rw.shm->stop_at = 0; rw.run = 0; }
        } else if (rw.run == 0 && rw.snap) {   /* the step is done: let the strip's slide finish */
            if (rw.snapT >= REWIND_SNAP_SEC) rw.snap = false;
        } else if (rw.run == 0) {
            int dir = rwIn && !ffIn ? 1 : ffIn && !rwIn ? 2 : 0;
            if (dir) {
                if (rw.inDir != dir) { rw.inDir = dir; rw.inT = 0.0f; }
                rw.inT += dt;
                if (rw.inT * 1000.0f >= (float)RW_HOLD_MS && !(rw.tap && dir == 1)) { rw.run = dir; rw.inDir = 0; }   /* tap mode: a held rewind is still one step, on release */
            } else if (rw.inDir) {   /* released before RW_HOLD_MS: one thumbnail back / forward */
                int f = (int)rw.shm->frame, st = (int)rw.shm->stride ? (int)rw.shm->stride : 60, to;
                if (rw.inDir == 1) {   /* the newest thumbnail before this frame, or as far back as it goes */
                    int oldest = f - (int)rw.shm->history;
                    to = oldest;
                    for (int i = 0; i < RW_SLOTS; i++) {
                        int sf = (int)rw.shm->slot_frame[i];
                        if (sf && sf < f && sf >= oldest && sf > to) to = sf;
                    }
                } else {
                    to = (f / st + 1) * st;
                }
                rw.inDir = 0;
                if (to > 0 && to != f) {
                    rw.stepFrom = f;
                    rw.stepTo = to;
                    rw.snapT = 0.0f;
                    rw.snap = true;
                    rw.frac = 1.0f;
                    rw.shm->stop_at = (uint32_t)to;
                    rw.run = to < f ? 3 : 4;
                    rw.stepT = 0.0f;
                    rw.stepRan = false;
                }
            }
        } else if ((rw.run == 1 && !rwIn) || (rw.run == 2 && !ffIn)) rw.run = 0;
        if (rw.run == 0 && !rw.inDir && back) { rw.open = false; rw.holdPause = true; }
    }
    if (rw.holdPause && !back) rw.holdPause = false;
    /* rewind / fast-forward key before unpausing, and pausing before letting go of it, so no frame
     * plays forward in between */
    bool wantPause = (rw.open && rw.run == 0) || rw.holdPause;
    if (wantPause) Rewind_Pause(true, dt);
    /* a step back runs at fast-forward speed too (Mednafen's fast forward speeds up its rewind) */
    Rewind_Key(RW_KC_REWIND, &rw.injBack, rw.open && (rw.run == 1 || rw.run == 3));
    Rewind_Key(RW_KC_FF, &rw.injIns, rw.open && (rw.run == 2 || rw.run == 3 || rw.run == 4));
    if (!wantPause) Rewind_Pause(false, dt);
    bool was = RewindAnim_Active(&rw.anim);
    if (!was && rw.open) rw.pressAlpha = RewindAnim_StartAlpha(rw.startT);   /* caption 1 only if it is showing */
    RewindAnim_Step(&rw.anim, rw.open, dt);
    if (!was && RewindAnim_Active(&rw.anim)) {
        XWindowAttributes at;
        int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(Rewind_XError);
        if (rw.local && rw.localPic.width > 0.0f) {
            rw.picX = (int)rw.localPic.x; rw.picY = (int)rw.localPic.y;
            rw.picW = (int)rw.localPic.width; rw.picH = (int)rw.localPic.height;
        } else if (rw.dpy && rw.child && XGetWindowAttributes(rw.dpy, rw.child, &at) && at.width > 0) {
            rw.picX = at.x; rw.picY = at.y; rw.picW = at.width; rw.picH = at.height;
        } else {
            rw.picW = GetScreenWidth(); rw.picH = GetScreenHeight(); rw.picX = rw.picY = 0;
        }
        XSetErrorHandler(old);
        Rewind_Textures();
    }
    Rewind_SetHidden(!RewindAnim_RealWindowShows(&rw.anim));
    if (RewindAnim_Active(&rw.anim) && rw.shm && rw.texOk) Rewind_UploadLive();
    if (rw.shm) {   /* held: the strip follows the game; at rest it eases back into whole slots */
        int st = (int)rw.shm->stride ? (int)rw.shm->stride : 60;
        if (rw.open && (rw.run == 1 || rw.run == 2))
            rw.frac = RewindStrip_Frac(rw.shm->slot_frame, RW_SLOTS, (float)rw.shm->frame, st);
        else if (rw.frac < 1.0f) rw.frac = fminf(1.0f, rw.frac + dt / REWIND_SNAP_SEC);
    }
}

#ifdef NSO_RUNAHEAD
/* Shelved (off; build with -DNSO_RUNAHEAD and a Mednafen built with it): run-ahead previews from commit
 * c53f23d. Mednafen (shared file version 4) publishes, while paused, the 2 frames before and the 2 after
 * the shown one (rewound_last, near_seq, near_valid after stop_at; 4 frames after the 64 slots). Not wired
 * in: it flickered and needs a frozen-texture design before it comes back. Kept for future work. */
enum { RW_NEAR = 4 };
typedef struct { uint32_t rewound_last, near_seq, near_valid; } RewindShmNear;   /* follows RewindShm */
static Texture2D rwNearTex[RW_NEAR];
static uint32_t rwNearSeen, rwNearValid, rwNearFrame;
[[maybe_unused]] static void Rewind_NearUpload(void)
{
    const volatile RewindShmNear *n = (const volatile RewindShmNear *)(rw.shm + 1);
    const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
    uint32_t nseq = __atomic_load_n(&n->near_seq, __ATOMIC_ACQUIRE);
    if (nseq == rwNearSeen || !rw.shm->paused) return;
    rwNearSeen = nseq;
    rwNearValid = n->near_valid;
    rwNearFrame = rw.shm->frame;
    for (int i = 0; i < RW_NEAR; i++)
        if (rwNearValid & (1u << i) && rw.liveW && rw.liveH)
            UpdateTextureRec(rwNearTex[i], (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH },
                             base + rw.frameBytes * (1 + RW_SLOTS + i));
}
/* slots -2..2 around cx, shifted by `shift` slots during a tap's slide */
[[maybe_unused]] static void Rewind_NearDraw(Rectangle src, float cx, float ty, float tw, float th, float step, float shift, float alpha)
{
    for (int k = -2; k <= 2; k++) {
        int i = k < 0 ? k + 2 : k + 1;
        if (k && !(rwNearValid & (1u << i))) continue;
        float mx = cx + step * ((float)k + shift);
        float a = RewindStrip_Alpha(fabsf((float)k + shift) + 1.0f) * alpha;
        DrawTexturePro(k ? rwNearTex[i] : rw.liveTex, src, (Rectangle){ mx - tw * 0.5f, ty, tw, th },
                       (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
    }
}
#endif

bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src)
{
    if (!rw.session || !rw.shm || !rw.map || !rw.shm->w || !rw.shm->h) return false;
    Rewind_Textures();
    Rewind_UploadLive();
    if (!rw.liveW || !rw.liveH) return false;
    *tex = rw.liveTex;
    *src = (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH };
    return true;
}

bool Rewind_MenuTap(void)
{
    bool t = rw.menuTap;
    rw.menuTap = false;
    return t;
}

/* ---- local mode (in-process games) ---- */
void Rewind_BeginLocal(bool pixel, bool scanlines, bool crtgeom, bool showControls, Rectangle pic, int fw, int fh)
{
    Rewind_End();
    if (fw <= 0 || fh <= 0) return;
    size_t frameBytes = (size_t)fw * (size_t)fh * 4;
    size_t want = RW_HEAD + frameBytes * (1 + RW_SLOTS);
    void *m = calloc(1, want);
    if (!m) return;
    memset(&rw, 0, sizeof(rw));
    rw.local = true;
    rw.localPic = pic;
    rw.fw = fw;
    rw.fh = fh;
    rw.frameBytes = frameBytes;
    rw.map = m;
    rw.mapSize = want;
    rw.shm = m;
    rw.shm->magic = RW_MAGIC;
    rw.shm->version = 3;
    rw.shm->enabled = 1;
    rw.shm->stride = 60;
    rw.shm->nslots = RW_SLOTS;
    rw.shm->maxhist = 599;   /* Mednafen's -srwframes 600 */
    rw.pixel = pixel;
    rw.scanlines = scanlines;
    rw.crtgeom = crtgeom;
    rw.showControls = showControls;
    rw.session = true;
    rw.frac = 1.0f;
    RewindAnim_Init(&rw.anim);
}

bool Rewind_IsLocal(void) { return rw.session && rw.local; }

bool Rewind_HidesGame(void)
{
    return rw.session && rw.texOk && rw.liveW && RewindAnim_Active(&rw.anim) && !RewindAnim_RealWindowShows(&rw.anim);
}

void Rewind_LocalCtl(bool *paused, bool *rewind, bool *ff)
{
    bool on = rw.session && rw.local && rw.shm;
    *paused = on && rw.shm->paused;
    *rewind = on && rw.injBack;
    *ff = on && rw.injIns;
}

unsigned Rewind_LocalHistory(void) { return (rw.session && rw.local && rw.shm) ? rw.shm->history : 0; }
uint32_t Rewind_LocalStopAt(void) { return (rw.session && rw.local && rw.shm) ? rw.shm->stop_at : 0; }
uint32_t Rewind_LocalStride(void) { return (rw.session && rw.local && rw.shm && rw.shm->stride) ? rw.shm->stride : 60; }

void Rewind_LocalSetOldest(bool any, uint32_t frame)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    rw.tapAny = any;
    rw.tapOldest = frame;
    volatile RewindShm *s = rw.shm;
    s->history = any && s->frame > frame ? s->frame - frame : 0;
    for (int i = 0; i < RW_SLOTS; i++)   /* a thumbnail before the oldest snapshot cannot be stepped to */
        if (!any || s->slot_frame[i] < frame) s->slot_frame[i] = 0;
}

void Rewind_SetLocalFps(double fps)
{
    if (!rw.session || !rw.local || !rw.shm || fps < 1.0 || fps > 240.0) return;
    rw.shm->stride = (uint32_t)(fps + 0.5);
}

static void Rewind_LocalPixels(const unsigned char *rgb24, int w, int h)
{
    uint8_t *live = (uint8_t *)rw.map + RW_HEAD;
    for (int i = 0, n = w * h; i < n; i++) {
        live[4 * i] = rgb24[3 * i];
        live[4 * i + 1] = rgb24[3 * i + 1];
        live[4 * i + 2] = rgb24[3 * i + 2];
        live[4 * i + 3] = 255;
    }
    rw.shm->w = (uint32_t)w;
    rw.shm->h = (uint32_t)h;
}

void Rewind_LocalShow(const unsigned char *rgb24, int w, int h)
{
    if (!rw.session || !rw.local || !rw.shm || !rgb24 || w <= 0 || h <= 0 || w > rw.fw || h > rw.fh) return;
    __atomic_add_fetch(&rw.shm->seq, 1, __ATOMIC_ACQ_REL);
    Rewind_LocalPixels(rgb24, w, h);
    __atomic_add_fetch(&rw.shm->seq, 1, __ATOMIC_RELEASE);
}

/* As Mednafen's NsoRw_Frame: counters, then the frame (RGBA) and every stride-th one as a thumbnail. */
static void Rewind_LocalPublishEx(const unsigned char *rgb24, int w, int h, bool rewound, bool countOnly);
void Rewind_LocalPublish(const unsigned char *rgb24, int w, int h, bool rewound)
{
    Rewind_LocalPublishEx(rgb24, w, h, rewound, false);
}
void Rewind_LocalPublishCount(void) { Rewind_LocalPublishEx(NULL, 0, 0, false, true); }
bool Rewind_LocalPixelsDue(void)
{
    if (!rw.session || !rw.local || !rw.shm) return false;
    uint32_t st = rw.shm->stride ? rw.shm->stride : 60;
    return (rw.shm->frame + 1) % st == 0;
}
static void Rewind_LocalPublishEx(const unsigned char *rgb24, int w, int h, bool rewound, bool countOnly)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    if (!rgb24 && !rewound && !countOnly) return;
    if (rgb24 && (w <= 0 || h <= 0 || w > rw.fw || h > rw.fh)) return;
    volatile RewindShm *s = rw.shm;
    uint8_t *live = (uint8_t *)rw.map + RW_HEAD;
    bool due = false;
    s->rewinding = rw.injBack;
    s->fastforward = rw.injIns;
    if (rewound) {
        if (s->history) { s->history--; s->frame--; }
        for (int i = 0; i < RW_SLOTS; i++)
            if (s->slot_frame[i] > s->frame) s->slot_frame[i] = 0;
    } else {
        s->frame++;
        if (rw.tap) s->history = rw.tapAny && s->frame > rw.tapOldest ? s->frame - rw.tapOldest : 0;   /* snapshots, not frames */
        else if (s->history < s->maxhist) s->history++;
        due = s->frame % s->stride == 0;
    }
    __atomic_add_fetch(&s->seq, 1, __ATOMIC_ACQ_REL);
    if (rgb24) Rewind_LocalPixels(rgb24, w, h);
    if (due) {
        unsigned slot = s->head;
        memcpy(live + rw.frameBytes * (1 + slot), live, (size_t)w * h * 4);
        s->slot_frame[slot] = s->frame;
        s->head = (slot + 1) % RW_SLOTS;
    }
    if (s->stop_at && s->frame == s->stop_at) {   /* a one-thumbnail step is done */
        s->paused = 1;
        s->stop_at = 0;
    }
    __atomic_add_fetch(&s->seq, 1, __ATOMIC_RELEASE);
}

void Rewind_LocalClear(void)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    rw.tapAny = false;
    rw.shm->history = 0;
    for (int i = 0; i < RW_SLOTS; i++) rw.shm->slot_frame[i] = 0;
}

/* ---- drawing ---- */
typedef struct { int kind; const char *text; float gap; } RwItem;   /* kind: 0 text, 1 ZL, 2 ZR, 3 plus, 4 B, 5 A, 6 Star */

static bool Rw_StarOk(void)
{
    if (rwStarFont.texture.id == 0 || rwStarFont.baseSize <= 0) return false;
    int gi = GetGlyphIndex(rwStarFont, RW_STAR_CP);
    return gi >= 0 && rwStarFont.glyphs[gi].value == RW_STAR_CP;
}

static float Rw_ItemW(Font f, float k, RwItem it)
{
    switch (it.kind) {
    case 1: case 2: return 28.0f * k;
    case 4: case 5: return 24.0f * k;
    case 6: return Rw_StarOk() ? GetGlyphInfo(rwStarFont, RW_STAR_CP).advanceX * 24.0f * k / (float)rwStarFont.baseSize
                               : 24.0f * k;
    default: return MeasureTextEx(f, it.kind == 3 ? "+" : it.text, 21.0f * k, 0.0f).x;
    }
}

/* Items laid out right-aligned at xr, vertically centred on cy. */
static void Rw_Row(Font f, float k, const RwItem *it, int n, float xr, float cy, float alpha)
{
    if (alpha <= 0.003f) return;
    float total = 0.0f, x;
    for (int i = 0; i < n; i++) total += Rw_ItemW(f, k, it[i]) + (i ? it[i].gap * k : 0.0f);
    x = xr - total;
    Color ink = Fade((Color){ 235, 235, 235, 255 }, alpha);
    for (int i = 0; i < n; i++) {
        if (i) x += it[i].gap * k;
        float w = Rw_ItemW(f, k, it[i]);
        switch (it[i].kind) {
        case 1: case 2: {
            Rectangle r = { x, cy - 11.0f * k, w, 22.0f * k };
            DrawRectangleRounded(r, 0.3f, 6, Fade(WHITE, alpha));
            const char *t = it[i].kind == 1 ? "ZL" : "ZR";
            Vector2 m = MeasureTextEx(f, t, 14.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x + (w - m.x) * 0.5f, cy - m.y * 0.5f }, 14.0f * k, 0.0f, Fade(BLACK, alpha));
            break; }
        case 4: case 5: {
            DrawCircle((int)(x + w * 0.5f), (int)cy, w * 0.5f, Fade((Color){ 232, 232, 232, 255 }, alpha));
            const char *t = it[i].kind == 4 ? "B" : "A";
            Vector2 m = MeasureTextEx(f, t, 16.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x + (w - m.x) * 0.5f, cy - m.y * 0.5f }, 16.0f * k, 0.0f, Fade(BLACK, alpha));
            break; }
        case 6:   /* the Star glyph, as tall as the B / A circles, in their light gray */
            if (Rw_StarOk())
                DrawTextCodepoint(rwStarFont, RW_STAR_CP, (Vector2){ x, cy - 12.0f * k }, 24.0f * k,
                                  Fade((Color){ 232, 232, 232, 255 }, alpha));
            break;
        default: {
            const char *t = it[i].kind == 3 ? "+" : it[i].text;
            Vector2 m = MeasureTextEx(f, t, 21.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x, cy - m.y * 0.5f }, 21.0f * k, 0.0f, ink);
            break; }
        }
        x += w;
    }
}

void Rewind_Draw(Font font, const char *capSuspend, const char *capHold, const char *capRewind, const char *capFF,
                 const char *capBack)
{
    if (!rw.session) return;
    const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight(), k = H / 720.0f;
    RewindLook look = RewindAnim_Look(&rw.anim);
    bool active = RewindAnim_Active(&rw.anim) && rw.texOk;
    const volatile RewindShm *s = rw.shm;
    if (active && s && rw.liveW && rw.liveH) {
        float pw = (float)rw.picW, ph = (float)rw.picH, aspect = pw / ph;
        float q = (1.0f - look.scale) / (1.0f - rewind_table[92 - REWIND_F0].scale);
        if (q > 1.0f) q = 1.0f;
        /* the shrunken game ends just above the panel (the reference: 0.95 of the screen height at its
         * 74.9% width), so a window taller than that shrinks a little further */
        float fit = 0.95f * H / ph;
        if (fit > 1.0f) fit = 1.0f;
        float sc = look.scale * (1.0f + (fit - 1.0f) * q);
        float w = pw * sc, h = ph * sc;
        float x = (float)rw.picX + pw * 0.5f - w * 0.5f, y = (float)rw.picY * (1.0f - q);
        bool point = rw.pixel && look.scale > 0.999f;
        if (point != rw.filterPoint) {
            SetTextureFilter(rw.liveTex, point ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR);
            rw.filterPoint = point;
        }
        Rectangle src = { 0, 0, (float)rw.liveW, (float)rw.liveH };
        bool crt = rw.crtgeom && CrtGeom_Ready();
        if (RewindAnim_RealWindowShows(&rw.anim) == false) {
            if (crt) CrtGeom_Draw(rw.liveTex, src, (Rectangle){ x, y, w, h }, rw.scanlines, WHITE);
            else DrawTexturePro(rw.liveTex, src, (Rectangle){ x, y, w, h }, (Vector2){ 0, 0 }, 0.0f, WHITE);
        }
        if (rw.scanlines && !crt && look.scale > 0.9f && !RewindAnim_RealWindowShows(&rw.anim)) {
            /* Mednafen's scanlines (90%): the lower half of every source row, only while the
             * picture is close to its real size where the lines are still clean */
            float row = h / (float)rw.liveH, a = 0.9f * fminf(1.0f, (look.scale - 0.9f) / 0.1f);
            for (int r = 0; r < (int)rw.liveH; r++)
                DrawRectangle((int)x, (int)(y + ((float)r + 0.5f) * row), (int)w, (int)(row * 0.5f + 0.5f), Fade(BLACK, a));
        }
        /* gray panel */
        float top = look.panelTop * H;
        if (look.panelAlpha > 0.003f)
            DrawRectangle(0, (int)top, (int)W, (int)(H - top) + 1,
                          Fade((Color){ REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, 255 }, look.panelAlpha));
        /* thumbnails: the selected (live) frame centred and the 3 thumbnails before it on its left, the
         * farther ones fading; they slide right while rewinding and left while fast-forwarding */
        if (look.thumbAlpha > 0.003f) {
            float th = REWIND_THUMB_H * k * look.thumbScale, tw = th * aspect;
            float step = tw + REWIND_GAP * k, cx = W * 0.5f, ty = top + REWIND_THUMB_DY * k;
            const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
            int frame = (int)s->frame;
            /* a tap's step: the strip slides to the target in REWIND_SNAP_SEC while the game catches up */
            float e = RewindStrip_Ease(rw.snapT / REWIND_SNAP_SEC);
            for (int i = 0; i < RW_SLOTS; i++) {
                uint32_t sf = s->slot_frame[i];
                if (!sf) continue;
                float p;
                if (rw.snap) {   /* from its place before the step to its place after it */
                    float pa = (float)RewindStrip_Rank(s->slot_frame, RW_SLOTS, sf, (float)rw.stepFrom);
                    float pb = (float)RewindStrip_Rank(s->slot_frame, RW_SLOTS, sf, (float)rw.stepTo);
                    p = pa + (pb - pa) * e;
                } else {
                    p = (float)RewindStrip_Rank(s->slot_frame, RW_SLOTS, sf, (float)frame) - 1.0f + rw.frac;
                }
                float mx = RewindStrip_X(cx, step, p);
                float a = RewindStrip_Alpha(p) * look.thumbAlpha;
                if (a <= 0.003f) continue;
                if (rw.slotLoaded[i] != sf) {
                    UpdateTextureRec(rw.slotTex[i], (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH },
                                     base + rw.frameBytes * (1 + i));
                    rw.slotLoaded[i] = sf;
                    SetTextureFilter(rw.slotTex[i], TEXTURE_FILTER_BILINEAR);
                }
                DrawTexturePro(rw.slotTex[i], src, (Rectangle){ mx - tw * 0.5f, ty, tw, th }, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
            }
            float bw = 2.0f * k;
            Rectangle sel = { cx - tw * 0.5f, ty, tw, th };
            DrawRectangleRec((Rectangle){ sel.x - bw, sel.y - bw, sel.width + 2 * bw, sel.height + 2 * bw }, Fade(WHITE, look.thumbAlpha));
            DrawTexturePro(rw.liveTex, src, sel, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, look.thumbAlpha));
        }
    }
    if (!rw.showControls) return;
    float barH = REWIND_BAR_H * H, cy = H - barH * 0.5f, xr = W - 39.0f * k;
    if (!RewindAnim_Active(&rw.anim)) {   /* not rewinding: only the start-of-game caption */
        look.bar = look.cap1 = RewindAnim_StartAlpha(rw.startT);
        look.cap2 = 0.0f;
    } else if (rw.anim.f < (float)REWIND_FSPLIT) {   /* leaving or entering: caption 1 only if it was showing */
        look.bar *= rw.pressAlpha;
        look.cap1 *= rw.pressAlpha;
    }
    if (look.bar > 0.003f) DrawRectangle(0, (int)(H - barH), (int)W, (int)barH + 1, Fade(BLACK, look.bar));
    /* in play: ZL+ZR Suspend Menu, a tap of ZL / ZR opens the screen */
    const RwItem first[] = { { 1, NULL, 0 }, { 3, NULL, 9 }, { 2, NULL, 9 }, { 0, capSuspend, 9 },
                             { 1, NULL, 34 }, { 0, capRewind, 9 }, { 2, NULL, 34 }, { 0, capFF, 9 } };
    /* N64: a tap of ZR opens the screen (the Home button opens the Suspend Menu) */
    const RwItem firstN64[] = { { 2, NULL, 0 }, { 0, capRewind, 9 }, { 0, "/", 6 }, { 0, capFF, 6 } };
    if (rw.n64) Rw_Row(font, k, firstN64, 4, xr, cy, look.cap1);
    else Rw_Row(font, k, first, 8, xr, cy, look.cap1);
    /* inside the screen (N64: Star instead of ZL) */
    const RwItem second[] = { { 0, capHold, 0 }, { rw.n64 ? 6 : 1, NULL, 9 }, { 0, capRewind, 9 },
                              { 0, capHold, 34 }, { 2, NULL, 9 }, { 0, capFF, 9 },
                              { 5, NULL, 34 }, { 0, capBack, 9 } };
    Rw_Row(font, k, second, 8, xr, cy, look.cap2);
}

#else   /* not Linux: no rewind */
void Rewind_Begin(const char *a, const char *b, bool c, bool d, bool e, bool f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
void Rewind_Reset(void) {}
void Rewind_End(void) {}
void Rewind_Frame(float dt, bool a, bool b, bool c, bool d) { (void)dt; (void)a; (void)b; (void)c; (void)d; }
bool Rewind_MenuTap(void) { return false; }
bool Rewind_Session(void) { return false; }
bool Rewind_NeedsDraw(void) { return false; }
bool Rewind_LiveFrame(Texture2D *t, Rectangle *r) { (void)t; (void)r; return false; }
void Rewind_SetN64(bool on) { (void)on; }
void Rewind_SetTap(bool on) { (void)on; }
void Rewind_LocalSetOldest(bool any, uint32_t frame) { (void)any; (void)frame; }
uint32_t Rewind_LocalStopAt(void) { return 0; }
uint32_t Rewind_LocalStride(void) { return 60; }
void Rewind_SetStarFont(Font font) { (void)font; }
void Rewind_BeginLocal(bool a, bool b, bool c, bool d, Rectangle e, int fw, int fh)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)fw; (void)fh; }
bool Rewind_IsLocal(void) { return false; }
bool Rewind_HidesGame(void) { return false; }
void Rewind_LocalCtl(bool *p, bool *r, bool *f) { *p = *r = *f = false; }
unsigned Rewind_LocalHistory(void) { return 0; }
void Rewind_LocalPublish(const unsigned char *a, int w, int h, bool r) { (void)a; (void)w; (void)h; (void)r; }
void Rewind_LocalPublishCount(void) {}
bool Rewind_LocalPixelsDue(void) { return false; }
void Rewind_LocalShow(const unsigned char *a, int w, int h) { (void)a; (void)w; (void)h; }
void Rewind_SetLocalFps(double fps) { (void)fps; }
void Rewind_LocalClear(void) {}
void Rewind_Draw(Font f, const char *a, const char *b, const char *c, const char *d, const char *e)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; }
#endif
#endif
#endif
#endif
