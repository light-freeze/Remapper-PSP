#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <stdarg.h>

#include "kfmt.h"
#include "log.h"

static char g_path[64];

void log_init(const char *dir)
{
    k_snprintf(g_path, sizeof(g_path), "%slog.txt", dir);
    SceUID fd = sceIoOpen(g_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd >= 0)
        sceIoClose(fd);
}

void log_printf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;

    if (!g_path[0])
        return;

    va_start(ap, fmt);
    int len = k_vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[len++] = '\n';

    SceUID fd = sceIoOpen(g_path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, 0777);
    if (fd < 0)
        return;
    sceIoWrite(fd, buf, len);
    sceIoClose(fd);
}
