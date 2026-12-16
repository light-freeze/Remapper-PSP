/*
 * A short text notice in the top-left corner of the game's screen (shown when
 * the remapping is switched in game).
 *
 * We hook the user syscall sceDisplaySetFrameBuf: when the game hands over a
 * finished frame, the text is drawn into it before it's passed on. Nothing is
 * allocated and nothing else changes. Anything unexpected about the frame
 * (address, line width, pixel format) and we don't draw at all. Writes go
 * through the uncached address, so they don't sit in the CPU cache while the
 * display reads the frame.
 *
 * The font is pspsdk's 8x8 debug font (libpspdebug's `msx`).
 */
#include <pspkernel.h>

#include "ark.h"
#include "log.h"
#include "notice.h"

#define DISPLAY_MODULE "sceDisplay_Service"
#define DISPLAY_LIB    "sceDisplay"
#define NID_SET_FRAMEBUF 0x289D82FE

#define NOTICE_US   3000000u
#define MARGIN      4    /* box from the screen corner */
#define PAD         3    /* text inside the box */
#define GLYPH       8
#define MAX_CHARS   58   /* (480 - 2 * (MARGIN + PAD)) / 8 */
#define FRAME_H     272

extern unsigned char msx[];

typedef int (*SetFrameBufFn)(void *topaddr, int bufferwidth, int pixelformat, int sync);

static SetFrameBufFn        g_orig;
static const char *volatile g_text;
static volatile unsigned int g_until;
static volatile unsigned int g_drawn;   /* frames drawn on, for the log */

void notice_show(const char *text)
{
    g_until = sceKernelGetSystemTimeLow() + NOTICE_US;
    g_text = text;
}

unsigned int notice_frames(void) { return g_drawn; }

/* The frame's uncached address, or 0 if it isn't plausibly a whole frame in
 * VRAM or in user RAM. */
static unsigned int frame_base(void *top, int width, int bpp)
{
    unsigned int phys = (unsigned int)top & 0x1FFFFFFF;
    unsigned int size = (unsigned int)width * FRAME_H * bpp;
    int vram = phys >= 0x04000000 && phys + size <= 0x04200000;
    int ram  = phys >= 0x08800000 && phys + size <= 0x0C000000;
    if (!vram && !ram)
        return 0;
    return 0x40000000 | phys;   /* uncached */
}

/* Darken a pixel to 1/4 (keeps the game visible behind the text). */
static unsigned int darken(unsigned int p, int fmt)
{
    switch (fmt) {
    case 0:  return (p >> 2) & 0x39E7;                  /* 5650 */
    case 1:  return ((p >> 2) & 0x1CE7) | 0x8000;       /* 5551 */
    case 2:  return ((p >> 2) & 0x0333) | 0xF000;       /* 4444 */
    default: return ((p >> 2) & 0x003F3F3F) | 0xFF000000; /* 8888 */
    }
}

static void draw(void *top, int width, int fmt, const char *text)
{
    if (!top || fmt < 0 || fmt > 3 || width < 480 || width > 1024)
        return;
    int bpp = fmt == 3 ? 4 : 2;
    unsigned int base = frame_base(top, width, bpp);
    if (!base)
        return;

    int len = 0;
    while (text[len] && len < MAX_CHARS) len++;
    const int bw = len * GLYPH + 2 * PAD, bh = GLYPH + 2 * PAD;
    const unsigned int white = fmt == 3 ? 0xFFFFFFFF : 0xFFFF;

    for (int y = 0; y < bh; y++) {
        int gy = y - PAD;   /* glyph row, if inside the text */
        for (int x = 0; x < bw; x++) {
            unsigned int off = ((unsigned int)(MARGIN + y) * width + MARGIN + x) * bpp;
            int gx = x - PAD;
            int on = 0;
            if (gy >= 0 && gy < GLYPH && gx >= 0 && gx < len * GLYPH) {
                unsigned char c = (unsigned char)text[gx / GLYPH];
                on = (msx[c * GLYPH + gy] >> (7 - gx % GLYPH)) & 1;
            }
            if (bpp == 4) {
                volatile unsigned int *px = (volatile unsigned int *)(base + off);
                *px = on ? white : darken(*px, fmt);
            } else {
                volatile unsigned short *px = (volatile unsigned short *)(base + off);
                *px = (unsigned short)(on ? white : darken(*px, fmt));
            }
        }
    }
    g_drawn++;
}

static int hook_set_framebuf(void *topaddr, int bufferwidth, int pixelformat, int sync)
{
    const char *text = g_text;
    if (text) {
        if ((int)(g_until - sceKernelGetSystemTimeLow()) > 0)
            draw(topaddr, bufferwidth, pixelformat, text);
        else
            g_text = 0;
    }
    return g_orig(topaddr, bufferwidth, pixelformat, sync);
}

int notice_install(void)
{
    void *fn = (void *)sctrlHENFindFunction(DISPLAY_MODULE, DISPLAY_LIB, NID_SET_FRAMEBUF);
    if (!fn) {
        log_printf("notice: sceDisplaySetFrameBuf not found; no on-screen notice");
        return 0;
    }
    g_orig = (SetFrameBufFn)fn;
    sctrlHENPatchSyscall(fn, hook_set_framebuf);
    sctrlFlushCache();
    return 1;
}

void notice_uninstall(void)
{
    g_text = 0;
    if (g_orig) {
        sctrlHENPatchSyscall(hook_set_framebuf, g_orig);   /* only if the entry is still ours */
        sctrlFlushCache();
    }
}
