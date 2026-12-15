#include "gfx.h"
#include "font.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdlib.h>

static uint16_t *s_fb = NULL;
static gfx_rect_t s_dirty[GFX_MAX_DIRTY];
static int s_dirty_cnt = 0;
static int s_clip_x0 = 0, s_clip_y0 = 0, s_clip_x1 = SCREEN_W - 1, s_clip_y1 = SCREEN_H - 1;

bool gfx_init(void) {
    // Allocate framebuffer in 80MHz Octal PSRAM first to keep ~150 KB of internal SRAM free
    size_t sz = SCREEN_W * SCREEN_H * sizeof(uint16_t);
    s_fb = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_fb) {
        s_fb = heap_caps_malloc(sz, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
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
    int cw = x1 - x0 + 1;
    int ch = y1 - y0 + 1;

    // Coalesce if overlapping or adjacent to an existing dirty rect
    for (int i = 0; i < s_dirty_cnt; i++) {
        gfx_rect_t *r = &s_dirty[i];
        int rx1 = r->x + r->w - 1, ry1 = r->y + r->h - 1;
        if (!(x1 + 2 < r->x || x0 - 2 > rx1 || y1 + 2 < r->y || y0 - 2 > ry1)) {
            int nx0 = x0 < r->x ? x0 : r->x;
            int ny0 = y0 < r->y ? y0 : r->y;
            int nx1 = x1 > rx1 ? x1 : rx1;
            int ny1 = y1 > ry1 ? y1 : ry1;
            r->x = (int16_t)nx0; r->y = (int16_t)ny0;
            r->w = (int16_t)(nx1 - nx0 + 1);
            r->h = (int16_t)(ny1 - ny0 + 1);
            return;
        }
    }

    if (s_dirty_cnt < GFX_MAX_DIRTY) {
        s_dirty[s_dirty_cnt++] = (gfx_rect_t){ (int16_t)x0, (int16_t)y0, (int16_t)cw, (int16_t)ch };
    } else {
        // Merge into rect 0 bounding box when table is full
        gfx_rect_t *r = &s_dirty[0];
        int nx0 = x0 < r->x ? x0 : r->x;
        int ny0 = y0 < r->y ? y0 : r->y;
        int nx1 = x1 > (r->x + r->w - 1) ? x1 : (r->x + r->w - 1);
        int ny1 = y1 > (r->y + r->h - 1) ? y1 : (r->y + r->h - 1);
        r->x = (int16_t)nx0; r->y = (int16_t)ny0;
        r->w = (int16_t)(nx1 - nx0 + 1);
        r->h = (int16_t)(ny1 - ny0 + 1);
    }
}

void gfx_mark_all_dirty(void) {
    s_dirty_cnt = 1;
    s_dirty[0] = (gfx_rect_t){ 0, 0, SCREEN_W, SCREEN_H };
}

int gfx_dirty_count(void) { return s_dirty_cnt; }

bool gfx_get_dirty_at(int idx, int *x, int *y, int *w, int *h) {
    if (idx < 0 || idx >= s_dirty_cnt) return false;
    *x = s_dirty[idx].x;
    *y = s_dirty[idx].y;
    *w = s_dirty[idx].w;
    *h = s_dirty[idx].h;
    return true;
}

bool gfx_get_dirty(int *x, int *y, int *w, int *h) {
    if (s_dirty_cnt == 0) return false;
    int x0 = s_dirty[0].x, y0 = s_dirty[0].y;
    int x1 = x0 + s_dirty[0].w - 1, y1 = y0 + s_dirty[0].h - 1;
    for (int i = 1; i < s_dirty_cnt; i++) {
        if (s_dirty[i].x < x0) x0 = s_dirty[i].x;
        if (s_dirty[i].y < y0) y0 = s_dirty[i].y;
        if (s_dirty[i].x + s_dirty[i].w - 1 > x1) x1 = s_dirty[i].x + s_dirty[i].w - 1;
        if (s_dirty[i].y + s_dirty[i].h - 1 > y1) y1 = s_dirty[i].y + s_dirty[i].h - 1;
    }
    *x = x0; *y = y0; *w = x1 - x0 + 1; *h = y1 - y0 + 1;
    return true;
}

void gfx_clear_dirty(void) {
    s_dirty_cnt = 0;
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

static inline void put_px(int x, int y, uint16_t color) {
    if (x >= s_clip_x0 && x <= s_clip_x1 && y >= s_clip_y0 && y <= s_clip_y1) {
        s_fb[y * SCREEN_W + x] = color;
    }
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
    uint32_t c32 = ((uint32_t)color << 16) | color;
    for (int py = y0; py <= y1; py++) {
        uint16_t *row = &s_fb[py * SCREEN_W + x0];
        int px = 0;
        if (((uintptr_t)row & 3) && px < cw) {
            row[px++] = color;
        }
        while (px + 1 < cw) {
            *(uint32_t *)(row + px) = c32;
            px += 2;
        }
        if (px < cw) row[px] = color;
    }
    gfx_mark_dirty(x0, y0, cw, y1 - y0 + 1);
}

void gfx_blit_rgb565(int x, int y, int w, int h, const uint16_t *src) {
    if (!src || w <= 0 || h <= 0) return;
    int x0 = x < s_clip_x0 ? s_clip_x0 : x;
    int y0 = y < s_clip_y0 ? s_clip_y0 : y;
    int x1 = (x + w - 1) > s_clip_x1 ? s_clip_x1 : (x + w - 1);
    int y1 = (y + h - 1) > s_clip_y1 ? s_clip_y1 : (y + h - 1);
    if (x0 > x1 || y0 > y1) return;

    int cw = x1 - x0 + 1;
    for (int py = y0; py <= y1; py++) {
        memcpy(&s_fb[py * SCREEN_W + x0],
               &src[(py - y) * w + (x0 - x)],
               (size_t)cw * sizeof(uint16_t));
    }
    gfx_mark_dirty(x0, y0, cw, y1 - y0 + 1);
}

void gfx_blit_sprite(int x, int y, int w, int h, const uint16_t *src, uint16_t transparent_col) {
    if (!src || w <= 0 || h <= 0) return;
    int x0 = x < s_clip_x0 ? s_clip_x0 : x;
    int y0 = y < s_clip_y0 ? s_clip_y0 : y;
    int x1 = (x + w - 1) > s_clip_x1 ? s_clip_x1 : (x + w - 1);
    int y1 = (y + h - 1) > s_clip_y1 ? s_clip_y1 : (y + h - 1);
    if (x0 > x1 || y0 > y1) return;

    for (int py = y0; py <= y1; py++) {
        const uint16_t *srow = &src[(py - y) * w + (x0 - x)];
        uint16_t *drow = &s_fb[py * SCREEN_W + x0];
        int cw = x1 - x0 + 1;
        for (int px = 0; px < cw; px++) {
            uint16_t c = srow[px];
            if (c != transparent_col) drow[px] = c;
        }
    }
    gfx_mark_dirty(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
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

void gfx_circle(int cx, int cy, int r, uint16_t color) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        put_px(cx + x, cy + y, color); put_px(cx + y, cy + x, color);
        put_px(cx - y, cy + x, color); put_px(cx - x, cy + y, color);
        put_px(cx - x, cy - y, color); put_px(cx - y, cy - x, color);
        put_px(cx + y, cy - x, color); put_px(cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
    gfx_mark_dirty(cx - r, cy - r, r * 2 + 1, r * 2 + 1);
}

void gfx_fill_circle(int cx, int cy, int r, uint16_t color) {
    int x = r, y = 0, err = 1 - x;
    while (x >= y) {
        for (int px = cx - x; px <= cx + x; px++) { put_px(px, cy + y, color); put_px(px, cy - y, color); }
        for (int px = cx - y; px <= cx + y; px++) { put_px(px, cy + x, color); put_px(px, cy - x, color); }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
    gfx_mark_dirty(cx - r, cy - r, r * 2 + 1, r * 2 + 1);
}

void gfx_line(int x0, int y0, int x1, int y1, uint16_t color) {
    int bx0 = x0 < x1 ? x0 : x1, by0 = y0 < y1 ? y0 : y1;
    int bx1 = x0 > x1 ? x0 : x1, by1 = y0 > y1 ? y0 : y1;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        put_px(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    gfx_mark_dirty(bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1);
}

static void draw_char_fast(int x, int y, char c, uint16_t fg, uint16_t bg, bool transparent_bg) {
    const uint8_t *glyph = font_get_glyph(c);
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1 << row)) put_px(x + col, y + row, fg);
            else if (!transparent_bg) put_px(x + col, y + row, bg);
        }
    }
    if (!transparent_bg) {
        for (int row = 0; row < 7; row++) put_px(x + 5, y + row, bg);
    }
}

void gfx_char(int x, int y, char c, uint16_t fg, uint16_t bg, bool transparent_bg) {
    draw_char_fast(x, y, c, fg, bg, transparent_bg);
    gfx_mark_dirty(x, y, 6, 7);
}

void gfx_text(int x, int y, const char *str, uint16_t fg, uint16_t bg, bool transparent_bg) {
    int cx = x, cy = y, max_x = x;
    while (*str) {
        if (*str == '\n') {
            cx = x;
            cy += 9;
        } else {
            draw_char_fast(cx, cy, *str, fg, bg, transparent_bg);
            cx += 6;
            if (cx > max_x) max_x = cx;
        }
        str++;
    }
    if (max_x > x) gfx_mark_dirty(x, y, max_x - x, cy - y + 7);
}
