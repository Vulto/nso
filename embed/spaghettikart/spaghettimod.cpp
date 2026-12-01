/* spaghettimod.cpp - Mario Kart 64 (SpaghettiKart, HarbourMasters) as an NSO in-process module
 * (embed/nsomod.h), built like embed/starship: SpaghettiKart's own objects, built from its
 * official source with NSO's small patches (patches/: the NSO_BUILD switch, NsoGameInit, and
 * libultraship's frame, audio and pad hooks as weak symbols), are linked here (Makefile) in two
 * libraries, libmk64game.so (every decompiled C object) and libspaghettikartmod.so (the C++
 * engine, libultraship, the port glue and this file). libultraship runs a hidden SDL window of
 * its own; its hooks land in the functions below. No suspend points, rewind or fast forward:
 * SpaghettiKart keeps the race (actors, objects, track, cameras) in C++ heap objects, which a copy
 * of the game library's memory cannot restore, so state_save is NULL and nsomod_snapshot is not
 * exported (NSO then offers neither). The original game has no Rumble Pak support, so no
 * nsomod_rumble either. The Ports tab builds it on the user's machine (nso-build.sh,
 * src/portsrc.h); `make install` does it in a dev tree. */
#include <embed/nsomod.h>

#include <SDL2/SDL.h>
#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

#include "port/Engine.h"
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
void CM_RequestReset(void);   /* port/Game.cpp (port/Game.h: C linkage) */
}
void NsoGameInit();   /* port/Game.cpp (patches/spaghettikart.patch): main() up to its loop */
void push_frame();    /* port/Game.cpp: one game update, drawn once per interpolated picture */

namespace {
constexpr int kW = 640, kH = 480;
constexpr int kInRate = 26800, kHostRate = 48000;   /* SpaghettiKart's audio rate (port/Engine.cpp) */
constexpr size_t kAudioCap = 32768;

struct Mod {
    std::array<uint8_t, kW * kH * 3> rgb{};
    std::deque<std::array<uint8_t, kW * kH * 3>> pics;   /* interpolated presents of one game update */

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
void AudioClear() {
    std::lock_guard<std::mutex> lock(M.audioMutex);
    M.audio.clear();
    M.audioPos = 0.0;
}

NsomodFrame ModFrame(const NsomodInput* in);

bool ModInit(const NsomodConfig* cfg) {
    if (!cfg || !cfg->data_path || !cfg->data_path[0]) return false;
    if (M.live) {   /* back from Game Selection (keep_loaded): the session is still there */
        if (M.path != cfg->data_path) return false;
        M.hostDpy = glXGetCurrentDisplay();
        M.hostDraw = glXGetCurrentDrawable();
        M.hostCtx = glXGetCurrentContext();
        AudioClear();   /* sound of before the pause */
        return HostRestore();
    }
    M.hostDpy = glXGetCurrentDisplay();
    M.hostDraw = glXGetCurrentDrawable();
    M.hostCtx = glXGetCurrentContext();
    if (!M.hostDpy || !M.hostCtx || !M.hostDraw) return false;
    setenv("SHIP_HOME", cfg->data_path, 1);
    {   /* mk64.o2r and spaghetti.o2r: the save folder first, else the module's own folder
         * (ports/N64/spaghettikart, where the Ports tab build puts them; patches/) */
        Dl_info di;
        std::string app = cfg->data_path;
        if (dladdr(reinterpret_cast<const void*>(&ModFrame), &di) && di.dli_fname && strchr(di.dli_fname, '/'))
            app.assign(di.dli_fname, strrchr(di.dli_fname, '/'));
        setenv("SHIP_APP_DIR", app.c_str(), 1);
    }
    setenv("NSO_EMBED_MODE", "1", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);   /* NSO plays the captured samples */
    NsoGameInit();   /* GameEngine::Create() (window, assets, audio thread), then the game's boot */
    M.win = SDL_GL_GetCurrentWindow();
    M.ctx = SDL_GL_GetCurrentContext();
    if (!M.win || !M.ctx) { HostRestore(); return false; }
    GameRelease();
    M.path = cfg->data_path;
    M.live = true;
    return true;
}

bool gDidLogic = true;

NsomodFrame ModFrame(const NsomodInput* in) {
    M.in = in ? *in : NsomodInput{};
    gDidLogic = false;
    if (M.live) {
        if (M.pics.empty()) {
            GameCurrent();
            WindowIsRunning();
            push_frame();   /* may capture several interpolated pictures into M.pics */
            GameRelease();
            gDidLogic = true;
        }
        if (!M.pics.empty()) {
            M.rgb = M.pics.front();
            M.pics.pop_front();
        }
    }
    return { M.rgb.data(), kW, kH };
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

/* Reset Game, or the module being replaced by another one. libultraship cannot be torn down
 * and built again inside one process and the libraries never unload (see the Makefile), so the
 * session stays and the game goes back to its first screen: SpaghettiKart's own reset
 * (CM_RequestReset, applied at the top of the next game frame). */
void ModShutdown() {
    if (!M.live) return;
    CM_RequestReset();
    M.pics.clear();
    AudioClear();
}

const NsomodApi kApi = {
    NSOMOD_API_VERSION, kW, kH, 30.0, 2, ModInit, ModFrame, ModAudioPull, nullptr, nullptr, ModShutdown, true,
};
}  // namespace

extern "C" const NsomodApi* nsomod_get_api(void) { return &kApi; }

static int CvarGetI(const char* name, int def) { return CVarGetInteger(name, def); }
static float CvarGetF(const char* name, float def) { return CVarGetFloat(name, def); }
static void CvarSetI(const char* name, int val) { CVarSetInteger(name, val); }
static void CvarSetF(const char* name, float val) { CVarSetFloat(name, val); }
static void CvarSaveFn(void) { CVarSave(); }
static void CvarApply(const char* name)
{
    if (!name || !Ship::Context::GetRawInstance() || !Ship::Context::GetRawInstance()->GetWindow()) return;
    auto wnd = Ship::Context::GetRawInstance()->GetWindow();
    if (strcmp(name, "gMSAAValue") == 0)
        wnd->SetMsaaLevel(CVarGetInteger("gMSAAValue", 1));
    if (strcmp(name, "gInternalResolution") == 0)
        wnd->SetResolutionMultiplier(CVarGetFloat("gInternalResolution", 1.0f));
}
static const NsomodCvar kCvar = {
    NSOMOD_CVAR_VERSION, CvarGetI, CvarSetI, CvarGetF, CvarSetF, CvarSaveFn, CvarApply,
};
extern "C" __attribute__((visibility("default"))) const NsomodCvar* nsomod_cvar(void) { return &kCvar; }

extern "C" __attribute__((visibility("default"))) double nsomod_present_fps(void)
{
    /* What SpaghettiKart really draws per game update (30 a second): the FPS setting, capped at
     * the display's refresh rate while its vsync setting is on (GameEngine::GetInterpolationFPS),
     * in steps of 30. */
    if (!M.live) return 30.0;
    const unsigned v = GameEngine::GetInterpolationFPS();
    return v <= 30 ? 30.0 : 30.0 * double((v + 29) / 30);
}
extern "C" __attribute__((visibility("default"))) bool nsomod_did_logic(void) { return gDidLogic; }
extern "C" __attribute__((visibility("default"))) bool nsomod_will_logic(void) { return M.pics.empty(); }

/* libultraship hooks (weak references in the patched tree) */
static void CaptureRgb(std::array<uint8_t, kW * kH * 3>& dst, const uint8_t* rgba, int width, int height)
{
    for (int y = 0; y < kH; ++y) {
        const int sy = height - 1 - (y * height / kH);   /* GL rows go bottom-up */
        for (int x = 0; x < kW; ++x) {
            const size_t s = (size_t(sy) * width + size_t(x * width / kW)) * 4;
            const size_t t = (size_t(y) * kW + x) * 3;
            dst[t] = rgba[s];
            dst[t + 1] = rgba[s + 1];
            dst[t + 2] = rgba[s + 2];
        }
    }
}

extern "C" void NsoLusCaptureFrame(const uint8_t* rgba, int width, int height) {
    if (!rgba || width <= 0 || height <= 0) return;
    std::array<uint8_t, kW * kH * 3> pic{};
    CaptureRgb(pic, rgba, width, height);
    M.rgb = pic;
    M.pics.push_back(pic);
}

/* Sample frames waiting here (libultraship's player counts the same unit). */
extern "C" int NsoLusAudioBuffered(void) {
    std::lock_guard<std::mutex> lock(M.audioMutex);
    return int(M.audio.size());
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
