/* portsrc.h - NSO's own module sources for the "build" ports (embed/sm64, embed/starship,
 * embed/spaghettikart and embed/nsomod.h), built into the nso binary. The PC Ports tab's A (portget.h) writes a port's files
 * to a staging folder and runs its recipe (embed/<id>/nso-build.sh, sourced by main.c's
 * PortGet_BuildScript), which builds them on the user's machine against the port's official source,
 * downloaded from its own project at a pinned commit (sha256 checked). Nothing of the ports (or of
 * the games) is in here: only NSO's code, and NSO's own small patches to the ports. */
#ifndef NSO_PORTSRC_H
#define NSO_PORTSRC_H

#include <stddef.h>
#include <string.h>

typedef struct {
    const char *path;   /* relative to the staging folder */
    const unsigned char *data;
    size_t size;
} PortSrcFile;

typedef struct {
    const char *id;       /* PortAsset.id */
    const char *recipe;   /* its nso-build.sh, relative to the staging folder */
    const PortSrcFile *files;
    int count;
} PortSrc;

static const unsigned char portsrc_api[] = {
#embed "../embed/nsomod.h"
};

/* Super Mario 64 (sm64ex) */
static const unsigned char portsrc_sm64_makefile[] = {
#embed "../embed/sm64/Makefile"
};
static const unsigned char portsrc_sm64_mod[] = {
#embed "../embed/sm64/sm64mod.c"
};
static const unsigned char portsrc_sm64_glue[] = {
#embed "../embed/sm64/sm64glue.c"
};
static const unsigned char portsrc_sm64_reloc[] = {
#embed "../embed/sm64/reloc.h"
};
static const unsigned char portsrc_sm64_recipe[] = {
#embed "../embed/sm64/nso-build.sh"
};
static const PortSrcFile portsrc_sm64[] = {
    { "embed/sm64/Makefile", portsrc_sm64_makefile, sizeof(portsrc_sm64_makefile) },
    { "embed/sm64/sm64mod.c", portsrc_sm64_mod, sizeof(portsrc_sm64_mod) },
    { "embed/sm64/sm64glue.c", portsrc_sm64_glue, sizeof(portsrc_sm64_glue) },
    { "embed/sm64/reloc.h", portsrc_sm64_reloc, sizeof(portsrc_sm64_reloc) },
    { "embed/sm64/nso-build.sh", portsrc_sm64_recipe, sizeof(portsrc_sm64_recipe) },
    { "embed/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

/* Star Fox 64 (Starship) */
static const unsigned char portsrc_ss_makefile[] = {
#embed "../embed/starship/Makefile"
};
static const unsigned char portsrc_ss_mod[] = {
#embed "../embed/starship/starshipmod.cpp"
};
static const unsigned char portsrc_ss_addpic[] = {
#embed "../embed/starship/addpic.sh"
};
static const unsigned char portsrc_ss_recipe[] = {
#embed "../embed/starship/nso-build.sh"
};
static const unsigned char portsrc_ss_patch[] = {
#embed "../embed/starship/patches/starship.patch"
};
static const unsigned char portsrc_ss_lus_patch[] = {
#embed "../embed/starship/patches/libultraship.patch"
};
static const PortSrcFile portsrc_starship[] = {
    { "embed/starship/Makefile", portsrc_ss_makefile, sizeof(portsrc_ss_makefile) },
    { "embed/starship/starshipmod.cpp", portsrc_ss_mod, sizeof(portsrc_ss_mod) },
    { "embed/starship/addpic.sh", portsrc_ss_addpic, sizeof(portsrc_ss_addpic) },
    { "embed/starship/nso-build.sh", portsrc_ss_recipe, sizeof(portsrc_ss_recipe) },
    { "embed/starship/patches/starship.patch", portsrc_ss_patch, sizeof(portsrc_ss_patch) },
    { "embed/starship/patches/libultraship.patch", portsrc_ss_lus_patch, sizeof(portsrc_ss_lus_patch) },
    { "embed/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

/* Mario Kart 64 (SpaghettiKart) */
static const unsigned char portsrc_sk_makefile[] = {
#embed "../embed/spaghettikart/Makefile"
};
static const unsigned char portsrc_sk_mod[] = {
#embed "../embed/spaghettikart/spaghettimod.cpp"
};
static const unsigned char portsrc_sk_addpic[] = {
#embed "../embed/spaghettikart/addpic.sh"
};
static const unsigned char portsrc_sk_heap[] = {
#embed "../embed/spaghettikart/nsoheap.cpp"
};
static const unsigned char portsrc_sk_heaph[] = {
#embed "../embed/spaghettikart/nsoheap.h"
};
static const unsigned char portsrc_sk_heapsyms[] = {
#embed "../embed/spaghettikart/heap.syms"
};
static const unsigned char portsrc_sk_noextern[] = {
#embed "../embed/spaghettikart/nso_noextern.h"
};
static const unsigned char portsrc_sk_recipe[] = {
#embed "../embed/spaghettikart/nso-build.sh"
};
static const unsigned char portsrc_sk_patch[] = {
#embed "../embed/spaghettikart/patches/spaghettikart.patch"
};
static const unsigned char portsrc_sk_lus_patch[] = {
#embed "../embed/spaghettikart/patches/libultraship.patch"
};
static const PortSrcFile portsrc_spaghettikart[] = {
    { "embed/spaghettikart/Makefile", portsrc_sk_makefile, sizeof(portsrc_sk_makefile) },
    { "embed/spaghettikart/spaghettimod.cpp", portsrc_sk_mod, sizeof(portsrc_sk_mod) },
    { "embed/spaghettikart/addpic.sh", portsrc_sk_addpic, sizeof(portsrc_sk_addpic) },
    { "embed/spaghettikart/nsoheap.cpp", portsrc_sk_heap, sizeof(portsrc_sk_heap) },
    { "embed/spaghettikart/nsoheap.h", portsrc_sk_heaph, sizeof(portsrc_sk_heaph) },
    { "embed/spaghettikart/heap.syms", portsrc_sk_heapsyms, sizeof(portsrc_sk_heapsyms) },
    { "embed/spaghettikart/nso_noextern.h", portsrc_sk_noextern, sizeof(portsrc_sk_noextern) },
    { "embed/spaghettikart/nso-build.sh", portsrc_sk_recipe, sizeof(portsrc_sk_recipe) },
    { "embed/spaghettikart/patches/spaghettikart.patch", portsrc_sk_patch, sizeof(portsrc_sk_patch) },
    { "embed/spaghettikart/patches/libultraship.patch", portsrc_sk_lus_patch, sizeof(portsrc_sk_lus_patch) },
    { "embed/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

#define PORTSRC_N(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const PortSrc portsrcs[] = {
    { "sm64", "embed/sm64/nso-build.sh", portsrc_sm64, PORTSRC_N(portsrc_sm64) },
    { "starship", "embed/starship/nso-build.sh", portsrc_starship, PORTSRC_N(portsrc_starship) },
    { "spaghettikart", "embed/spaghettikart/nso-build.sh", portsrc_spaghettikart, PORTSRC_N(portsrc_spaghettikart) },
};

/* The sources of the build port with this PortAsset id, or NULL. */
static const PortSrc *PortSrc_For(const char *id)
{
    for (int i = 0; id && i < PORTSRC_N(portsrcs); i++)
        if (strcmp(portsrcs[i].id, id) == 0) return &portsrcs[i];
    return NULL;
}

#endif /* NSO_PORTSRC_H */
