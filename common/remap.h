/*
 * Shared by the kernel plugin and the configuration app.
 * Must not depend on any libc: the plugin links no newlib.
 *
 * Files (under <dev>:/SEPLUGINS/remapper/):
 *
 *   titles.txt            <title key> = <profile name>
 *   profiles/<title folder>/<name>.txt
 *                         <physical input> = <input(s) the game sees> | None
 *                         <physical input> = <first> > <then>   (chord, see below)
 *                         StickThreshold = 0.50
 *   profiles/<title folder>/settings.ini   (per title, not a remapping)
 *                         SwitchButton = Note   (cycles the title's remappings in game; None = off)
 *                         SwitchHold = 1.0      (seconds held to switch; 0 = on press)
 *
 * Title keys:
 *   - PSP ISO / UMD / PSN / PS1 EBOOT: the 9-character disc ID, e.g. ULUS10013
 *   - Homebrew EBOOT (SFO category "MG"): the folder path without device,
 *     e.g. PSP/GAME/CAVESTORY  (homebrew often all share the ID UCJS10041)
 *
 * Inputs not listed in a profile map to themselves. The analog stick's four
 * directions (StickUp...) are inputs like buttons: as a source a direction is
 * "pressed" once the stick is pushed past StickThreshold (-1..1 axis, 0 = centre);
 * as a target it pushes the stick fully that way.
 *
 * Chords: "Triangle = R > Circle" presses R as soon as Triangle goes down and
 * adds Circle ChordDelay ms later (per profile, default RM_CHORD_DELAY_DEFAULT),
 * while R stays held; both are released with Triangle. A quick tap still plays
 * the whole chord. "Triangle = R + Circle" presses both at once.
 */
#ifndef REMAPPER_COMMON_REMAP_H
#define REMAPPER_COMMON_REMAP_H

typedef unsigned int rm_u32;

#define RM_DIR            "/SEPLUGINS/remapper/"
#define RM_TITLES_FILE    "titles.txt"
#define RM_PROFILES_DIR   "profiles/"
#define RM_PROFILE_EXT    ".txt"
#define RM_SETTINGS_FILE  "settings.ini"

#define RM_NAME_MAX       32   /* profile name incl. NUL */
#define RM_PATH_MAX       200  /* longest config file path incl. NUL */
#define RM_KEY_MAX        64   /* title key incl. NUL */
#define RM_GAMEID_LEN     9

/* Button bits (same values as PSP_CTRL_* in pspctrl.h). */
#define RM_SELECT    0x000001u
#define RM_START     0x000008u
#define RM_UP        0x000010u
#define RM_RIGHT     0x000020u
#define RM_DOWN      0x000040u
#define RM_LEFT      0x000080u
#define RM_LTRIGGER  0x000100u
#define RM_RTRIGGER  0x000200u
#define RM_TRIANGLE  0x001000u
#define RM_CIRCLE    0x002000u
#define RM_CROSS     0x004000u
#define RM_SQUARE    0x008000u
#define RM_HOME      0x010000u
#define RM_VOLUP     0x100000u
#define RM_VOLDOWN   0x200000u
#define RM_SCREEN    0x400000u
#define RM_NOTE      0x800000u

/* Analog stick directions. Not real button bits: the PSP never sets these high
 * bits, so they're free to carry stick directions through the remap table. */
#define RM_STICK_UP     0x10000000u
#define RM_STICK_DOWN   0x20000000u
#define RM_STICK_LEFT   0x40000000u
#define RM_STICK_RIGHT  0x80000000u
#define RM_STICK_DIRS   (RM_STICK_UP | RM_STICK_DOWN | RM_STICK_LEFT | RM_STICK_RIGHT)

/* Every real button bit the controller driver reports. */
#define RM_REAL_BUTTONS 0x0FFFFFFFu

/* Buttons a game can see. */
#define RM_GAME_BUTTONS (RM_SELECT | RM_START | RM_UP | RM_RIGHT | RM_DOWN | RM_LEFT | \
                         RM_LTRIGGER | RM_RTRIGGER | RM_TRIANGLE | RM_CIRCLE | RM_CROSS | RM_SQUARE)
/* Valid remap targets: game buttons and stick directions. */
#define RM_GAME_TARGETS (RM_GAME_BUTTONS | RM_STICK_DIRS)
/* Buttons only visible to kernel code (valid remap sources only). */
#define RM_SYSTEM_BUTTONS (RM_VOLUP | RM_VOLDOWN | RM_SCREEN | RM_NOTE)

/* Stick threshold in hundredths of full deflection. */
#define RM_THRESHOLD_DEFAULT 20
#define RM_THRESHOLD_MIN     5
#define RM_THRESHOLD_MAX     95
#define RM_THRESHOLD_STEP    5
/* A direction already pressed stays pressed until the stick drops this much
 * below the threshold, so it doesn't flicker when held right at it. */
#define RM_THRESHOLD_HYST    10

typedef struct {
    rm_u32      mask;
    const char *name;   /* config file name */
    const char *label;  /* UI label */
} RmButton;

/* Remappable physical inputs, in UI order: the editor's first page holds
 * the first RM_PAGE1_COUNT (buttons and stick), the second the system buttons.
 * HOME is deliberately absent. */
#define RM_NUM_BUTTONS 20
#define RM_PAGE1_COUNT 16
extern const RmButton rm_buttons[RM_NUM_BUTTONS];

/* Chord timing, in ms: the second step joins ChordDelay after the first (the
 * default is 4 frames at 60 fps, 2 at 30). The minimum is just over one frame
 * at 60 fps, so the steps never land in the same frame. */
#define RM_CHORD_DELAY_DEFAULT 66
#define RM_CHORD_DELAY_MIN     18
#define RM_CHORD_DELAY_MAX     300
#define RM_CHORD_DELAY_STEP    6
#define RM_CHORD_DELAY_US      (RM_CHORD_DELAY_DEFAULT * 1000u)   /* the default, in us */
/* A chord stays fully held at least this long after its second step, even if
 * the source was only tapped. */
#define RM_CHORD_HOLD_US  66000u
/* The editor records at most this many inputs per mapping. */
#define RM_MAX_TARGET_INPUTS 2

/* A profile: for each rm_buttons[i], what the game sees (0 = nothing), and an
 * optional second step pressed slightly later (0 = none). */
typedef struct {
    rm_u32 target[RM_NUM_BUTTONS];
    rm_u32 then[RM_NUM_BUTTONS];
    int    threshold;               /* stick threshold, hundredths (RM_THRESHOLD_*) */
    int    chord_delay;             /* ms before a chord's second step (RM_CHORD_DELAY_*) */
} RmProfile;

/* Compiled form used on the input path. */
typedef struct {
    rm_u32 sources;                 /* inputs whose mapping isn't identity */
    int    count;
    rm_u32 src[RM_NUM_BUTTONS];
    rm_u32 dst[RM_NUM_BUTTONS];
    rm_u32 then[RM_NUM_BUTTONS];    /* chord second step, 0 = none */
    int    chords;                  /* number of entries with a second step */
    rm_u32 stick_sources;           /* stick directions remapped away */
    rm_u32 stick_targets;           /* stick directions some input pushes */
    int    threshold;
    unsigned int chord_delay_us;    /* from RmProfile.chord_delay */
} RmTable;

/*
 * Per-title settings. In-game switching: holding all of `switch_button` (1 to
 * RM_SWITCH_MAX_INPUTS buttons pressed together) for `hold` tenths of a second
 * moves to the title's next remapping (in name order, wrapping). Each button
 * reaches the game as usual until all of them are down; a combo let go before
 * the hold time reaches the game as a short press. With hold 0 the switch
 * happens as soon as all are down.
 */
#define RM_SWITCH_HOLD_DEFAULT 10   /* tenths of a second */
#define RM_SWITCH_HOLD_MAX     20
#define RM_SWITCH_MAX_INPUTS   3
/* Inputs that can be in the switch combo: any real button (not the stick). */
#define RM_SWITCH_BUTTONS (RM_GAME_BUTTONS | RM_SYSTEM_BUTTONS)

typedef struct {
    rm_u32 switch_button;   /* 1-3 of RM_SWITCH_BUTTONS held together, 0 = off */
    int    switch_hold;     /* tenths of a second, 0..RM_SWITCH_HOLD_MAX */
} RmSettings;

void   rm_settings_default(RmSettings *s);
void   rm_settings_parse(RmSettings *s, const char *text, int len);
/* "1.5" or "1.5s" -> 15 (tenths, clamped to 0..RM_SWITCH_HOLD_MAX). Returns -1 if not a number. */
int    rm_parse_hold(const char *s, int len);
/* 15 -> "1.5". */
void   rm_format_hold(int tenths, char *out, int size);

void   rm_profile_default(RmProfile *p);
int    rm_profile_is_default(const RmProfile *p);
/* Parse profile text. Unknown lines are ignored. Returns number of rules read. */
int    rm_profile_parse(RmProfile *p, const char *text, int len);
void   rm_table_build(RmTable *t, const RmProfile *p);

/*
 * Map raw (positive-logic) inputs to what the game should see. `raw` holds
 * real buttons plus RM_STICK_* bits for directions past the threshold.
 * Returns buttons for the game; *forced receives the stick directions that
 * mappings push (identity stick bits are not included). The result may still
 * contain RM_STICK_* bits: callers strip them before handing it to the game.
 */
/* Stateless: a chord counts as fully pressed (both steps) while its source is. */
static inline rm_u32 rm_table_apply_ex(const RmTable *t, rm_u32 raw, rm_u32 *forced)
{
    rm_u32 out = raw & ~(t->sources | RM_SYSTEM_BUTTONS);
    rm_u32 f = 0;
    for (int i = 0; i < t->count; i++)
        if (raw & t->src[i])
            f |= t->dst[i] | t->then[i];
    if (forced) *forced = f & RM_STICK_DIRS;
    return out | f;
}

static inline rm_u32 rm_table_apply(const RmTable *t, rm_u32 raw)
{
    return rm_table_apply_ex(t, raw, 0);
}

/* Per-entry chord playback state (one per table entry), owned by the caller. */
typedef struct {
    int          active;
    unsigned int start_us;
} RmChordState;

/*
 * Like rm_table_apply_ex, but plays chords over time: `now_us` is a
 * microsecond clock (wraparound is fine). `st` has t->count entries, zeroed
 * at start.
 */
rm_u32 rm_table_apply_timed(const RmTable *t, RmChordState *st, rm_u32 raw, unsigned int now_us,
                            rm_u32 *forced);

/*
 * Stick position (0..255 per axis, 128 = centre, up/left = 0) to RM_STICK_*
 * bits for directions pushed past `threshold`. `prev` is the previous result,
 * for hysteresis.
 */
rm_u32 rm_stick_dirs(int lx, int ly, int threshold, rm_u32 prev);

/*
 * Rewrite the stick position the game sees: remapped-away directions read as
 * centred on their side, and `forced` directions push fully that way
 * (diagonals are kept on the stick's circle).
 */
void   rm_stick_output(const RmTable *t, rm_u32 forced, unsigned char *lx, unsigned char *ly);

/* "0.50" -> 50 (clamped to RM_THRESHOLD_MIN..MAX). Returns -1 if not a number. */
int    rm_parse_threshold(const char *s, int len);
/* 50 -> "0.50". */
void   rm_format_threshold(int threshold, char *out, int size);
/* "66" or "66ms" -> 66 (clamped to RM_CHORD_DELAY_MIN..MAX). Returns -1 if not a number. */
int    rm_parse_chord_delay(const char *s, int len);

/* "Triangle + Circle" -> mask. Returns 0 for "None"/unknown. *ok set to 0 on unknown names. */
rm_u32 rm_parse_buttons(const char *s, int len, int *ok);
/* mask -> "Triangle + Circle" or "None". Returns length written. */
int    rm_format_buttons(rm_u32 mask, char *out, int size);
/* first/then -> "R > Circle" (`sep` between the steps, e.g. " > "); just the
 * first step if then == 0. Returns length written. */
int    rm_format_target(rm_u32 first, rm_u32 then, const char *sep, char *out, int size);
/* Number of inputs (set bits) in a mask. */
int    rm_count_inputs(rm_u32 mask);
int    rm_button_index(rm_u32 mask);

/*
 * Look up `key` in titles.txt text. Copies the profile name to `name`.
 * Returns 1 if found, 0 otherwise.
 */
int    rm_titles_find(const char *text, int len, const char *key, char *name, int size);

/* Small libc-free helpers. */
int    rm_strlen(const char *s);
void   rm_strlcpy(char *dst, const char *src, int size);
int    rm_strieq(const char *a, const char *b);
/* ASCII case-insensitive order, like strcasecmp: <0, 0, >0. */
int    rm_stricmp(const char *a, const char *b);
int    rm_strnieq(const char *a, const char *b, int n);
int    rm_is_gameid(const char *s);
/* Normalize a key in place: trim, uppercase, '\\' -> '/', strip leading '/' and trailing '/'. */
void   rm_key_normalize(char *s);
/* Folder name under profiles/ for a title's own profiles: the key with '/' -> '_'
 * (e.g. "ULUS10013", "PSP_GAME_CAVESTORY"). */
void   rm_key_dirname(const char *key, char *out, int size);

#endif
