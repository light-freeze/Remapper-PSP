#include <pspiofilemgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "iso.h"
#include "scan.h"
#include "sfo.h"

#define MAX_DEPTH 3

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
}

void scan_free(TitleList *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}
