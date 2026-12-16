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

/*
 * Check whether the system has taken the game's buttons (Home dialog, screen
 * off) and tell sysbtn. Returns nonzero while it has. Called by the hooks and
 * by a polling thread, so it doesn't depend on the game reading input.
 */
int hooks_update_owner(void);
/* Cross's button-mask mode at launch, and the latest one read (for the log). */
int hooks_mask_base(void);
int hooks_mask_mode(void);

/* Install sceCtrl hooks that apply `table`. Returns number of hooks installed. */
int hooks_install(const RmTable *table);
/* Point the syscalls back at the originals (only entries that are still ours). */
void hooks_uninstall(void);

#endif
