#ifndef REMAPPER_SYSBTN_H
#define REMAPPER_SYSBTN_H

#include "../../common/remap.h"

/*
 * Vol+/Vol-/Note/Screen are handled by sceImpose through "special button"
 * callbacks it registers with the controller driver at boot. We wrap those
 * callbacks to (a) see the real state of these buttons, and (b) stop the
 * system acting on the ones a profile remaps (`block`).
 *
 * Returns the number of callbacks wrapped (0 = nothing found or anything
 * looked unexpected; then nothing was changed). Logs what it does.
 */
int    sysbtn_install(rm_u32 block);

/* Change which buttons are hidden (a subset of what sysbtn_install covered),
 * e.g. when the remapping is switched in game. */
void   sysbtn_set_block(rm_u32 block);

/* Put the original callbacks back (only slots that still hold our wrapper). */
void   sysbtn_uninstall(void);

/* Nonzero once at least one callback is wrapped; sysbtn_state() is then valid. */
int    sysbtn_active(void);
/* Log per-callback counters, prefixed with `when`. */
void   sysbtn_log_stats(const char *when);
/* Vol/Note/Screen bits currently held, as seen by the wrapped callbacks. */
rm_u32 sysbtn_state(void);
/* Nonzero: hide nothing (the system has taken the game's buttons). Turning it
 * off stops a volume ramp started meanwhile by a remapped Vol button. */
void   sysbtn_set_passthrough(int on);
/* Call periodically (thread context): re-clears impose's Vol flags while a
 * remapped Vol button is held, in case impose wrote them back. */
void   sysbtn_tick(void);
/* How many times impose's Vol press flags were cleared (for the log). */
unsigned int sysbtn_vol_cleared(void);

#endif
