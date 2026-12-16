#include <pspkernel.h>
#include <psputility.h>
#include <psprtc.h>
#include <string.h>

#include "../../common/remap.h"
#include "ark_user.h"
#include "input.h"
#include "sound.h"   /* app_log */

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

/* sceCtrlPeekBufferPositive in the controller driver (user library NID; ARK
 * resolves it like it does for the plugin). */
#define CTRL_MODULE   "sceController_Service"
#define CTRL_LIB      "sceCtrl"
#define NID_PEEK_POS  0x3A622550

static void *g_kpeek;
static int   g_kpeek_state;   /* 0 = not tried, 1 = works, -1 = unavailable */

static void kpeek_init(void)
{
    g_kpeek_state = -1;
    unsigned int fn = sctrlHENFindFunction(CTRL_MODULE, CTRL_LIB, NID_PEEK_POS);
    /* Only a kernel address (a stub that didn't resolve returns an error code). */
    if (fn < 0x88000000u || fn >= 0x8A000000u) {
        app_log("input: controller driver not found (%08X); Note/Screen/Vol can't be recorded", fn);
        return;
    }
    static SceCtrlData pad;
    KernelCallArg a;
    memset(&a, 0, sizeof(a));
    a.arg[0] = (unsigned int)&pad;
    a.arg[1] = 1;
    int r = kuKernelCall((void *)fn, &a);
    if (r < 0 || (int)a.ret1 != 1) {
        app_log("input: kernel read failed (%08X, %d); Note/Screen/Vol can't be recorded", (unsigned)r, (int)a.ret1);
        return;
    }
    g_kpeek = (void *)fn;
    g_kpeek_state = 1;
    app_log("input: kernel read works (driver at %08X, buttons %06X)", fn, pad.Buttons);
}

int input_all_ok(void)
{
    if (!g_kpeek_state) kpeek_init();
    return g_kpeek_state > 0;
}

unsigned int input_all_buttons(void)
{
    static SceCtrlData pad;
    if (input_all_ok()) {
        KernelCallArg a;
        memset(&a, 0, sizeof(a));
        a.arg[0] = (unsigned int)&pad;
        a.arg[1] = 1;
        if (kuKernelCall(g_kpeek, &a) >= 0 && (int)a.ret1 == 1)
            return pad.Buttons;
    }
    sceCtrlPeekBufferPositive(&pad, 1);
    return pad.Buttons;
}

void input_wait_release(Input *in)
{
    g_prev = 0xFFFFFFFF;
    in->pressed = 0;
}
