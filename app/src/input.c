#include <pspkernel.h>
#include <psputility.h>
#include <psprtc.h>
#include <string.h>

#include "input.h"

#define REPEAT_MASK  (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)
#define REPEAT_DELAY 18  /* frames before repeating */
#define REPEAT_RATE  4   /* frames between repeats */

static unsigned int g_prev;
static int g_repeat_frames;

void input_init(Input *in)
{
    memset(in, 0, sizeof(*in));
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    int enter = PSP_UTILITY_ACCEPT_CROSS;
    if (sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_UNKNOWN, &enter) < 0)
        enter = PSP_UTILITY_ACCEPT_CROSS;
    in->accept = enter == PSP_UTILITY_ACCEPT_CIRCLE ? PSP_CTRL_CIRCLE : PSP_CTRL_CROSS;
    in->cancel = enter == PSP_UTILITY_ACCEPT_CIRCLE ? PSP_CTRL_CROSS : PSP_CTRL_CIRCLE;
    g_prev = 0xFFFFFFFF; /* ignore buttons held at launch */
}

void input_update(Input *in)
{
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(&pad, 1);
    unsigned int now = pad.Buttons;
    in->lx = pad.Lx;
    in->ly = pad.Ly;

    if (g_prev == 0xFFFFFFFF) {
        g_prev = now;
        in->held = now;
        in->pressed = 0;
        return;
    }

    in->held = now;
    in->pressed = now & ~g_prev;

    if (now & REPEAT_MASK && (now & REPEAT_MASK) == (g_prev & REPEAT_MASK)) {
        if (++g_repeat_frames >= REPEAT_DELAY && (g_repeat_frames - REPEAT_DELAY) % REPEAT_RATE == 0)
            in->pressed |= now & REPEAT_MASK;
    } else {
        g_repeat_frames = 0;
    }
    g_prev = now;
}

void input_wait_release(Input *in)
{
    g_prev = 0xFFFFFFFF;
    in->pressed = 0;
}
