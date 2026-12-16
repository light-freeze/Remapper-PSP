#include <pspkernel.h>
#include <pspctrl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "input.h"
#include "osk.h"
#include "scan.h"
#include "sound.h"
#include "store.h"
#include "ui.h"
#include "version.h"

/*
 * One screen: the list of games. Selecting a game opens a popup with that
 * game's own named remappings (never shared with other games), "No remapping",
 * "+ New remapping..." and "In-game switching" (a button that cycles the
 * game's remappings while playing). The one chosen there is what the plugin
 * applies at launch.
 */

/* ---- layout ------------------------------------------------------------ */

#define HEADER_H   44
#define FOOTER_H   26
#define ROW_H      19
#define LIST_Y     (HEADER_H + 2)
#define LIST_ROWS  ((SCREEN_H - HEADER_H - FOOTER_H - 4) / ROW_H)
#define TEXT_SZ    0.62f
#define SMALL_SZ   0.52f
#define TITLE_SZ   0.8f
#define HINT_SZ    0.6f
#define ICON_PX    18
#define COL_HINT   RGBA(0xc4, 0xca, 0xd6, 0xff)

#define CAPTURE_TIMEOUT_FRAMES (5 * 60)

#define PICK_ROWS  7

typedef enum { MODE_LIST, MODE_PICK, MODE_EDIT, MODE_CONFIRM, MODE_UNSAVED, MODE_SWITCH } Mode;
typedef void (*ConfirmFn)(void);

static struct {
    Input     in;
    Store     store;
    TitleList titles;
    int       running;

    Mode mode;
    int  sel, top;

    /* Remapping picker for the selected title (its profiles are in S.store). */
    int  pick_sel, pick_top;
    RmSettings settings;               /* the title's, loaded with the picker */

    /* In-game switching dialog. */
    RmSettings sw, sw_saved;
    int        sw_sel;                 /* SW_ROW_BUTTON or SW_ROW_HOLD */

    /* Editor. */
    char      edit_name[RM_NAME_MAX];
    int       edit_new;                /* not saved yet: save and use it on exit */
    RmProfile edit, edit_saved;
    int       edit_sel;
    int       capturing;
    unsigned  cap_mask;                /* first input(s) pressed */
    unsigned  cap_then;                /* input pressed after them, 0 = none */
    unsigned  cap_stick;               /* stick directions held, for hysteresis */
    int       cap_frames;
    int       unsaved_sel;             /* unsaved-changes popup: UNSAVED_SAVE.. */

    /* Yes/no confirmation. */
    char      confirm_text[96];
    char      confirm_detail[128];
    ConfirmFn confirm_fn;
    Mode      confirm_return;

    char pending[RM_NAME_MAX];         /* profile a confirm/rename acts on */

    /* Transient status message. */
    char     toast[96];
    int      toast_frames;
    unsigned toast_color;
} S;

static void toast(unsigned color, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void toast(unsigned color, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(S.toast, sizeof(S.toast), fmt, ap);
    va_end(ap);
    S.toast_frames = 150;
    S.toast_color = color;
}

/* Navigation sounds: decide/cancel are played where the action happens;
 * cursor moves are detected once per frame in update(). */
static int g_sound_played;
static void snd(Sound s)
{
    sound_play(s);
    g_sound_played = 1;
}

/* ---- button hints ------------------------------------------------------ */

/*
 * Hint strings mix text and button tokens: {X} {O} {T} {S} are the face
 * buttons, {OK}/{BACK} the system accept/cancel button, and any other
 * {NAME} (START, SELECT...) is drawn as a rounded label. A run of two or more
 * spaces separates hint groups: it's `gap` px wide, or as wide as the spaces
 * themselves if gap < 0.
 */
static int hints_layout(const char *s, int x, int cy, unsigned color, int draw, int gap)
{
    int x0 = x, base = cy + 5;   /* text baseline for HINT_SZ, centred on cy */
    char buf[96];
    while (*s) {
        if (*s == '{') {
            const char *end = strchr(s, '}');
            if (!end) break;
            int n = (int)(end - s - 1);
            if (n >= (int)sizeof(buf)) n = sizeof(buf) - 1;
            memcpy(buf, s + 1, n);
            buf[n] = '\0';
            s = end + 1;

            int icon = -1;
            if (!strcmp(buf, "OK"))        icon = S.in.accept == PSP_CTRL_CROSS ? ICON_CROSS : ICON_CIRCLE;
            else if (!strcmp(buf, "BACK")) icon = S.in.cancel == PSP_CTRL_CROSS ? ICON_CROSS : ICON_CIRCLE;
            else if (!strcmp(buf, "X"))    icon = ICON_CROSS;
            else if (!strcmp(buf, "O"))    icon = ICON_CIRCLE;
            else if (!strcmp(buf, "T"))    icon = ICON_TRIANGLE;
            else if (!strcmp(buf, "S"))    icon = ICON_SQUARE;
            if (icon >= 0)
                x += draw ? gfx_icon((Icon)icon, x, cy, ICON_PX) : ICON_PX;
            else
                x += gfx_pill(buf, x, cy, ICON_PX, draw);
            x += 4;
        } else if (s[0] == ' ' && s[1] == ' ') {
            int n = 0;
            while (s[n] == ' ') n++;
            if (gap >= 0) {
                x += gap;
            } else {
                memset(buf, ' ', n);
                buf[n] = '\0';
                x += gfx_text_width(buf, HINT_SZ);
            }
            s += n;
        } else {
            /* Text up to the next token or group gap. */
            int n = 0;
            while (s[n] && s[n] != '{' && !(s[n] == ' ' && s[n + 1] == ' ')) n++;
            if (n >= (int)sizeof(buf)) n = sizeof(buf) - 1;
            memcpy(buf, s, n);
            buf[n] = '\0';
            s += n;
            if (draw) gfx_text(x, base, buf, color, HINT_SZ, ALIGN_LEFT);
            x += gfx_text_width(buf, HINT_SZ);
        }
    }
    return x - x0;
}

static void draw_hints(int x, int cy, Align align, const char *s, unsigned color)
{
    int w = hints_layout(s, 0, cy, color, 0, -1);
    if (align == ALIGN_CENTER) x -= w / 2;
    else if (align == ALIGN_RIGHT) x -= w;
    hints_layout(s, x, cy, color, 1, -1);
}

/* ---- list helpers ------------------------------------------------------ */

static void list_move(int *sel, int *top, int count, unsigned pressed)
{
    if (count <= 0) { *sel = 0; *top = 0; return; }
    if (pressed & PSP_CTRL_UP)    *sel = *sel > 0 ? *sel - 1 : count - 1;
    if (pressed & PSP_CTRL_DOWN)  *sel = *sel < count - 1 ? *sel + 1 : 0;
    if (pressed & PSP_CTRL_LEFT)  { *sel -= LIST_ROWS; if (*sel < 0) *sel = 0; }
    if (pressed & PSP_CTRL_RIGHT) { *sel += LIST_ROWS; if (*sel >= count) *sel = count - 1; }
    if (*sel >= count) *sel = count - 1;
    if (*sel < *top) *top = *sel;
    if (*sel >= *top + LIST_ROWS) *top = *sel - LIST_ROWS + 1;
}

static void draw_scrollbar(int top, int count)
{
    if (count <= LIST_ROWS) return;
    int track = LIST_ROWS * ROW_H;
    int h = track * LIST_ROWS / count;
    if (h < 8) h = 8;
    int y = LIST_Y + (track - h) * top / (count - LIST_ROWS);
    gfx_rect(SCREEN_W - 4, LIST_Y, 2, track, COL_PANEL);
    gfx_rect(SCREEN_W - 4, y, 2, h, COL_DIM);
}

static void draw_row_bg(int i, int selected)
{
    int y = LIST_Y + i * ROW_H;
    if (selected) gfx_rect(4, y, SCREEN_W - 12, ROW_H - 1, COL_SEL);
}

static int row_text_y(int i) { return LIST_Y + i * ROW_H + 14; }

/* Filled "UMD" tag for the disc in the drive, in place of the type label.
 * Amber with dark text so it stands out on plain and selected rows alike. */
static void draw_umd_tag(int x, int i)
{
    const char *s = "UMD";
    int w = gfx_text_width(s, SMALL_SZ) + 8;
    gfx_rect(x - 4, LIST_Y + i * ROW_H + 4, w, ROW_H - 7, COL_ACCENT);
    gfx_text(x, row_text_y(i), s, COL_BG, SMALL_SZ, ALIGN_LEFT);
}

/* Footer hints from x = 4; if they'd run past the right edge, the gaps
 * between hint groups shrink (down to 6 px) until they fit. */
static void draw_footer(const char *hints)
{
    const int x = 4, cy = SCREEN_H - FOOTER_H / 2;
    gfx_rect(0, SCREEN_H - FOOTER_H, SCREEN_W, FOOTER_H, COL_BAR);
    int gap = -1;
    if (hints_layout(hints, x, cy, COL_HINT, 0, -1) > SCREEN_W - 2 * x)
        for (gap = 14; gap > 6 && hints_layout(hints, x, cy, COL_HINT, 0, gap) > SCREEN_W - 2 * x; gap--)
            ;
    hints_layout(hints, x, cy, COL_HINT, 1, gap);
}

/* Bottom edge for the toast: above the footer, or above whatever a screen
 * draws there (the editor's note panel). Reset every frame. */
static int g_toast_bottom;

/* Drawn last, over everything (popups included). */
static void draw_toast(void)
{
    if (S.toast_frames <= 0) return;
    const int pad = 8, max_w = SCREEN_W - 2 * pad - 16;
    int w = gfx_text_width(S.toast, SMALL_SZ);
    if (w > max_w) w = max_w;
    int bw = w + 2 * pad, bh = 20;
    int bx = SCREEN_W - bw - 4, by = g_toast_bottom - bh;
    gfx_rect(bx, by, bw, bh, COL_TOAST_BG);
    gfx_text_clip(bx + pad, by + 14, S.toast, S.toast_color, SMALL_SZ, max_w);
}

static void draw_header(const char *subtitle)
{
    gfx_rect(0, 0, SCREEN_W, HEADER_H, COL_BAR);
    int tw = gfx_text(10, 19, "Remapper", COL_ACCENT, TITLE_SZ, ALIGN_LEFT);
    gfx_text(10 + tw + 6, 19, "v" REMAPPER_VERSION, COL_DIM, SMALL_SZ, ALIGN_LEFT);

    if (S.mode != MODE_EDIT && S.mode != MODE_UNSAVED) {
        char count[32];
        int n = S.titles.count - (S.titles.count && S.titles.items[0].pending);
        snprintf(count, sizeof(count), "%d game%s", n, n == 1 ? "" : "s");
        gfx_text(SCREEN_W - 10, 19, count, COL_DIM, SMALL_SZ, ALIGN_RIGHT);
    }

    const char *warn = NULL;
    switch (S.store.plugin_status) {
    case PLUGIN_NOT_FOUND: warn = "remapper.prx is not in SEPLUGINS/PLUGINS.TXT - remaps won't apply"; break;
    case PLUGIN_DISABLED:  warn = "remapper.prx is turned off in PLUGINS.TXT - remaps won't apply"; break;
    case PLUGIN_NO_POPS:   warn = "Add a 'pops' line for remapper.prx to remap PS1 games"; break;
    }
    if (warn)
        gfx_text_clip(10, 38, warn, COL_WARN, SMALL_SZ, SCREEN_W - 20);
    else if (subtitle)
        gfx_text_clip(10, 38, subtitle, COL_DIM, SMALL_SZ, SCREEN_W - 20);
}

static void draw_dialog_box(int w, int h, int *x, int *y)
{
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, COL_SHADE);
    *x = (SCREEN_W - w) / 2;
    *y = (SCREEN_H - h) / 2;
    gfx_rect(*x - 1, *y - 1, w + 2, h + 2, COL_DIM);
    gfx_rect(*x, *y, w, h, COL_DIALOG);
}

/* Centred text, shortened with "..." to fit max_w. */
static void text_center_clip(int cx, int y, const char *s, unsigned color, float size, int max_w)
{
    int w = gfx_text_width(s, size);
    if (w > max_w) w = max_w;
    gfx_text_clip(cx - w / 2, y, s, color, size, max_w);
}

static const Title *cur_title(void) { return &S.titles.items[S.sel]; }

/* ---- names ------------------------------------------------------------- */

static void draw_pick_bg(void);

/* Ask for a remapping name. Returns 1 with a sanitized name, unique for this
 * game (except `allow_same`), in `out`. */
static int ask_name(const char *title, const char *initial, const char *allow_same, char out[RM_NAME_MAX])
{
    char raw[64];
    int r = osk_input(title, initial, raw, sizeof(raw), draw_pick_bg);
    input_wait_release(&S.in);
    if (r < 0) {
        toast(COL_WARN, "Could not open the keyboard (error %08X). Try again.", (unsigned)r);
        return 0;
    }
    if (r != 1)
        return 0;
    if (store_sanitize_name(raw, out) < 0) {
        toast(COL_WARN, "The name can't be empty");
        return 0;
    }
    if (allow_same && rm_strieq(out, allow_same))
        return 1;
    if (store_profile_exists(&S.store, out)) {
        toast(COL_WARN, "This game already has a remapping named '%s'", out);
        return 0;
    }
    return 1;
}

static void suggest_name(char out[RM_NAME_MAX])
{
    for (int n = S.store.profile_count + 1; n < 1000; n++) {
        snprintf(out, RM_NAME_MAX, "Mapping %d", n);
        if (!store_profile_exists(&S.store, out)) return;
    }
}

/* ---- editor ------------------------------------------------------------ */

static void editor_open(const char *name, int is_new)
{
    rm_strlcpy(S.edit_name, name, sizeof(S.edit_name));
    S.edit_new = is_new;
    if (is_new || store_load_profile(&S.store, name, &S.edit) < 0)
        rm_profile_default(&S.edit);
    S.edit_saved = S.edit;
    S.edit_sel = 0;
    S.capturing = 0;
    S.mode = MODE_EDIT;
}

/* Leave the editor; with save = 0 nothing is written (a new remapping is never created). */
static void editor_close(int save)
{
    const Title *t = cur_title();
    int changed = memcmp(&S.edit, &S.edit_saved, sizeof(S.edit)) != 0;
    if (!save) {
        if (S.edit_new)
            toast(COL_DIM, "New remapping discarded");
        else if (changed)
            toast(COL_DIM, "Changes to '%s' discarded", S.edit_name);
    } else if (S.edit_new || changed) {
        if (store_save_profile(&S.store, S.edit_name, &S.edit) < 0) {
            toast(COL_WARN, "Could not save '%s' (error %08X)", S.edit_name, store_last_error());
            return; /* stay in the editor so nothing is lost */
        }
        if (S.edit_new) {
            /* A new remapping is what the user wants to play with: use it. */
            if (store_set_assignment(&S.store, t->key, S.edit_name) < 0)
                toast(COL_WARN, "Saved, but could not write titles.txt (error %08X)", store_last_error());
            else
                toast(COL_CHANGED, "Saved '%s' and set it for this game", S.edit_name);
        } else {
            toast(COL_CHANGED, "Saved '%s'", S.edit_name);
        }
    }
    /* Back to the game list; the picker closes too. */
    S.mode = MODE_LIST;
    input_wait_release(&S.in);
}

/*
 * Editor rows: page 1 = rm_buttons[0 .. RM_PAGE1_COUNT-1] (buttons and stick)
 * in two columns of 8; page 2 = the system buttons plus the stick threshold
 * and chord delay sliders. S.edit_sel is an rm_buttons index, EDIT_THRESHOLD
 * or EDIT_CHORD_DELAY.
 */
#define EDIT_THRESHOLD   RM_NUM_BUTTONS
#define EDIT_CHORD_DELAY (RM_NUM_BUTTONS + 1)
#define PAGE1_HALF     (RM_PAGE1_COUNT / 2)
/* Buttons of the unsaved-changes popup, left to right. */
enum { UNSAVED_SAVE, UNSAVED_DISCARD, UNSAVED_CANCEL, UNSAVED_COUNT };

static int edit_page(void) { return S.edit_sel >= RM_PAGE1_COUNT; }

/* Buttons and stick directions held right now, as remap targets. */
static unsigned held_targets(void)
{
    S.cap_stick = rm_stick_dirs(S.in.lx, S.in.ly, S.edit.threshold, S.cap_stick);
    return (S.in.held & RM_GAME_BUTTONS) | S.cap_stick;
}

static void editor_update(void)
{
    unsigned p = S.in.pressed;

    if (S.capturing) {
        unsigned held = held_targets();
        if (S.capturing == 1) {           /* wait for everything to be released */
            if (!held) S.capturing = 2;
            return;
        }
        if (held) {
            /* Record press order, up to RM_MAX_TARGET_INPUTS inputs. Inputs
             * that go down in the same frame count as pressed together. */
            unsigned fresh = held & ~(S.cap_mask | S.cap_then);
            int room = RM_MAX_TARGET_INPUTS - rm_count_inputs(S.cap_mask | S.cap_then);
            while (fresh && rm_count_inputs(fresh) > room)
                fresh &= fresh - 1;       /* keep the lowest bits that fit */
            if (fresh) {
                if (!S.cap_mask) S.cap_mask = fresh;
                else if (!S.cap_then) S.cap_then = fresh;
            }
            S.cap_frames = 0;
        } else if (S.cap_mask) {          /* released: commit */
            snd(SND_POPUP);
            S.edit.target[S.edit_sel] = S.cap_mask;
            S.edit.then[S.edit_sel] = S.cap_then;
            S.capturing = 0;
            input_wait_release(&S.in);
        } else if (++S.cap_frames > CAPTURE_TIMEOUT_FRAMES) {
            S.capturing = 0;
        }
        return;
    }

    if (p & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
        S.edit_sel = edit_page() ? 0 : RM_PAGE1_COUNT;
        return;
    }

    if (!edit_page()) {
        int i = S.edit_sel;
        if (p & PSP_CTRL_UP)    S.edit_sel = (i % PAGE1_HALF == 0) ? i + PAGE1_HALF - 1 : i - 1;
        if (p & PSP_CTRL_DOWN)  S.edit_sel = (i % PAGE1_HALF == PAGE1_HALF - 1) ? i - PAGE1_HALF + 1 : i + 1;
        if (p & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) S.edit_sel = (i + PAGE1_HALF) % RM_PAGE1_COUNT;
    } else {
        const int first = RM_PAGE1_COUNT, last = EDIT_CHORD_DELAY;
        if (p & PSP_CTRL_UP)   S.edit_sel = S.edit_sel == first ? last : S.edit_sel - 1;
        if (p & PSP_CTRL_DOWN) S.edit_sel = S.edit_sel == last ? first : S.edit_sel + 1;
        if (S.edit_sel == EDIT_THRESHOLD) {
            int t = S.edit.threshold;
            if (p & PSP_CTRL_LEFT)  t -= RM_THRESHOLD_STEP;
            if (p & PSP_CTRL_RIGHT) t += RM_THRESHOLD_STEP;
            if (t < RM_THRESHOLD_MIN) t = RM_THRESHOLD_MIN;
            if (t > RM_THRESHOLD_MAX) t = RM_THRESHOLD_MAX;
            S.edit.threshold = t;
        } else if (S.edit_sel == EDIT_CHORD_DELAY) {
            int d = S.edit.chord_delay;
            if (p & PSP_CTRL_LEFT)  d -= RM_CHORD_DELAY_STEP;
            if (p & PSP_CTRL_RIGHT) d += RM_CHORD_DELAY_STEP;
            if (d < RM_CHORD_DELAY_MIN) d = RM_CHORD_DELAY_MIN;
            if (d > RM_CHORD_DELAY_MAX) d = RM_CHORD_DELAY_MAX;
            S.edit.chord_delay = d;
        }
    }

    int is_button = S.edit_sel < RM_NUM_BUTTONS;
    if ((p & S.in.accept) && is_button) {
        snd(SND_DECIDE);
        S.capturing = 1;
        S.cap_mask = 0;
        S.cap_then = 0;
        S.cap_frames = 0;
        S.cap_stick = 0;
    } else if (p & PSP_CTRL_SQUARE) {
        snd(SND_DECIDE);
        if (is_button) {
            S.edit.target[S.edit_sel] = rm_buttons[S.edit_sel].mask;
            S.edit.then[S.edit_sel] = 0;
        }
        else if (S.edit_sel == EDIT_THRESHOLD) S.edit.threshold = RM_THRESHOLD_DEFAULT;
        else S.edit.chord_delay = RM_CHORD_DELAY_DEFAULT;
    } else if ((p & PSP_CTRL_TRIANGLE) && is_button) {
        snd(SND_DECIDE);
        S.edit.target[S.edit_sel] = 0;
        S.edit.then[S.edit_sel] = 0;
    } else if (p & PSP_CTRL_SELECT) {
        snd(SND_DECIDE);
        rm_profile_default(&S.edit);
        toast(COL_DIM, "Everything reset to default");
    } else if (p & PSP_CTRL_START) {
        snd(SND_DECIDE);
        editor_close(1);
    } else if (p & S.in.cancel) {
        if (memcmp(&S.edit, &S.edit_saved, sizeof(S.edit)) != 0) {
            snd(SND_POPUP);
            S.unsaved_sel = UNSAVED_SAVE;
            S.mode = MODE_UNSAVED;
        } else {
            snd(SND_CANCEL);
            editor_close(0);
        }
    }
}

/*
 * What the game sees: "Circle + Square" when pressed together; a sequential
 * chord draws an arrow glyph between its steps ("Circle -> Square").
 */
static void draw_target(int x, int base, unsigned first, unsigned then, unsigned col, int max_w)
{
    char a[64], b[64];
    rm_format_buttons(first, a, sizeof(a));
    if (!then) {
        gfx_text_clip(x, base, a, col, TEXT_SZ, max_w);
        return;
    }
    rm_format_buttons(then, b, sizeof(b));
    const int gap = 5, aw = 10, th = 2;   /* 6 px shaft + 4 px head, 8 px tall */
    int wa = gfx_text_width(a, TEXT_SZ);
    if (wa + 2 * gap + aw > max_w) {
        gfx_text_clip(x, base, a, col, TEXT_SZ, max_w);
        return;
    }
    gfx_text(x, base, a, col, TEXT_SZ, ALIGN_LEFT);
    int ax = x + wa + gap;
    gfx_arrow(ax, base - 4, aw, th, col);
    int bx = ax + aw + gap, room = x + max_w - bx;
    if (room > 0)
        gfx_text_clip(bx, base, b, col, TEXT_SZ, room);
}

static void draw_button_row(int i, int x, int y, int w, int h)
{
    unsigned m = rm_buttons[i].mask;
    int sys = (m & RM_SYSTEM_BUTTONS) != 0;
    int mapped_away = sys && !(S.edit.target[i] & RM_GAME_TARGETS);
    int changed = (S.edit.target[i] != m || S.edit.then[i]) && !mapped_away;
    int sel = i == S.edit_sel;
    if (sel)
        gfx_rect(x, y, w, h - 2, S.capturing ? COL_ACCENT : COL_SEL);

    unsigned fg = sel && S.capturing ? COL_BG : COL_TEXT;
    gfx_text(x + 8, y + 14, rm_buttons[i].label, fg, TEXT_SZ, ALIGN_LEFT);

    const int tx = x + 92, tw = w - 98;
    if (sel && S.capturing) {
        if (S.cap_mask) draw_target(tx, y + 14, S.cap_mask, S.cap_then, COL_BG, tw);
        else gfx_text(tx, y + 14, "Press...", COL_BG, TEXT_SZ, ALIGN_LEFT);
    } else if (mapped_away) {
        gfx_text(tx, y + 14, "-", COL_DIM, TEXT_SZ, ALIGN_LEFT);
    } else {
        unsigned tcol = changed ? COL_CHANGED : sel ? COL_TEXT : COL_DIM;
        draw_target(tx, y + 14, S.edit.target[i] & RM_GAME_TARGETS, S.edit.then[i] & RM_GAME_TARGETS, tcol, tw);
    }
}

static void column_heads(int x)
{
    gfx_text(x + 8, HEADER_H + 14, "Input", COL_DIM, SMALL_SZ, ALIGN_LEFT);
    gfx_text(x + 92, HEADER_H + 14, "Game sees", COL_DIM, SMALL_SZ, ALIGN_LEFT);
}

/* A page-2 slider row: section label above, then name, value and a meter. */
static void draw_slider(int y, const char *section, const char *label, const char *value,
                        int sel, int changed, int amount, int full)
{
    const int row_h = 20;
    gfx_text(16, y - 2, section, COL_DIM, SMALL_SZ, ALIGN_LEFT);
    if (sel) gfx_rect(8, y + 2, SCREEN_W - 16, row_h - 2, COL_SEL);
    gfx_text(16, y + 16, label, COL_TEXT, TEXT_SZ, ALIGN_LEFT);
    gfx_text(8 + 92 + 60, y + 16, value, changed ? COL_CHANGED : sel ? COL_TEXT : COL_DIM, TEXT_SZ, ALIGN_LEFT);
    const int mx = 8 + 92 + 120, mw = SCREEN_W - mx - 20, my = y + 8;
    gfx_rect(mx, my, mw, 6, COL_BAR);
    gfx_rect(mx, my, mw * amount / full, 6, changed ? COL_CHANGED : COL_DIM);
}

static void editor_draw(void)
{
    char sub[200];
    snprintf(sub, sizeof(sub), "Editing '%s' for %s", S.edit_name, cur_title()->name);
    draw_header(sub);
    draw_hints(SCREEN_W - 10, 13, ALIGN_RIGHT, edit_page() ? "{L}{R} Page 2/2" : "{L}{R} Page 1/2", COL_HINT);

    const int col_w = (SCREEN_W - 24) / 2;
    const int row_h = 20;
    const int y0 = HEADER_H + 18;

    if (!edit_page()) {
        /* Two columns of 8: d-pad and face buttons; shoulders, Start/Select, stick. */
        column_heads(8);
        column_heads(8 + col_w + 8);
        for (int i = 0; i < RM_PAGE1_COUNT; i++) {
            int col = i / PAGE1_HALF, row = i % PAGE1_HALF;
            draw_button_row(i, 8 + col * (col_w + 8), y0 + row * row_h, col_w, row_h);
        }
    } else {
        column_heads(8);
        int y = y0;
        for (int i = RM_PAGE1_COUNT; i < RM_NUM_BUTTONS; i++, y += row_h)
            draw_button_row(i, 8, y, col_w, row_h);

        /* Stick threshold: a meter from 0 (centre) to 1 (edge). */
        y += 12;
        char t[16];
        rm_format_threshold(S.edit.threshold, t, sizeof(t));
        draw_slider(y, "Analog stick", "Stick threshold", t, S.edit_sel == EDIT_THRESHOLD,
                    S.edit.threshold != RM_THRESHOLD_DEFAULT, S.edit.threshold, 100);

        /* Chord delay: a meter from 0 to the maximum. */
        y += row_h + 14;
        snprintf(t, sizeof(t), "%d ms", S.edit.chord_delay);
        draw_slider(y, "Chords", "Chord delay", t, S.edit_sel == EDIT_CHORD_DELAY,
                    S.edit.chord_delay != RM_CHORD_DELAY_DEFAULT, S.edit.chord_delay, RM_CHORD_DELAY_MAX);

        /* Right column: what page 2 is for. */
        int rx = 8 + col_w + 16;
        gfx_text(rx, y0 + 14, "System buttons can be remapped", COL_DIM, SMALL_SZ, ALIGN_LEFT);
        gfx_text(rx, y0 + 30, "to game buttons or the stick.", COL_DIM, SMALL_SZ, ALIGN_LEFT);
        gfx_text(rx, y0 + 52, "Mapped ones stop their system job", COL_DIM, SMALL_SZ, ALIGN_LEFT);
        gfx_text(rx, y0 + 68, "(volume, brightness...) in this game.", COL_DIM, SMALL_SZ, ALIGN_LEFT);
    }

    /* Context line for the selected row, on its own panel above the footer. */
    const char *note = NULL;
    char buf[160];
    unsigned m = S.edit_sel < RM_NUM_BUTTONS ? rm_buttons[S.edit_sel].mask : 0;
    if (S.capturing) {
        snprintf(buf, sizeof(buf), "For %s: press 1-2 inputs (together = A + B, in turn = A -> B), then release. 5s to cancel.",
                 rm_buttons[S.edit_sel].label);
        note = buf;
    } else if (S.edit_sel == EDIT_THRESHOLD) {
        note = "How far the stick must be pushed (0 = centre, 1 = edge) for a Stick input to count.";
    } else if (S.edit_sel == EDIT_CHORD_DELAY) {
        note = "For a chord pressed in order (A -> B): how long after A the game sees B.";
    } else if (m & RM_SYSTEM_BUTTONS) {
        note = "If mapped, this button stops doing its system job while this game runs.";
    } else if (m & RM_STICK_DIRS) {
        note = "Pushed past the stick threshold, this sends what's mapped instead of moving the stick.";
    }
    if (note) {
        const int nh = 18, ny = SCREEN_H - FOOTER_H - nh - 2;
        gfx_rect(4, ny, SCREEN_W - 8, nh, COL_DIALOG);
        gfx_text_clip(10, ny + 13, note, S.capturing ? COL_ACCENT : COL_DIM, SMALL_SZ, SCREEN_W - 20);
        g_toast_bottom = ny - 2;
    }

    if (S.edit_sel == EDIT_THRESHOLD || S.edit_sel == EDIT_CHORD_DELAY)
        draw_footer("Left/Right Change  {S} Reset  {SELECT} Reset all  {START} Save  {BACK} Cancel");
    else
        draw_footer("{OK} Set  {S} Reset  {T} None  {SELECT} Reset all  {START} Save  {BACK} Cancel");
}

/* ---- confirm ------------------------------------------------------------ */

static void confirm(Mode ret, ConfirmFn fn, const char *text, const char *detail)
{
    rm_strlcpy(S.confirm_text, text, sizeof(S.confirm_text));
    rm_strlcpy(S.confirm_detail, detail ? detail : "", sizeof(S.confirm_detail));
    S.confirm_fn = fn;
    S.confirm_return = ret;
    S.mode = MODE_CONFIRM;
}

static void confirm_update(void)
{
    if (S.in.pressed & S.in.accept) {
        snd(SND_DECIDE);
        S.mode = S.confirm_return;
        S.confirm_fn();
    } else if (S.in.pressed & S.in.cancel) {
        snd(SND_CANCEL);
        S.mode = S.confirm_return;
    }
}

static void confirm_draw(void)
{
    int x, y;
    const int w = 380, h = 100;
    draw_dialog_box(w, h, &x, &y);
    gfx_text(SCREEN_W / 2, y + 28, S.confirm_text, COL_TEXT, TEXT_SZ, ALIGN_CENTER);
    if (S.confirm_detail[0])
        text_center_clip(SCREEN_W / 2, y + 50, S.confirm_detail, COL_ACCENT, TEXT_SZ, w - 24);
    draw_hints(SCREEN_W / 2, y + h - 18, ALIGN_CENTER, "{OK} Yes        {BACK} No", COL_HINT);
}

static void do_delete(void)
{
    if (store_delete_profile(&S.store, S.pending) < 0)
        toast(COL_WARN, "Could not delete '%s' (error %08X)", S.pending, store_last_error());
    else
        toast(COL_DIM, "Deleted '%s'", S.pending);
    if (S.pick_sel > S.store.profile_count) S.pick_sel = S.store.profile_count;
}

/* ---- unsaved changes ---------------------------------------------------- */

/* Leaving the editor with changes: Save / Discard / Cancel, picked with
 * Left/Right and the accept button; the cancel button means Cancel. */
static const char *const g_unsaved_labels[UNSAVED_COUNT] = { "Save", "Discard", "Cancel" };

static void unsaved_update(void)
{
    unsigned p = S.in.pressed;
    if (p & PSP_CTRL_LEFT)  S.unsaved_sel = (S.unsaved_sel + UNSAVED_COUNT - 1) % UNSAVED_COUNT;
    if (p & PSP_CTRL_RIGHT) S.unsaved_sel = (S.unsaved_sel + 1) % UNSAVED_COUNT;

    int choice = -1;
    if (p & S.in.cancel) choice = UNSAVED_CANCEL;
    else if (p & S.in.accept) choice = S.unsaved_sel;
    if (choice < 0) return;
    snd(choice == UNSAVED_CANCEL ? SND_CANCEL : SND_DECIDE);

    /* Back to the editor first: Save stays there if writing fails. */
    S.mode = MODE_EDIT;
    if (choice == UNSAVED_SAVE) editor_close(1);
    else if (choice == UNSAVED_DISCARD) editor_close(0);
    else input_wait_release(&S.in);
}

static void unsaved_draw(void)
{
    int x, y;
    const int w = 340, h = 104;
    draw_dialog_box(w, h, &x, &y);
    gfx_text(SCREEN_W / 2, y + 28, "You have unsaved changes", COL_TEXT, TEXT_SZ, ALIGN_CENTER);
    char detail[64];
    snprintf(detail, sizeof(detail), "to '%s'.", S.edit_name);
    text_center_clip(SCREEN_W / 2, y + 48, detail, COL_ACCENT, TEXT_SZ, w - 24);

    const int bw = 90, bh = 22, gap = 12;
    int bx = (SCREEN_W - (UNSAVED_COUNT * bw + (UNSAVED_COUNT - 1) * gap)) / 2, by = y + h - bh - 14;
    for (int i = 0; i < UNSAVED_COUNT; i++, bx += bw + gap) {
        int sel = i == S.unsaved_sel;
        gfx_rect(bx, by, bw, bh, sel ? COL_SEL : COL_PANEL);
        gfx_text(bx + bw / 2, by + 15, g_unsaved_labels[i], sel ? COL_TEXT : COL_DIM, TEXT_SZ, ALIGN_CENTER);
    }
}

/* ---- game list --------------------------------------------------------- */

static void titles_draw(void)
{
    draw_header("Choose a game to pick or set up its button remapping.");
    if (S.titles.count == 0) {
        gfx_text(SCREEN_W / 2, 120, "No games found.", COL_TEXT, TEXT_SZ, ALIGN_CENTER);
        gfx_text(SCREEN_W / 2, 142, "Looked in ISO/ and PSP/GAME/ on ms0: and ef0:", COL_DIM, SMALL_SZ, ALIGN_CENTER);
    }
    for (int i = 0; i < LIST_ROWS && S.top + i < S.titles.count; i++) {
        int idx = S.top + i;
        const Title *t = &S.titles.items[idx];
        int sel = idx == S.sel;
        draw_row_bg(i, sel);
        int y = row_text_y(i);
        gfx_text_clip(12, y, t->name, t->pending ? COL_DIM : COL_TEXT, TEXT_SZ, 250);
        if (t->in_drive)
            draw_umd_tag(270, i);
        else
            gfx_text(270, y, title_type_name(t->type), sel ? COL_TEXT : COL_DIM, SMALL_SZ, ALIGN_LEFT);
        if (t->pending) continue;
        const char *active = store_get_assignment(&S.store, t->key);
        if (active)
            gfx_text_clip(332, y, active, COL_CHANGED, SMALL_SZ, SCREEN_W - 332 - 12);
        else
            gfx_text(332, y, "-", COL_DIM, SMALL_SZ, ALIGN_LEFT);
    }
    draw_scrollbar(S.top, S.titles.count);
    draw_footer("{OK} Choose remapping   {START} Exit");
}

static void titles_update(void)
{
    unsigned p = S.in.pressed;
    if (p & PSP_CTRL_START) {
        S.running = 0;
        return;
    }
    list_move(&S.sel, &S.top, S.titles.count, p);
    if (S.titles.count == 0 || !(p & S.in.accept) || cur_title()->pending) return;
    snd(SND_DECIDE);

    const Title *t = cur_title();
    store_load_game(&S.store, t->key);
    store_load_settings(&S.store, &S.settings);
    const char *active = store_get_assignment(&S.store, t->key);
    S.pick_sel = 0;
    S.pick_top = 0;
    for (int i = 0; active && i < S.store.profile_count; i++)
        if (rm_strieq(S.store.profiles[i], active)) S.pick_sel = i + 1;
    S.mode = MODE_PICK;
}

/* ---- remapping picker for one game ------------------------------------- */

/* Rows: 0 = no remapping, 1..n = this game's remappings, n+1 = new, n+2 = in-game switching. */
static int pick_count(void) { return S.store.profile_count + 3; }
static int pick_new_row(void) { return S.store.profile_count + 1; }
static int pick_switch_row(void) { return S.store.profile_count + 2; }
static int pick_is_profile(int i) { return i > 0 && i < pick_new_row(); }

static void switch_open(void);
static void combo_label(rm_u32 m, const char *none, char *out, int size);

/* "L + R, hold 1.0 s", "Note, at once" or "Off". */
static void switch_summary(const RmSettings *st, char *out, int size)
{
    if (!st->switch_button) {
        rm_strlcpy(out, "Off", size);
        return;
    }
    char label[64];
    combo_label(st->switch_button, "None", label, sizeof(label));
    if (!st->switch_hold) {
        snprintf(out, size, "%s, at once", label);
    } else {
        char h[8];
        rm_format_hold(st->switch_hold, h, sizeof(h));
        snprintf(out, size, "%s, hold %s s", label, h);
    }
}

static void pick_update(void)
{
    unsigned p = S.in.pressed;
    int count = pick_count();
    list_move(&S.pick_sel, &S.pick_top, count, p & (PSP_CTRL_UP | PSP_CTRL_DOWN));
    const Title *t = cur_title();
    int sel = S.pick_sel;

    if (p & S.in.cancel) {
        snd(SND_CANCEL);
        S.mode = MODE_LIST;
        return;
    }
    if (p & S.in.accept) {
        snd(sel == pick_new_row() ? SND_POPUP : SND_DECIDE);   /* "+ New remapping..." */
        if (sel == pick_switch_row()) {
            switch_open();
        } else if (sel == 0) {
            if (store_set_assignment(&S.store, t->key, NULL) < 0)
                toast(COL_WARN, "Could not write titles.txt (error %08X)", store_last_error());
            else
                toast(COL_DIM, "No remapping for %s", t->name);
            S.mode = MODE_LIST;
        } else if (sel == pick_new_row()) {
            char suggestion[RM_NAME_MAX], name[RM_NAME_MAX];
            suggest_name(suggestion);
            if (ask_name("Name for this remapping", suggestion, NULL, name))
                editor_open(name, 1);
        } else {
            const char *name = S.store.profiles[sel - 1];
            if (store_set_assignment(&S.store, t->key, name) < 0)
                toast(COL_WARN, "Could not write titles.txt (error %08X)", store_last_error());
            else
                toast(COL_CHANGED, "%s now uses '%s'", t->name, name);
            S.mode = MODE_LIST;
        }
        return;
    }
    if (!pick_is_profile(sel)) return;
    const char *name = S.store.profiles[sel - 1];

    if (p & PSP_CTRL_TRIANGLE) {
        snd(SND_DECIDE);
        editor_open(name, 0);
    } else if (p & PSP_CTRL_SQUARE) {
        snd(SND_POPUP);
        rm_strlcpy(S.pending, name, sizeof(S.pending));
        char detail[128];
        snprintf(detail, sizeof(detail), "'%s'?", name);
        confirm(MODE_PICK, do_delete, "Delete this remapping", detail);
    } else if (p & PSP_CTRL_SELECT) {
        snd(SND_DECIDE);
        char newname[RM_NAME_MAX];
        rm_strlcpy(S.pending, name, sizeof(S.pending));
        if (ask_name("Rename remapping", S.pending, S.pending, newname) && !rm_strieq(newname, S.pending)) {
            if (store_rename_profile(&S.store, S.pending, newname) < 0)
                toast(COL_WARN, "Could not rename '%s' (error %08X)", S.pending, store_last_error());
            for (int i = 0; i < S.store.profile_count; i++)
                if (rm_strieq(S.store.profiles[i], newname)) S.pick_sel = i + 1;
        }
    }
}

static void pick_draw(void)
{
    int x, y;
    const int w = 420, h = 46 + PICK_ROWS * ROW_H + 30;
    draw_dialog_box(w, h, &x, &y);
    const Title *t = cur_title();
    gfx_text_clip(x + 10, y + 18, t->name, COL_TEXT, TEXT_SZ, w - 20);
    gfx_text(x + 10, y + 34, t->key, COL_DIM, SMALL_SZ, ALIGN_LEFT);

    const char *active = store_get_assignment(&S.store, t->key);
    int count = pick_count();
    if (S.pick_sel < S.pick_top) S.pick_top = S.pick_sel;
    if (S.pick_sel >= S.pick_top + PICK_ROWS) S.pick_top = S.pick_sel - PICK_ROWS + 1;
    for (int i = 0; i < PICK_ROWS && S.pick_top + i < count; i++) {
        int idx = S.pick_top + i;
        int ry = y + 42 + i * ROW_H;
        const char *label;
        unsigned col = COL_TEXT;
        int current = 0;
        if (idx == 0) { label = "No remapping"; current = !active; }
        else if (idx == pick_new_row()) { label = "+ New remapping..."; col = COL_ACCENT; }
        else if (idx == pick_switch_row()) label = "In-game switching";
        else { label = S.store.profiles[idx - 1]; current = active && rm_strieq(active, label); }
        if (idx == S.pick_sel) gfx_rect(x + 4, ry, w - 8, ROW_H - 1, COL_SEL);
        if (idx == pick_switch_row()) {
            /* A setting, not a remapping: a rule above it, its value on the right. */
            gfx_rect(x + 10, ry - 1, w - 20, 1, COL_PANEL);
            char v[96];
            switch_summary(&S.settings, v, sizeof(v));
            gfx_text_clip(x + 14, ry + 14, label, col, TEXT_SZ, 150);
            /* Right-aligned; a long combo is clipped instead of running into the label. */
            unsigned vc = S.settings.switch_button ? COL_CHANGED : COL_DIM;
            const int room = w - 12 - 170;
            if (gfx_text_width(v, SMALL_SZ) > room)
                gfx_text_clip(x + w - 12 - room, ry + 14, v, vc, SMALL_SZ, room);
            else
                gfx_text(x + w - 12, ry + 14, v, vc, SMALL_SZ, ALIGN_RIGHT);
            continue;
        }
        gfx_text_clip(x + 14, ry + 14, label, col, TEXT_SZ, w - 90);
        if (current) gfx_text(x + w - 12, ry + 14, "in use", COL_CHANGED, SMALL_SZ, ALIGN_RIGHT);
    }
    if (count > PICK_ROWS) {
        gfx_text(x + w - 12, y + 18, S.pick_top > 0 ? "more above" : "", COL_DIM, SMALL_SZ, ALIGN_RIGHT);
        if (S.pick_top + PICK_ROWS < count)
            gfx_text(x + w - 12, y + 34, "more below", COL_DIM, SMALL_SZ, ALIGN_RIGHT);
    }

    const char *hints = pick_is_profile(S.pick_sel)
        ? "{OK} Use   {T} Edit   {S} Delete   {SELECT} Rename   {BACK} Back"
        : S.pick_sel == 0 ? "{OK} Use   {BACK} Back"
        : S.pick_sel == pick_switch_row() ? "{OK} Set up   {BACK} Back" : "{OK} Create   {BACK} Back";
    draw_hints(x + w / 2, y + h - 15, ALIGN_CENTER, hints, COL_HINT);
}

static void draw_pick_bg(void)
{
    titles_draw();
    pick_draw();
}

/* ---- in-game switching -------------------------------------------------- */

/*
 * Two rows: the switch combo, recorded like a remapping (press 1-3 buttons
 * together, release), and the hold time. Changes are saved on leaving.
 * Note/Screen/Vol are read through ARK's kernel bridge (input_all_buttons).
 */
enum { SW_ROW_BUTTON, SW_ROW_HOLD, SW_ROWS };

/* "L + R + Note" with UI labels, or `none`. */
static void combo_label(rm_u32 m, const char *none, char *out, int size)
{
    int n = 0;
    out[0] = '\0';
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        if (!(m & rm_buttons[i].mask)) continue;
        n += snprintf(out + n, n < size ? size - n : 0, "%s%s", n ? " + " : "", rm_buttons[i].label);
    }
    if (!n) rm_strlcpy(out, none, size);
}

static void switch_open(void)
{
    S.sw = S.settings;
    S.sw_saved = S.settings;
    S.sw_sel = SW_ROW_BUTTON;
    S.capturing = 0;
    S.mode = MODE_SWITCH;
}

static void switch_close(void)
{
    S.mode = MODE_PICK;
    if (!memcmp(&S.sw, &S.sw_saved, sizeof(S.sw)))
        return;
    if (store_save_settings(&S.store, &S.sw) < 0) {
        toast(COL_WARN, "Could not save the settings (error %08X)", store_last_error());
        return;
    }
    S.settings = S.sw;
    if (S.sw.switch_button)
        toast(COL_CHANGED, "In-game switching set for %s", cur_title()->name);
    else
        toast(COL_DIM, "In-game switching off for %s", cur_title()->name);
}

static void switch_update(void)
{
    if (S.capturing) {
        unsigned held = input_all_buttons() & RM_SWITCH_BUTTONS;
        if (S.capturing == 1) {           /* wait for everything to be released */
            if (!held) S.capturing = 2;
            return;
        }
        if (held) {
            /* Everything pressed together counts, up to the limit. */
            unsigned fresh = held & ~S.cap_mask;
            int room = RM_SWITCH_MAX_INPUTS - rm_count_inputs(S.cap_mask);
            while (fresh && rm_count_inputs(fresh) > room)
                fresh &= fresh - 1;       /* keep the lowest bits that fit */
            if ((fresh | S.cap_mask) & RM_SYSTEM_BUTTONS && !(S.cap_mask & RM_SYSTEM_BUTTONS))
                app_log("switch: recorded a system button (%06X)", fresh);
            S.cap_mask |= fresh;
            S.cap_frames = 0;
        } else if (S.cap_mask) {          /* released: commit */
            snd(SND_POPUP);
            S.sw.switch_button = S.cap_mask;
            S.capturing = 0;
            input_wait_release(&S.in);
        } else if (++S.cap_frames > CAPTURE_TIMEOUT_FRAMES) {
            S.capturing = 0;
            input_wait_release(&S.in);
        }
        return;
    }

    unsigned p = S.in.pressed;
    if (p & (PSP_CTRL_UP | PSP_CTRL_DOWN))
        S.sw_sel = (S.sw_sel + 1) % SW_ROWS;

    if (S.sw_sel == SW_ROW_HOLD && S.sw.switch_button) {
        int h = S.sw.switch_hold;
        if (p & PSP_CTRL_LEFT)  h--;
        if (p & PSP_CTRL_RIGHT) h++;
        if (h < 0) h = 0;
        if (h > RM_SWITCH_HOLD_MAX) h = RM_SWITCH_HOLD_MAX;
        S.sw.switch_hold = h;
    }

    if ((p & S.in.accept) && S.sw_sel == SW_ROW_BUTTON) {
        snd(SND_DECIDE);
        S.capturing = 1;
        S.cap_mask = 0;
        S.cap_frames = 0;
        input_all_ok();                   /* looks the driver up (and logs) once */
    } else if ((p & PSP_CTRL_TRIANGLE) && S.sw_sel == SW_ROW_BUTTON) {
        snd(SND_DECIDE);
        S.sw.switch_button = 0;
    } else if ((p & PSP_CTRL_SQUARE) && S.sw_sel == SW_ROW_HOLD) {
        snd(SND_DECIDE);
        S.sw.switch_hold = RM_SWITCH_HOLD_DEFAULT;
    } else if (p & S.in.cancel) {
        snd(SND_CANCEL);
        switch_close();
    }
}

static void switch_draw(void)
{
    int x, y;
    const int w = 440, h = 196;
    draw_dialog_box(w, h, &x, &y);
    gfx_text(x + 10, y + 18, "In-game switching", COL_TEXT, TEXT_SZ, ALIGN_LEFT);
    gfx_text_clip(x + 10, y + 34, cur_title()->name, COL_DIM, SMALL_SZ, w - 20);

    const int rx = x + 4, rw = w - 8, vx = x + 150;
    int ry = y + 44;
    int on = S.sw.switch_button != 0;
    int cap = S.capturing != 0;
    char v[64];

    /* The combo, highlighted like an editor row while recording. */
    if (S.sw_sel == SW_ROW_BUTTON) gfx_rect(rx, ry, rw, ROW_H - 1, cap ? COL_ACCENT : COL_SEL);
    gfx_text(x + 14, ry + 14, "Switch button", cap ? COL_BG : COL_TEXT, TEXT_SZ, ALIGN_LEFT);
    if (cap) combo_label(S.cap_mask, "Press...", v, sizeof(v));
    else combo_label(S.sw.switch_button, "None", v, sizeof(v));
    gfx_text_clip(vx, ry + 14, v, cap ? COL_BG : on ? COL_CHANGED : COL_DIM, TEXT_SZ, x + w - 12 - vx);

    ry += ROW_H;
    if (S.sw_sel == SW_ROW_HOLD) gfx_rect(rx, ry, rw, ROW_H - 1, COL_SEL);
    gfx_text(x + 14, ry + 14, "Hold to switch", on ? COL_TEXT : COL_DIM, TEXT_SZ, ALIGN_LEFT);
    char hs[8];
    rm_format_hold(S.sw.switch_hold, hs, sizeof(hs));
    snprintf(v, sizeof(v), S.sw.switch_hold ? "%s s" : "%s s (at once)", hs);
    gfx_text(vx, ry + 14, v, on ? COL_TEXT : COL_DIM, TEXT_SZ, ALIGN_LEFT);
    const int mx = x + w - 120, mw = 100;
    gfx_rect(mx, ry + 7, mw, 6, COL_BAR);
    gfx_rect(mx, ry + 7, mw * S.sw.switch_hold / RM_SWITCH_HOLD_MAX, 6, on ? COL_CHANGED : COL_DIM);

    /* What it does. */
    const char *lines[5];
    int n = 0;
    char warn[80] = "";
    unsigned col = COL_DIM;
    if (cap) {
        col = COL_ACCENT;
        lines[n++] = "Press 1-3 buttons together, then release. 5s to cancel.";
        if (!input_all_ok())
            lines[n++] = "Note, Screen and Vol can't be read here on this system.";
    } else if (!on) {
        lines[n++] = "Record a button or combo that switches this game to";
        lines[n++] = "its next remapping while you play. A notice shows which.";
    } else {
        lines[n++] = S.sw.switch_hold ? "Hold it to switch to the next remapping, in list order."
                                      : "Press it to switch to the next remapping, in list order.";
        if (rm_count_inputs(S.sw.switch_button) > 1)
            lines[n++] = "Each button reaches the game until all are down.";
        if (S.sw.switch_hold)
            lines[n++] = "Let go sooner, and the game gets it as a short press.";
        if (S.sw.switch_button & RM_SYSTEM_BUTTONS)
            lines[n++] = "Note/Screen/Vol in it stop their system job in this game.";
        if (S.store.profile_count < 2)
            snprintf(warn, sizeof(warn), "This game has %d remapping%s: add another to switch.",
                     S.store.profile_count, S.store.profile_count == 1 ? "" : "s");
    }
    int ty = ry + ROW_H + 18;
    for (int i = 0; i < n; i++, ty += 15)
        gfx_text(x + 14, ty, lines[i], col, SMALL_SZ, ALIGN_LEFT);
    if (warn[0])
        gfx_text(x + 14, ty, warn, COL_WARN, SMALL_SZ, ALIGN_LEFT);

    if (!cap)
        draw_hints(x + w / 2, y + h - 15, ALIGN_CENTER,
                   S.sw_sel == SW_ROW_BUTTON ? "{OK} Record   {T} None   {BACK} Done"
                                             : "Left/Right Change   {S} Reset   {BACK} Done", COL_HINT);
}

/* ---- frame ------------------------------------------------------------- */

/*
 * The UMD row comes and goes with the disc, and is filled in once the drive has been
 * read; an ISO of the disc moves to the top and back. Rows shift: keep the same game
 * selected (cur_title() is also what the picker and editor work on). If the selected
 * row went away, the cursor stays where it was. Runs before update() snapshots the
 * selection, so the move doesn't play a cursor sound.
 */
static void umd_update(void)
{
    char key[RM_KEY_MAX] = "";
    if (S.titles.count && !cur_title()->pending)
        rm_strlcpy(key, cur_title()->key, sizeof(key));
    if (!scan_umd_update(&S.titles, S.mode != MODE_LIST && S.sel == 0))
        return;

    int found = 0;
    for (int i = 0; key[0] && i < S.titles.count; i++)
        if (strcmp(S.titles.items[i].key, key) == 0) { S.sel = i; found = 1; break; }
    if (!found && S.sel >= S.titles.count)
        S.sel = S.titles.count > 0 ? S.titles.count - 1 : 0;
    int max_top = S.titles.count - LIST_ROWS;
    if (S.top > max_top) S.top = max_top > 0 ? max_top : 0;
    list_move(&S.sel, &S.top, S.titles.count, 0);
}

static void update(void)
{
    umd_update();

    /* Anything the cursor or a slider moved, for the cursor sound. */
    const Mode mode = S.mode;
    const int before[] = { S.sel, S.pick_sel, S.edit_sel, S.unsaved_sel, S.edit.threshold, S.edit.chord_delay,
                           S.sw_sel, S.sw.switch_hold };
    g_sound_played = 0;

    switch (S.mode) {
    case MODE_EDIT:    editor_update(); break;
    case MODE_PICK:    pick_update(); break;
    case MODE_CONFIRM: confirm_update(); break;
    case MODE_UNSAVED: unsaved_update(); break;
    case MODE_SWITCH:  switch_update(); break;
    case MODE_LIST:    titles_update(); break;
    }

    const int after[] = { S.sel, S.pick_sel, S.edit_sel, S.unsaved_sel, S.edit.threshold, S.edit.chord_delay,
                          S.sw_sel, S.sw.switch_hold };
    if (!g_sound_played && S.mode == mode && memcmp(before, after, sizeof(before)) != 0)
        sound_play(SND_CURSOR);
}

static void draw(void)
{
    g_toast_bottom = SCREEN_H - FOOTER_H - 3;
    gfx_begin();
    switch (S.mode) {
    case MODE_EDIT:    editor_draw(); break;
    case MODE_PICK:    draw_pick_bg(); break;
    case MODE_CONFIRM: draw_pick_bg(); confirm_draw(); break;
    case MODE_UNSAVED: editor_draw(); unsaved_draw(); break;
    case MODE_SWITCH:  draw_pick_bg(); switch_draw(); break;
    case MODE_LIST:    titles_draw(); break;
    }
    draw_toast();
    gfx_end();
    if (S.toast_frames > 0) S.toast_frames--;
}

/* ---- scanning ---------------------------------------------------------- */

static unsigned int g_last_progress;

static void scan_progress(const char *path, int found)
{
    unsigned int now = sceKernelGetSystemTimeLow();
    if (now - g_last_progress < 100000) return; /* redraw at most 10x/s */
    g_last_progress = now;

    gfx_begin();
    gfx_text(SCREEN_W / 2, 120, "Looking for games...", COL_TEXT, TEXT_SZ, ALIGN_CENTER);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d found", found);
    gfx_text(SCREEN_W / 2, 142, buf, COL_DIM, SMALL_SZ, ALIGN_CENTER);
    const char *slash = strrchr(path, '/');
    gfx_text_clip(20, 170, slash ? slash + 1 : path, COL_DIM, SMALL_SZ, SCREEN_W - 40);
    gfx_end();
}

void ui_run(const char *self_path)
{
    memset(&S, 0, sizeof(S));
    S.running = 1;
    input_init(&S.in);

    if (store_init(&S.store) < 0)
        toast(COL_WARN, "Can't create %s", S.store.dir);
    sound_init(S.store.dir);

    char self_dir[256] = "";
    if (self_path) {
        rm_strlcpy(self_dir, self_path, sizeof(self_dir));
        char *slash = strrchr(self_dir, '/');
        if (slash) *slash = '\0';
    }
    scan_titles(&S.titles, self_dir[0] ? self_dir : NULL, scan_progress);

    while (S.running) {
        input_update(&S.in);
        update();
        draw();
    }

    sound_shutdown();
    scan_free(&S.titles);
    store_free(&S.store);
}
