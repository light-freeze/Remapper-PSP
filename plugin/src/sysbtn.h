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

/* Put the original callbacks back (only slots that still hold our wrapper). */
void   sysbtn_uninstall(void);

/* Nonzero once at least one callback is wrapped; sysbtn_state() is then valid. */
int    sysbtn_active(void);
/* Log per-callback counters, prefixed with `when`. */
void   sysbtn_log_stats(const char *when);
/* Vol/Note/Screen bits currently held, as seen by the wrapped callbacks. */
rm_u32 sysbtn_state(void);

#endif
