/*
 * Remapper configuration app (EBOOT.PBP).
 * Lists installed titles and lets the user create button profiles and
 * assign them per title. The remapper.prx plugin applies them in-game.
 */
#include <pspkernel.h>
#include <psputility.h>

#include "gfx.h"
#include "ui.h"

PSP_MODULE_INFO("Remapper", PSP_MODULE_USER, 0, 2);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024); /* leave room for the OSK utility */

static int exit_cb(int arg1, int arg2, void *common)
{
    sceKernelExitGame();
    return 0;
}

static int callback_thread(SceSize args, void *argp)
{
    int cb = sceKernelCreateCallback("ExitCallback", exit_cb, NULL);
    sceKernelRegisterExitCallback(cb);
    sceKernelSleepThreadCB();
    return 0;
}

int main(int argc, char *argv[])
{
    int th = sceKernelCreateThread("CallbackThread", callback_thread, 0x11, 0xFA0, 0, NULL);
    if (th >= 0)
        sceKernelStartThread(th, 0, NULL);

    if (gfx_init() == 0)
        ui_run(argc > 0 ? argv[0] : NULL);

    gfx_shutdown();
    sceKernelExitGame();
    return 0;
}
