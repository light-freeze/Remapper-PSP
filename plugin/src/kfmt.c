#include <pspsysclib.h>

#include "kfmt.h"

typedef struct {
    char  *buf;
    size_t size;
    size_t len;
} KfmtCtx;

static void kfmt_cb(void *arg, int ch)
{
    KfmtCtx *ctx = arg;

    /* 0x200 / 0x201 mark start / end of string. */
    if (ch == 0x200 || ch == 0x201)
        return;
    if (ctx->len + 1 < ctx->size)
        ctx->buf[ctx->len++] = (char)ch;
}

int k_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    KfmtCtx ctx = { buf, size, 0 };

    prnt(kfmt_cb, &ctx, fmt, ap);
    if (size > 0)
        buf[ctx.len] = '\0';
    return (int)ctx.len;
}

int k_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    int len = k_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return len;
}
