#include <pspiofilemgr.h>
#include <pspthreadman.h>
#include <pspumd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ark_user.h"
#include "iso.h"
#include "scan.h"
#include "sfo.h"
#include "sound.h"

#define MAX_DEPTH 3
#define UMD_READY_TIMEOUT_US (8 * 1000 * 1000)

const char *title_type_name(TitleType t)
{
    switch (t) {
    case TITLE_PSP: return "PSP";
    case TITLE_PSN: return "PSN";
    case TITLE_PS1: return "PS1";
    default:        return "Homebrew";
    }
}

static Title *add(TitleList *l)
{
    if (l->count == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        Title *n = realloc(l->items, cap * sizeof(Title));
        if (!n) return NULL;
        l->items = n;
        l->cap = cap;
    }
    Title *t = &l->items[l->count++];
    memset(t, 0, sizeof(*t));
    return t;
}

static int has_ext(const char *name, const char *ext)
{
    int n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

static int is_dir(const SceIoDirent *d)
{
    return FIO_S_ISDIR(d->d_stat.st_mode);
}

/* Basename without extension, used when an image has no TITLE. */
static void stem(const char *path, char *out, int size)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
    rm_strlcpy(out, b, size);
    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
}

static void scan_iso_dir(TitleList *l, const char *dir, int depth, ScanProgress progress)
{
    SceUID d = sceIoDopen(dir);
    if (d < 0) return;

    SceIoDirent ent;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        char path[320];
        if (ent.d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent.d_name);

        if (is_dir(&ent)) {
            if (depth < MAX_DEPTH && strcasecmp(ent.d_name, "VIDEO") != 0)
                scan_iso_dir(l, path, depth + 1, progress);
        } else if (has_ext(ent.d_name, ".iso") || has_ext(ent.d_name, ".cso") || has_ext(ent.d_name, ".zso")) {
            if (progress) progress(path, l->count);
            char id[16];
            SfoInfo sfo;
            if (iso_read_info(path, id, &sfo) == 0) {
                Title *t = add(l);
                if (!t) break;
                rm_strlcpy(t->key, id, sizeof(t->key));
                rm_strlcpy(t->path, path, sizeof(t->path));
                if (sfo.title[0]) rm_strlcpy(t->name, sfo.title, sizeof(t->name));
                else stem(path, t->name, sizeof(t->name));
                t->type = TITLE_PSP;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

static int read_pbp_sfo(const char *path, SfoInfo *sfo)
{
    memset(sfo, 0, sizeof(*sfo));
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;

    unsigned char hdr[40];
    int ok = -1;
    if (sceIoRead(fd, hdr, sizeof(hdr)) == sizeof(hdr) && memcmp(hdr, "\0PBP", 4) == 0) {
        unsigned int off = hdr[8] | hdr[9] << 8 | hdr[10] << 16 | (unsigned int)hdr[11] << 24;
        unsigned int end = hdr[12] | hdr[13] << 8 | hdr[14] << 16 | (unsigned int)hdr[15] << 24;
        unsigned int len = end > off ? end - off : 0;
        if (len > 0 && len <= 64 * 1024) {
            unsigned char *buf = malloc(len);
            if (buf) {
                sceIoLseek32(fd, off, PSP_SEEK_SET);
                if (sceIoRead(fd, buf, len) == (int)len)
                    ok = sfo_parse(buf, len, sfo);
                free(buf);
            }
        }
    }
    sceIoClose(fd);
    return ok;
}

/* "ms0:/PSP/GAME/FOO" -> "PSP/GAME/FOO" (normalized), matching the plugin. */
static void path_key(const char *dir, char *key, int size)
{
    const char *colon = strchr(dir, ':');
    rm_strlcpy(key, colon ? colon + 1 : dir, size);
    rm_key_normalize(key);
}

static void add_pbp(TitleList *l, const char *dir, const char *eboot)
{
    SfoInfo sfo;
    if (read_pbp_sfo(eboot, &sfo) < 0)
        return;

    /* Skip game updates and save-data-only folders. */
    if (strcmp(sfo.category, "PG") == 0 || strcmp(sfo.category, "MS") == 0)
        return;

    Title *t = add(l);
    if (!t) return;
    rm_strlcpy(t->path, eboot, sizeof(t->path));
    if (sfo.title[0]) rm_strlcpy(t->name, sfo.title, sizeof(t->name));
    else {
        const char *b = strrchr(dir, '/');
        rm_strlcpy(t->name, b ? b + 1 : dir, sizeof(t->name));
    }

    /* Must match plugin/src/gameid.c: PSN and PS1 use the disc ID,
     * homebrew uses its folder (many share the ID UCJS10041). */
    int id_ok = rm_is_gameid(sfo.disc_id);
    if (strcmp(sfo.category, "ME") == 0 && id_ok) {
        t->type = TITLE_PS1;
    } else if (strcmp(sfo.category, "EG") == 0 && id_ok) {
        t->type = TITLE_PSN;
    } else {
        t->type = TITLE_HOMEBREW;
        path_key(dir, t->key, sizeof(t->key));
        return;
    }
    memcpy(t->key, sfo.disc_id, 9);
    t->key[9] = '\0';
    rm_key_normalize(t->key);
}

static void scan_game_dir(TitleList *l, const char *dir, int depth, const char *self_dir, ScanProgress progress)
{
    SceUID d = sceIoDopen(dir);
    if (d < 0) return;

    SceIoDirent ent;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        char path[320], eboot[340];
        if (ent.d_name[0] == '.' || !is_dir(&ent)) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, ent.d_name);
        snprintf(eboot, sizeof(eboot), "%s/EBOOT.PBP", path);
        if (self_dir && strcasecmp(path, self_dir) == 0) {
            memset(&ent, 0, sizeof(ent));
            continue;
        }

        SceIoStat st;
        if (sceIoGetstat(eboot, &st) >= 0) {
            if (progress) progress(eboot, l->count);
            add_pbp(l, path, eboot);
        } else if (depth < 1) {
            scan_game_dir(l, path, depth + 1, self_dir, progress); /* category folders */
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

/* ---- UMD drive ----------------------------------------------------------- */

/*
 * "Disable UMD Drive" in ARK's settings, as it applies to homebrew right now.
 * Readable on ARK-4 only. On ARK-5 (different struct size) nothing is copied and
 * this returns 0: there, sceUmdCheckMedium is the guard. Both ARKs disable the
 * drive the same way (Compat/PSP syspatch.c disableUMD): CheckMedium is patched
 * to report no disc and the drive is cut off at the GPIO, so it's never activated.
 */
static int umd_disabled_by_ark(void)
{
    ArkSEConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    sctrlSEGetConfigEx(&cfg, sizeof(cfg));
    if (!cfg.magic) {
        app_log("umd: ARK settings not readable (ARK-5?), relying on sceUmdCheckMedium");
        return 0;
    }
    return cfg.noumd != 0;
}

/* The disc ID the way ARK reads it for a UMD (core/systemctrl/src/gameinfo.c):
 * "ULUS-10013" at the start of UMD_DATA.BIN, without the dash. */
static int umd_data_id(char id[16])
{
    char raw[10];
    SceUID fd = sceIoOpen("disc0:/UMD_DATA.BIN", PSP_O_RDONLY, 0);
    if (fd < 0) return -1;
    int n = sceIoRead(fd, raw, sizeof(raw));
    sceIoClose(fd);
    if (n != (int)sizeof(raw) || raw[4] != '-') return -1;
    memcpy(id, raw, 4);
    memcpy(id + 4, raw + 5, 5);
    id[9] = '\0';
    return rm_is_gameid(id) ? 0 : -1;
}

static int umd_sfo(SfoInfo *sfo)
{
    memset(sfo, 0, sizeof(*sfo));
    SceUID fd = sceIoOpen("disc0:/PSP_GAME/PARAM.SFO", PSP_O_RDONLY, 0);
    if (fd < 0) return -1;
    int ok = -1;
    int len = sceIoLseek32(fd, 0, PSP_SEEK_END);
    if (len > 0 && len <= 64 * 1024 && sceIoLseek32(fd, 0, PSP_SEEK_SET) == 0) {
        unsigned char *buf = malloc(len);
        if (buf) {
            if (sceIoRead(fd, buf, len) == len)
                ok = sfo_parse(buf, len, sfo);
            free(buf);
        }
    }
    sceIoClose(fd);
    return ok;
}

/*
 * Is there a disc worth reading? Quick, never spins the drive: false if ARK has
 * the drive disabled or sceUmdCheckMedium reports no disc (always the case on a
 * PSP Go, where it reports none or isn't linked at all).
 */
static int umd_has_disc(void)
{
    if (umd_disabled_by_ark()) {
        app_log("umd: drive disabled in ARK settings, not touched");
        return 0;
    }
    int medium = sceUmdCheckMedium();
    if (medium <= 0) {
        app_log("umd: no disc (%08X)", (unsigned)medium);
        return 0;
    }
    return 1;
}

/* Spin up the drive and read the game on it. Slow (seconds): runs on its own thread. */
static int read_umd(Title *out)
{
    int r = sceUmdActivate(1, "disc0:");
    if (r < 0) {
        app_log("umd: activate failed (%08X)", (unsigned)r);
        return -1;
    }
    r = sceUmdWaitDriveStatWithTimer(PSP_UMD_READY, UMD_READY_TIMEOUT_US);
    if (r < 0) {
        app_log("umd: not ready (%08X)", (unsigned)r);
        return -1;
    }

    char id[16];
    SfoInfo sfo;
    int have_sfo = umd_sfo(&sfo) == 0;
    if (umd_data_id(id) < 0) {
        if (!have_sfo || !rm_is_gameid(sfo.disc_id)) {
            app_log("umd: no game ID (not a PSP game disc?)");
            return -1;
        }
        memcpy(id, sfo.disc_id, 9);
        id[9] = '\0';
    }
    if (have_sfo && sfo.category[0] && strcmp(sfo.category, "UG") != 0) {
        app_log("umd: %s has category '%s', skipped", id, sfo.category);
        return -1;
    }

    memset(out, 0, sizeof(*out));
    rm_strlcpy(out->key, id, sizeof(out->key));
    rm_key_normalize(out->key);
    rm_strlcpy(out->path, "disc0:", sizeof(out->path));
    rm_strlcpy(out->name, have_sfo && sfo.title[0] ? sfo.title : out->key, sizeof(out->name));
    out->type = TITLE_PSP;
    out->in_drive = 1;
    app_log("umd: %s '%s'", out->key, out->name);
    return 0;
}

/*
 * The reader thread fills only g_umd.result/ok, then sets done. The list itself
 * is touched only by the main thread, in scan_umd_finish, so it needs no lock.
 */
static struct {
    volatile int done;
    int          ok;
    Title        result;
} g_umd;

#define BARRIER() __asm__ volatile("" ::: "memory")

static int umd_thread(SceSize args, void *argp)
{
    g_umd.ok = read_umd(&g_umd.result) == 0;
    BARRIER();
    g_umd.done = 1;
    return sceKernelExitDeleteThread(0);
}

/* Row 0 while the drive is read: tagged "UMD", can't be opened. */
static void add_umd_placeholder(TitleList *l)
{
    if (!add(l)) return;
    memmove(&l->items[1], &l->items[0], (l->count - 1) * sizeof(Title));
    Title *t = &l->items[0];
    memset(t, 0, sizeof(*t));
    rm_strlcpy(t->name, "Reading the UMD...", sizeof(t->name));
    t->type = TITLE_PSP;
    t->in_drive = 1;
    t->pending = 1;
}

static void start_umd_read(TitleList *l)
{
    memset(&g_umd, 0, sizeof(g_umd));
    add_umd_placeholder(l);
    if (l->count == 0 || !l->items[0].pending)
        return;
    /* Lower priority than the UI (0x20), so drawing never waits on it. */
    SceUID th = sceKernelCreateThread("RemapperUmd", umd_thread, 0x30, 0x4000, PSP_THREAD_ATTR_USER, NULL);
    if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
        app_log("umd: can't start the reader thread (%08X), reading now", (unsigned)th);
        if (th >= 0) sceKernelDeleteThread(th);
        g_umd.ok = read_umd(&g_umd.result) == 0;
        g_umd.done = 1;
    }
}

int scan_umd_finish(TitleList *l)
{
    if (l->count == 0 || !l->items[0].pending || !g_umd.done)
        return 0;
    BARRIER();

    if (!g_umd.ok) {
        memmove(&l->items[0], &l->items[1], (l->count - 1) * sizeof(Title));
        l->count--;
        return 1;
    }
    /* An ISO of the same disc has the same key, so the plugin can't tell them
     * apart: that row takes the UMD's place instead of a second one appearing. */
    int i;
    for (i = 1; i < l->count; i++)
        if (strcasecmp(l->items[i].key, g_umd.result.key) == 0)
            break;
    if (i < l->count) {
        l->items[0] = l->items[i];
        l->items[0].in_drive = 1;
        memmove(&l->items[i], &l->items[i + 1], (l->count - i - 1) * sizeof(Title));
        l->count--;
    } else {
        l->items[0] = g_umd.result;
    }
    return 1;
}

static int cmp_title(const void *a, const void *b)
{
    return strcasecmp(((const Title *)a)->name, ((const Title *)b)->name);
}

void scan_titles(TitleList *list, const char *self_dir, ScanProgress progress)
{
    static const char *devs[] = { "ms0:", "ef0:" };
    char dir[64];

    memset(list, 0, sizeof(*list));
    for (int i = 0; i < 2; i++) {
        snprintf(dir, sizeof(dir), "%s/ISO", devs[i]);
        scan_iso_dir(list, dir, 0, progress);
        snprintf(dir, sizeof(dir), "%s/PSP/GAME", devs[i]);
        scan_game_dir(list, dir, 0, self_dir, progress);
    }
    if (list->count > 1)
        qsort(list->items, list->count, sizeof(Title), cmp_title);

    if (umd_has_disc())
        start_umd_read(list);
}

void scan_free(TitleList *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}
