/* portset_test.c - Starship and SpaghettiKart settings tables, visibility, FPS values, dependencies. */
#define _DEFAULT_SOURCE
#define LANG_IMPLEMENTATION
#include "lang.h"
#include "portset.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define NSTORE 128
static struct { char name[80]; int is_float; int i; float f; } store[NSTORE];
static int nstore;

static int find(const char *name)
{
    for (int i = 0; i < nstore; i++)
        if (strcmp(store[i].name, name) == 0) return i;
    return -1;
}
static int geti(const char *name, int def)
{
    int i = find(name);
    if (i < 0) return def;
    return store[i].is_float ? (int)store[i].f : store[i].i;
}
static float getf(const char *name, float def)
{
    int i = find(name);
    if (i < 0) return def;
    return store[i].is_float ? store[i].f : (float)store[i].i;
}
static void seti(const char *name, int val)
{
    int i = find(name);
    if (i < 0) {
        if (nstore >= NSTORE) return;
        i = nstore++;
        snprintf(store[i].name, sizeof(store[i].name), "%s", name);
    }
    store[i].is_float = 0;
    store[i].i = val;
}
static void setf(const char *name, float val)
{
    int i = find(name);
    if (i < 0) {
        if (nstore >= NSTORE) return;
        i = nstore++;
        snprintf(store[i].name, sizeof(store[i].name), "%s", name);
    }
    store[i].is_float = 1;
    store[i].f = val;
}

int main(void)
{
    const PortsetTable *t = Portset_TableForPath("ports/N64/starship");
    CHECK(t && strcmp(t->id, "starship") == 0);
    CHECK(t->title == S_EMB_PORTSET);
    CHECK(!Portset_TableForPath("ports/N64/sm64"));
    CHECK(!Portset_TableForPath(NULL));

    /* Starship's table: every row is well formed. */
    int groups = 0, resets = 0, restarts = 0, fps = 0;
    for (int i = 0; i < t->nitems; i++) {
        const PortsetItem *it = &t->items[i];
        CHECK(it->label >= 0 && it->label < S_COUNT);
        if (it->type == PORTSET_GROUP) { groups++; CHECK(!it->cvar); continue; }
        if (it->type == PORTSET_RESET) { resets++; CHECK(!it->cvar); continue; }
        if (it->type != PORTSET_ASPECT) CHECK(it->cvar && it->cvar[0]);
        if (it->restart) restarts++;
        if (it->cvar && strcmp(it->cvar, "gInterpolationFPS") == 0) {
            fps++;
            CHECK(it->nchoice == 8 && it->evals && it->evals[0] == 20);
            CHECK(it->evals[1] == 30 && it->evals[2] == 60 && it->evals[7] == 360);
            CHECK(Portset_EnumStore(it, 0) == 20);
            CHECK(Portset_EnumIndex(it, 20) == 0);
            CHECK(Portset_EnumIndex(it, 60) == 2);
        }
        if (it->type == PORTSET_ENUM) CHECK(it->nchoice >= 2);
    }
    CHECK(groups == 7 && resets == 1 && fps == 1);
    CHECK(restarts == 2);   /* texture filter, gamma boost */

    /* Advanced rows stay hidden until that toggle is on; Hold L needs rapid fire. */
    nstore = 0;
    int nvis = 0;
    for (int i = 0; i < t->nitems; i++)
        if (Portset_Visible(t, i, geti, getf)) nvis++;
    CHECK(nvis > 20 && nvis < t->nitems);

    int i_adv = -1, i_ar = -1, i_lcharge = -1, i_score = -1, i_rapid = -1, i_sced = -1;
    for (int i = 0; i < t->nitems; i++) {
        const char *c = t->items[i].cvar;
        if (t->items[i].type == PORTSET_ASPECT) i_ar = i;
        if (c && strcmp(c, "gAdvancedResolution.Enabled") == 0) i_adv = i;
        if (c && strcmp(c, "gLtoCharge") == 0) i_lcharge = i;
        if (c && strcmp(c, "gScoreEditValue") == 0) i_score = i;
        if (c && strcmp(c, "gRapidFire") == 0) i_rapid = i;
        if (c && strcmp(c, "gScoreEditor") == 0) i_sced = i;
    }
    CHECK(i_adv >= 0 && i_ar >= 0 && i_lcharge >= 0 && i_score >= 0);
    CHECK(!Portset_Visible(t, i_ar, geti, getf));
    CHECK(!Portset_Visible(t, i_lcharge, geti, getf));
    CHECK(!Portset_Visible(t, i_score, geti, getf));
    seti("gAdvancedResolution.Enabled", 1);
    setf("gAdvancedResolution.AspectRatioX", 16.f);
    setf("gAdvancedResolution.AspectRatioY", 9.f);
    CHECK(Portset_Visible(t, i_ar, geti, getf));
    CHECK(Portset_AspectPreset(16.f, 9.f) == 3);
    CHECK(!Portset_Visible(t, i_ar + 1, geti, getf));   /* Custom X hidden on 16:9 */
    CHECK(Portset_Step(&t->items[i_ar], -1, geti, getf, seti, setf)); /* 16:9 -> 4:3 */
    CHECK(Portset_AspectPreset(getf("gAdvancedResolution.AspectRatioX", 0),
                               getf("gAdvancedResolution.AspectRatioY", 0)) == 2);
    CHECK(Portset_Step(&t->items[i_ar], -1, geti, getf, seti, setf)); /* 4:3 -> Custom */
    CHECK(Portset_AspectPreset(getf("gAdvancedResolution.AspectRatioX", 0),
                               getf("gAdvancedResolution.AspectRatioY", 0)) == 1);
    CHECK(Portset_Visible(t, i_ar + 1, geti, getf));
    seti("gRapidFire", 1);
    seti("gScoreEditor", 1);
    CHECK(Portset_Visible(t, i_lcharge, geti, getf));
    CHECK(Portset_Visible(t, i_score, geti, getf));

    /* FPS Original stores 20; a step up is 30. */
    nstore = 0;
    int i_fps = -1;
    for (int i = 0; i < t->nitems; i++)
        if (t->items[i].cvar && strcmp(t->items[i].cvar, "gInterpolationFPS") == 0) i_fps = i;
    CHECK(i_fps >= 0);
    CHECK(Portset_Step(&t->items[i_fps], 1, geti, getf, seti, setf));
    CHECK(geti("gInterpolationFPS", 0) == 30);
    CHECK(Portset_Step(&t->items[i_fps], -1, geti, getf, seti, setf));
    CHECK(geti("gInterpolationFPS", 0) == 20);

    /* Radio expand and HUD aspect side effects. */
    int i_radio = -1, i_hud = -1;
    for (int i = 0; i < t->nitems; i++) {
        if (t->items[i].cvar && strcmp(t->items[i].cvar, "gRadioCommBox.Selection") == 0) i_radio = i;
        if (t->items[i].cvar && strcmp(t->items[i].cvar, "gHUDAspectRatio.Selection") == 0) i_hud = i;
    }
    CHECK(Portset_Step(&t->items[i_radio], 1, geti, getf, seti, setf));
    CHECK(geti("gRadioCommBox.expand", 0) == 1);
    CHECK(Portset_Step(&t->items[i_hud], 1, geti, getf, seti, setf)); /* Expand(0) -> Custom(1) */
    CHECK(geti("gHUDAspectRatio.Enabled", 0) == 1);
    CHECK(geti("gHUDAspectRatio.X", 0) == 1);

    Portset_ResetAll(t, seti, setf);
    CHECK(geti("gInterpolationFPS", 99) == 20);
    CHECK(geti("gDisableLOD", 0) == 1);
    CHECK(geti("gHUDPointFiltering", 0) == 1);
    CHECK(geti("gAdvancedResolution.IntegerScale.NeverExceedBounds", 0) == 1);

    char val[64];
    Portset_ValueText(&t->items[i_fps], val, (int)sizeof(val), geti, getf, LANG_EN);
    CHECK(strcmp(val, "Original") == 0);

    /* SpaghettiKart: picked by its save folder, its own title; the same groups but Restoration. */
    const PortsetTable *k = Portset_TableForPath("saves/n64/spaghettikart");
    CHECK(k && strcmp(k->id, "spaghettikart") == 0 && k->title == S_EMB_PORTSET_SK);
    CHECK(Portset_TableForPath("ports/N64/spaghettikart") == k);
    CHECK(strcmp(nso_strings[LANG_EN][k->title], "SpaghettiKart settings") == 0);
    int kgroups = 0, kresets = 0, krestarts = 0, kfps = -1, kcc = -1, kccval = -1, kfar = -1, kcull = -1;
    for (int i = 0; i < k->nitems; i++) {
        const PortsetItem *it = &k->items[i];
        CHECK(it->label >= 0 && it->label < S_COUNT);
        CHECK(nso_strings[LANG_EN][it->label] && nso_strings[LANG_PT][it->label]);
        if (it->type == PORTSET_GROUP) { kgroups++; CHECK(!it->cvar); CHECK(it->label != S_PORTSET_RESTO); continue; }
        if (it->type == PORTSET_RESET) { kresets++; continue; }
        if (it->type != PORTSET_ASPECT) CHECK(it->cvar && it->cvar[0]);
        if (it->restart) krestarts++;
        for (int c = 0; it->elabels && c < it->nchoice; c++)
            CHECK(nso_strings[LANG_EN][it->elabels[c]] && nso_strings[LANG_PT][it->elabels[c]]);
        if (!it->cvar) continue;
        /* not audio, controls, window / renderer / vsync or debug windows */
        CHECK(strstr(it->cvar, "Volume") == NULL && strcmp(it->cvar, "gVsyncEnabled") != 0);
        CHECK(strcmp(it->cvar, "gMatchRefreshRate") != 0 && strcmp(it->cvar, "gSdlWindowedFullscreen") != 0);
        CHECK(strncmp(it->cvar, "gSettings.", 10) != 0 && strcmp(it->cvar, "gConsoleEnabled") != 0);
        if (strcmp(it->cvar, "gInterpolationFPS") == 0) kfps = i;
        if (strcmp(it->cvar, "gEnableCustomCC") == 0) kcc = i;
        if (strcmp(it->cvar, "gCustomCC") == 0) kccval = i;
        if (strcmp(it->cvar, "gFarFrustrum") == 0) kfar = i;
        if (strcmp(it->cvar, "gNoCulling") == 0) kcull = i;
    }
    CHECK(kgroups == 6 && kresets == 1 && krestarts == 1);   /* texture filter */
    CHECK(kfps >= 0 && kcc >= 0 && kccval >= 0 && kfar >= 0 && kcull >= 0);
    /* FPS: Original is SpaghettiKart's 30; a step up is 60 */
    nstore = 0;
    CHECK(k->items[kfps].nchoice == 7 && k->items[kfps].evals[0] == 30 && k->items[kfps].evals[6] == 360);
    Portset_ValueText(&k->items[kfps], val, (int)sizeof(val), geti, getf, LANG_EN);
    CHECK(strcmp(val, "Original") == 0);
    CHECK(Portset_Step(&k->items[kfps], 1, geti, getf, seti, setf));
    CHECK(geti("gInterpolationFPS", 0) == 60);
    CHECK(!Portset_Step(&k->items[kfps], -1, geti, getf, seti, setf) || geti("gInterpolationFPS", 0) == 30);
    /* the CC value only with Custom CC, the draw distance only without culling */
    CHECK(!Portset_Visible(k, kccval, geti, getf) && !Portset_Visible(k, kfar, geti, getf));
    seti("gEnableCustomCC", 1);
    seti("gNoCulling", 1);
    CHECK(Portset_Visible(k, kccval, geti, getf) && Portset_Visible(k, kfar, geti, getf));
    Portset_ValueText(&k->items[kccval], val, (int)sizeof(val), geti, getf, LANG_EN);
    CHECK(strcmp(val, "150") == 0);
    Portset_ResetAll(k, seti, setf);
    CHECK(geti("gInterpolationFPS", 0) == 30 && geti("gDisableLod", 0) == 1 && geti("gNumTrains", 0) == 2);
    CHECK(geti("gShowSpaghettiVersion", 0) == 1 && geti("gEnableCustomCC", 1) == 0);

    /* (void) to keep unused-variable checks quiet if a CHECK is compiled out */
    (void)i_rapid;
    (void)i_sced;

    if (fails) return 1;
    puts("portset_test: ok");
    return 0;
}
