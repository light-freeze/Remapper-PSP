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

#endif
