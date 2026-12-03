/*
 * PSM01-rebuilt firmware - minimal immediate-mode graphics on the ST7789.
 * No frame buffer (32 KiB RAM): everything is drawn straight to the panel,
 * text is drawn opaque so fields can be updated in place without flicker.
 */
#ifndef PSM01_GFX_H
#define PSM01_GFX_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint8_t        w, h;      /* cell size in pixels (monospace)        */
    uint16_t       stride;    /* bytes per glyph                        */
    uint8_t        first;     /* first code for contiguous fonts        */
    uint8_t        count;     /* number of glyphs                       */
    const char    *map;       /* glyph order for sparse fonts, or NULL  */
    const uint8_t *data;      /* 4 bpp, 2 px per byte, high nibble first */
} font_t;

extern const font_t font_small, font_medium, font_large;

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

#define C_BLACK   RGB565(0, 0, 0)
#define C_WHITE   RGB565(255, 255, 255)
#define C_GREY    RGB565(120, 120, 120)
#define C_DGREY   RGB565(40, 44, 52)
#define C_PANEL   RGB565(22, 25, 31)
#define C_VOLT    RGB565(255, 206, 46)
#define C_AMP     RGB565(64, 200, 255)
#define C_WATT    RGB565(240, 120, 255)
#define C_GREEN   RGB565(40, 210, 90)
#define C_RED     RGB565(255, 60, 50)
#define C_ORANGE  RGB565(255, 150, 30)
#define C_SEL     RGB565(50, 90, 160)

enum { ALIGN_LEFT, ALIGN_RIGHT, ALIGN_CENTER };

void gfx_fill(int x, int y, int w, int h, uint16_t c);
void gfx_rect(int x, int y, int w, int h, uint16_t c);   /* 1 px outline */
int  gfx_text_width(const char *s, const font_t *f);
/* draw s at (x,y); returns x after the last glyph */
int  gfx_text(int x, int y, const char *s, const font_t *f, uint16_t fg, uint16_t bg);
/* draw s inside a field of width w, padding the rest with bg */
void gfx_field(int x, int y, int w, const char *s, const font_t *f,
               uint16_t fg, uint16_t bg, int align);
/* like gfx_field, but glyph index 'hl' is drawn inverted (edit cursor) */
void gfx_field_hl(int x, int y, int w, const char *s, const font_t *f,
                  uint16_t fg, uint16_t bg, int align, int hl, uint16_t hl_bg);

#endif
