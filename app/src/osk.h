#ifndef APP_OSK_H
#define APP_OSK_H

/* Draws the screen behind the keyboard each frame. */
typedef void (*OskBackground)(void);

/*
 * Show the system on-screen keyboard. `out` is pre-filled with `initial`.
 * Returns 1 if the user confirmed, 0 if cancelled, < 0 on error.
 */
int osk_input(const char *title, const char *initial, char *out, int size, OskBackground bg);

#endif
