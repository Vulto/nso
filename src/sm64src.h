/* sm64src.h - NSO's own Super Mario 64 module sources (embed/sm64 and embed/nsomod.h), built into the
 * nso binary. The PC Ports tab's A (portget.h, a "build" port) writes them to a staging folder and
 * builds them on the user's machine against sm64ex's official source, downloaded from its own project
 * at a pinned commit. Nothing of sm64ex (or of the game) is in here: only NSO's code. */
#ifndef NSO_SM64SRC_H
#define NSO_SM64SRC_H

#include <stddef.h>

typedef struct {
    const char *path;   /* relative to the staging folder */
    const unsigned char *data;
    size_t size;
} Sm64SrcFile;

static const unsigned char sm64src_makefile[] = {
#embed "../embed/sm64/Makefile"
};
static const unsigned char sm64src_mod[] = {
#embed "../embed/sm64/sm64mod.c"
};
static const unsigned char sm64src_glue[] = {
#embed "../embed/sm64/sm64glue.c"
};
static const unsigned char sm64src_reloc[] = {
#embed "../embed/sm64/reloc.h"
};
static const unsigned char sm64src_api[] = {
#embed "../embed/nsomod.h"
};

static const Sm64SrcFile sm64src_files[] = {
    { "embed/sm64/Makefile", sm64src_makefile, sizeof(sm64src_makefile) },
    { "embed/sm64/sm64mod.c", sm64src_mod, sizeof(sm64src_mod) },
    { "embed/sm64/sm64glue.c", sm64src_glue, sizeof(sm64src_glue) },
    { "embed/sm64/reloc.h", sm64src_reloc, sizeof(sm64src_reloc) },
    { "embed/nsomod.h", sm64src_api, sizeof(sm64src_api) },
};
static const int sm64src_count = (int)(sizeof(sm64src_files) / sizeof(sm64src_files[0]));

#endif /* NSO_SM64SRC_H */
