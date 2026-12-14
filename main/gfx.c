#include "gfx.h"
#include "font.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdlib.h>

static uint16_t *s_fb = NULL;
static int s_dirty_x0 = 0, s_dirty_y0 = 0, s_dirty_x1 = -1, s_dirty_y1 = -1;
static int s_clip_x0 = 0, s_clip_y0 = 0, s_clip_x1 = SCREEN_W - 1, s_clip_y1 = SCREEN_H - 1;

bool gfx_init(void) {
    // Prefer internal DMA-capable SRAM for fastest pixel access; fall back to PSRAM
    size_t sz = SCREEN_W * SCREEN_H * sizeof(uint16_t);
    s_fb = heap_caps_malloc(sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_fb) {
        s_fb = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!s_fb) return false;
    memset(s_fb, 0, sz);
    gfx_mark_all_dirty();
    return true;
}

uint16_t *gfx_framebuffer(void) {
    return s_fb;
}

void gfx_mark_dirty(int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w - 1;
    int y1 = y + h - 1;
    if (x1 >= SCREEN_W) x1 = SCREEN_W - 1;
    if (y1 >= SCREEN_H) y1 = SCREEN_H - 1;
    if (x0 > x1 || y0 > y1) return;

    if (s_dirty_x1 < s_dirty_x0) {
        s_dirty_x0 = x0; s_dirty_y0 = y0;
        s_dirty_x1 = x1; s_dirty_y1 = y1;
    } else {
        if (x0 < s_dirty_x0) s_dirty_x0 = x0;
        if (y0 < s_dirty_y0) s_dirty_y0 = y0;
        if (x1 > s_dirty_x1) s_dirty_x1 = x1;
        if (y1 > s_dirty_y1) s_dirty_y1 = y1;
    }
}

void gfx_mark_all_dirty(void) {
    s_dirty_x0 = 0; s_dirty_y0 = 0;
    s_dirty_x1 = SCREEN_W - 1; s_dirty_y1 = SCREEN_H - 1;
}

bool gfx_get_dirty(int *x, int *y, int *w, int *h) {
    if (s_dirty_x1 < s_dirty_x0 || s_dirty_y1 < s_dirty_y0) return false;
    *x = s_dirty_x0;
    *y = s_dirty_y0;
    *w = s_dirty_x1 - s_dirty_x0 + 1;
    *h = s_dirty_y1 - s_dirty_y0 + 1;
    return true;
}

void gfx_clear_dirty(void) {
    s_dirty_x0 = 0; s_dirty_y0 = 0;
    s_dirty_x1 = -1; s_dirty_y1 = -1;
}

void gfx_set_clip(int x, int y, int w, int h) {
    s_clip_x0 = x < 0 ? 0 : x;
    s_clip_y0 = y < 0 ? 0 : y;
    s_clip_x1 = (x + w - 1) >= SCREEN_W ? SCREEN_W - 1 : (x + w - 1);
    s_clip_y1 = (y + h - 1) >= SCREEN_H ? SCREEN_H - 1 : (y + h - 1);
}

void gfx_reset_clip(void) {
    s_clip_x0 = 0; s_clip_y0 = 0;
    s_clip_x1 = SCREEN_W - 1; s_clip_y1 = SCREEN_H - 1;
}

void gfx_pixel(int x, int y, uint16_t color) {
    if (x < s_clip_x0 || x > s_clip_x1 || y < s_clip_y0 || y > s_clip_y1) return;
    s_fb[y * SCREEN_W + x] = color;
    gfx_mark_dirty(x, y, 1, 1);
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < s_clip_x0 ? s_clip_x0 : x;
    int y0 = y < s_clip_y0 ? s_clip_y0 : y;
    int x1 = (x + w - 1) > s_clip_x1 ? s_clip_x1 : (x + w - 1);
    int y1 = (y + h - 1) > s_clip_y1 ? s_clip_y1 : (y + h - 1);
    if (x0 > x1 || y0 > y1) return;

    int cw = x1 - x0 + 1;
    for (int py = y0; py <= y1; py++) {
        uint16_t *row = &s_fb[py * SCREEN_W + x0];
        for (int px = 0; px < cw; px++) {
            row[px] = color;
        }
    }
    gfx_mark_dirty(x0, y0, cw, y1 - y0 + 1);
}

void gfx_hline(int x, int y, int w, uint16_t color) {
    gfx_fill_rect(x, y, w, 1, color);
}

void gfx_vline(int x, int y, int h, uint16_t color) {
    gfx_fill_rect(x, y, 1, h, color);
}

void gfx_draw_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    gfx_hline(x, y, w, color);
    gfx_hline(x, y + h - 1, w, color);
    gfx_vline(x, y, h, color);
    gfx_vline(x + w - 1, y, h, color);
}

void gfx_line(int x0, int y0, int x1, int y1, uint16_t color) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        gfx_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_char(int x, int y, char c, uint16_t fg, uint16_t bg, bool transparent_bg) {
    const uint8_t *glyph = font_get_glyph(c);
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1 << row)) {
                gfx_pixel(x + col, y + row, fg);
            } else if (!transparent_bg) {
                gfx_pixel(x + col, y + row, bg);
            }
        }
    }
    if (!transparent_bg) {
        gfx_vline(x + 5, y, 7, bg);
    }
}

void gfx_text(int x, int y, const char *str, uint16_t fg, uint16_t bg, bool transparent_bg) {
    int cx = x;
    while (*str) {
        if (*str == '\n') {
            cx = x;
            y += 9;
        } else {
            gfx_char(cx, y, *str, fg, bg, transparent_bg);
            cx += 6;
        }
        str++;
    }
}
