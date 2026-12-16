/*
 * Wrapping sceImpose's special-button callbacks.
 *
 * The controller driver keeps registered callbacks in slots of
 *     { u32 button_mask; void (*callback)(u32 cur, u32 last, void *arg); u32 gp; void *arg; }
 * and calls them from its vblank interrupt when a watched button changes,
 * with gp set to the owner's value. On 6.6x impose registers two: one for
 * Home/Screen/Note/Disc and one for Vol+/Vol-.
 *
 * We find those slots by scanning the driver's data for a callback pointer
 * into impose's code, preceded by a plausible button mask and followed by
 * impose's own gp value, then swap in our wrapper. The wrapper runs in
 * interrupt context with impose's gp: it must be tiny and must not use gp
 * (the plugin is built with -G0). Nothing is changed if any check fails.
 *
 * While the system has taken the game's buttons (Home dialog, screen off;
 * see sysbtn_set_passthrough) nothing is hidden, so Vol etc. work normally.
 *
 * impose's Vol callback only sets "Vol+/Vol- pressed" flags in its state
 * struct; its own thread then steps the volume for as long as a flag is set
 * and a kernel peek (which no button mask hides) shows the button held. So
 * when blocking resumes with Vol still held, we clear those flags, or the
 * volume keeps ramping. The flag is found by decoding the callback's first
 * instructions (see find_vol_flag); if they don't match, we don't touch it.
 */
#include <pspkernel.h>
#include <psploadcore.h>

#include "log.h"
#include "sysbtn.h"

/* Firmware 6.6x module record (layout as in ARK-4 common/include/module2.h). */
typedef struct {
    unsigned char pad0[0x68];
    unsigned int  gp_value;    /* 0x68 */
    unsigned int  text_addr;   /* 0x6C */
    unsigned int  text_size;   /* 0x70 */
    unsigned int  data_size;   /* 0x74 */
    unsigned int  bss_size;    /* 0x78 */
} FwModule;

typedef void (*BtnCallback)(unsigned int cur, unsigned int last, void *arg);

typedef struct {
    volatile unsigned int *slot;   /* address of the callback pointer */
    BtnCallback            orig;
    unsigned int           mask;   /* buttons this callback watches */
    volatile unsigned int  calls, hidden, passed;   /* diagnostics */
    volatile unsigned int  last_cur;
    unsigned int           seen;   /* the state impose was last shown */
    int                    primed;
} Wrap;

#define MAX_WRAPS 4
/* Bits a special-button mask may contain: Home, Hold, Wlan, Remote, Vol, Screen, Note, Disc, MS. */
#define SPECIAL_BITS 0x03FF0000u
#define VOL_BITS     0x00300000u   /* Vol+ | Vol-; also impose's press-flag bits */

static Wrap            g_wraps[MAX_WRAPS];
static int             g_wrap_count;
static volatile rm_u32 g_block;
static volatile rm_u32 g_state;
static volatile int    g_passthrough;

/* impose's Vol press flags: *g_vol_state + g_vol_flag_off (0 = not found). */
static const volatile unsigned int *g_vol_state;
static unsigned int                 g_vol_flag_off;
static volatile unsigned int        g_vol_cleared;

static void wrap_call(Wrap *w, unsigned int cur, unsigned int last, void *arg)
{
    rm_u32 mine = w->mask & RM_SYSTEM_BUTTONS;
    g_state = (g_state & ~mine) | (cur & mine);
    w->calls++;
    w->last_cur = cur;

    /* Hide the remapped buttons from the system, unless it has taken the
     * game's buttons. */
    rm_u32 b = g_passthrough ? 0 : (g_block & w->mask);
    if (!w->primed) {
        w->seen = last & ~b;
        w->primed = 1;
    }
    cur &= ~b;
    /* Give impose the state it last saw as `last`, not the real one, so its
     * edges stay consistent when blocking starts or stops mid-press. */
    last = (last & ~w->mask) | (w->seen & w->mask);
    if (((cur ^ last) & w->mask) == 0) {
        w->hidden++;   /* nothing it would notice changed: don't call it */
        return;
    }
    w->seen = cur;
    w->passed++;
    w->orig(cur, last, arg);
}


/* One entry point per slot: the callback's arguments don't say which slot it is. */
static void wrap0(unsigned int c, unsigned int l, void *a) { wrap_call(&g_wraps[0], c, l, a); }
static void wrap1(unsigned int c, unsigned int l, void *a) { wrap_call(&g_wraps[1], c, l, a); }
static void wrap2(unsigned int c, unsigned int l, void *a) { wrap_call(&g_wraps[2], c, l, a); }
static void wrap3(unsigned int c, unsigned int l, void *a) { wrap_call(&g_wraps[3], c, l, a); }
static const BtnCallback g_entry[MAX_WRAPS] = { wrap0, wrap1, wrap2, wrap3 };

int sysbtn_active(void) { return g_wrap_count > 0; }
rm_u32 sysbtn_state(void) { return g_state; }
unsigned int sysbtn_vol_cleared(void) { return g_vol_cleared; }

static unsigned int phys(unsigned int a) { return a & 0x1FFFFFFF; }

static int kernel_ram(unsigned int a)
{
    return (a & 0xE0000000) == 0x80000000 && phys(a) >= 0x08000000 && phys(a) < 0x0C000000 && !(a & 3);
}

/* Clear impose's press flags for the remapped Vol buttons (stops a ramp that
 * started while nothing was hidden). Interrupts off: the callback sets these
 * flags from the vblank interrupt. */
static void clear_vol_flags(void)
{
    rm_u32 bits = g_block & VOL_BITS;
    if (!g_vol_state || !bits)
        return;
    int intr = sceKernelCpuSuspendIntr();
    unsigned int st = *g_vol_state;
    if (kernel_ram(st)) {
        volatile unsigned int *flags = (volatile unsigned int *)(st + g_vol_flag_off);
        if (*flags & bits) {
            *flags &= ~bits;
            g_vol_cleared++;
        }
    }
    sceKernelCpuResumeIntr(intr);
}

void sysbtn_set_block(rm_u32 block)
{
    /* Only bits a wrapped callback covers can be hidden. */
    rm_u32 covered = 0;
    for (int i = 0; i < g_wrap_count; i++) covered |= g_wraps[i].mask;
    g_block = block & covered;
}

void sysbtn_set_passthrough(int on)
{
    g_passthrough = on;
    if (!on)
        clear_vol_flags();
}

void sysbtn_tick(void)
{
    /* Normally a no-op: covers impose's thread writing the flags back from a
     * stale copy right as we cleared them. Only while a remapped Vol is held. */
    if (!g_passthrough && (g_state & g_block & VOL_BITS))
        clear_vol_flags();
}

static int in_range(unsigned int w, unsigned int lo, unsigned int hi)
{
    return phys(w) >= phys(lo) && phys(w) < phys(hi);
}

/*
 * impose's Vol callback starts   lui rX, hi ; lw rS, lo(rX)   loading its
 * state-struct pointer, then sets the press flags with  sw rT, off(rS)  (the
 * first store through rS). On 6.6x: state pointer at impose data+8, flags at
 * +0xC4. Anything else: leave it alone.
 */
static void find_vol_flag(const Wrap *w, unsigned int itext, unsigned int iend)
{
    const unsigned int *code = (const unsigned int *)w->orig;
    unsigned int i0 = code[0], i1 = code[1];
    unsigned int rx = (i0 >> 16) & 31, rs = (i1 >> 16) & 31;
    if ((i0 >> 26) != 0x0F || (i1 >> 26) != 0x23 || ((i1 >> 21) & 31) != rx || !rs) {
        log_printf("sysbtn: Vol callback starts 0x%08X 0x%08X, not recognized; Vol flags not cleared", i0, i1);
        return;
    }
    unsigned int ptr = (i0 << 16) + (unsigned int)(int)(short)(i1 & 0xFFFF);
    if (!in_range(ptr, itext, iend) || (ptr & 3)) {
        log_printf("sysbtn: Vol state pointer 0x%08X outside impose; Vol flags not cleared", ptr);
        return;
    }
    unsigned int off = 0;
    for (int k = 2; k < 40 && code[k] != 0x03E00008u /* jr ra */; k++) {
        unsigned int ins = code[k];
        if ((ins >> 26) == 0x2B && ((ins >> 21) & 31) == rs) {
            off = ins & 0xFFFF;
            break;
        }
    }
    unsigned int st = *(const volatile unsigned int *)ptr;
    if (!off || off >= 0x1000 || (off & 3) || !kernel_ram(st)) {
        log_printf("sysbtn: Vol flags not found (state 0x%08X off 0x%X); Vol flags not cleared", st, off);
        return;
    }
    g_vol_flag_off = off;
    g_vol_state = (const volatile unsigned int *)ptr;
    log_printf("sysbtn: Vol press flags at [impose+0x%05X]+0x%X", phys(ptr) - phys(itext), off);
}

int sysbtn_install(rm_u32 block)
{
    const FwModule *ctrl = (const FwModule *)sceKernelFindModuleByName("sceController_Service");
    const FwModule *imp  = (const FwModule *)sceKernelFindModuleByName("sceImpose_Driver");
    if (!ctrl || !imp) {
        log_printf("sysbtn: controller or impose module not found; system buttons not wrapped");
        return 0;
    }

    unsigned int cdata = (ctrl->text_addr + ctrl->text_size + 3) & ~3u;
    unsigned int cend  = ctrl->text_addr + ctrl->text_size + ctrl->data_size + ctrl->bss_size;
    unsigned int itext = imp->text_addr, itext_end = itext + imp->text_size;
    unsigned int iend  = itext_end + imp->data_size + imp->bss_size;
    if (!(ctrl->text_addr & 0x80000000) || !(itext & 0x80000000) || cend - ctrl->text_addr > 0x40000 ||
        iend - itext > 0x40000) {
        log_printf("sysbtn: implausible module ranges; system buttons not wrapped");
        return 0;
    }

    /* Find candidate slots first; patch only if the whole picture is sane. */
    volatile unsigned int *found[MAX_WRAPS];
    int n = 0;
    for (unsigned int a = cdata + 4; a + 8 <= cend; a += 4) {
        volatile unsigned int *p = (volatile unsigned int *)a;
        unsigned int mask = p[-1], cb = p[0], gp = p[1];
        if (!in_range(cb, itext, itext_end) || (cb & 3))
            continue;
        if (!mask || (mask & ~SPECIAL_BITS) || phys(gp) != phys(imp->gp_value)) {
            log_printf("sysbtn: ignoring impose pointer at ctrl+0x%05X (mask 0x%08X gp 0x%08X, impose gp 0x%08X)",
                       a - ctrl->text_addr, mask, gp, imp->gp_value);
            continue;
        }
        if (!(mask & block))
            continue;   /* watches nothing we remap: leave it alone */
        if (n == MAX_WRAPS) {
            log_printf("sysbtn: more than %d callbacks; system buttons not wrapped", MAX_WRAPS);
            return 0;
        }
        found[n++] = p;
    }

    rm_u32 covered = 0;
    for (int i = 0; i < n; i++) covered |= found[i][-1];
    if (!n || (covered & block) != block) {
        log_printf("sysbtn: callbacks found cover 0x%08X, need 0x%08X; system buttons not wrapped", covered, block);
        return 0;
    }

    g_block = block;
    int intr = sceKernelCpuSuspendIntr();
    /* Re-check under the lock in case a slot changed since the scan. */
    for (int i = 0; i < n; i++) {
        if (!in_range(found[i][0], itext, itext_end)) {
            sceKernelCpuResumeIntr(intr);
            log_printf("sysbtn: callback changed during install; system buttons not wrapped");
            return 0;
        }
    }
    for (int i = 0; i < n; i++) {
        Wrap *w = &g_wraps[i];
        w->slot = found[i];
        w->orig = (BtnCallback)found[i][0];
        w->mask = found[i][-1];
        found[i][0] = (unsigned int)g_entry[i];
    }
    g_wrap_count = n;
    sceKernelCpuResumeIntr(intr);

    for (int i = 0; i < n; i++) {
        log_printf("sysbtn: wrapped callback for 0x%08X (impose+0x%05X)%s", g_wraps[i].mask,
                   phys((unsigned int)g_wraps[i].orig) - phys(itext),
                   (g_wraps[i].mask & block) ? ", blocking remapped buttons" : "");
        if (g_wraps[i].mask & block & VOL_BITS)
            find_vol_flag(&g_wraps[i], itext, iend);
    }
    return n;
}

void sysbtn_log_stats(const char *when)
{
    if (!g_wrap_count) {
        log_printf("%s sysbtn: not active", when);
        return;
    }
    for (int i = 0; i < g_wrap_count; i++) {
        const Wrap *w = &g_wraps[i];
        log_printf("%s sysbtn slot 0x%08X: calls=%u hidden=%u passed=%u last=0x%08X slot=%s", when, w->mask,
                   w->calls, w->hidden, w->passed, w->last_cur,
                   *w->slot == (unsigned int)g_entry[i] ? "ours" : "REPLACED");
    }
}

void sysbtn_uninstall(void)
{
    if (!g_wrap_count)
        return;
    /* Interrupts off: the callbacks run from the vblank interrupt, so none can
     * be mid-call, and none can start until the originals are back. */
    int intr = sceKernelCpuSuspendIntr();
    for (int i = 0; i < g_wrap_count; i++)
        if (*g_wraps[i].slot == (unsigned int)g_entry[i])
            *g_wraps[i].slot = (unsigned int)g_wraps[i].orig;
    g_wrap_count = 0;
    sceKernelCpuResumeIntr(intr);
}
