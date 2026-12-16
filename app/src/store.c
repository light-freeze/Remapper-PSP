#include <pspiofilemgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "store.h"

#define MAX_FILE (256 * 1024)
#define CFG_TMP_MAX  (RM_PATH_MAX + 8)

/* ---- file helpers ------------------------------------------------------ */

static char *read_file(const char *path, int *len)
{
    *len = 0;
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return NULL;
    int size = sceIoLseek32(fd, 0, PSP_SEEK_END);
    sceIoLseek32(fd, 0, PSP_SEEK_SET);
    if (size < 0 || size > MAX_FILE) {
        sceIoClose(fd);
        return NULL;
    }
    char *buf = malloc(size + 1);
    if (!buf) {
        sceIoClose(fd);
        return NULL;
    }
    int n = sceIoRead(fd, buf, size);
    sceIoClose(fd);
    if (n < 0) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

static int g_last_error;

int store_last_error(void)
{
    return g_last_error;
}

/* sceIoMkdir without a trailing slash (the FAT driver may reject one). */
static void mkdir_one(const char *path)
{
    char buf[CFG_TMP_MAX];
    int n = (int)strlen(path);
    if (n >= (int)sizeof(buf)) return;
    memcpy(buf, path, n + 1);
    while (n > 0 && buf[n - 1] == '/') buf[--n] = '\0';
    if (n > 0 && buf[n - 1] != ':') sceIoMkdir(buf, 0777);
}

/* Create every directory leading up to the file `path`. */
static void mkdir_parents(const char *path)
{
    char buf[CFG_TMP_MAX];
    int n = (int)strlen(path);
    if (n >= (int)sizeof(buf)) return;
    memcpy(buf, path, n + 1);
    char *start = strchr(buf, ':');
    for (char *p = start ? start + 2 : buf; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir_one(buf);
        *p = '/';
    }
}

static int write_direct(const char *path, const char *data, int len)
{
    SceUID fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        g_last_error = fd;
        return -1;
    }
    int n = sceIoWrite(fd, data, len);
    sceIoClose(fd);
    if (n != len) {
        g_last_error = n < 0 ? n : 0x7FFF0000 | (n & 0xFFFF); /* short write: card full? */
        return -1;
    }
    return 0;
}

/* Write a temp file first so a failed write (full card, pulled card) never
 * destroys the existing config, then swap it into place. */
static int write_file(const char *path, const char *data, int len)
{
    char tmp[CFG_TMP_MAX];
    g_last_error = 0;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (write_direct(tmp, data, len) < 0) {
        /* The folder may be missing (new game folder, or mkdir failed at startup). */
        mkdir_parents(path);
        if (write_direct(tmp, data, len) < 0) {
            sceIoRemove(tmp);
            /* Last resort: some drivers dislike the ".txt.tmp" name. */
            return write_direct(path, data, len);
        }
    }
    sceIoRemove(path);
    if (sceIoRename(tmp, path) >= 0)
        return 0;
    /* Some drivers want the destination as a bare file name. */
    const char *base = strrchr(path, '/');
    if (base && sceIoRename(tmp, base + 1) >= 0)
        return 0;
    /* Rename unsupported: the data is verified writable, write in place. */
    int r = write_direct(path, data, len);
    sceIoRemove(tmp);
    return r;
}

static int file_exists(const char *path)
{
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0 && !FIO_S_ISDIR(st.st_mode);
}

static int contains_nocase(const char *hay, const char *needle)
{
    int n = strlen(needle);
    for (; *hay; hay++)
        if (strncasecmp(hay, needle, n) == 0) return 1;
    return 0;
}

static int dir_exists(const char *path)
{
    SceUID d = sceIoDopen(path);
    if (d < 0) return 0;
    sceIoDclose(d);
    return 1;
}

/* <dir>profiles/<title folder>/ */
static void game_dir(const Store *s, const char *key, char *out, int size)
{
    char dir[RM_KEY_MAX];
    rm_key_dirname(key, dir, sizeof(dir));
    snprintf(out, size, "%s%s%s/", s->dir, RM_PROFILES_DIR, dir);
}

static void profile_path(const Store *s, const char *key, const char *name, char *out, int size)
{
    char dir[RM_KEY_MAX];
    rm_key_dirname(key, dir, sizeof(dir));
    snprintf(out, size, "%s%s%s/%s%s", s->dir, RM_PROFILES_DIR, dir, name, RM_PROFILE_EXT);
}

/* Profiles from before per-game folders: <dir>profiles/<name>.txt */
static void flat_path(const Store *s, const char *name, char *out, int size)
{
    snprintf(out, size, "%s%s%s%s", s->dir, RM_PROFILES_DIR, name, RM_PROFILE_EXT);
}

/* ---- names ------------------------------------------------------------- */

int store_sanitize_name(const char *in, char out[RM_NAME_MAX])
{
    int n = 0;
    while (*in == ' ') in++;
    for (; *in && n < RM_NAME_MAX - 1; in++) {
        unsigned char c = (unsigned char)*in;
        if (c < 0x20 || c >= 0x7F || strchr("\\/:*?\"<>|=#;", c))
            c = '_';
        out[n++] = (char)c;
    }
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '.')) n--;
    out[n] = '\0';
    return n > 0 ? 0 : -1;
}

/* ---- PLUGINS.TXT status ------------------------------------------------ */

static int plugin_status(const char *dev)
{
    char path[64];
    int len;
    snprintf(path, sizeof(path), "%s/SEPLUGINS/PLUGINS.TXT", dev);
    char *text = read_file(path, &len);
    if (!text) return PLUGIN_NOT_FOUND;

    int game = 0, pops = 0, listed = 0;
    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        /* "<runlevel>, <path>, <on|off>" */
        char *a = strchr(line, ','), *b = a ? strchr(a + 1, ',') : NULL;
        if (!a || !b) continue;
        *a = '\0'; *b = '\0';
        char *runlevel = line, *prx = a + 1, *state = b + 1;
        if (!contains_nocase(prx, "remapper.prx")) continue;
        listed = 1;
        while (*state == ' ' || *state == '\t') state++;
        int on = strncasecmp(state, "on", 2) == 0 || *state == '1' || strncasecmp(state, "true", 4) == 0 ||
                 strncasecmp(state, "enabled", 7) == 0;
        if (!on) continue;
        if (contains_nocase(runlevel, "game") || contains_nocase(runlevel, "all") || contains_nocase(runlevel, "always")) game = 1;
        if (contains_nocase(runlevel, "pops") || contains_nocase(runlevel, "ps1") || contains_nocase(runlevel, "psx") ||
            contains_nocase(runlevel, "all") || contains_nocase(runlevel, "always")) pops = 1;
    }
    free(text);
    if (game && pops) return PLUGIN_ENABLED;
    if (game) return PLUGIN_NO_POPS;
    return listed ? PLUGIN_DISABLED : PLUGIN_NOT_FOUND;
}

/* ---- assignments (titles.txt) ------------------------------------------ */

static int g_loading;

static void load_assignments(Store *s)
{
    char path[RM_PATH_MAX];
    int len;
    snprintf(path, sizeof(path), "%s%s", s->dir, RM_TITLES_FILE);
    char *text = read_file(path, &len);
    if (!text) return;

    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#' || line[0] == ';') continue;
        *eq = '\0';
        char key[RM_KEY_MAX], name[RM_NAME_MAX];
        rm_strlcpy(key, line, sizeof(key));
        rm_key_normalize(key);
        char *v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        rm_strlcpy(name, v, sizeof(name));
        int n = strlen(name);
        while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '\r' || name[n - 1] == '\t')) name[--n] = '\0';
        if (key[0] && name[0])
            store_set_assignment(s, key, name);
    }
    free(text);
}

static int save_assignments(const Store *s)
{
    int cap = 320 + s->assign_count * (RM_KEY_MAX + RM_NAME_MAX + 4);
    char *buf = malloc(cap);
    if (!buf) return -1;
    int n = snprintf(buf, cap,
                     "# Remapper: which remapping each title uses.\n"
                     "# <title ID or PSP/GAME/folder> = <name>\n"
                     "# The plugin loads profiles/<title folder>/<name>.txt, where the title folder\n"
                     "# is the key with '/' replaced by '_' (e.g. PSP_GAME_CAVESTORY).\n");
    for (int i = 0; i < s->assign_count; i++)
        n += snprintf(buf + n, cap - n, "%s = %s\n", s->assign[i].key, s->assign[i].profile);

    char path[RM_PATH_MAX];
    snprintf(path, sizeof(path), "%s%s", s->dir, RM_TITLES_FILE);
    int r = write_file(path, buf, n);
    free(buf);
    return r;
}

const char *store_get_assignment(const Store *s, const char *key)
{
    for (int i = 0; i < s->assign_count; i++)
        if (rm_strieq(s->assign[i].key, key)) return s->assign[i].profile;
    return NULL;
}

static int set_assignment_mem(Store *s, const char *key, const char *profile)
{
    for (int i = 0; i < s->assign_count; i++) {
        if (!rm_strieq(s->assign[i].key, key)) continue;
        if (!profile || !profile[0]) {
            s->assign[i] = s->assign[--s->assign_count];
        } else {
            rm_strlcpy(s->assign[i].profile, profile, RM_NAME_MAX);
        }
        return 0;
    }
    if (!profile || !profile[0]) return 0;
    if (s->assign_count == s->assign_cap) {
        int cap = s->assign_cap ? s->assign_cap * 2 : 32;
        Assignment *n = realloc(s->assign, cap * sizeof(Assignment));
        if (!n) return -1;
        s->assign = n;
        s->assign_cap = cap;
    }
    Assignment *a = &s->assign[s->assign_count++];
    rm_strlcpy(a->key, key, RM_KEY_MAX);
    rm_strlcpy(a->profile, profile, RM_NAME_MAX);
    return 0;
}

int store_set_assignment(Store *s, const char *key, const char *profile)
{
    if (set_assignment_mem(s, key, profile) < 0) return -1;
    return g_loading ? 0 : save_assignments(s);
}

/* ---- one game's profiles ----------------------------------------------- */

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

void store_load_game(Store *s, const char *key)
{
    rm_strlcpy(s->game_key, key, sizeof(s->game_key));
    s->profile_count = 0;

    char path[RM_PATH_MAX];
    game_dir(s, key, path, sizeof(path));
    SceUID d = sceIoDopen(path);
    if (d < 0) return;

    SceIoDirent ent;
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        int n = strlen(ent.d_name), e = strlen(RM_PROFILE_EXT);
        if (!FIO_S_ISDIR(ent.d_stat.st_mode) && n > e && n - e < RM_NAME_MAX &&
            strcasecmp(ent.d_name + n - e, RM_PROFILE_EXT) == 0) {
            if (s->profile_count == s->profile_cap) {
                int cap = s->profile_cap ? s->profile_cap * 2 : 16;
                void *p = realloc(s->profiles, cap * RM_NAME_MAX);
                if (!p) break;
                s->profiles = p;
                s->profile_cap = cap;
            }
            memcpy(s->profiles[s->profile_count], ent.d_name, n - e);
            s->profiles[s->profile_count][n - e] = '\0';
            s->profile_count++;
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
    qsort(s->profiles, s->profile_count, RM_NAME_MAX, cmp_name);
}

int store_profile_exists(const Store *s, const char *name)
{
    for (int i = 0; i < s->profile_count; i++)
        if (rm_strieq(s->profiles[i], name)) return 1;
    return 0;
}

int store_load_profile(const Store *s, const char *name, RmProfile *p)
{
    char path[RM_PATH_MAX];
    int len;
    profile_path(s, s->game_key, name, path, sizeof(path));
    char *text = read_file(path, &len);
    if (!text) {
        rm_profile_default(p);
        return -1;
    }
    rm_profile_parse(p, text, len);
    free(text);
    return 0;
}

static int format_profile(const RmProfile *p, char *buf, int size)
{
    char from[32], to[96];
    int n = snprintf(buf, size,
                     "# Remapper profile. Edit with the Remapper app or by hand.\n"
                     "# <button> = <button(s) the game sees> | None\n"
                     "# Buttons not listed keep their normal function.\n"
                     "# Buttons: Up Down Left Right Triangle Circle Cross Square L R Start Select\n"
                     "# Both at once: <button> = <first> + <second>\n"
                     "# Chord: <button> = <first> > <then>  (second pressed ChordDelay ms after the first)\n"
                     "# Analog stick: StickUp StickDown StickLeft StickRight\n"
                     "#   as a source: pressed once pushed past StickThreshold (0..1)\n"
                     "#   as a target: pushes the stick fully that way\n"
                     "# Sources only: VolUp VolDown Note Screen\n");
    int stick_used = 0, chord_used = 0;
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        if ((p->target[i] | p->then[i]) & RM_STICK_DIRS) stick_used = 1;
        if (p->then[i]) chord_used = 1;
        if (p->target[i] == rm_buttons[i].mask && !p->then[i]) continue;
        if (rm_buttons[i].mask & RM_STICK_DIRS) stick_used = 1;
        rm_format_buttons(rm_buttons[i].mask, from, sizeof(from));
        rm_format_target(p->target[i] & RM_GAME_TARGETS, p->then[i], " > ", to, sizeof(to));
        n += snprintf(buf + n, size - n, "%s = %s\n", from, to);
    }
    if (stick_used || p->threshold != RM_THRESHOLD_DEFAULT) {
        char t[8];
        rm_format_threshold(p->threshold, t, sizeof(t));
        n += snprintf(buf + n, size - n, "StickThreshold = %s\n", t);
    }
    if (chord_used || p->chord_delay != RM_CHORD_DELAY_DEFAULT)
        n += snprintf(buf + n, size - n, "ChordDelay = %d\n", p->chord_delay);
    return n;
}

int store_save_profile(Store *s, const char *name, const RmProfile *p)
{
    char buf[2048], path[RM_PATH_MAX];
    int n = format_profile(p, buf, sizeof(buf));
    profile_path(s, s->game_key, name, path, sizeof(path));
    int r = write_file(path, buf, n);
    if (r == 0) store_load_game(s, s->game_key);
    return r;
}

int store_delete_profile(Store *s, const char *name)
{
    char path[RM_PATH_MAX];
    profile_path(s, s->game_key, name, path, sizeof(path));
    int r = sceIoRemove(path);
    if (r < 0) g_last_error = r;

    const char *cur = store_get_assignment(s, s->game_key);
    if (cur && rm_strieq(cur, name) && store_set_assignment(s, s->game_key, NULL) < 0)
        r = -1;
    store_load_game(s, s->game_key);
    return r < 0 ? -1 : 0;
}

int store_rename_profile(Store *s, const char *from, const char *to)
{
    char a[RM_PATH_MAX], b[RM_PATH_MAX];
    profile_path(s, s->game_key, from, a, sizeof(a));
    profile_path(s, s->game_key, to, b, sizeof(b));

    int r = sceIoRename(a, b);
    if (r < 0) {
        /* Fallback: copy, then remove the old file. */
        RmProfile p;
        if (store_load_profile(s, from, &p) < 0 || store_save_profile(s, to, &p) < 0)
            return -1;
        sceIoRemove(a);
    }
    const char *cur = store_get_assignment(s, s->game_key);
    if (cur && rm_strieq(cur, from) && store_set_assignment(s, s->game_key, to) < 0) {
        store_load_game(s, s->game_key);
        return -1;
    }
    store_load_game(s, s->game_key);
    return 0;
}

/* ---- per-title settings ------------------------------------------------ */

static void settings_path(const Store *s, char *out, int size)
{
    char dir[RM_KEY_MAX];
    rm_key_dirname(s->game_key, dir, sizeof(dir));
    snprintf(out, size, "%s%s%s/%s", s->dir, RM_PROFILES_DIR, dir, RM_SETTINGS_FILE);
}

void store_load_settings(const Store *s, RmSettings *out)
{
    char path[RM_PATH_MAX];
    int len;
    settings_path(s, path, sizeof(path));
    char *text = read_file(path, &len);
    if (!text) {
        rm_settings_default(out);
        return;
    }
    rm_settings_parse(out, text, len);
    free(text);
}

int store_save_settings(Store *s, const RmSettings *in)
{
    char buf[640], path[RM_PATH_MAX], button[64], hold[8];
    if (in->switch_button) rm_format_buttons(in->switch_button, button, sizeof(button));
    else rm_strlcpy(button, "None", sizeof(button));
    rm_format_hold(in->switch_hold, hold, sizeof(hold));
    int n = snprintf(buf, sizeof(buf),
                     "# Remapper: settings for this game. Edit with the Remapper app or by hand.\n"
                     "# SwitchButton = <button> | <button + button (+ button)> | None\n"
                     "#   In game, holding all of them switches to this game's next remapping (in name order).\n"
                     "#   Each reaches the game until all are down.\n"
                     "# SwitchHold = <seconds, 0.0 to 2.0>\n"
                     "#   How long to hold them. Let go sooner and the game gets a short press. 0 = at once.\n"
                     "SwitchButton = %s\n"
                     "SwitchHold = %s\n",
                     button, hold);
    settings_path(s, path, sizeof(path));
    return write_file(path, buf, n);
}

/* ---- migration from shared profiles ------------------------------------ */

/*
 * Before per-game folders, titles.txt pointed at profiles/<name>.txt, which any
 * number of titles could share. Give every title its own copy in its folder,
 * then remove the old file once all its titles have one.
 */
static void migrate_flat_profiles(Store *s)
{
    char game[RM_PATH_MAX], flat[RM_PATH_MAX];
    for (int i = 0; i < s->assign_count; i++) {
        const Assignment *a = &s->assign[i];
        profile_path(s, a->key, a->profile, game, sizeof(game));
        flat_path(s, a->profile, flat, sizeof(flat));
        if (file_exists(game) || !file_exists(flat)) continue;
        int len;
        char *text = read_file(flat, &len);
        if (!text) continue;
        write_file(game, text, len);
        free(text);
    }
    for (int i = 0; i < s->assign_count; i++) {
        flat_path(s, s->assign[i].profile, flat, sizeof(flat));
        if (!file_exists(flat)) continue;
        int all_copied = 1;
        for (int j = 0; j < s->assign_count && all_copied; j++) {
            if (!rm_strieq(s->assign[j].profile, s->assign[i].profile)) continue;
            profile_path(s, s->assign[j].key, s->assign[j].profile, game, sizeof(game));
            all_copied = file_exists(game);
        }
        if (all_copied) sceIoRemove(flat);
    }
}

/* ---- init -------------------------------------------------------------- */

int store_init(Store *s)
{
    memset(s, 0, sizeof(*s));

    /* Use the device the plugin is installed on; prefer ms0: (PSP Go: ef0: fallback). */
    const char *dev = "ms0:";
    if (!dir_exists("ms0:/SEPLUGINS") && dir_exists("ef0:/SEPLUGINS"))
        dev = "ef0:";
    snprintf(s->dir, sizeof(s->dir), "%s%s", dev, RM_DIR);

    char path[RM_PATH_MAX];
    snprintf(path, sizeof(path), "%s/SEPLUGINS", dev);
    mkdir_one(path);
    mkdir_one(s->dir);
    snprintf(path, sizeof(path), "%s%s", s->dir, RM_PROFILES_DIR);
    mkdir_one(path);

    s->plugin_status = plugin_status(dev);

    g_loading = 1;
    load_assignments(s);
    g_loading = 0;
    migrate_flat_profiles(s);
    return dir_exists(s->dir) ? 0 : -1;
}

void store_free(Store *s)
{
    free(s->assign);
    free(s->profiles);
    memset(s, 0, sizeof(*s));
}
