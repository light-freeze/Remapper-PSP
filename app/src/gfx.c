#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <intraFont.h>
#include <math.h>
#include <string.h>

#include "gfx.h"

#define BUF_W 512

static unsigned int __attribute__((aligned(16))) g_list[256 * 1024];
static intraFont *g_font;   /* Latin */
static intraFont *g_sym;    /* Japanese font: has the ○ × △ □ glyphs */

typedef struct {
    unsigned int color;
    short x, y, z;
} Vertex;

typedef struct {
    unsigned int color;
    float x, y, z;
} VertexF;

int gfx_init(void)
{
    void *fbp0 = guGetStaticVramBuffer(BUF_W, SCREEN_H, GU_PSM_8888);
    void *fbp1 = guGetStaticVramBuffer(BUF_W, SCREEN_H, GU_PSM_8888);

    sceGuInit();
    sceGuStart(GU_DIRECT, g_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_W);
    sceGuDispBuffer(SCREEN_W, SCREEN_H, fbp1, BUF_W);
    sceGuOffset(2048 - SCREEN_W / 2, 2048 - SCREEN_H / 2);
    sceGuViewport(2048, 2048, SCREEN_W, SCREEN_H);
    sceGuScissor(0, 0, SCREEN_W, SCREEN_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuShadeModel(GU_SMOOTH);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    intraFontInit();
    g_font = intraFontLoad("flash0:/font/ltn0.pgf", INTRAFONT_CACHE_ASCII);
    g_sym  = intraFontLoad("flash0:/font/jpn0.pgf", INTRAFONT_CACHE_MED);
    if (!g_font)
        return -1;
    intraFontSetEncoding(g_font, INTRAFONT_STRING_UTF8);
    if (g_sym) {
        intraFontSetEncoding(g_sym, INTRAFONT_STRING_UTF8);
        intraFontSetAltFont(g_font, g_sym);
    }
    return 0;
}

void gfx_shutdown(void)
{
    if (g_sym) intraFontUnload(g_sym);
    if (g_font) intraFontUnload(g_font);
    intraFontShutdown();
    sceGuTerm();
}

void gfx_begin(void)
{
    sceGuStart(GU_DIRECT, g_list);
    sceGuClearColor(COL_BG);
    sceGuClear(GU_COLOR_BUFFER_BIT);
}

void gfx_end_no_swap(void)
{
    sceGuFinish();
    sceGuSync(0, 0);
}

void gfx_swap(void)
{
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

void gfx_end(void)
{
    gfx_end_no_swap();
    gfx_swap();
}

/* intraFont changes GU state; put back what untextured, blended shapes need. */
static void shape_state(void)
{
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuShadeModel(GU_FLAT);
}

void gfx_rect(int x, int y, int w, int h, unsigned int color)
{
    if (w <= 0 || h <= 0) return;
    Vertex *v = sceGuGetMemory(2 * sizeof(Vertex));
    v[0].color = color; v[0].x = x;     v[0].y = y;     v[0].z = 0;
    v[1].color = color; v[1].x = x + w; v[1].y = y + h; v[1].z = 0;
    /* The GE reads RAM, not the CPU cache: without this, rects drawn late in a
     * frame (popups, toasts) can reach the GE as stale/zero vertices. */
    sceKernelDcacheWritebackRange(v, 2 * sizeof(Vertex));
    shape_state();
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, 0, v);
}

/* ---- vector shapes (button icons) -------------------------------------- */

#define CIRCLE_SEGS 28

static VertexF *fverts(int n)
{
    return sceGuGetMemory(n * sizeof(VertexF));
}

static void fdraw(int prim, VertexF *v, int n)
{
    sceKernelDcacheWritebackRange(v, n * sizeof(VertexF));
    shape_state();
    sceGuDrawArray(prim, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, n, 0, v);
}

static void fset(VertexF *v, float x, float y, unsigned int color)
{
    v->color = color; v->x = x; v->y = y; v->z = 0;
}

void gfx_circle(int cx, int cy, int r, unsigned int color)
{
    VertexF *v = fverts(CIRCLE_SEGS + 2);
    fset(&v[0], cx, cy, color);
    for (int i = 0; i <= CIRCLE_SEGS; i++) {
        float a = i * (2.0f * GU_PI / CIRCLE_SEGS);
        fset(&v[i + 1], cx + cosf(a) * r, cy + sinf(a) * r, color);
    }
    fdraw(GU_TRIANGLE_FAN, v, CIRCLE_SEGS + 2);
}

static void ring(float cx, float cy, float r_out, float r_in, unsigned int color)
{
    VertexF *v = fverts(2 * (CIRCLE_SEGS + 1));
    for (int i = 0; i <= CIRCLE_SEGS; i++) {
        float a = i * (2.0f * GU_PI / CIRCLE_SEGS), c = cosf(a), s = sinf(a);
        fset(&v[2 * i],     cx + c * r_out, cy + s * r_out, color);
        fset(&v[2 * i + 1], cx + c * r_in,  cy + s * r_in,  color);
    }
    fdraw(GU_TRIANGLE_STRIP, v, 2 * (CIRCLE_SEGS + 1));
}

static void triangle(float x0, float y0, float x1, float y1, float x2, float y2, unsigned int color)
{
    VertexF *v = fverts(3);
    fset(&v[0], x0, y0, color);
    fset(&v[1], x1, y1, color);
    fset(&v[2], x2, y2, color);
    fdraw(GU_TRIANGLES, v, 3);
}

/* Line of thickness `th` with square ends. */
static void thick_line(float x0, float y0, float x1, float y1, float th, unsigned int color)
{
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
    if (len <= 0) return;
    float nx = -dy / len * th / 2, ny = dx / len * th / 2;
    VertexF *v = fverts(4);
    fset(&v[0], x0 + nx, y0 + ny, color);
    fset(&v[1], x0 - nx, y0 - ny, color);
    fset(&v[2], x1 + nx, y1 + ny, color);
    fset(&v[3], x1 - nx, y1 - ny, color);
    fdraw(GU_TRIANGLE_STRIP, v, 4);
}

/* Nearest whole pixel (values here are never negative). */
static int px(float v) { return (int)(v + 0.5f); }

/*
 * Every position and size below is a whole pixel: centres, radii, strokes and
 * offsets are rounded once, from the proportions in the comments.
 */
int gfx_icon(Icon icon, int x, int cy, int size)
{
    int r = (size + 1) / 2, cx = x + r;    /* badge radius */
    int s = px(r * 0.6f);                  /* symbol radius */
    int th = px(size * 0.14f) - 1;         /* stroke width */
    if (th < 2) th = 2;
    gfx_circle(cx, cy, r, COL_BADGE);

    switch (icon) {
    case ICON_CROSS: {
        /* Two arms with half-circle caps (a disc of the stroke's radius at
         * each end covers the square end). */
        int d = px(s * 0.78f), cr = th / 2;
        thick_line(cx - d, cy - d, cx + d, cy + d, th, COL_ICON_CROSS);
        thick_line(cx - d, cy + d, cx + d, cy - d, th, COL_ICON_CROSS);
        gfx_circle(cx - d, cy - d, cr, COL_ICON_CROSS);
        gfx_circle(cx + d, cy + d, cr, COL_ICON_CROSS);
        gfx_circle(cx - d, cy + d, cr, COL_ICON_CROSS);
        gfx_circle(cx + d, cy - d, cr, COL_ICON_CROSS);
        break;
    }
    case ICON_CIRCLE:
        ring(cx, cy, s, s - th, COL_ICON_CIRCLE);
        break;
    case ICON_TRIANGLE: {
        /* Hollow equilateral triangle: an outer one, then the middle cut out in
         * the badge colour, inset so every edge is `th` thick (an equilateral
         * triangle's inradius is half its circumradius, so the inner
         * circumradius is R - 2*th). R = s + 2 puts its corners as close to the
         * badge's edge as the square's (~2 px); centred on cy, the top corner
         * and the bottom ones are then equally far from that edge. */
        int R = s + 2, ty = cy;
        triangle(cx, ty - R, cx - px(R * 0.866f), ty + px(R * 0.5f), cx + px(R * 0.866f), ty + px(R * 0.5f),
                 COL_ICON_TRIANGLE);
        int ri = R - 2 * th;
        if (ri >= 1)
            triangle(cx, ty - ri, cx - px(ri * 0.866f), ty + px(ri * 0.5f), cx + px(ri * 0.866f),
                     ty + px(ri * 0.5f), COL_BADGE);
        break;
    }
    case ICON_SQUARE: {
        /* Outline as four rectangles: outer half-size o, border th. */
        int o = px(s * 0.74f + th * 0.5f);
        gfx_rect(cx - o, cy - o, 2 * o, th, COL_ICON_SQUARE);
        gfx_rect(cx - o, cy + o - th, 2 * o, th, COL_ICON_SQUARE);
        gfx_rect(cx - o, cy - o + th, th, 2 * o - 2 * th, COL_ICON_SQUARE);
        gfx_rect(cx + o - th, cy - o + th, th, 2 * o - 2 * th, COL_ICON_SQUARE);
        break;
    }
    }
    return size;
}

int gfx_arrow(int x, int cy, int w, int th, unsigned int color)
{
    int hl = 2 * th, hh = 2 * th;          /* arrowhead length and half height */
    if (hl > w / 2) hl = w / 2;
    gfx_rect(x, cy - th / 2, w - hl, th, color);
    triangle(x + w, cy, x + w - hl, cy - hh, x + w - hl, cy + hh, color);
    return w;
}

int gfx_pill(const char *label, int x, int cy, int size, int draw)
{
    float tsz = size * 0.029f;             /* text scale for a pill this tall */
    int r = size / 2;
    int w = gfx_text_width(label, tsz) + px(size * 0.8f);
    if (w < size) w = size;
    if (draw) {
        gfx_circle(x + r, cy, r, COL_BADGE);
        gfx_circle(x + w - r, cy, r, COL_BADGE);
        gfx_rect(x + r, cy - r, w - 2 * r, 2 * r, COL_BADGE);
        gfx_text(x + w / 2, cy + px(size * 0.24f), label, COL_TEXT, tsz, ALIGN_CENTER);
    }
    return w;
}

static void style(float size, unsigned int color, unsigned int align)
{
    intraFontSetStyle(g_font, size, color, 0, 0.0f, align);
    if (g_sym)
        intraFontSetStyle(g_sym, size, color, 0, 0.0f, align);
}

int gfx_text_width(const char *s, float size)
{
    if (!g_font) return 0;
    style(size, COL_TEXT, INTRAFONT_ALIGN_LEFT);
    return px(intraFontMeasureText(g_font, s));
}

int gfx_text(int x, int y, const char *s, unsigned int color, float size, Align align)
{
    if (!g_font) return 0;
    /* Align here, so the text starts on a whole pixel. */
    int w = gfx_text_width(s, size);
    if (align == ALIGN_CENTER) x -= w / 2;
    else if (align == ALIGN_RIGHT) x -= w;
    style(size, color, INTRAFONT_ALIGN_LEFT);
    sceGuEnable(GU_TEXTURE_2D);
    intraFontPrint(g_font, (float)x, (float)y, s);
    sceGuDisable(GU_TEXTURE_2D);
    return w;
}

void gfx_text_clip(int x, int y, const char *s, unsigned int color, float size, int max_w)
{
    if (gfx_text_width(s, size) <= max_w) {
        gfx_text(x, y, s, color, size, ALIGN_LEFT);
        return;
    }
    char buf[256];
    int n = (int)strlen(s);
    if (n > (int)sizeof(buf) - 4) n = sizeof(buf) - 4;
    while (n > 0) {
        /* Don't cut inside a UTF-8 sequence. */
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
        memcpy(buf, s, n);
        strcpy(buf + n, "...");
        if (gfx_text_width(buf, size) <= max_w) break;
        n--;
    }
    gfx_text(x, y, buf, color, size, ALIGN_LEFT);
}
