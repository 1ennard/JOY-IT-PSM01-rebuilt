/*
 * PSM01-rebuilt firmware - minimal graphics primitives.
 */
#include "gfx.h"
#include "hal.h"
#include <string.h>

static int clip(int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > LCD_W) *w = LCD_W - *x;
    if (*y + *h > LCD_H) *h = LCD_H - *y;
    return *w > 0 && *h > 0;
}

void gfx_fill(int x, int y, int w, int h, uint16_t c)
{
    if (!clip(&x, &y, &w, &h)) return;
    hal_lcd_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    hal_lcd_fill(c, (size_t)w * (size_t)h);
}

void gfx_rect(int x, int y, int w, int h, uint16_t c)
{
    gfx_fill(x, y, w, 1, c);
    gfx_fill(x, y + h - 1, w, 1, c);
    gfx_fill(x, y, 1, h, c);
    gfx_fill(x + w - 1, y, 1, h, c);
}

static const uint8_t *glyph(const font_t *f, uint8_t ch)
{
    if (f->map) {
        const char *p = strchr(f->map, (char)ch);
        if (!p || ch == 0) return NULL;
        return f->data + (size_t)(p - f->map) * f->stride;
    }
    if (ch < f->first || ch >= f->first + f->count) return NULL;
    return f->data + (size_t)(ch - f->first) * f->stride;
}

int gfx_text_width(const char *s, const font_t *f)
{
    return (int)strlen(s) * f->w;
}

static uint16_t blend(uint16_t fg, uint16_t bg, unsigned a)   /* a: 0..15 */
{
    unsigned r = ((fg >> 11) * a + (bg >> 11) * (15 - a)) / 15;
    unsigned g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (15 - a)) / 15;
    unsigned b = ((fg & 31) * a + (bg & 31) * (15 - a)) / 15;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void draw_glyph(int x, int y, const uint8_t *g, const font_t *f, const uint16_t pal[16])
{
    uint16_t line[64];
    int w = f->w, h = f->h;
    if (x < 0 || y < 0 || x + w > LCD_W || y + h > LCD_H || w > 64) return;
    hal_lcd_window((uint16_t)x, (uint16_t)y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    int bpr = (w + 1) / 2;
    for (int row = 0; row < h; row++) {
        const uint8_t *src = g ? g + row * bpr : NULL;
        for (int col = 0; col < w; col++) {
            unsigned a = src ? ((col & 1) ? (src[col >> 1] & 15u) : (src[col >> 1] >> 4)) : 0u;
            line[col] = pal[a];
        }
        hal_lcd_push(line, (size_t)w);
    }
}

static void palette(uint16_t pal[16], uint16_t fg, uint16_t bg)
{
    for (unsigned a = 0; a < 16; a++) pal[a] = blend(fg, bg, a);
}

int gfx_text(int x, int y, const char *s, const font_t *f, uint16_t fg, uint16_t bg)
{
    uint16_t pal[16];
    palette(pal, fg, bg);
    for (; *s; s++, x += f->w)
        draw_glyph(x, y, glyph(f, (uint8_t)*s), f, pal);
    return x;
}

void gfx_field_hl(int x, int y, int w, const char *s, const font_t *f,
                  uint16_t fg, uint16_t bg, int align, int hl, uint16_t hl_bg)
{
    int tw = gfx_text_width(s, f);
    if (tw > w) tw = w;
    int off = align == ALIGN_RIGHT ? w - tw : (align == ALIGN_CENTER ? (w - tw) / 2 : 0);
    if (off > 0) gfx_fill(x, y, off, f->h, bg);
    uint16_t pal[16], palh[16];
    palette(pal, fg, bg);
    palette(palh, fg, hl_bg);
    int cx = x + off;
    for (int i = 0; s[i] && cx + f->w <= x + w; i++, cx += f->w)
        draw_glyph(cx, y, glyph(f, (uint8_t)s[i]), f, i == hl ? palh : pal);
    if (cx < x + w) gfx_fill(cx, y, x + w - cx, f->h, bg);
}

void gfx_field(int x, int y, int w, const char *s, const font_t *f,
               uint16_t fg, uint16_t bg, int align)
{
    gfx_field_hl(x, y, w, s, f, fg, bg, align, -1, bg);
}
