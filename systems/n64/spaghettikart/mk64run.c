/* mk64run.c - a standalone raylib host for an NSO in-process module (systems/nsomod.h), for testing
 * and timing a port outside NSO: one window, the module's frame() at the set rate, its picture
 * drawn 4:3, its sound through a raylib AudioStream, keyboard / first gamepad as player 1.
 * ABI 3 modules hand a GL texture (nsomod_frame_texture); ABI 2 ones an RGB24 picture.
 *
 *   mk64run MODULE.so DATA_DIR [--fps N] [--frames N] [--script FILE] [--shot FRAME:FILE]...
 *           [--size WxH] [--novsync] [--gpusync] [--allpads] [--stats SEC] [--mute]
 *
 * --script: lines "FROM TO KEYS" (frames, inclusive; KEYS = A,B,Z,L,R,START,UP,DOWN,LEFT,RIGHT,
 * CU,CD,CL,CR joined by '+'), the only input while it runs. --gpusync: glFinish after frame()
 * so the frame() time includes the GPU. Statistics go to stderr. */
#define _POSIX_C_SOURCE 200809L
#include "raylib.h"
#include "rlgl.h"
#include "../../nsomod.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void glFinish(void);

static const NsomodApi *api;
static nsomod_frame_texture_fn frameTexture;
static bool mute;

static double Now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void AudioCb(void *buf, unsigned int frames)
{
    int16_t *out = buf;
    size_t got = api && !mute ? api->audio_pull(out, frames) : 0;
    memset(out + got * 2, 0, (frames - got) * 2 * sizeof(int16_t));
}

typedef struct { int from, to; NsomodInput in; } Step;
static Step steps[512];
static int nsteps;

static void ParseKeys(char *k, NsomodInput *in)
{
    for (char *t = strtok(k, "+,"); t; t = strtok(NULL, "+,")) {
        if (!strcmp(t, "A")) in->a = true;
        else if (!strcmp(t, "B")) in->b = true;
        else if (!strcmp(t, "Z")) in->z = true;
        else if (!strcmp(t, "L")) in->l = true;
        else if (!strcmp(t, "R")) in->r = true;
        else if (!strcmp(t, "START")) in->start = true;
        else if (!strcmp(t, "UP")) in->ly = -1.0f;
        else if (!strcmp(t, "DOWN")) in->ly = 1.0f;
        else if (!strcmp(t, "LEFT")) in->lx = -1.0f;
        else if (!strcmp(t, "RIGHT")) in->lx = 1.0f;
        else if (!strcmp(t, "DUP")) in->up = true;
        else if (!strcmp(t, "DDOWN")) in->down = true;
        else if (!strcmp(t, "CU")) in->ry = -1.0f;
        else if (!strcmp(t, "CD")) in->ry = 1.0f;
        else if (!strcmp(t, "CL")) in->rx = -1.0f;
        else if (!strcmp(t, "CR")) in->rx = 1.0f;
    }
}

static void LoadScript(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "mk64run: no script %s\n", path); exit(1); }
    char line[256], keys[200];
    while (fgets(line, sizeof line, f) && nsteps < 512) {
        int a, b;
        if (line[0] == '#' || sscanf(line, "%d %d %199s", &a, &b, keys) != 3) continue;
        steps[nsteps] = (Step){ .from = a, .to = b };
        ParseKeys(keys, &steps[nsteps].in);
        nsteps++;
    }
    fclose(f);
}

static NsomodInput ReadInput(long frame)
{
    NsomodInput in = { 0 };
    if (nsteps) {
        for (int i = 0; i < nsteps; i++)
            if (frame >= steps[i].from && frame <= steps[i].to) return steps[i].in;
        return in;
    }
    in.a = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_X);
    in.b = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_C);
    in.z = IsKeyDown(KEY_Z);
    in.l = IsKeyDown(KEY_Q);
    in.r = IsKeyDown(KEY_SPACE);
    in.start = IsKeyDown(KEY_ENTER);
    in.lx = (float)IsKeyDown(KEY_RIGHT) - (float)IsKeyDown(KEY_LEFT);
    in.ly = (float)IsKeyDown(KEY_DOWN) - (float)IsKeyDown(KEY_UP);
    if (IsGamepadAvailable(0)) {
        in.a |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
        in.b |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
        in.z |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_LEFT_TRIGGER_2);
        in.l |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_LEFT_TRIGGER_1);
        in.r |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_RIGHT_TRIGGER_1);
        in.start |= IsGamepadButtonDown(0, GAMEPAD_BUTTON_MIDDLE_RIGHT);
        float ax = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_X), ay = GetGamepadAxisMovement(0, GAMEPAD_AXIS_LEFT_Y);
        if (ax * ax + ay * ay > in.lx * in.lx + in.ly * in.ly) { in.lx = ax; in.ly = ay; }
        in.rx = GetGamepadAxisMovement(0, GAMEPAD_AXIS_RIGHT_X);
        in.ry = GetGamepadAxisMovement(0, GAMEPAD_AXIS_RIGHT_Y);
    }
    return in;
}

static int Cmp(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void Report(const char *what, double *v, int n)
{
    if (n <= 0) return;
    double *s = malloc(sizeof(double) * (size_t)n), sum = 0;
    memcpy(s, v, sizeof(double) * (size_t)n);
    qsort(s, (size_t)n, sizeof(double), Cmp);
    for (int i = 0; i < n; i++) sum += s[i];
    fprintf(stderr, "  %-10s n=%-5d mean=%7.3f p50=%7.3f p95=%7.3f p99=%7.3f max=%7.3f ms\n", what, n, sum / n * 1e3,
            s[n / 2] * 1e3, s[(int)(n * 0.95)] * 1e3, s[(int)(n * 0.99)] * 1e3, s[n - 1] * 1e3);
    free(s);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: mk64run MODULE.so DATA_DIR [options]\n"); return 2; }
    const char *modPath = argv[1], *dataDir = argv[2];
    int fps = 0, rw = 640, rh = 480;   /* fps 0: the module's own setting */
    long maxFrames = 0;
    bool vsync = true, gpusync = false, allPads = false, fixDt = false, rwTrace = false;
    long rwAt = -1, rwLen = 0, rwShot = -1;   /* --rwtest N:M (rewind snapshot) / --sttest N:M (suspend file) */
    bool stTest = false;
    double statSec = 5.0;
    struct { long frame; const char *file; } shots[32];
    int nshots = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) maxFrames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) LoadScript(argv[++i]);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &rw, &rh);
        else if (!strcmp(argv[i], "--novsync")) vsync = false;
        else if (!strcmp(argv[i], "--gpusync")) gpusync = true;
        else if (!strcmp(argv[i], "--fixdt")) fixDt = true;
        else if (!strcmp(argv[i], "--rwtrace")) rwTrace = true;
        else if (!strcmp(argv[i], "--rwshot") && i + 1 < argc) rwShot = atol(argv[++i]);   /* rwpassN_F.png */   /* --rwtest: each frame's picture hash */   /* nsomod_frame_dt = exactly 1 / --fps */
        else if (!strcmp(argv[i], "--allpads")) allPads = true;   /* the script drives players 1-4 */
        /* Determinism: at frame N keep the state, at N+M hash the picture, go back to N, replay the
         * same input, hash again: the two must match (rewind / suspend points give the same game). */
        else if ((!strcmp(argv[i], "--rwtest") || !strcmp(argv[i], "--sttest")) && i + 1 < argc) {
            stTest = !strcmp(argv[i], "--sttest");
            sscanf(argv[++i], "%ld:%ld", &rwAt, &rwLen);
        }
        else if (!strcmp(argv[i], "--mute")) mute = true;
        else if (!strcmp(argv[i], "--stats") && i + 1 < argc) statSec = atof(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc && nshots < 32) {
            char *a = argv[++i], *c = strchr(a, ':');
            if (c) { *c = 0; shots[nshots].frame = atol(a); shots[nshots].file = c + 1; nshots++; }
        }
    }

    SetConfigFlags((vsync ? FLAG_VSYNC_HINT : 0) | FLAG_WINDOW_RESIZABLE);
    InitWindow(rw, rh, "mk64run");
    SetTargetFPS(fps > 0 ? fps : 30);

    void *so = dlopen(modPath, RTLD_NOW | RTLD_LOCAL);
    if (!so) { fprintf(stderr, "mk64run: %s\n", dlerror()); return 1; }
    nsomod_get_api_fn get = (nsomod_get_api_fn)dlsym(so, NSOMOD_ENTRY);
    api = get ? get() : NULL;
    if (!api) { fprintf(stderr, "mk64run: no %s\n", NSOMOD_ENTRY); return 1; }
    frameTexture = (nsomod_frame_texture_fn)dlsym(so, NSOMOD_FRAME_TEXTURE_ENTRY);
    nsomod_set_target_fn setTarget = (nsomod_set_target_fn)dlsym(so, NSOMOD_SET_TARGET_ENTRY);
    if (setTarget) setTarget(rw, rh, GetMonitorRefreshRate(GetCurrentMonitor()));
    nsomod_host_size_fn hostSize = (nsomod_host_size_fn)dlsym(so, NSOMOD_HOST_SIZE_ENTRY);
    if (hostSize) hostSize(rw, rh);
    nsomod_input_pads_fn inputPads = (nsomod_input_pads_fn)dlsym(so, NSOMOD_INPUT_PADS_ENTRY);
    nsomod_rumble_pad_fn rumblePad = (nsomod_rumble_pad_fn)dlsym(so, NSOMOD_RUMBLE_PAD_ENTRY);
    float lastPad[4] = { 0 };
    nsomod_frame_dt_fn frameDt = (nsomod_frame_dt_fn)dlsym(so, NSOMOD_FRAME_DT_ENTRY);
    static double dtLog[200000];   /* each frame's step, so a --rwtest replay gets the same ones */
    double dtLast = Now();
    fprintf(stderr, "mk64run: %s, ABI %s, %d fps target, %dx%d, vsync %s\n", modPath, frameTexture ? "3 (texture)" : "2 (rgb24)",
            fps, rw, rh, vsync ? "on" : "off");

    double t0 = Now();
    if (!api->init(&(NsomodConfig){ .data_path = dataDir, .sample_rate = 48000 })) {
        fprintf(stderr, "mk64run: init failed\n");
        return 1;
    }
    fprintf(stderr, "mk64run: init %.0f ms\n", (Now() - t0) * 1e3);
    nsomod_cvar_fn cvarGet = (nsomod_cvar_fn)dlsym(so, NSOMOD_CVAR_ENTRY);
    const NsomodCvar *cv = cvarGet ? cvarGet() : NULL;
    if (fps > 0 && cv && cv->set_int) cv->set_int("gInterpolationFPS", fps);   /* the game rate (NSO's FPS slider) */
    nsomod_present_fps_fn presentFps = (nsomod_present_fps_fn)dlsym(so, NSOMOD_PRESENT_FPS_ENTRY);
    int paced = 0;
    nsomod_rumble_fn rumble = (nsomod_rumble_fn)dlsym(so, NSOMOD_RUMBLE_ENTRY);
    float lastRumble = 0.0f;

    InitAudioDevice();
    SetAudioStreamBufferSizeDefault(1024);
    AudioStream as = LoadAudioStream(48000, 16, 2);
    SetAudioStreamCallback(as, AudioCb);
    PlayAudioStream(as);

    nsomod_snapshot_fn snapGet = (nsomod_snapshot_fn)dlsym(so, NSOMOD_SNAPSHOT_ENTRY);
    const NsomodSnapshot *snap = snapGet ? snapGet() : NULL;
    void *snapBuf = (snap && rwAt >= 0 && !stTest) ? malloc(snap->size) : NULL;
    char stPath[256];
    snprintf(stPath, sizeof(stPath), "%s/mk64run-sttest.state", dataDir);
    int rwPass = 0;
    unsigned long long rwHash[2] = { 0 };
    float rwRumble[2][4] = { { 0 } };
    Texture2D cpuTex = { 0 };
    enum { CAP = 100000 };
    static double tFrame[CAP], tLoop[CAP];
    int nf = 0;
    long frame = 0;
    double last = Now(), lastStat = last;
    while (!WindowShouldClose() && (!maxFrames || frame < maxFrames)) {
        if (rwAt >= 0 && frame == rwAt && rwPass == 0) {
            bool ok = stTest ? (api->state_save && api->state_save(stPath)) : (snapBuf && snap->save(snapBuf));
            fprintf(stderr, "mk64run: frame %ld %s save %s\n", frame, stTest ? "suspend" : "rewind", ok ? "ok" : "FAILED");
        }
        NsomodInput in = ReadInput(frame);
        {   /* pace at the module's real game rate (no interpolation: one frame() per picture) */
            int want = presentFps ? (int)(presentFps() + 0.5) : (fps > 0 ? fps : 30);
            if (want != paced) { SetTargetFPS(want); paced = want; fprintf(stderr, "mk64run: frame %ld: %d fps\n", frame, want); }
        }
        if (inputPads) {
            NsomodInput pads[4] = { in };
            if (allPads) pads[1] = pads[2] = pads[3] = in;
            inputPads(pads, 4);
        }
        double a = Now();
        if (frameDt && frame >= 0 && frame < 200000) {   /* the real time since the last frame (<= 0.1 s) */
            double d = a - dtLast;
            if (d > 0.1) d = 0.1;
            if (d <= 0.0) d = 1.0 / 30.0;
            if (fixDt) d = 1.0 / (fps > 0 ? fps : 30);
            if (rwPass == 1 && frame >= rwAt && frame <= rwAt + rwLen) d = dtLog[frame];   /* replay: same step */
            else dtLog[frame] = d;
            frameDt(d);
        }
        dtLast = a;
        NsomodFrame f = api->frame(&in);
        if (gpusync) glFinish();
        double b = Now();
        if (rumble) {   /* log each change of the motor level (a pad would play it) */
            float r = rumble();
            if ((r > 0.0f) != (lastRumble > 0.0f) || (r > 0.0f && r != lastRumble))
                fprintf(stderr, "mk64run: frame %ld rumble %.2f\n", frame, r);
            lastRumble = r;
        }
        for (int p = 0; rumblePad && p < 4; p++) {   /* each player's motor */
            float r = rumblePad(p);
            if ((r > 0.0f) != (lastPad[p] > 0.0f) || (r > 0.0f && r != lastPad[p]))
                fprintf(stderr, "mk64run: frame %ld pad %d rumble %.2f\n", frame, p + 1, r);
            lastPad[p] = r;
        }

        Texture2D tex = { 0 };
        Rectangle src = { 0 };
        float aspect = 4.0f / 3.0f;   /* the picture's (NsomodTexture view_w / view_h) */
        NsomodTexture nt = { 0 };
        if (frameTexture && frameTexture(&nt)) {
            tex = (Texture2D){ .id = nt.id, .width = nt.width, .height = nt.height, .mipmaps = 1,
                               .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8 };
            src = (Rectangle){ 0, 0, (float)nt.width, nt.flip_y ? -(float)nt.height : (float)nt.height };
            if (f.aspect_x > 0 && f.aspect_y > 0) aspect = (float)f.aspect_x / (float)f.aspect_y;
        } else if (f.rgb24) {
            if (!cpuTex.id) {
                Image im = { .data = (void *)f.rgb24, .width = f.width, .height = f.height, .mipmaps = 1,
                             .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8 };
                cpuTex = LoadTextureFromImage(im);
            } else UpdateTexture(cpuTex, f.rgb24);
            tex = cpuTex;
            src = (Rectangle){ 0, 0, (float)f.width, (float)f.height };
            aspect = (f.aspect_x > 0 && f.aspect_y > 0) ? (float)f.aspect_x / (float)f.aspect_y : (float)f.width / (float)f.height;
        }
        if (getenv("MK64RUN_DEBUG") && frame % 200 == 0) fprintf(stderr, "mk64run: frame %ld texture id %u %dx%d flip %d aspect %d:%d rgb24 %p\n", frame, tex.id, tex.width, tex.height, src.height < 0, f.aspect_x, f.aspect_y, (void *)f.rgb24);
        BeginDrawing();
        ClearBackground(BLACK);
        if (tex.id) {
            float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
            float w = sh * aspect <= sw ? sh * aspect : sw, h = w / aspect;
            DrawTexturePro(tex, src, (Rectangle){ (sw - w) / 2, (sh - h) / 2, w, h }, (Vector2){ 0 }, 0, WHITE);
        }
        EndDrawing();
        for (int i = 0; i < nshots; i++)
            if (shots[i].frame == frame) TakeScreenshot(shots[i].file);

        double now = Now();
        if (nf < CAP) { tFrame[nf] = b - a; tLoop[nf] = now - last; nf++; }
        last = now;
        if (rwTrace && rwAt >= 0 && rwPass < 2 && frame >= rwAt && frame < rwAt + rwLen) {
            NsomodTexture ht = { 0 };
            unsigned long long h = 1469598103934665603ULL;
            if (frameTexture && frameTexture(&ht)) {
                unsigned char *px = rlReadTexturePixels(ht.id, ht.width, ht.height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                for (size_t k = 0; px && k < (size_t)ht.width * ht.height * 4; k++) h = (h ^ px[k]) * 1099511628211ULL;
                if (px && frame == rwShot) {
                    char name[64];
                    snprintf(name, sizeof name, "rwpass%d_%ld.png", rwPass + 1, frame);
                    Image im = { .data = px, .width = ht.width, .height = ht.height, .mipmaps = 1,
                                 .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
                    if (ht.flip_y) ImageFlipVertical(&im);
                    ExportImage(im, name);
                    px = im.data;
                }
                RL_FREE(px);
            }
            fprintf(stderr, "mk64run: trace pass %d frame %ld %016llx\n", rwPass + 1, frame, h);
        }
        if (rwAt >= 0 && rwPass < 2 && frame == rwAt + rwLen) {
            NsomodTexture ht = { 0 };
            unsigned long long h = 1469598103934665603ULL;
            if (frameTexture && frameTexture(&ht)) {
                unsigned char *px = rlReadTexturePixels(ht.id, ht.width, ht.height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                for (size_t k = 0; px && k < (size_t)ht.width * ht.height * 4; k++) h = (h ^ px[k]) * 1099511628211ULL;
                RL_FREE(px);
            }
            rwHash[rwPass] = h;
            for (int p = 0; rumblePad && p < 4; p++) rwRumble[rwPass][p] = rumblePad(p);
            fprintf(stderr, "mk64run: frame %ld pass %d picture %016llx rumble %.2f %.2f %.2f %.2f\n", frame, rwPass + 1, h,
                    rwRumble[rwPass][0], rwRumble[rwPass][1], rwRumble[rwPass][2], rwRumble[rwPass][3]);
            if (rwPass == 0) {
                bool ok = stTest ? (api->state_load && api->state_load(stPath)) : (snapBuf && snap->load(snapBuf));
                fprintf(stderr, "mk64run: back to frame %ld: %s\n", rwAt, ok ? "ok" : "FAILED");
                rwPass = 1;
                frame = rwAt;
                continue;
            }
            rwPass = 2;
            fprintf(stderr, "mk64run: %s test %s\n", stTest ? "suspend" : "rewind", rwHash[0] == rwHash[1] ? "SAME PICTURE" : "DIFFERENT PICTURE");
        }
        frame++;
        if (statSec > 0 && now - lastStat >= statSec) {
            fprintf(stderr, "mk64run: frame %ld, %.2f fps\n", frame, nf / (now - lastStat));
            Report("frame()", tFrame, nf);
            Report("present", tLoop, nf);
            nf = 0;
            lastStat = now;
        }
    }
    if (nf) {
        fprintf(stderr, "mk64run: frame %ld (end)\n", frame);
        Report("frame()", tFrame, nf);
        Report("present", tLoop, nf);
    }
    UnloadAudioStream(as);
    CloseAudioDevice();
    if (api->shutdown) api->shutdown();
    CloseWindow();
    _Exit(0);   /* the module's libraries stay loaded (see the Makefile); skip their destructors */
}
