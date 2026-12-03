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
#define UMD_READY_TIMEOUT_US (30 * 1000 * 1000)   /* give up on a disc that never spins up */
#define UMD_WAIT_STEP_US     (1000 * 1000)
#define SCE_KERNEL_ERROR_WAIT_TIMEOUT 0x800201A8u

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

/* Spin up the drive and read the game on it. Slow (seconds): runs on its own thread. */
static int read_umd(Title *out)
{
    int r = sceUmdActivate(1, "disc0:");
    if (r < 0) {
        app_log("umd: activate failed (%08X)", (unsigned)r);
        return -1;
    }
    /* Spin-up time varies: 8 s was once too short right after a reinsertion. Wait in
     * steps, so an ejection ends the wait early. */
    unsigned int start = sceKernelGetSystemTimeLow();
    for (;;) {
        r = sceUmdWaitDriveStatWithTimer(PSP_UMD_READY, UMD_WAIT_STEP_US);
        if (r >= 0)
            break;
        unsigned int ms = (sceKernelGetSystemTimeLow() - start) / 1000;
        if ((unsigned)r != SCE_KERNEL_ERROR_WAIT_TIMEOUT) {
            app_log("umd: not ready (%08X) after %u ms", (unsigned)r, ms);
            return -1;
        }
        if (sceUmdCheckMedium() <= 0) {
            app_log("umd: ejected while spinning up");
            return -1;
        }
        if (ms >= UMD_READY_TIMEOUT_US / 1000) {
            app_log("umd: not ready after %u ms", ms);
            return -1;
        }
    }
    app_log("umd: ready after %u ms", (sceKernelGetSystemTimeLow() - start) / 1000);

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
 * is touched only by the main thread, in scan_umd_update, so it needs no lock.
 */
static struct {
    volatile int done;
    int          ok;
    Title        result;
} g_umd;

/* Main-thread state of the drive, kept between scan_umd_update calls. */
static struct {
    int          allowed;   /* ARK hasn't disabled the drive */
    int          seen;      /* the disc now in the drive was handled (read, or being read) */
    int          busy;      /* the reader thread is running */
    int          discard;   /* ...but its disc was ejected: ignore the result */
    int          active;    /* disc0: was activated by us */
    int          eject_pending; /* ejected while its row was open: handle once closed */
    unsigned int last_poll;
} g_drive;

#define UMD_POLL_US 500000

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
    g_drive.busy = 1;
    g_drive.active = 1;
    /* Lower priority than the UI (0x20), so drawing never waits on it. */
    SceUID th = sceKernelCreateThread("RemapperUmd", umd_thread, 0x30, 0x4000, PSP_THREAD_ATTR_USER, NULL);
    if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
        app_log("umd: can't start the reader thread (%08X), reading now", (unsigned)th);
        if (th >= 0) sceKernelDeleteThread(th);
        g_umd.ok = read_umd(&g_umd.result) == 0;
        g_umd.done = 1;
    }
}

static int cmp_title(const void *a, const void *b)
{
    return strcasecmp(((const Title *)a)->name, ((const Title *)b)->name);
}

static void remove_row0(TitleList *l)
{
    memmove(&l->items[0], &l->items[1], (l->count - 1) * sizeof(Title));
    l->count--;
}

/* The read finished: its game goes in row 0, or the placeholder goes away. */
static void merge_umd(TitleList *l)
{
    if (!g_umd.ok) {
        remove_row0(l);
        return;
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
}

/* The disc was ejected: drop its row 0, or send an ISO of it back to its sorted place. */
static void unpin_umd(TitleList *l)
{
    Title *t = &l->items[0];
    if (t->pending || strcmp(t->path, "disc0:") == 0) {
        remove_row0(l);
        return;
    }
    Title iso = *t;
    iso.in_drive = 0;
    int pos = 1;                                    /* rows 1.. are sorted */
    while (pos < l->count && cmp_title(&l->items[pos], &iso) <= 0)
        pos++;
    memmove(&l->items[0], &l->items[1], (pos - 1) * sizeof(Title));
    l->items[pos - 1] = iso;
}

static void umd_deactivate(void)
{
    if (!g_drive.active) return;
    int r = sceUmdDeactivate(1, "disc0:");
    if (r < 0) app_log("umd: deactivate failed (%08X)", (unsigned)r);
    g_drive.active = 0;
}

int scan_umd_update(TitleList *l, int row0_open)
{
    int changed = 0;

    if (g_drive.busy && g_umd.done) {
        BARRIER();
        g_drive.busy = 0;
        if (g_drive.discard) {
            g_drive.discard = 0;
            umd_deactivate();
        } else if (l->count && l->items[0].pending) {
            merge_umd(l);
            changed = 1;
        }
    }

    if (!g_drive.allowed)
        return changed;
    unsigned int now = sceKernelGetSystemTimeLow();
    if (now - g_drive.last_poll < UMD_POLL_US)
        return changed;
    g_drive.last_poll = now;

    /* Only reports the drive's state: never spins it up. */
    int present = sceUmdCheckMedium() > 0;
    int pinned = l->count && l->items[0].in_drive;
    if (g_drive.seen && (!present || g_drive.eject_pending)) {
        /* Its picker or editor is open: removing the row would hand them another game.
         * Remembered, in case another disc goes in before it's closed. */
        if (pinned && row0_open) {
            g_drive.eject_pending = 1;
            return changed;
        }
        app_log("umd: disc ejected");
        g_drive.eject_pending = 0;
        g_drive.seen = 0;
        if (g_drive.busy) g_drive.discard = 1;
        else umd_deactivate();
        if (pinned) {
            unpin_umd(l);
            changed = 1;
        }
    } else if (present && !g_drive.seen && !g_drive.busy) {
        app_log("umd: disc inserted");
        g_drive.seen = 1;
        start_umd_read(l);
        changed = 1;
    }
    return changed;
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

    /* The drive is then watched by scan_umd_update; this first look shows the
     * placeholder before the list is drawn. */
    memset(&g_drive, 0, sizeof(g_drive));
    g_drive.allowed = !umd_disabled_by_ark();
    if (!g_drive.allowed) {
        app_log("umd: drive disabled in ARK settings, not touched");
        return;
    }
    if (sceUmdCheckMedium() > 0) {
        app_log("umd: disc in the drive");
        g_drive.seen = 1;
        start_umd_read(list);
    } else {
        app_log("umd: no disc");
    }
    g_drive.last_poll = sceKernelGetSystemTimeLow();
}

void scan_free(TitleList *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}
