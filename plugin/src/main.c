/*
 * Remapper - per-title button remapping plugin for ARK-4.
 *
 * On load: identify the running title, look up its assigned profile in
 * <dev>:/SEPLUGINS/remapper/titles.txt, and if there is one, hook sceCtrl to
 * apply it. Titles without an assignment, and the XMB, are left untouched.
 * There is no in-game UI; profiles are edited with the Remapper app.
 */
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspinit.h>

#include "ark.h"
#include "config.h"
#include "sysbtn.h"
#include "gameid.h"
#include "hooks.h"
#include "kfmt.h"
#include "log.h"
#include "version.h"

PSP_MODULE_INFO("Remapper", PSP_MODULE_KERNEL, 0, 2);

/*
 * Runs for the whole game:
 *   - every 50 ms, checks whether the system has taken the game's buttons
 *     (Home dialog, screen off), so remapped Vol etc. work then even if the
 *     game stops reading input; logs each change (a limited number);
 *   - 30 s in, logs which sceCtrl functions the title used, for hardware
 *     debugging. Little memory-stick I/O during play.
 */
static SceUID g_monitor_thread = -1;

#define OWNER_LOG_MAX 40

static void log_stats(void)
{
    volatile HookStats *s = &g_hook_stats;
    log_printf("After 30s: peekPos=%u peekNeg=%u readPos=%u readNeg=%u peekLatch=%u readLatch=%u",
               s->peek_pos, s->peek_neg, s->read_pos, s->read_neg, s->peek_latch, s->read_latch);
    log_printf("After 30s: system buttons seen 0x%06X in %u reads, first at %u ms",
               s->system_bits_seen, s->system_samples, s->system_first_ms ? s->system_first_ms - 1 : 0);
    sysbtn_log_stats("After 30s:");
}

static int monitor_thread(SceSize args, void *argp)
{
    unsigned int start = sceKernelGetSystemTimeLow();
    int stats_done = 0, owner = 0, logged = 0;
    for (;;) {
        sceKernelDelayThread(50 * 1000);
        unsigned int ms = (sceKernelGetSystemTimeLow() - start) / 1000;
        int now = hooks_update_owner();
        sysbtn_tick();
        if (now != owner) {
            owner = now;
            if (logged < OWNER_LOG_MAX) {
                logged++;
                log_printf("%u ms: %s (Cross mask mode %d, %d at launch; Vol ramps stopped so far: %u)", ms,
                           now ? "system took the buttons (Home dialog or screen off): system buttons work normally"
                               : "game has the buttons again",
                           hooks_mask_mode(), hooks_mask_base(), sysbtn_vol_cleared());
            }
        }
        if (!stats_done && ms >= 30000) {
            stats_done = 1;
            log_stats();
        }
    }
    return 0;
}

static void describe_profile(const RmProfile *p)
{
    char from[32];
    char to[64];
    for (int i = 0; i < RM_NUM_BUTTONS; i++) {
        if (p->target[i] == rm_buttons[i].mask && !p->then[i])
            continue;
        rm_format_buttons(rm_buttons[i].mask, from, sizeof(from));
        rm_format_target(p->target[i] & RM_GAME_TARGETS, p->then[i], " > ", to, sizeof(to));
        log_printf("  %s -> %s", from, to);
    }
    char t[8];
    rm_format_threshold(p->threshold, t, sizeof(t));
    log_printf("  StickThreshold %s, ChordDelay %d ms", t, p->chord_delay);
}

int module_start(SceSize args, void *argp)
{
    config_init(args > 0 ? (const char *)argp : NULL);
    log_init(config_dir());
    log_printf("Remapper %s, ARK 0x%08X", REMAPPER_VERSION, sctrlHENGetVersion());

    Runlevel rl = runlevel_get();
    log_printf("Runlevel %s (apitype 0x%X), file %s", runlevel_name(rl), sceKernelInitApitype(),
               sceKernelInitFileName() ? sceKernelInitFileName() : "<none>");

    /* Never touch the XMB, even if PLUGINS.TXT loads us there. */
    if (rl == RUNLEVEL_VSH || rl == RUNLEVEL_UNKNOWN)
        return 0;

    char key[RM_KEY_MAX];
    if (title_key_get(rl, key) < 0) {
        log_printf("Could not identify title; not remapping");
        return 0;
    }
    log_printf("Title key: %s", key);

    char name[RM_NAME_MAX];
    RmProfile profile;
    if (config_load_for_title(key, name, &profile) <= 0) {
        log_printf("No profile for this title; not remapping");
        return 0;
    }

    RmTable table;
    rm_table_build(&table, &profile);
    if (table.count == 0 && table.sources == 0) {
        log_printf("Profile '%s' changes nothing; not remapping", name);
        return 0;
    }

    log_printf("Profile '%s':", name);
    describe_profile(&profile);

    int n = hooks_install(&table);
    log_printf("Installed %d/6 sceCtrl hooks", n);


    /* Remapped Vol/Note/Screen: stop the system acting on them too. */
    rm_u32 sys = 0;
    for (int i = 0; i < table.count; i++)
        sys |= table.src[i] & RM_SYSTEM_BUTTONS;
    if (sys)
        sysbtn_install(sys);

    log_printf("Cross mask mode at launch: %d", hooks_mask_base());

    SceUID th = sceKernelCreateThread("RemapperMonitor", monitor_thread, 0x70, 0x1000, 0, NULL);
    if (th >= 0 && sceKernelStartThread(th, 0, NULL) >= 0)
        g_monitor_thread = th;
    return 0;
}

/*
 * Normally never called: a game's plugins stay loaded until the game exits,
 * which reboots the system software. If something does unload us, our code is
 * about to be freed, so put back everything that points into it first.
 */
int module_stop(SceSize args, void *argp)
{
    if (g_monitor_thread >= 0) {
        sceKernelTerminateDeleteThread(g_monitor_thread);
        g_monitor_thread = -1;
    }
    sysbtn_uninstall();
    hooks_uninstall();
    /* Let any game thread already inside one of our hooks finish (they're
     * short), before the module's memory goes away. */
    sceKernelDelayThread(100 * 1000);
    log_printf("Unloaded: hooks and system-button callbacks restored");
    return 0;
}
