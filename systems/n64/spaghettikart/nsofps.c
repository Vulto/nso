/* systems/n64/spaghettikart/nsofps.c - the optional on-screen game frame rate (nsomod_show_fps, systems/nsomod.h).
 * Draws the number onto the module's own picture texture with NSO's raylib / rlgl (shared, not linked
 * here), between NSO's frames: BeginTextureMode / EndTextureMode flush the batch and put the
 * framebuffer, viewport and matrices back. A file of its own because raylib.h's Image clashes with
 * the game's (see nsorlver.c). */
#include <raylib.h>
#include <rlgl.h>
#include <stdio.h>
#include <stdlib.h>

__attribute__((visibility("default"))) void nso_mk64_fps_overlay(unsigned tex, int w, int h, int flip_y, double fps)
{
    static unsigned fbo, attached;
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("MK64_FPS_DEBUG") != NULL;
    if (dbg) fprintf(stderr, "nsofps: tex %u %dx%d flip %d fps %.1f\n", tex, w, h, flip_y, fps);
    if (!tex || w < 16 || h < 16) return;
    if (!fbo) fbo = rlLoadFramebuffer();
    if (!fbo) return;
    if (dbg && attached != tex) fprintf(stderr, "nsofps: fbo %u complete %d\n", fbo, 0);
    if (attached != tex) {
        rlFramebufferAttach(fbo, tex, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
        attached = tex;
        if (dbg) fprintf(stderr, "nsofps: attached, complete %d\n", (int)rlFramebufferComplete(fbo));
    }
    RenderTexture2D rt = { 0 };
    rt.id = fbo;
    rt.texture = (Texture2D){ .id = tex, .width = w, .height = h, .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    char s[32];
    snprintf(s, sizeof s, "%.1f FPS", fps);
    const int size = h / 20 < 12 ? 12 : h / 20;
    BeginTextureMode(rt);
    rlDisableBackfaceCulling();   /* the picture's pass may leave these on; the mirrored projection flips the winding */
    rlDisableDepthTest();
    rlDisableScissorTest();
    rlEnableColorBlend();
    if (!flip_y) {   /* a top-down texture: raylib's render-texture projection would draw it upside down */
        rlMatrixMode(RL_PROJECTION);
        rlLoadIdentity();
        rlOrtho(0, w, 0, h, 0.0, 1.0);
        rlMatrixMode(RL_MODELVIEW);
        rlLoadIdentity();
    }
    const int x = size / 2, y = flip_y ? size / 2 : h - size - size / 2;
    if (dbg) DrawRectangle(0, 0, w / 4, h / 4, RED);
    DrawText(s, x + 1, y + 1, size, BLACK);
    DrawText(s, x, y, size, LIME);
    EndTextureMode();
    rlEnableBackfaceCulling();   /* raylib's own defaults (the port sets its own state again each frame) */
}
