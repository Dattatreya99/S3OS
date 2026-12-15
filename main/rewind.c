#include "rewind.h"
#include "apps.h"
#include "gfx.h"
#include "theme.h"
#include "vdisp.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RW_W 240
#define RW_H 160
#define RW_MAX 20

typedef struct {
    uint16_t px[RW_W * RW_H];
    uint32_t ts_sec;
} rw_frame_t;

static rw_frame_t *s_ring = NULL;
static int  s_head = 0, s_cnt = 0, s_cur = 0;
static bool s_play = false;
static uint64_t s_cap_ms = 0, s_play_ms = 0;

void rewind_init(void) {
    if (!s_ring) {
        s_ring = heap_caps_malloc(RW_MAX * sizeof(rw_frame_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    s_head = s_cnt = s_cur = 0;
}

static void capture_now(void) {
    if (!s_ring) return;
    const uint16_t *fb = gfx_framebuffer();
    if (!fb) return;
    rw_frame_t *f = &s_ring[s_head];
    for (int y = 0; y < RW_H; y++) {
        const uint16_t *src = fb + (y * 2) * SCREEN_W;
        uint16_t *dst = f->px + y * RW_W;
        for (int x = 0; x < RW_W; x++) dst[x] = src[x * 2];
    }
    f->ts_sec = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    s_head = (s_head + 1) % RW_MAX;
    if (s_cnt < RW_MAX) s_cnt++;
    s_cur = s_cnt - 1;
}

void rewind_capture_tick(int active_app_id) {
    if (!s_ring || active_app_id == APP_REWIND) return;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_cap_ms < 800) return;
    s_cap_ms = now;
    capture_now();
}

static int ring_idx(int logical) {
    if (s_cnt == 0) return 0;
    int start = (s_cnt < RW_MAX) ? 0 : s_head;
    return (start + logical) % RW_MAX;
}

void rewind_draw(int cx, int cy, int cw, int ch) {
    const theme_t *th = theme_get();
    if (!s_ring) {
        gfx_text(cx + 8, cy + 20, "PSRAM Ring Unavailable", COL_RED, 0, true);
        return;
    }
    if (s_cnt == 0) capture_now();
    if (s_cur >= s_cnt) s_cur = s_cnt - 1;
    if (s_cur < 0) s_cur = 0;

    rw_frame_t *f = &s_ring[ring_idx(s_cur)];
    int vx = cx + (cw - RW_W) / 2, vy = cy + 16;
    if (vx < cx + 2) vx = cx + 2;
    int draw_w = (cw - 4 < RW_W) ? (cw - 4) : RW_W;
    int draw_h = (ch - 48 < RW_H) ? (ch - 48) : RW_H;
    uint16_t *fb = gfx_framebuffer();
    for (int y = 0; y < draw_h; y++) {
        memcpy(&fb[(vy + y) * SCREEN_W + vx], &f->px[y * RW_W], (size_t)draw_w * 2);
    }
    gfx_draw_rect(vx - 1, vy - 1, draw_w + 2, draw_h + 2, COL_CYAN);

    uint32_t now_s = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    int32_t ago = (int32_t)now_s - (int32_t)f->ts_sec;
    char buf[44];
    snprintf(buf, sizeof(buf), "TimeTravel %d/%d (-%ds)", s_cur + 1, s_cnt, ago < 0 ? 0 : (int)ago);
    gfx_text(cx + 4, cy + 4, buf, COL_YELLOW, 0, true);

    // Timeline bar
    int ty = cy + ch - 28;
    gfx_fill_rect(cx + 6, ty, cw - 12, 6, th->taskbar);
    if (s_cnt > 1) {
        int pos = ((cw - 16) * s_cur) / (s_cnt - 1);
        gfx_fill_rect(cx + 6 + pos, ty - 1, 6, 8, COL_CYAN);
    }

    int by = cy + ch - 18;
    const char *btns[6] = { "|<", "<", s_play ? "||" : ">", ">>", ">|", "Save" };
    int bxs[6] = { 4, 34, 64, 94, 124, 158 };
    int bws[6] = { 26, 26, 26, 26, 26, 40 };
    for (int i = 0; i < 6; i++) {
        gfx_fill_rect(cx + bxs[i], by, bws[i], 14, (i == 2 && s_play) ? COL_GREEN : th->accent_dark);
        gfx_text(cx + bxs[i] + 5, by + 3, btns[i], (i == 2 && s_play) ? COL_BLACK : COL_WHITE, 0, true);
    }
}

void rewind_click(int cx, int cy, int cw, int ch, int mx, int my) {
    int ty = cy + ch - 28;
    if (my >= ty - 3 && my <= ty + 9 && s_cnt > 1) {
        s_play = false;
        int rel = mx - (cx + 6);
        int w = cw - 12;
        if (rel < 0) rel = 0;
        if (rel > w) rel = w;
        s_cur = (rel * (s_cnt - 1)) / w;
        return;
    }
    int by = cy + ch - 18;
    if (my < by || my >= by + 14) return;
    int rx = mx - cx;
    if (rx >= 4 && rx < 30) { s_play = false; s_cur = 0; }
    else if (rx >= 34 && rx < 60) { s_play = false; if (s_cur > 0) s_cur--; }
    else if (rx >= 64 && rx < 90) { s_play = !s_play; }
    else if (rx >= 94 && rx < 120) { s_play = false; if (s_cur < s_cnt - 1) s_cur++; }
    else if (rx >= 124 && rx < 150) { s_play = false; s_cur = s_cnt - 1; }
    else if (rx >= 158 && rx < 198 && s_ring && s_cnt > 0) {
        rw_frame_t *f = &s_ring[ring_idx(s_cur)];
        FILE *fp = fopen("/fs/rewind.bmp", "wb");
        if (fp) {
            uint32_t rsz = RW_W * 3, isz = rsz * RW_H, fsz = 54 + isz;
            uint8_t h[54] = {'B','M',(uint8_t)fsz,(uint8_t)(fsz>>8),(uint8_t)(fsz>>16),(uint8_t)(fsz>>24),
                0,0,0,0,54,0,0,0,40,0,0,0,(uint8_t)RW_W,(uint8_t)(RW_W>>8),0,0,(uint8_t)RW_H,(uint8_t)(RW_H>>8),0,0,
                1,0,24,0,0,0,0,0,(uint8_t)isz,(uint8_t)(isz>>8),(uint8_t)(isz>>16),(uint8_t)(isz>>24)};
            fwrite(h, 1, 54, fp);
            uint8_t row[RW_W * 3];
            for (int y = RW_H - 1; y >= 0; y--) {
                for (int x = 0; x < RW_W; x++) {
                    uint16_t p = f->px[y * RW_W + x];
                    row[x*3] = (uint8_t)((p & 0x1F) << 3);
                    row[x*3+1] = (uint8_t)(((p >> 5) & 0x3F) << 2);
                    row[x*3+2] = (uint8_t)(((p >> 11) & 0x1F) << 3);
                }
                fwrite(row, 1, rsz, fp);
            }
            fclose(fp);
            vdisp_beep(880, 45);
        }
    }
}

bool rewind_key(uint8_t ch) {
    if (ch == 0x13 || ch == 'a') { s_play = false; if (s_cur > 0) s_cur--; return true; }
    if (ch == 0x14 || ch == 'd') { s_play = false; if (s_cur < s_cnt - 1) s_cur++; return true; }
    if (ch == ' ') { s_play = !s_play; return true; }
    return false;
}

bool rewind_tick(void) {
    if (!s_play || s_cnt <= 1) return false;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_play_ms < 220) return false;
    s_play_ms = now;
    s_cur = (s_cur + 1) % s_cnt;
    return true;
}
