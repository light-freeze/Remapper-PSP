/*
 * sceCtrl hooks.
 *
 * We replace the *user-mode syscall* entries of sceCtrl (like ARK's vshctrl
 * does), so only what applications see changes. Kernel callers, including
 * ARK's exit combo and the system's volume handling, still see raw input.
 *
 * Each hook calls the original, then rewrites the returned samples in place.
 * Hooks run on the game's thread inside a syscall: keep them short, no I/O,
 * no allocation, tiny stack.
 */
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspctrl_kernel.h>
#include <pspsdk.h>

#include "ark.h"
#include "hooks.h"
#include "sysbtn.h"

#define CTRL_MODULE "sceController_Service"
#define CTRL_LIB    "sceCtrl"

#define NID_PEEK_POS   0x3A622550
#define NID_PEEK_NEG   0xC152080A
#define NID_READ_POS   0x1F803938
#define NID_READ_NEG   0x60B81F86
#define NID_PEEK_LATCH 0xB1D0E5CD
#define NID_READ_LATCH 0x0B588501


typedef int (*CtrlBufFn)(SceCtrlData *, int);
typedef int (*CtrlLatchFn)(SceCtrlLatch *);

volatile HookStats g_hook_stats;

static RmTable     g_table;
static int         g_want_system;  /* profile maps Vol/Note/Screen */
static int         g_want_stick;   /* profile reads or writes the stick */
static CtrlBufFn   g_peek_pos, g_peek_neg, g_read_pos, g_read_neg;
static CtrlLatchFn g_peek_latch, g_read_latch;
static unsigned int g_start_us;

/* Stick directions currently past the threshold (with hysteresis), and the
 * ones that turned on/off since the game's last ReadLatch. */
static rm_u32 g_stick_state, g_stick_made, g_stick_broke;
/* What the game saw as held at its last ReadLatch, after remapping. */
static rm_u32 g_latch_prev;
/* Chord playback, one per table entry. */
static RmChordState g_chords[RM_NUM_BUTTONS];

/* Whether the system has taken the game's buttons (Home dialog, screen off).
 * It does that through the driver's button mask, so Cross's mask mode differs
 * from what it was at launch. */
static int          g_mask_base;
static volatile int g_mask_mode;
static volatile int g_system_owns;
/* System buttons held when the system gave the buttons back were doing their
 * system job (e.g. volume in the Home dialog): the game doesn't see them until
 * they're let go and pressed again. */
static volatile rm_u32 g_sys_suppress;

int hooks_update_owner(void)
{
    int mode = sceCtrlGetButtonMask(PSP_CTRL_CROSS);
    int owns = mode != g_mask_base;
    g_mask_mode = mode;
    if (owns != g_system_owns) {
        if (!owns)
            g_sys_suppress = RM_SYSTEM_BUTTONS;   /* narrowed to the held ones on the next read */
        g_system_owns = owns;
        sysbtn_set_passthrough(owns);
    }
    return owns;
}

int hooks_mask_base(void) { return g_mask_base; }
int hooks_mask_mode(void) { return g_mask_mode; }

/* Apply the table; with chords, time-based (second step joins a bit later). */
static rm_u32 apply_now(rm_u32 raw, rm_u32 *forced)
{
    if (g_table.chords)
        return rm_table_apply_timed(&g_table, g_chords, raw, sceKernelGetSystemTimeLow(), forced);
    return rm_table_apply_ex(&g_table, raw, forced);
}

static inline int is_user_ptr(const void *p, unsigned int size)
{
    unsigned int a = (unsigned int)p;
    return a && !(a & 0x80000000) && !((a + size) & 0x80000000);
}

static void note_system(rm_u32 sys)
{
    if (!sys) return;
    g_hook_stats.system_bits_seen |= sys;
    g_hook_stats.system_samples++;
    if (!g_hook_stats.system_first_ms)
        g_hook_stats.system_first_ms = (sceKernelGetSystemTimeLow() - g_start_us) / 1000 + 1;
}

/*
 * Current controller state with kernel privileges (k1 = 0), so Vol/Note/Screen
 * aren't masked out. Peek doesn't consume the kernel's sample buffer, so the
 * system's own handling of those buttons is unaffected.
 */
static int peek_kernel(SceCtrlData *k)
{
    if (!g_peek_pos)
        return 0;
    u32 k1 = pspSdkSetK1(0);
    int r = g_peek_pos(k, 1);
    pspSdkSetK1(k1);
    if (r <= 0)
        return 0;
    note_system(k->Buttons & RM_SYSTEM_BUTTONS);
    return 1;
}

/* Vol/Note/Screen held now: from the wrapped system callbacks when we have
 * them (reliable, and the only option once they're blocked), else a peek. */
static rm_u32 system_buttons_raw(void)
{
    if (sysbtn_active()) {
        rm_u32 sys = sysbtn_state();
        note_system(sys);
        return sys;
    }
    SceCtrlData k;
    return peek_kernel(&k) ? k.Buttons & RM_SYSTEM_BUTTONS : 0;
}

/* What the game may see of them: minus the ones still suppressed. */
static rm_u32 system_buttons(void)
{
    rm_u32 sys = system_buttons_raw();
    rm_u32 sup = g_sys_suppress & sys;   /* released ones stop being suppressed */
    g_sys_suppress = sup;
    return sys & ~sup;
}

/* Stick position -> RM_STICK_* bits for remapped directions, tracking edges. */
static rm_u32 stick_update(int lx, int ly)
{
    if (!g_table.stick_sources)
        return 0;
    rm_u32 now = rm_stick_dirs(lx, ly, g_table.threshold, g_stick_state) & g_table.stick_sources;
    g_stick_made  |= now & ~g_stick_state;
    g_stick_broke |= g_stick_state & ~now;
    g_stick_state = now;
    return now;
}

static void remap_samples(SceCtrlData *pad, int count, int negative)
{
    if (count <= 0 || !is_user_ptr(pad, count * sizeof(SceCtrlData)))
        return;
    /* The system has the buttons: the game gets what the driver gives it
     * (nothing), not remapped Vol/Note/Screen or pushed stick directions. */
    if (hooks_update_owner())
        return;

    rm_u32 sys = g_want_system ? system_buttons() : 0;
    for (int i = 0; i < count; i++) {
        /* Only real button bits: in negative logic the unused high bits are
         * set, and those carry stick directions inside the table. */
        rm_u32 raw = (negative ? ~pad[i].Buttons : pad[i].Buttons) & RM_REAL_BUTTONS;
        raw |= sys | stick_update(pad[i].Lx, pad[i].Ly);

        rm_u32 forced;
        rm_u32 out = apply_now(raw, &forced) & RM_REAL_BUTTONS;
        if (g_want_stick)
            rm_stick_output(&g_table, forced, &pad[i].Lx, &pad[i].Ly);
        pad[i].Buttons = negative ? ~out : out;
    }
}

static int hook_peek_pos(SceCtrlData *pad, int count)
{
    int r = g_peek_pos(pad, count);
    g_hook_stats.peek_pos++;
    remap_samples(pad, r, 0);
    return r;
}

static int hook_peek_neg(SceCtrlData *pad, int count)
{
    int r = g_peek_neg(pad, count);
    g_hook_stats.peek_neg++;
    remap_samples(pad, r, 1);
    return r;
}

static int hook_read_pos(SceCtrlData *pad, int count)
{
    int r = g_read_pos(pad, count);
    g_hook_stats.read_pos++;
    remap_samples(pad, r, 0);
    return r;
}

static int hook_read_neg(SceCtrlData *pad, int count)
{
    int r = g_read_neg(pad, count);
    g_hook_stats.read_neg++;
    remap_samples(pad, r, 1);
    return r;
}

/*
 * Latch: instead of the current state, the latch functions report changes
 * since the game's last ReadLatch: uiMake = went down, uiBreak = went up,
 * uiPress = held now, uiRelease = not held now. The driver builds it from the
 * physical buttons only, so we rebuild it for what the game should see:
 *   - held now: the current state (kernel peek, so the stick and
 *     Vol/Note/Screen are included) run through the table;
 *   - went down / up: real button edges mapped through the table, edges of
 *     stick directions seen since the last ReadLatch, and the difference
 *     between what was held at the last ReadLatch and what's held now.
 * PeekLatch reports the same without resetting anything.
 */
static void remap_latch(SceCtrlLatch *l, int consume)
{
    if (!is_user_ptr(l, sizeof(*l)))
        return;
    if (hooks_update_owner())
        return;

    SceCtrlData k;
    rm_u32 raw_now, stick = 0;
    if (peek_kernel(&k)) {
        raw_now = k.Buttons & RM_GAME_BUTTONS;
        stick = stick_update(k.Lx, k.Ly);
    } else {
        raw_now = l->uiPress & RM_GAME_BUTTONS;
    }
    if (g_want_system)
        raw_now |= system_buttons();

    rm_u32 now = apply_now(raw_now | stick, 0) & RM_REAL_BUTTONS;
    rm_u32 made = rm_table_apply(&g_table, (l->uiMake & RM_REAL_BUTTONS) | g_stick_made) & RM_REAL_BUTTONS;
    rm_u32 brk  = rm_table_apply(&g_table, (l->uiBreak & RM_REAL_BUTTONS) | g_stick_broke) & RM_REAL_BUTTONS;
    if (g_table.chords) {
        /* A chord's inputs go down and up on their own schedule, not with the
         * source's edges: report them as made only once held, and as broken
         * only once let go (the now/prev diff below covers the rest). */
        rm_u32 chord_bits = 0;
        for (int i = 0; i < g_table.count; i++)
            if (g_table.then[i]) chord_bits |= g_table.dst[i] | g_table.then[i];
        made = (made & ~chord_bits) | (made & chord_bits & now);
        brk  = (brk & ~chord_bits) | (brk & chord_bits & ~now);
    }
    made |= now & ~g_latch_prev;
    brk  |= g_latch_prev & ~now;

    l->uiMake    = made;
    l->uiBreak   = brk;
    l->uiPress   = now;
    l->uiRelease = ~now;

    if (consume) {
        g_latch_prev = now;
        g_stick_made = 0;
        g_stick_broke = 0;
    }
}

static int hook_peek_latch(SceCtrlLatch *l)
{
    int r = g_peek_latch(l);
    g_hook_stats.peek_latch++;
    if (r >= 0)
        remap_latch(l, 0);
    return r;
}

static int hook_read_latch(SceCtrlLatch *l)
{
    int r = g_read_latch(l);
    g_hook_stats.read_latch++;
    if (r >= 0)
        remap_latch(l, 1);
    return r;
}

static int patch(unsigned int nid, void **orig, void *hook)
{
    void *fn = (void *)sctrlHENFindFunction(CTRL_MODULE, CTRL_LIB, nid);
    if (!fn)
        return 0;
    *orig = fn;
    sctrlHENPatchSyscall(fn, hook);
    return 1;
}

int hooks_install(const RmTable *table)
{
    g_table = *table;
    g_start_us = sceKernelGetSystemTimeLow();
    g_want_system = 0;
    for (int i = 0; i < table->count; i++)
        if (table->src[i] & RM_SYSTEM_BUTTONS)
            g_want_system = 1;
    g_want_stick = table->stick_sources || table->stick_targets;
    g_mask_base = sceCtrlGetButtonMask(PSP_CTRL_CROSS);
    g_mask_mode = g_mask_base;
    g_system_owns = 0;

    int n = 0;
    /* Resolve every original before any syscall is redirected. */
    n += patch(NID_PEEK_POS,   (void **)&g_peek_pos,   hook_peek_pos);
    n += patch(NID_PEEK_NEG,   (void **)&g_peek_neg,   hook_peek_neg);
    n += patch(NID_READ_POS,   (void **)&g_read_pos,   hook_read_pos);
    n += patch(NID_READ_NEG,   (void **)&g_read_neg,   hook_read_neg);
    n += patch(NID_PEEK_LATCH, (void **)&g_peek_latch, hook_peek_latch);
    n += patch(NID_READ_LATCH, (void **)&g_read_latch, hook_read_latch);
    sctrlFlushCache();
    return n;
}

static void unpatch(void *orig, void *hook)
{
    if (orig)
        sctrlHENPatchSyscall(hook, orig);   /* replaces only entries that still hold `hook` */
}

void hooks_uninstall(void)
{
    unpatch(g_peek_pos,   hook_peek_pos);
    unpatch(g_peek_neg,   hook_peek_neg);
    unpatch(g_read_pos,   hook_read_pos);
    unpatch(g_read_neg,   hook_read_neg);
    unpatch(g_peek_latch, hook_peek_latch);
    unpatch(g_read_latch, hook_read_latch);
    sctrlFlushCache();
}
