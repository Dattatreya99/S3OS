#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SCREEN_W 320
#define SCREEN_H 240
#define GFX_MAX_DIRTY 8

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

#define COL_BLACK       RGB565(0, 0, 0)
#define COL_WHITE       RGB565(255, 255, 255)
#define COL_BG          RGB565(18, 28, 46)
#define COL_BG_GRID     RGB565(26, 40, 64)
#define COL_TASKBAR     RGB565(14, 18, 28)
#define COL_ACCENT      RGB565(56, 142, 245)
#define COL_ACCENT_DARK RGB565(32, 92, 175)
#define COL_WIN_BG      RGB565(30, 34, 44)
#define COL_WIN_BORDER  RGB565(72, 82, 102)
#define COL_TITLE_ACT   RGB565(45, 110, 200)
#define COL_TITLE_INACT RGB565(50, 56, 70)
#define COL_CLOSE_BTN   RGB565(215, 70, 75)
#define COL_TEXT        RGB565(235, 240, 248)
#define COL_TEXT_DIM    RGB565(150, 160, 180)
#define COL_GREEN       RGB565(70, 210, 120)
#define COL_YELLOW      RGB565(245, 200, 65)
#define COL_RED         RGB565(235, 80, 80)
#define COL_CYAN        RGB565(70, 210, 230)

typedef struct {
    int16_t x, y, w, h;
} gfx_rect_t;

bool gfx_init(void);
uint16_t *gfx_framebuffer(void);

// Multi-dirty-rectangle tracking
void gfx_mark_dirty(int x, int y, int w, int h);
void gfx_mark_all_dirty(void);
int  gfx_dirty_count(void);
bool gfx_get_dirty_at(int idx, int *x, int *y, int *w, int *h);
bool gfx_get_dirty(int *x, int *y, int *w, int *h);
void gfx_clear_dirty(void);

void gfx_set_clip(int x, int y, int w, int h);
void gfx_reset_clip(void);

void gfx_pixel(int x, int y, uint16_t color);
void gfx_fill_rect(int x, int y, int w, int h, uint16_t color);
void gfx_blit_rgb565(int x, int y, int w, int h, const uint16_t *src);
void gfx_blit_sprite(int x, int y, int w, int h, const uint16_t *src, uint16_t transparent_col);
void gfx_draw_rect(int x, int y, int w, int h, uint16_t color);
void gfx_circle(int cx, int cy, int r, uint16_t color);
void gfx_fill_circle(int cx, int cy, int r, uint16_t color);
void gfx_hline(int x, int y, int w, uint16_t color);
void gfx_vline(int x, int y, int h, uint16_t color);
void gfx_line(int x0, int y0, int x1, int y1, uint16_t color);
void gfx_char(int x, int y, char c, uint16_t fg, uint16_t bg, bool transparent_bg);
void gfx_text(int x, int y, const char *str, uint16_t fg, uint16_t bg, bool transparent_bg);
