/* rewind.h - Mednafen's game rewind (NES and SNES) inside NSO.
 *
 * Mednafen runs with -srwautoenable 1 (600 frames of history); its rewind, fast-forward and pause
 * commands sit on F13 / F14 / F15 (launch.h), which NSO presses with XTest. A tap of ZL or ZR on the
 * pad, or of Backspace or Insert on the keyboard (read with XQueryKeymap; the emulator does not act on
 * them), opens the rewind screen with the game paused; inside it, holding ZL / Backspace rewinds and
 * holding ZR / Insert fast-forwards, releasing pauses again; a tap steps one game frame back or forward
 * (Mednafen stopping there by itself: stop_at), and B (pad or keyboard) closes it and
 * resumes the game once B is released. Holding them during play does nothing. A tap of ZL+ZR opens
 * the Suspend Menu, as on Switch Online. A small patch in the Mednafen tree
 * (src/drivers/main.cpp, NSO_REWIND_SHM) publishes every emulated frame, the number of frames
 * that can still be rewound, whether the game is paused, a thumbnail of the game every second (60
 * frames) and, while paused, the 2 frames before and after the shown one (the 2 ahead run ahead with no
 * input, then the game state is put back) to a shared file. While the screen is open NSO hides the emulator's window
 * (X Shape: it keeps the keyboard focus), draws the live frame itself, shrunk over the gray panel
 * with the thumbnail strip, per rewindanim.h.
 * With "Show controls in game" a black caption bar is drawn over the bottom edge of the game (the
 * window stays full size): at game start for a few seconds, and while rewinding. Linux only. */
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
       RW_FRAME_BYTES = RW_FW * RW_FH * 4, RW_HOLD_MS = 250, RW_NEAR = 4,
       RW_KC_REWIND = 191, RW_KC_FF = 192, RW_KC_PAUSE = 193 };   /* X keycodes of F13-F15 (evdev) */
typedef struct {   /* same layout as Mednafen's NsoRwHeader */
    uint32_t magic, version, seq, enabled, w, h, rewinding, history, maxhist, frame, stride, nslots, head;
    uint32_t slot_frame[RW_SLOTS];
    uint32_t fastforward;   /* the fast-forward key is active (0 with an older Mednafen) */
    uint32_t paused;        /* Mednafen's pause (frame advance) holds the game (version 2) */
    uint32_t stop_at;       /* written by NSO: Mednafen pauses when frame reaches it (version 3) */
    uint32_t rewound_last;  /* the shown frame came from a rewind (version 4) */
    uint32_t near_seq;      /* bumped once the near frames are new */
    uint32_t near_valid;    /* bit i: near frame i is there (0 = 2 back, 1 = 1 back, 2 = 1 ahead, 3 = 2 ahead) */
} RewindShm;

static struct {
    bool session, pixel, scanlines, crtgeom, showControls, texOk, hidden, injBack, injIns, injPause, menuTap, filterPoint;
    bool gestBoth;   /* ZL+ZR were down together in this press */
    bool open;       /* the rewind screen is open */
    bool holdPause;  /* closed with B: the game stays paused until B is released */
    int run;         /* inside the screen: 0 paused, 1 / 2 rewinding / fast-forwarding (held),
                        3 / 4 a one-frame step back / forward (tapped) */
    int inDir;       /* the trigger or key pressed while paused, not yet a hold: 1 rewind, 2 fast forward */
    bool stepRan;    /* the step's game ran (Mednafen unpaused) */
    bool snap;       /* a tap's step: the strip slides one slot (snapDir) and stays frozen until the new frames are in */
    int snapDir;     /* -1: the strip moves left (a step forward), 1: right (a step back) */
    float snapT;
    bool nearOk;     /* the near textures hold the frames around nearFrame */
    uint32_t nearSeen, nearFrame, nearValid, stepNearSeq;
    float pauseCool, pauseDown, inT, stepT;
    char shmPath[1300], menuDir[1200];
    void *map;
    size_t mapSize;
    volatile RewindShm *shm;
    Display *dpy;
    Window child;
    RewindAnim anim;
    Texture2D liveTex, slotTex[RW_SLOTS], nearTex[RW_NEAR];
    uint32_t slotLoaded[RW_SLOTS], seenSeq;
    float gestT, retry, startT, pressAlpha;
    int picX, picY, picW, picH;
} rw;

static int Rewind_XError(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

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
    KeyCode c = rw.dpy ? XKeysymToKeycode(rw.dpy, sym) : 0;
    return c && (keys[c >> 3] & (1 << (c & 7)));
}

/* A Mednafen that publishes its pause state, stops at a frame and makes the near frames (version 4). */
static bool Rewind_CanPause(void) { return rw.shm && rw.shm->version >= 4; }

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
        for (int i = 0; i < RW_NEAR; i++) UnloadTexture(rw.nearTex[i]);
        rw.texOk = false;
    }
}

void Rewind_End(void)
{
    if (!rw.session) return;
    Rewind_KeysUp();
    Rewind_SetHidden(false);
    Rewind_Unload();
    if (rw.map) munmap(rw.map, rw.mapSize);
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
    rw.pixel = pixel;
    rw.scanlines = scanlines;
    rw.crtgeom = crtgeom;
    rw.showControls = showControls;
    rw.session = true;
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
    if (!rw.map) {
        int fd = open(rw.shmPath, O_RDWR);   /* read-write: NSO sets stop_at */
        struct stat st;
        size_t want = RW_HEAD + (size_t)RW_FRAME_BYTES * (1 + RW_SLOTS + RW_NEAR);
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
    Image img = GenImageColor(RW_FW, RW_FH, BLACK);
    rw.liveTex = LoadTextureFromImage(img);
    for (int i = 0; i < RW_SLOTS; i++) rw.slotTex[i] = LoadTextureFromImage(img);
    for (int i = 0; i < RW_NEAR; i++) {
        rw.nearTex[i] = LoadTextureFromImage(img);
        SetTextureFilter(rw.nearTex[i], TEXTURE_FILTER_BILINEAR);
    }
    rw.nearOk = false;
    rw.nearSeen = 0;
    UnloadImage(img);
    rw.texOk = true;
    memset(rw.slotLoaded, 0, sizeof(rw.slotLoaded));
    rw.seenSeq = 0;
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
    if (rw.child) rw.startT += dt;   /* the game's window exists: the start caption's clock */
    if (!rw.map || !rw.dpy || !rw.child) {
        rw.retry -= dt;
        if (rw.retry <= 0.0f) { rw.retry = 0.25f; Rewind_Open(); }
    }
    char keys[32] = { 0 };
    if (rw.dpy) XQueryKeymap(rw.dpy, keys);
    bool kRw = Rewind_KeyDown(keys, XK_BackSpace), kFf = Rewind_KeyDown(keys, XK_Insert);
    bool back = b || Rewind_KeyDown(keys, XK_b);
    bool rwIn = zl || kRw, ffIn = zr || kFf;
    if (!rw.open) {
        /* a tap (released before RW_HOLD_MS) of ZL, ZR, Backspace or Insert opens the screen; a longer
         * hold does nothing; ZL+ZR together = Suspend Menu when both are released */
        if (rwIn || ffIn) {
            rw.gestT += dt;
            if (zl && zr) rw.gestBoth = true;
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
        /* inside: hold to rewind / fast-forward, release to pause; a tap steps one game frame; B (while
         * paused) closes */
        if (rw.snap) {
            rw.snapT += dt;
            rw.stepT += dt;
        }
        if (rw.run >= 3) {   /* a step: done once Mednafen paused itself at stop_at */
            if (!rw.shm->paused) rw.stepRan = true;
            bool stuck = rw.stepT > 2.0f || (rw.run == 3 && rw.stepRan && rw.shm->history == 0);
            if ((rw.stepRan && rw.shm->paused) || stuck) { rw.shm->stop_at = 0; rw.run = 0; }
        } else if (rw.run == 0 && rw.snap) {   /* the step is done: the strip unfreezes once the frames around it are in */
            if ((rw.shm->near_seq != rw.stepNearSeq && rw.snapT >= REWIND_SNAP_SEC) || rw.stepT > 2.0f) rw.snap = false;
        } else if (rw.run == 0) {
            int dir = rwIn && !ffIn ? 1 : ffIn && !rwIn ? 2 : 0;
            if (dir) {
                if (rw.inDir != dir) { rw.inDir = dir; rw.inT = 0.0f; }
                rw.inT += dt;
                if (rw.inT * 1000.0f >= (float)RW_HOLD_MS) { rw.run = dir; rw.inDir = 0; }
            } else if (rw.inDir) {   /* released before RW_HOLD_MS: one game frame back / forward */
                /* right after forward play Mednafen's first rewound frame shows the same picture again */
                int f = (int)rw.shm->frame, back = rw.shm->rewound_last ? 1 : 2, to;
                if (rw.inDir == 1) to = (int)rw.shm->history >= back ? f - back : f;
                else to = f + 1;
                rw.inDir = 0;
                if (to > 0 && to != f) {
                    rw.snapDir = to < f ? 1 : -1;
                    rw.snapT = 0.0f;
                    rw.snap = true;
                    rw.stepNearSeq = rw.shm->near_seq;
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
        if (rw.dpy && rw.child && XGetWindowAttributes(rw.dpy, rw.child, &at) && at.width > 0) {
            rw.picX = at.x; rw.picY = at.y; rw.picW = at.width; rw.picH = at.height;
        } else {
            rw.picW = GetScreenWidth(); rw.picH = GetScreenHeight(); rw.picX = rw.picY = 0;
        }
        XSetErrorHandler(old);
        Rewind_Textures();
    }
    Rewind_SetHidden(!RewindAnim_RealWindowShows(&rw.anim));
    if (RewindAnim_Active(&rw.anim) && rw.shm && rw.texOk) {
        const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
        uint32_t seq = __atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE);
        if (seq != rw.seenSeq && !rw.snap) {   /* a step's snap slides the pictures it started with */
            rw.seenSeq = seq;
            if (rw.shm->w && rw.shm->h)   /* packed rows of the frame's own width */
                UpdateTextureRec(rw.liveTex, (Rectangle){ 0, 0, (float)rw.shm->w, (float)rw.shm->h }, base);
            rw.nearOk = false;
        }
        /* the 2 frames before and after the shown one, made by Mednafen while paused */
        uint32_t nseq = __atomic_load_n(&rw.shm->near_seq, __ATOMIC_ACQUIRE);
        if (nseq != rw.nearSeen && !rw.snap && rw.shm->paused) {
            rw.nearSeen = nseq;
            rw.nearValid = rw.shm->near_valid;
            rw.nearFrame = rw.shm->frame;
            for (int i = 0; i < RW_NEAR; i++)
                if (rw.nearValid & (1u << i) && rw.shm->w && rw.shm->h)
                    UpdateTextureRec(rw.nearTex[i], (Rectangle){ 0, 0, (float)rw.shm->w, (float)rw.shm->h },
                                     base + (size_t)RW_FRAME_BYTES * (1 + RW_SLOTS + i));
            rw.nearOk = true;
        }
    }
}

bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src)
{
    if (!rw.session || !rw.shm || !rw.map || !rw.shm->w || !rw.shm->h) return false;
    Rewind_Textures();
    const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
    uint32_t seq = __atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE);
    if (seq != rw.seenSeq && !rw.snap) {
        rw.seenSeq = seq;
        rw.nearOk = false;
        UpdateTextureRec(rw.liveTex, (Rectangle){ 0, 0, (float)rw.shm->w, (float)rw.shm->h }, base);
    }
    *tex = rw.liveTex;
    *src = (Rectangle){ 0, 0, (float)rw.shm->w, (float)rw.shm->h };
    return true;
}

bool Rewind_MenuTap(void)
{
    bool t = rw.menuTap;
    rw.menuTap = false;
    return t;
}

/* ---- drawing ---- */
typedef struct { int kind; const char *text; float gap; } RwItem;   /* kind: 0 text, 1 ZL, 2 ZR, 3 plus, 4 B, 5 A */

static float Rw_ItemW(Font f, float k, RwItem it)
{
    switch (it.kind) {
    case 1: case 2: return 28.0f * k;
    case 4: case 5: return 24.0f * k;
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
    if (active && s && s->w && s->h) {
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
        Rectangle src = { 0, 0, (float)s->w, (float)s->h };
        bool crt = rw.crtgeom && CrtGeom_Ready();
        if (RewindAnim_RealWindowShows(&rw.anim) == false) {
            if (crt) CrtGeom_Draw(rw.liveTex, src, (Rectangle){ x, y, w, h }, rw.scanlines, WHITE);
            else DrawTexturePro(rw.liveTex, src, (Rectangle){ x, y, w, h }, (Vector2){ 0, 0 }, 0.0f, WHITE);
        }
        if (rw.scanlines && !crt && look.scale > 0.9f && !RewindAnim_RealWindowShows(&rw.anim)) {
            /* Mednafen's scanlines (90%): the lower half of every source row, only while the
             * picture is close to its real size where the lines are still clean */
            float row = h / (float)s->h, a = 0.9f * fminf(1.0f, (look.scale - 0.9f) / 0.1f);
            for (int r = 0; r < (int)s->h; r++)
                DrawRectangle((int)x, (int)(y + ((float)r + 0.5f) * row), (int)w, (int)(row * 0.5f + 0.5f), Fade(BLACK, a));
        }
        /* gray panel */
        float top = look.panelTop * H;
        if (look.panelAlpha > 0.003f)
            DrawRectangle(0, (int)top, (int)W, (int)(H - top) + 1,
                          Fade((Color){ REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, 255 }, look.panelAlpha));
        /* thumbnails: 5 at most, the selected (live) frame centred, faded farther out. Paused: the 2 frames
         * before and after it, one game frame apart (Mednafen's near frames); a tap slides them one slot in
         * REWIND_SNAP_SEC. Held: the thumbnails Mednafen takes every `stride` frames slide by, rewinding
         * from the left, fast-forwarding from the right. */
        if (look.thumbAlpha > 0.003f) {
            float th = REWIND_THUMB_H * k * look.thumbScale, tw = th * aspect;
            float step = tw + REWIND_GAP * k, cx = W * 0.5f, ty = top + REWIND_THUMB_DY * k;
            float half = REWIND_NEAR_FADE * step;
            const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
            int frame = (int)s->frame, stride = (int)s->stride ? (int)s->stride : 60;
            bool nearDraw = rw.nearOk && (rw.snap || rw.nearFrame == (uint32_t)frame);
            float shift = rw.snap ? RewindStrip_SnapFrame(0, rw.snapDir, rw.snapT) : 0.0f;
            if (nearDraw) {
                for (int n = -2; n <= 2; n++) {
                    int i = n < 0 ? n + 2 : n + 1;   /* near frame index */
                    if (n && !(rw.nearValid & (1u << i))) continue;
                    float mx = RewindStrip_NearX(cx, step, n, shift);
                    float a = RewindStrip_EdgeAlpha(mx, cx, step, half) * look.thumbAlpha;
                    if (a <= 0.003f) continue;
                    DrawTexturePro(n ? rw.nearTex[i] : rw.liveTex, src, (Rectangle){ mx - tw * 0.5f, ty, tw, th },
                                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
                }
            } else {
                float lead = ceilf((cx + tw * 0.5f) / step);   /* fast forward: enter off the right edge */
                for (int i = 0; i < RW_SLOTS; i++) {
                    uint32_t sf = s->slot_frame[i];
                    if (!sf || (int)sf > frame + stride || frame - (int)sf >= (int)s->maxhist) continue;
                    for (int side = 0; side < 2; side++) {
                        float mx = side ? RewindStripFF_X(cx, step, (float)frame, (int)sf, stride, lead)
                                        : RewindStrip_X(cx, step, (float)frame, (int)sf, stride);
                        float a = RewindStrip_EdgeAlpha(mx, cx, step, half) * look.thumbAlpha;
                        if (a <= 0.003f) continue;
                        if (rw.slotLoaded[i] != sf) {
                            UpdateTextureRec(rw.slotTex[i], (Rectangle){ 0, 0, (float)s->w, (float)s->h },
                                             base + (size_t)RW_FRAME_BYTES * (1 + i));
                            rw.slotLoaded[i] = sf;
                            SetTextureFilter(rw.slotTex[i], TEXTURE_FILTER_BILINEAR);
                        }
                        DrawTexturePro(rw.slotTex[i], src, (Rectangle){ mx - tw * 0.5f, ty, tw, th }, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
                    }
                }
                DrawTexturePro(rw.liveTex, src, (Rectangle){ cx - tw * 0.5f, ty, tw, th }, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, look.thumbAlpha));
            }
            float bw = 2.0f * k;
            DrawRectangleLinesEx((Rectangle){ cx - tw * 0.5f - bw, ty - bw, tw + 2 * bw, th + 2 * bw }, bw, Fade(WHITE, look.thumbAlpha));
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
    Rw_Row(font, k, first, 8, xr, cy, look.cap1);
    /* inside the screen */
    const RwItem second[] = { { 0, capHold, 0 }, { 1, NULL, 9 }, { 0, capRewind, 9 },
                              { 0, capHold, 34 }, { 2, NULL, 9 }, { 0, capFF, 9 },
                              { 4, NULL, 34 }, { 0, capBack, 9 } };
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
void Rewind_Draw(Font f, const char *a, const char *b, const char *c, const char *d, const char *e)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; }
#endif
#endif
#endif
#endif
