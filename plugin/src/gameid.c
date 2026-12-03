#include <pspkernel.h>
#include <pspinit.h>
#include <string.h>

#include "ark.h"
#include "gameid.h"
#include "log.h"

Runlevel runlevel_get(void)
{
    /* Same apitype classification ARK-4 and ARK-5 use for PLUGINS.TXT runlevels
     * (reference/ARK-4/core/systemctrl/src/plugin.c). */
    int apitype = sceKernelInitApitype();

    if (apitype >= 0x200)
        return RUNLEVEL_VSH;
    if (apitype == 0x144 || apitype == 0x155)
        return RUNLEVEL_POPS;
    if (apitype == 0x141 || apitype == 0x152)
        return RUNLEVEL_HOMEBREW;
    return RUNLEVEL_GAME;
}

const char *runlevel_name(Runlevel rl)
{
    switch (rl) {
    case RUNLEVEL_VSH:      return "VSH";
    case RUNLEVEL_GAME:     return "GAME";
    case RUNLEVEL_HOMEBREW: return "HOMEBREW";
    case RUNLEVEL_POPS:     return "POPS";
    default:                return "UNKNOWN";
    }
}

/* Read a string param from the running title's PARAM.SFO. */
static int init_param(const char *name, char *out, int size)
{
    char buf[64];
    u32 len = sizeof(buf);
    memset(buf, 0, sizeof(buf));
    if (sctrlGetInitPARAM(name, NULL, &len, buf) < 0)
        return -1;
    buf[sizeof(buf) - 1] = '\0';
    rm_strlcpy(out, buf, size);
    return 0;
}

/*
 * Kernel game-info block. ARK-4 fills offset 0x44 with the disc ID for UMD,
 * ISO and POPS titles before plugins start (core/systemctrl/src/gameinfo.c).
 * Reading it needs no UMD access. SysMemForKernel_EF29061C == sceKernelGetGameInfo.
 */
static int gameinfo_id(char out[RM_KEY_MAX])
{
    void *(*get_game_info)(void) =
        (void *)sctrlHENFindFunction("sceSystemMemoryManager", "SysMemForKernel", 0xEF29061C);
    if (!get_game_info)
        return -1;
    unsigned char *info = get_game_info();
    if (!info)
        return -1;
    char id[RM_GAMEID_LEN + 1];
    memcpy(id, info + 0x44, RM_GAMEID_LEN);
    id[RM_GAMEID_LEN] = '\0';
    if (!rm_is_gameid(id))
        return -1;
    rm_strlcpy(out, id, RM_KEY_MAX);
    return 0;
}

static int sfo_id(char out[RM_KEY_MAX])
{
    char id[16];
    if (init_param("DISC_ID", id, sizeof(id)) < 0 || !rm_is_gameid(id))
        return -1;
    id[RM_GAMEID_LEN] = '\0';
    rm_strlcpy(out, id, RM_KEY_MAX);
    return 0;
}

/* "ms0:/PSP/GAME/FOO/EBOOT.PBP" -> "PSP/GAME/FOO" */
static int path_key(char out[RM_KEY_MAX])
{
    const char *file = sceKernelInitFileName();
    if (!file)
        return -1;
    const char *colon = strchr(file, ':');
    rm_strlcpy(out, colon ? colon + 1 : file, RM_KEY_MAX);

    char *slash = strrchr(out, '/');
    if (slash)
        *slash = '\0';
    rm_key_normalize(out);
    return out[0] ? 0 : -1;
}

int title_key_get(Runlevel rl, char key[RM_KEY_MAX])
{
    key[0] = '\0';

    switch (rl) {
    case RUNLEVEL_GAME:
        if (gameinfo_id(key) == 0 || sfo_id(key) == 0)
            return 0;
        return -1;

    case RUNLEVEL_POPS:
        if (sfo_id(key) == 0 || gameinfo_id(key) == 0)
            return 0;
        return -1;

    case RUNLEVEL_HOMEBREW: {
        /* PSN titles ("EG") have unique IDs. Homebrew ("MG") frequently ships
         * with pspsdk's default UCJS10041, so key those by folder instead. */
        char category[8] = "";
        init_param("CATEGORY", category, sizeof(category));
        log_printf("SFO category: %s", category[0] ? category : "<none>");
        if (rm_strieq(category, "EG") && sfo_id(key) == 0)
            return 0;
        return path_key(key);
    }

    default:
        return -1;
    }
}
