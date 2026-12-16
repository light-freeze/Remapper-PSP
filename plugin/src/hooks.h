#ifndef REMAPPER_HOOKS_H
#define REMAPPER_HOOKS_H

#include "../../common/remap.h"

/* Diagnostics, logged by the main thread a while after the game starts. */
typedef struct {
    unsigned int peek_pos, peek_neg, read_pos, read_neg, peek_latch, read_latch;
    unsigned int system_bits_seen; /* OR of Vol/Note/Screen bits observed */
    unsigned int system_samples;   /* kernel peeks that returned any of them */
    unsigned int system_first_ms;  /* ms after hooks_install of the first one, 0 = never */
} HookStats;

extern volatile HookStats g_hook_stats;

/* One of the title's remappings, compiled. */
typedef struct {
    RmTable table;
    rm_u32  sys_sources;      /* system buttons it remaps (hidden from the system) */
    int     want_system;      /* it maps Vol/Note/Screen */
    int     want_stick;       /* it reads or writes the stick */
    char    name[RM_NAME_MAX];
    char    notice[RM_NAME_MAX + 32];   /* "Remapper: <name> (i/n)" */
} HookProfile;

/*
 * Check whether the system has taken the game's buttons (Home dialog, screen
 * off) and tell sysbtn. Returns nonzero while it has. Called by the hooks and
 * by a polling thread, so it doesn't depend on the game reading input.
 */
int hooks_update_owner(void);
/* Cross's button-mask mode at launch, and the latest one read (for the log). */
int hooks_mask_base(void);
int hooks_mask_mode(void);

/*
 * Install sceCtrl hooks applying profiles[active]. `profiles` must stay valid
 * until hooks_uninstall. If switch_button (a combo of 1-3 buttons) is set,
 * holding all of it for switch_hold_us (0 = at once) moves to the next
 * profile, wrapping; let go earlier, it reaches the game as a short press.
 * Returns number of hooks installed.
 */
int hooks_install(const HookProfile *profiles, int count, int active, rm_u32 switch_button,
                  unsigned int switch_hold_us);
/* Point the syscalls back at the originals (only entries that are still ours). */
void hooks_uninstall(void);

/* Index of the profile in use, and how many switches happened (for the log). */
int          hooks_current(void);
unsigned int hooks_switches(void);
/* System buttons to hide from the system for the profile in use. */
rm_u32       hooks_system_block(void);

#endif
