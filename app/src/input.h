#ifndef APP_INPUT_H
#define APP_INPUT_H

#include <pspctrl.h>

typedef struct {
    unsigned int held;      /* currently down */
    unsigned int pressed;   /* went down this frame, plus key-repeat for d-pad/L/R */
    unsigned int accept;    /* system "enter" button (Cross or Circle) */
    unsigned int cancel;
    int          lx, ly;    /* analog stick, 0..255, 128 = centre */
} Input;

void input_init(Input *in);
void input_update(Input *in);
/* Discard edges until every button is released (after leaving a dialog). */
void input_wait_release(Input *in);

/*
 * All buttons held now, Note/Screen/Vol included (an app normally can't see
 * those): the controller driver called with kernel rights through ARK's
 * KUBridge. Falls back to the ordinary read (no system buttons) if that isn't
 * available; input_all_ok() says which.
 */
unsigned int input_all_buttons(void);
int          input_all_ok(void);

#endif
