#include <pspkernel.h>
#include <psputility.h>
#include <string.h>

#include "gfx.h"
#include "osk.h"

#define OSK_MAX 64

static void to_ucs2(const char *in, unsigned short *out, int size)
{
    int i = 0;
    for (; in[i] && i < size - 1; i++) out[i] = (unsigned char)in[i];
    out[i] = 0;
}

static void draw_frame(OskBackground bg)
{
    gfx_begin();
    if (bg) bg();
    gfx_rect(0, 0, SCREEN_W, SCREEN_H, COL_SHADE);
    gfx_end_no_swap();
}

int osk_input(const char *title, const char *initial, char *out, int size, OskBackground bg)
{
    unsigned short desc[OSK_MAX], intext[OSK_MAX], outtext[OSK_MAX];
    to_ucs2(title, desc, OSK_MAX);
    to_ucs2(initial, intext, OSK_MAX);
    memset(outtext, 0, sizeof(outtext));

    int limit = size - 1 < OSK_MAX - 1 ? size - 1 : OSK_MAX - 1;

    SceUtilityOskData data;
    memset(&data, 0, sizeof(data));
    data.language = PSP_UTILITY_OSK_LANGUAGE_DEFAULT;
    data.lines = 1;
    data.unk_24 = 1;
    data.inputtype = PSP_UTILITY_OSK_INPUTTYPE_ALL;
    data.desc = desc;
    data.intext = intext;
    data.outtextlength = OSK_MAX;
    data.outtextlimit = limit;
    data.outtext = outtext;

    SceUtilityOskParams params;
    memset(&params, 0, sizeof(params));
    params.base.size = sizeof(params);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_LANGUAGE, &params.base.language);
    sceUtilityGetSystemParamInt(PSP_SYSTEMPARAM_ID_INT_UNKNOWN, &params.base.buttonSwap);
    params.base.graphicsThread = 17;
    params.base.accessThread = 19;
    params.base.fontThread = 18;
    params.base.soundThread = 16;
    params.datacount = 1;
    params.data = &data;

    /* A previous dialog may still be shutting down; InitStart fails until it's gone. */
    for (int i = 0; i < 120 && sceUtilityOskGetStatus() != PSP_UTILITY_DIALOG_NONE; i++) {
        draw_frame(bg);
        gfx_swap();
    }

    int r = sceUtilityOskInitStart(&params);
    if (r < 0)
        return r;

    /* Run until the dialog is fully shut down (status back to NONE), not just
     * FINISHED: leaving early is what makes the next InitStart fail. */
    int frames = 0, seen = 0;
    for (;;) {
        draw_frame(bg);
        int status = sceUtilityOskGetStatus();
        if (status == PSP_UTILITY_DIALOG_VISIBLE)
            sceUtilityOskUpdate(1);
        else if (status == PSP_UTILITY_DIALOG_QUIT)
            sceUtilityOskShutdownStart();
        else if (status == PSP_UTILITY_DIALOG_NONE && (seen || frames > 60))
            break;
        else if (status < 0)
            return status;
        if (status != PSP_UTILITY_DIALOG_NONE) seen = 1;
        frames++;
        gfx_swap();
    }

    if (params.base.result == 1 || data.result == PSP_UTILITY_OSK_RESULT_CANCELLED)
        return 0;

    /* Confirming without editing may leave outtext empty: keep the initial text. */
    if (data.result == PSP_UTILITY_OSK_RESULT_UNCHANGED || outtext[0] == 0)
        memcpy(outtext, intext, sizeof(outtext));

    int n = 0;
    for (; outtext[n] && n < size - 1; n++)
        out[n] = outtext[n] < 0x80 ? (char)outtext[n] : '_';
    out[n] = '\0';
    return 1;
}
