#ifndef APP_GFX_H
#define APP_GFX_H

#define SCREEN_W 480
#define SCREEN_H 272

/* Colors are 0xAABBGGRR (GU / intraFont order). */
#define RGBA(r, g, b, a) ((unsigned int)(((a) << 24) | ((b) << 16) | ((g) << 8) | (r)))

#define COL_BG        RGBA(0x16, 0x1a, 0x22, 0xff)
#define COL_PANEL     RGBA(0x22, 0x28, 0x34, 0xff)
#define COL_BAR       RGBA(0x0f, 0x12, 0x18, 0xff)
#define COL_SEL       RGBA(0x2f, 0x6f, 0xd6, 0xff)
#define COL_TEXT      RGBA(0xec, 0xee, 0xf2, 0xff)
#define COL_DIM       RGBA(0x8a, 0x93, 0xa3, 0xff)
#define COL_ACCENT    RGBA(0xff, 0xc8, 0x57, 0xff)
#define COL_CHANGED   RGBA(0x7d, 0xd8, 0x8a, 0xff)
#define COL_WARN      RGBA(0xff, 0x7a, 0x6b, 0xff)
#define COL_DIALOG    RGBA(0x11, 0x11, 0x11, 0xcc)   /* popups: 17,17,17 at 80% */
#define COL_SHADE     RGBA(0x00, 0x00, 0x00, 0x99)   /* dims the screen behind popups */
#define COL_BADGE     RGBA(0x3a, 0x40, 0x4c, 0xff)   /* button icon background */
#define COL_ICON_CROSS    RGBA(0x8c, 0xb8, 0xff, 0xff)
#define COL_ICON_CIRCLE   RGBA(0xff, 0x70, 0x70, 0xff)
#define COL_ICON_TRIANGLE RGBA(0x55, 0xe0, 0xb0, 0xff)
#define COL_ICON_SQUARE   RGBA(0xf5, 0x92, 0xe0, 0xff)
#define COL_TOAST_BG  RGBA(0x00, 0x00, 0x00, 0xff)

typedef enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT } Align;

int   gfx_init(void);
void  gfx_shutdown(void);
void  gfx_begin(void);           /* start a frame, clear to COL_BG */
void  gfx_end(void);             /* finish, vsync, swap */
/* For utility dialogs (OSK): finish GU work without swapping. */
void  gfx_end_no_swap(void);
void  gfx_swap(void);

void  gfx_rect(int x, int y, int w, int h, unsigned int color);
/* All positions and sizes are whole pixels. `size` is a font scale, not pixels. */

/* Draw UTF-8 text; returns width in pixels. size: 1.0 = ~20px font. */
int   gfx_text(int x, int y, const char *s, unsigned int color, float size, Align align);
/* Like gfx_text but clipped to max_w by truncating with "...". */
void  gfx_text_clip(int x, int y, const char *s, unsigned int color, float size, int max_w);
int   gfx_text_width(const char *s, float size);

/* Filled circle. */
void  gfx_circle(int cx, int cy, int r, unsigned int color);

/* PlayStation face-button icons drawn as shapes, `size` px wide and vertically
 * centred on cy. Returns the width. */
typedef enum { ICON_CROSS, ICON_CIRCLE, ICON_TRIANGLE, ICON_SQUARE } Icon;
int   gfx_icon(Icon icon, int x, int cy, int size);
/* Right-pointing arrow ("->") `w` px long with a `th` px shaft and a head
 * 2*th long and 4*th tall, vertically centred on cy. Returns the width. */
int   gfx_arrow(int x, int cy, int w, int th, unsigned int color);
/* Rounded label for START, SELECT, L, R... Returns the width; draws only if `draw`. */
int   gfx_pill(const char *label, int x, int cy, int size, int draw);

#endif
