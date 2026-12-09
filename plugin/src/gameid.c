#include <pspkernel.h>
#include <pspinit.h>
#include <pspiofilemgr.h>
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

/* Raw bytes for the log: printable ASCII as is, anything else as \xNN. */
static const char *show_raw(const void *data, int n, char *out, int size)
{
    static const char hex[] = "0123456789ABCDEF";
    const unsigned char *b = data;
    int w = 0;
    for (int i = 0; i < n && w + 5 <= size; i++) {
        if (b[i] >= 0x20 && b[i] < 0x7F && b[i] != '\\') {
            out[w++] = (char)b[i];
        } else {
            out[w++] = '\\';
            out[w++] = 'x';
            out[w++] = hex[b[i] >> 4];
            out[w++] = hex[b[i] & 15];
        }
    }
    out[w] = '\0';
    return out;
}

/*
 * Kernel game-info block. ARK fills offset 0x44 with the disc ID for ISO and
 * POPS titles before plugins start (core/systemctrl/src/gameinfo.c).
 * Reading it needs no UMD access. SysMemForKernel_EF29061C == sceKernelGetGameInfo.
 * Each ID source logs why it failed, so a user's log.txt shows what went wrong.
 */
static int gameinfo_id(char out[RM_KEY_MAX])
{
    void *(*get_game_info)(void) =
        (void *)sctrlHENFindFunction("sceSystemMemoryManager", "SysMemForKernel", 0xEF29061C);
    if (!get_game_info) {
        log_printf("ID from game info: function not found");
        return -1;
    }
    unsigned char *info = get_game_info();
    if (!info) {
        log_printf("ID from game info: none");
        return -1;
    }
    char id[RM_GAMEID_LEN + 1];
    memcpy(id, info + 0x44, RM_GAMEID_LEN);
    id[RM_GAMEID_LEN] = '\0';
    if (!rm_is_gameid(id)) {
        char shown[RM_GAMEID_LEN * 4 + 1];
        log_printf("ID from game info: invalid \"%s\"", show_raw(info + 0x44, RM_GAMEID_LEN, shown, sizeof(shown)));
        return -1;
    }
    rm_strlcpy(out, id, RM_KEY_MAX);
    return 0;
}

static int sfo_id(char out[RM_KEY_MAX])
{
    char buf[64];
    u32 len = sizeof(buf);
    memset(buf, 0, sizeof(buf));
    int res = sctrlGetInitPARAM("DISC_ID", NULL, &len, buf);
    if (res < 0) {
        log_printf("ID from PARAM.SFO: error 0x%08X", res);
        return -1;
    }
    if (!rm_is_gameid(buf)) {
        char shown[16 * 4 + 1];
        int n = len < 16 ? (int)len : 16;
        log_printf("ID from PARAM.SFO: invalid \"%s\"", show_raw(buf, n, shown, sizeof(shown)));
        return -1;
    }
    buf[RM_GAMEID_LEN] = '\0';
    rm_strlcpy(out, buf, RM_KEY_MAX);
    return 0;
}

/* "ULUS-10013" at the start of UMD_DATA.BIN, without the dash: how ARK reads a
 * UMD's ID, and the same as app/src/scan.c. ISOs contain the file too. */
static int umd_data_id(char out[RM_KEY_MAX])
{
    char raw[10];
    SceUID fd = sceIoOpen("disc0:/UMD_DATA.BIN", PSP_O_RDONLY, 0);
    if (fd < 0) {
        log_printf("ID from UMD_DATA.BIN: open error 0x%08X", fd);
        return -1;
    }
    int n = sceIoRead(fd, raw, sizeof(raw));
    sceIoClose(fd);
    if (n < 0) {
        log_printf("ID from UMD_DATA.BIN: read error 0x%08X", n);
        return -1;
    }

    char id[RM_GAMEID_LEN + 1];
    if (n == (int)sizeof(raw) && raw[4] == '-') {
        memcpy(id, raw, 4);
        memcpy(id + 4, raw + 5, 5);
        id[RM_GAMEID_LEN] = '\0';
        if (rm_is_gameid(id)) {
            rm_strlcpy(out, id, RM_KEY_MAX);
            log_printf("ID from UMD_DATA.BIN: %s", id);
            return 0;
        }
    }
    char shown[sizeof(raw) * 4 + 1];
    log_printf("ID from UMD_DATA.BIN: invalid \"%s\"", show_raw(raw, n, shown, sizeof(shown)));
    return -1;
}

/*
 * DISC_ID from PSP_GAME/PARAM.SFO inside the ISO, read through ARK's ISO driver.
 * On ARK-5 plugins start before disc0: is mounted, so the reads above fail there;
 * the driver itself works (ARK reads the game-info ID with it even earlier). It
 * also handles CSO/ZSO. Same fallback as app/src/iso.c, so the keys match.
 */
#define ISO_SECTOR 2048
typedef int (*IsoReadFn)(u32 offset, void *ptr, u32 len);

static u32 rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 rd16(const unsigned char *p) { return p[0] | p[1] << 8; }

static int iso_dir_find(IsoReadFn rd, u32 lba, u32 size, const char *name, u32 *out_lba, u32 *out_size)
{
    static unsigned char sec[ISO_SECTOR]; /* only used at load, keeps the stack small */
    int nlen = (int)strlen(name);
    for (u32 pos = 0; pos < size && pos < 16 * ISO_SECTOR; pos += ISO_SECTOR) {
        if (rd((lba + pos / ISO_SECTOR) * ISO_SECTOR, sec, ISO_SECTOR) != ISO_SECTOR)
            return -1;
        for (int i = 0; i < ISO_SECTOR;) {
            int rlen = sec[i];
            if (rlen < 34 || i + rlen > ISO_SECTOR)
                break; /* 0: rest of the sector is padding */
            int flen = sec[i + 32];
            const char *fname = (const char *)sec + i + 33;
            int cmp = flen;
            for (int k = 0; k < flen; k++)
                if (fname[k] == ';') { cmp = k; break; }
            if (cmp == nlen && strncmp(fname, name, nlen) == 0) {
                *out_lba = rd32(sec + i + 2);
                *out_size = rd32(sec + i + 10);
                return 0;
            }
            i += rlen;
        }
    }
    return -1;
}

static int iso_sfo_id(char out[RM_KEY_MAX])
{
    IsoReadFn rd = (IsoReadFn)sctrlHENFindFunction("PRO_Inferno_Driver", "inferno_driver", 0xB573209C);
    if (!rd) {
        log_printf("ID from ISO PARAM.SFO: ISO driver not found");
        return -1;
    }

    unsigned char root[34];
    u32 dlba, dsize, slba, ssize;
    if (rd(16 * ISO_SECTOR + 156, root, sizeof(root)) != (int)sizeof(root) ||
        iso_dir_find(rd, rd32(root + 2), rd32(root + 10), "PSP_GAME", &dlba, &dsize) < 0 ||
        iso_dir_find(rd, dlba, dsize, "PARAM.SFO", &slba, &ssize) < 0) {
        log_printf("ID from ISO PARAM.SFO: file not found");
        return -1;
    }

    /* PSF header: magic, version, key table, data table, entry count; 16-byte entries follow. */
    u32 base = slba * ISO_SECTOR;
    unsigned char hdr[20];
    if (rd(base, hdr, sizeof(hdr)) != (int)sizeof(hdr) || memcmp(hdr, "\0PSF", 4) != 0) {
        log_printf("ID from ISO PARAM.SFO: not an SFO");
        return -1;
    }
    u32 keys = rd32(hdr + 8), data = rd32(hdr + 12), count = rd32(hdr + 16);
    for (u32 e = 0; e < count && e < 64; e++) {
        unsigned char ent[16];
        char key[8];
        if (rd(base + 20 + e * 16, ent, sizeof(ent)) != (int)sizeof(ent) ||
            rd(base + keys + rd16(ent), key, sizeof(key)) != (int)sizeof(key))
            break;
        if (memcmp(key, "DISC_ID", 8) != 0)
            continue;
        char id[16];
        u32 len = rd32(ent + 4);
        if (len > sizeof(id) - 1)
            len = sizeof(id) - 1;
        memset(id, 0, sizeof(id));
        if (rd(base + data + rd32(ent + 12), id, len) != (int)len)
            break;
        if (!rm_is_gameid(id)) {
            char shown[sizeof(id) * 4 + 1];
            log_printf("ID from ISO PARAM.SFO: invalid \"%s\"", show_raw(id, (int)len, shown, sizeof(shown)));
            return -1;
        }
        id[RM_GAMEID_LEN] = '\0';
        rm_strlcpy(out, id, RM_KEY_MAX);
        log_printf("ID from ISO PARAM.SFO: %s", id);
        return 0;
    }
    log_printf("ID from ISO PARAM.SFO: no DISC_ID");
    return -1;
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
        if (gameinfo_id(key) == 0 || sfo_id(key) == 0 || iso_sfo_id(key) == 0 || umd_data_id(key) == 0)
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
