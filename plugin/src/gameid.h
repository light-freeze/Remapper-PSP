#ifndef REMAPPER_GAMEID_H
#define REMAPPER_GAMEID_H

#include "../../common/remap.h"

typedef enum {
    RUNLEVEL_UNKNOWN = 0,
    RUNLEVEL_VSH,       /* XMB */
    RUNLEVEL_GAME,      /* UMD / ISO */
    RUNLEVEL_HOMEBREW,  /* EBOOT.PBP from memory stick: homebrew and PSN titles */
    RUNLEVEL_POPS,      /* PS1 classics */
} Runlevel;

Runlevel    runlevel_get(void);
const char *runlevel_name(Runlevel rl);

/*
 * Compute the title key for the running application (see common/remap.h).
 * Returns 0 on success, < 0 if the title can't be identified.
 */
int title_key_get(Runlevel rl, char key[RM_KEY_MAX]);

#endif
