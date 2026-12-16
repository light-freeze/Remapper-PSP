#include "remap.h"

const RmButton rm_buttons[RM_NUM_BUTTONS] = {
    { RM_UP,       "Up",       "Up"       },
    { RM_DOWN,     "Down",     "Down"     },
    { RM_LEFT,     "Left",     "Left"     },
    { RM_RIGHT,    "Right",    "Right"    },
    { RM_TRIANGLE, "Triangle", "Triangle" },
    { RM_CIRCLE,   "Circle",   "Circle"   },
    { RM_CROSS,    "Cross",    "Cross"    },
    { RM_SQUARE,   "Square",   "Square"   },
    { RM_LTRIGGER, "L",        "L"        },
    { RM_RTRIGGER, "R",        "R"        },
    { RM_START,    "Start",    "Start"    },
    { RM_SELECT,   "Select",   "Select"   },
    { RM_STICK_UP,    "StickUp",    "Stick Up"    },
    { RM_STICK_DOWN,  "StickDown",  "Stick Down"  },
    { RM_STICK_LEFT,  "StickLeft",  "Stick Left"  },
    { RM_STICK_RIGHT, "StickRight", "Stick Right" },
    { RM_VOLUP,    "VolUp",    "Vol +"    },
    { RM_VOLDOWN,  "VolDown",  "Vol -"    },
    { RM_NOTE,     "Note",     "Note"     },
    { RM_SCREEN,   "Screen",   "Screen"   },
};

/* ---- string helpers ---------------------------------------------------- */

static int rm_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int rm_upper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static int rm_space(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

int rm_strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

void rm_strlcpy(char *dst, const char *src, int size)
{
    int i = 0;
    if (size <= 0) return;
    for (; i < size - 1 && src[i]; i++) dst[i] = src[i];
    dst[i] = '\0';
}

int rm_strnieq(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        if (rm_lower((unsigned char)a[i]) != rm_lower((unsigned char)b[i])) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}

int rm_strieq(const char *a, const char *b)
{
    while (*a && rm_lower((unsigned char)*a) == rm_lower((unsigned char)*b)) { a++; b++; }
    return *a == '\0' && *b == '\0';
}

int rm_stricmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = rm_lower((unsigned char)*a), y = rm_lower((unsigned char)*b);
        if (x != y || !x) return x - y;
    }
}

int rm_is_gameid(const char *s)
{
    for (int i = 0; i < 4; i++)
        if (rm_upper((unsigned char)s[i]) < 'A' || rm_upper((unsigned char)s[i]) > 'Z') return 0;
    for (int i = 4; i < 9; i++)
        if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

void rm_key_normalize(char *s)
{
    int r = 0, w = 0;
    while (rm_space((unsigned char)s[r])) r++;
    while (s[r] == '/' || s[r] == '\\') r++;
    for (; s[r]; r++) {
        char c = s[r] == '\\' ? '/' : s[r];
        s[w++] = (char)rm_upper((unsigned char)c);
    }
    while (w > 0 && (rm_space((unsigned char)s[w - 1]) || s[w - 1] == '/')) w--;
    s[w] = '\0';
}

void rm_key_dirname(const char *key, char *out, int size)
{
    int i = 0;
    for (; key[i] && i < size - 1; i++)
        out[i] = key[i] == '/' ? '_' : key[i];
    out[i] = '\0';
}

/* Trim [*b, *e) in place. */
static void rm_trim(const char **b, const char **e)
{
    while (*b < *e && rm_space((unsigned char)**b)) (*b)++;
    while (*e > *b && rm_space((unsigned char)(*e)[-1])) (*e)--;
}

/* ---- buttons ----------------------------------------------------------- */

int rm_button_index(rm_u32 mask)
{
    for (int i = 0; i < RM_NUM_BUTTONS; i++)
        if (rm_buttons[i].mask == mask) return i;
    return -1;
}

static rm_u32 rm_button_by_name(const char *s, int len)
{
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        const char *n = rm_buttons[i].name;
        if (rm_strlen(n) == len && rm_strnieq(n, s, len)) return rm_buttons[i].mask;
    }
    /* Accept a few aliases people will naturally type. */
    if (len == 8 && rm_strnieq(s, "LTrigger", 8)) return RM_LTRIGGER;
    if (len == 8 && rm_strnieq(s, "RTrigger", 8)) return RM_RTRIGGER;
    if (len == 1 && rm_strnieq(s, "X", 1))        return RM_CROSS;
    if (len == 1 && rm_strnieq(s, "O", 1))        return RM_CIRCLE;
    return 0;
}

rm_u32 rm_parse_buttons(const char *s, int len, int *ok)
{
    rm_u32 mask = 0;
    const char *p = s, *end = s + len;
    if (ok) *ok = 1;

    while (p < end) {
        const char *q = p;
        while (q < end && *q != '+') q++;
        const char *b = p, *e = q;
        rm_trim(&b, &e);
        if (e > b) {
            if ((e - b) == 4 && rm_strnieq(b, "None", 4)) {
                /* explicit nothing */
            } else {
                rm_u32 m = rm_button_by_name(b, (int)(e - b));
                if (!m && ok) *ok = 0;
                mask |= m;
            }
        }
        p = q + 1;
    }
    return mask;
}

int rm_format_buttons(rm_u32 mask, char *out, int size)
{
    int n = 0;
    if (size <= 0) return 0;
    out[0] = '\0';
    if (!mask) {
        rm_strlcpy(out, "None", size);
        return rm_strlen(out);
    }
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        if (!(mask & rm_buttons[i].mask)) continue;
        const char *parts[2] = { n ? " + " : "", rm_buttons[i].name };
        for (int k = 0; k < 2; k++)
            for (const char *c = parts[k]; *c && n < size - 1; c++) out[n++] = *c;
    }
    out[n] = '\0';
    return n;
}

int rm_format_target(rm_u32 first, rm_u32 then, const char *sep, char *out, int size)
{
    int n = rm_format_buttons(first, out, size);
    if (!then) return n;
    for (const char *c = sep; *c && n < size - 1; c++) out[n++] = *c;
    out[n] = '\0';
    if (n < size - 1) n += rm_format_buttons(then, out + n, size - n);
    return n;
}

int rm_count_inputs(rm_u32 mask)
{
    int n = 0;
    for (; mask; mask &= mask - 1) n++;
    return n;
}

/* ---- profiles ---------------------------------------------------------- */

void rm_profile_default(RmProfile *p)
{
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        p->target[i] = rm_buttons[i].mask;
        p->then[i] = 0;
    }
    p->threshold = RM_THRESHOLD_DEFAULT;
    p->chord_delay = RM_CHORD_DELAY_DEFAULT;
}

int rm_profile_is_default(const RmProfile *p)
{
    if (p->threshold != RM_THRESHOLD_DEFAULT) return 0;
    if (p->chord_delay != RM_CHORD_DELAY_DEFAULT) return 0;
    for (int i = 0; i < RM_NUM_BUTTONS; i++)
        if (p->target[i] != rm_buttons[i].mask || p->then[i]) return 0;
    return 1;
}

/* Iterate "key = value" lines, skipping blanks and #/; comments. */
typedef void (*rm_kv_fn)(void *ctx, const char *k, int klen, const char *v, int vlen);

static void rm_parse_kv(const char *text, int len, rm_kv_fn fn, void *ctx)
{
    const char *p = text, *end = text + len;
    while (p < end) {
        const char *eol = p;
        while (eol < end && *eol != '\n') eol++;

        const char *b = p, *e = eol;
        rm_trim(&b, &e);
        if (b < e && *b != '#' && *b != ';') {
            const char *eq = b;
            while (eq < e && *eq != '=') eq++;
            if (eq < e) {
                const char *kb = b, *ke = eq, *vb = eq + 1, *ve = e;
                rm_trim(&kb, &ke);
                rm_trim(&vb, &ve);
                if (ke > kb) fn(ctx, kb, (int)(ke - kb), vb, (int)(ve - vb));
            }
        }
        p = eol + 1;
    }
}

typedef struct { RmProfile *p; int rules; } RmProfileCtx;

static void rm_profile_kv(void *vctx, const char *k, int klen, const char *v, int vlen)
{
    RmProfileCtx *ctx = vctx;
    if (klen == 14 && rm_strnieq(k, "StickThreshold", 14)) {
        int t = rm_parse_threshold(v, vlen);
        if (t >= 0) {
            ctx->p->threshold = t;
            ctx->rules++;
        }
        return;
    }
    if (klen == 10 && rm_strnieq(k, "ChordDelay", 10)) {
        int d = rm_parse_chord_delay(v, vlen);
        if (d >= 0) {
            ctx->p->chord_delay = d;
            ctx->rules++;
        }
        return;
    }
    rm_u32 src = rm_button_by_name(k, klen);
    int idx = rm_button_index(src);
    if (idx < 0) return;

    /* "<first> > <then>": an optional second, slightly later step. */
    int split = vlen;
    for (int i = 0; i < vlen; i++)
        if (v[i] == '>') { split = i; break; }

    int ok, ok2 = 1;
    rm_u32 dst = rm_parse_buttons(v, split, &ok);
    rm_u32 then = split < vlen ? rm_parse_buttons(v + split + 1, vlen - split - 1, &ok2) : 0;
    if (!ok || !ok2) return;
    dst &= RM_GAME_TARGETS;
    then &= RM_GAME_TARGETS & ~dst;
    if (!dst && then) { dst = then; then = 0; }   /* "None > X" is just X */
    ctx->p->target[idx] = dst;
    ctx->p->then[idx] = then;
    ctx->rules++;
}

int rm_profile_parse(RmProfile *p, const char *text, int len)
{
    RmProfileCtx ctx = { p, 0 };
    rm_profile_default(p);
    rm_parse_kv(text, len, rm_profile_kv, &ctx);
    return ctx.rules;
}

void rm_table_build(RmTable *t, const RmProfile *p)
{
    t->sources = 0;
    t->count = 0;
    t->stick_sources = 0;
    t->stick_targets = 0;
    t->chords = 0;
    t->threshold = p->threshold;
    t->chord_delay_us = (unsigned int)p->chord_delay * 1000u;
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        rm_u32 src = rm_buttons[i].mask;
        /* System buttons' default target is themselves, which masks to 0:
         * the game never sees them unless they're mapped to a game button. */
        rm_u32 dst = p->target[i] & RM_GAME_TARGETS;
        rm_u32 then = p->then[i] & RM_GAME_TARGETS & ~dst;
        if (dst == src && !then) continue;
        if (!(src & RM_SYSTEM_BUTTONS)) t->sources |= src; /* system bits are always stripped */
        if (src & RM_STICK_DIRS) t->stick_sources |= src;
        t->stick_targets |= (dst | then) & RM_STICK_DIRS;
        if (dst || then) {
            t->src[t->count] = src;
            t->dst[t->count] = dst ? dst : then;
            t->then[t->count] = dst ? then : 0;
            if (t->then[t->count]) t->chords++;
            t->count++;
        }
    }
}

rm_u32 rm_table_apply_timed(const RmTable *t, RmChordState *st, rm_u32 raw, unsigned int now_us,
                            rm_u32 *forced)
{
    rm_u32 out = raw & ~(t->sources | RM_SYSTEM_BUTTONS);
    rm_u32 f = 0;
    for (int i = 0; i < t->count; i++) {
        int down = (raw & t->src[i]) != 0;
        if (!t->then[i]) {
            if (down) f |= t->dst[i];
            continue;
        }
        RmChordState *c = &st[i];
        if (down && !c->active) {
            c->active = 1;
            c->start_us = now_us;
        }
        if (!c->active) continue;
        unsigned int el = now_us - c->start_us;
        if (!down && el >= t->chord_delay_us + RM_CHORD_HOLD_US) {
            c->active = 0;   /* released, and the chord has fully played */
            continue;
        }
        f |= t->dst[i];
        if (el >= t->chord_delay_us) f |= t->then[i];
    }
    if (forced) *forced = f & RM_STICK_DIRS;
    return out | f;
}

/* ---- analog stick ------------------------------------------------------ */

/* `amount` is how far the stick is pushed that way, 0..128. */
static int rm_dir_on(int amount, int threshold, int was_on)
{
    int t = was_on ? threshold - RM_THRESHOLD_HYST : threshold;
    if (t < 1) t = 1;
    return amount * 100 >= t * 127;
}

rm_u32 rm_stick_dirs(int lx, int ly, int threshold, rm_u32 prev)
{
    int x = lx - 128, y = ly - 128;
    rm_u32 d = 0;
    if (x > 0 && rm_dir_on(x,  threshold, prev & RM_STICK_RIGHT)) d |= RM_STICK_RIGHT;
    if (x < 0 && rm_dir_on(-x, threshold, prev & RM_STICK_LEFT))  d |= RM_STICK_LEFT;
    if (y > 0 && rm_dir_on(y,  threshold, prev & RM_STICK_DOWN))  d |= RM_STICK_DOWN;
    if (y < 0 && rm_dir_on(-y, threshold, prev & RM_STICK_UP))    d |= RM_STICK_UP;
    return d;
}

void rm_stick_output(const RmTable *t, rm_u32 forced, unsigned char *lx, unsigned char *ly)
{
    int x = *lx - 128, y = *ly - 128;

    /* A remapped direction no longer moves the stick that way. */
    if ((t->stick_sources & RM_STICK_RIGHT) && x > 0) x = 0;
    if ((t->stick_sources & RM_STICK_LEFT)  && x < 0) x = 0;
    if ((t->stick_sources & RM_STICK_DOWN)  && y > 0) y = 0;
    if ((t->stick_sources & RM_STICK_UP)    && y < 0) y = 0;

    int fx = !!(forced & RM_STICK_RIGHT) - !!(forced & RM_STICK_LEFT);
    int fy = !!(forced & RM_STICK_DOWN)  - !!(forced & RM_STICK_UP);
    if (fx && fy) {
        /* Diagonal: 127 * cos(45 deg), so it's no stronger than a real stick. */
        x = fx * 90;
        y = fy * 90;
    } else {
        if (fx) x = fx > 0 ? 127 : -128;
        if (fy) y = fy > 0 ? 127 : -128;
    }
    *lx = (unsigned char)(x + 128);
    *ly = (unsigned char)(y + 128);
}

int rm_parse_threshold(const char *s, int len)
{
    int i = 0, whole = 0, frac = 0, digits = 0, any = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') { whole = whole * 10 + (s[i] - '0'); i++; any = 1; }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            if (digits < 2) { frac = frac * 10 + (s[i] - '0'); digits++; }
            i++;
            any = 1;
        }
    }
    while (i < len && rm_space((unsigned char)s[i])) i++;
    if (!any || i != len || whole > 1) return -1;
    if (digits == 1) frac *= 10;
    int t = whole * 100 + frac;
    if (t < RM_THRESHOLD_MIN) t = RM_THRESHOLD_MIN;
    if (t > RM_THRESHOLD_MAX) t = RM_THRESHOLD_MAX;
    return t;
}

void rm_format_threshold(int threshold, char *out, int size)
{
    if (size < 5) { if (size > 0) out[0] = '\0'; return; }
    if (threshold < 0) threshold = 0;
    if (threshold > 100) threshold = 100;
    out[0] = (char)('0' + threshold / 100);
    out[1] = '.';
    out[2] = (char)('0' + threshold / 10 % 10);
    out[3] = (char)('0' + threshold % 10);
    out[4] = '\0';
}

int rm_parse_chord_delay(const char *s, int len)
{
    int i = 0, ms = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        if (ms < 100000) ms = ms * 10 + (s[i] - '0');
        i++;
    }
    if (i == 0) return -1;
    while (i < len && rm_space((unsigned char)s[i])) i++;
    if (i + 2 <= len && rm_strnieq(s + i, "ms", 2)) i += 2;
    while (i < len && rm_space((unsigned char)s[i])) i++;
    if (i != len) return -1;
    if (ms < RM_CHORD_DELAY_MIN) ms = RM_CHORD_DELAY_MIN;
    if (ms > RM_CHORD_DELAY_MAX) ms = RM_CHORD_DELAY_MAX;
    return ms;
}

/* ---- per-title settings ------------------------------------------------ */

void rm_settings_default(RmSettings *s)
{
    s->switch_button = 0;
    s->switch_hold = RM_SWITCH_HOLD_DEFAULT;
}

int rm_parse_hold(const char *s, int len)
{
    int i = 0, whole = 0, frac = 0, any = 0;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        if (whole < 1000) whole = whole * 10 + (s[i] - '0');
        i++;
        any = 1;
    }
    if (i < len && s[i] == '.') {
        i++;
        if (i < len && s[i] >= '0' && s[i] <= '9') { frac = s[i] - '0'; any = 1; }
        while (i < len && s[i] >= '0' && s[i] <= '9') i++;
    }
    while (i < len && rm_space((unsigned char)s[i])) i++;
    if (i < len && (s[i] == 's' || s[i] == 'S')) i++;
    while (i < len && rm_space((unsigned char)s[i])) i++;
    if (!any || i != len) return -1;
    int t = whole * 10 + frac;
    return t > RM_SWITCH_HOLD_MAX ? RM_SWITCH_HOLD_MAX : t;
}

void rm_format_hold(int tenths, char *out, int size)
{
    if (size < 5) { if (size > 0) out[0] = '\0'; return; }
    if (tenths < 0) tenths = 0;
    if (tenths > 99) tenths = 99;
    int n = 0;
    out[n++] = (char)('0' + tenths / 10);
    out[n++] = '.';
    out[n++] = (char)('0' + tenths % 10);
    out[n] = '\0';
}

static void rm_settings_kv(void *ctx, const char *k, int klen, const char *v, int vlen)
{
    RmSettings *s = ctx;
    if (klen == 12 && rm_strnieq(k, "SwitchButton", 12)) {
        int ok;
        rm_u32 b = rm_parse_buttons(v, vlen, &ok);
        /* 1-3 real buttons; anything else (the stick, too many) turns switching off. */
        int n = rm_count_inputs(b);
        s->switch_button = (ok && n >= 1 && n <= RM_SWITCH_MAX_INPUTS && !(b & ~RM_SWITCH_BUTTONS)) ? b : 0;
    } else if (klen == 10 && rm_strnieq(k, "SwitchHold", 10)) {
        int t = rm_parse_hold(v, vlen);
        if (t >= 0) s->switch_hold = t;
    }
}

void rm_settings_parse(RmSettings *s, const char *text, int len)
{
    rm_settings_default(s);
    rm_parse_kv(text, len, rm_settings_kv, s);
}

/* ---- titles ------------------------------------------------------------ */

typedef struct { const char *key; char *name; int size; int found; } RmTitleCtx;

static void rm_title_kv(void *vctx, const char *k, int klen, const char *v, int vlen)
{
    RmTitleCtx *ctx = vctx;
    if (ctx->found || klen >= RM_KEY_MAX) return;

    char key[RM_KEY_MAX];
    for (int i = 0; i < klen; i++) key[i] = k[i];
    key[klen] = '\0';
    rm_key_normalize(key);
    if (!rm_strieq(key, ctx->key)) return;

    int n = vlen < ctx->size - 1 ? vlen : ctx->size - 1;
    for (int i = 0; i < n; i++) ctx->name[i] = v[i];
    ctx->name[n] = '\0';
    ctx->found = n > 0;
}

int rm_titles_find(const char *text, int len, const char *key, char *name, int size)
{
    RmTitleCtx ctx = { key, name, size, 0 };
    rm_parse_kv(text, len, rm_title_kv, &ctx);
    return ctx.found;
}
