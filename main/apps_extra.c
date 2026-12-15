#include "apps_extra.h"
#include "apps.h"
#include "gfx.h"
#include "theme.h"
#include "vdisp.h"
#include "hw_extras.h"
#include "sensors.h"
#include "doom.h"
#include "arcade.h"
#include "render3d.h"
#include "media.h"
#include "smarthome.h"
#include "gps.h"
#include "chip8.h"
#include "rewind.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// --- RGB LED (GPIO48) ---
static uint8_t s_rgb[3] = { 0, 32, 64 };
static bool s_rgb_rainbow = false;
static uint8_t s_rgb_phase = 0;

// --- Oscope ---
static uint16_t s_adc_buf[128];
static bool s_oscope_live = false;

// --- UART1 ---
static char s_uart_lines[8][28];
static int  s_uart_cnt = 0;
static char s_uart_in[24] = "";
static int  s_uart_in_len = 0;

// --- ESP-NOW Chat ---
static char s_chat_lines[8][28];
static int  s_chat_cnt = 0;
static char s_chat_in[24] = "";
static int  s_chat_in_len = 0;

// --- AES Vault ---
static char s_vlt_pin[8] = "1234";
static bool s_vlt_unlocked = false;
static char s_vlt_text[64] = "Secret note";
static int  s_vlt_len = 11;
static char s_vlt_msg[24] = "Locked";

// --- Tetris (10x16) ---
#define TET_W 10
#define TET_H 16
static uint8_t s_tet_grid[TET_H][TET_W];
static int s_tet_x = 4, s_tet_y = 0, s_tet_rot = 0, s_tet_kind = 0, s_tet_score = 0;
static bool s_tet_dead = false;
static uint64_t s_tet_ms = 0;
static const uint16_t s_tet_shapes[4][4] = {
    { 0x0F00, 0x2222, 0x0F00, 0x2222 }, // I
    { 0x0660, 0x0660, 0x0660, 0x0660 }, // O
    { 0x0E40, 0x4C40, 0x4E00, 0x4640 }, // T
    { 0x0E20, 0x44C0, 0x8E00, 0x6440 }, // L
};

// --- Pong ---
static int s_pong_py = 40, s_pong_ay = 40;
static int s_pong_bx = 70, s_pong_by = 48, s_pong_dx = 2, s_pong_dy = 1;
static int s_pong_s1 = 0, s_pong_s2 = 0;
static uint64_t s_pong_ms = 0;

// --- Timer / Pomodoro ---
static bool s_tmr_run = false;
static bool s_tmr_pomo = false;
static uint32_t s_tmr_sec = 0;
static uint64_t s_tmr_ms = 0;

// --- Bench Tools ---
static int s_res_b1 = 1, s_res_b2 = 0, s_res_mul = 2; // 10 * 100 = 1k

// --- Music ---
static int s_mus_idx = -1, s_mus_step = 0;
static uint64_t s_mus_ms = 0;

// --- Plug & Play Sensors Hub ---
static int s_sns_tab = 0; // 0=I2C, 1=Analog/Digital, 2=Sonar(HC-SR04)
static uint64_t s_sns_ms = 0;
static int s_sonar_cm = -1;

static void push_line(char buf[8][28], int *cnt, const char *s) {
    if (*cnt < 8) {
        snprintf(buf[*cnt], 28, "%s", s);
        (*cnt)++;
    } else {
        for (int i = 0; i < 7; i++) memcpy(buf[i], buf[i + 1], 28);
        snprintf(buf[7], 28, "%s", s);
    }
}

static bool tet_hit(int nx, int ny, int rot) {
    uint16_t m = s_tet_shapes[s_tet_kind][rot & 3];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (m & (0x8000 >> (r * 4 + c))) {
                int gx = nx + c, gy = ny + r;
                if (gx < 0 || gx >= TET_W || gy >= TET_H) return true;
                if (gy >= 0 && s_tet_grid[gy][gx]) return true;
            }
    return false;
}

static void tet_reset(void) {
    memset(s_tet_grid, 0, sizeof(s_tet_grid));
    s_tet_x = 3; s_tet_y = 0; s_tet_kind = rand() % 4; s_tet_rot = 0;
    s_tet_score = 0; s_tet_dead = false;
}

void apps_extra_init(void) {
    tet_reset();
    sensors_init();
    doom_init();
    arcade_init();
    render3d_init();
    media_init();
    smarthome_init();
    gps_init();
    chip8_init();
    rewind_init();
    push_line(s_uart_lines, &s_uart_cnt, "UART1 115200 TX17/RX18");
    push_line(s_chat_lines, &s_chat_cnt, "ESP-NOW Broadcast Ready");
}

void apps_extra_close(int id) {
    if (id == APP_RENDER3D) render3d_free();
    else if (id == APP_MEDIA) media_free();
    else if (id == APP_CHIP8) chip8_free();
}

void apps_extra_draw(int id, int cx, int cy, int cw, int ch) {
    const theme_t *th = theme_get();
    char buf[40];

    if (id == APP_RGBLED) {
        gfx_text(cx + 4, cy + 4, "WS2812 RGB (GPIO48):", th->text, 0, true);
        const char *lbl[3] = { "R", "G", "B" };
        const uint16_t cols[3] = { COL_RED, COL_GREEN, COL_ACCENT };
        for (int i = 0; i < 3; i++) {
            int ry = cy + 18 + i * 20;
            gfx_fill_rect(cx + 4, ry, 14, 14, cols[i]);
            gfx_text(cx + 8, ry + 3, lbl[i], COL_WHITE, 0, true);
            gfx_fill_rect(cx + 22, ry, 20, 14, th->accent_dark); gfx_text(cx + 29, ry + 3, "-", COL_WHITE, 0, true);
            snprintf(buf, sizeof(buf), "%3u", s_rgb[i]);
            gfx_text(cx + 48, ry + 3, buf, th->text, 0, true);
            gfx_fill_rect(cx + 74, ry, 20, 14, th->accent_dark); gfx_text(cx + 81, ry + 3, "+", COL_WHITE, 0, true);
        }
        gfx_fill_rect(cx + 4, cy + 82, 64, 15, s_rgb_rainbow ? COL_GREEN : th->accent_dark);
        gfx_text(cx + 10, cy + 86, "Rainbow", s_rgb_rainbow ? COL_BLACK : COL_WHITE, 0, true);
        gfx_fill_rect(cx + 74, cy + 82, 42, 15, COL_CLOSE_BTN);
        gfx_text(cx + 84, cy + 86, "Off", COL_WHITE, 0, true);
    } else if (id == APP_OSCOPE) {
        gfx_fill_rect(cx + 4, cy + 2, 52, 12, th->accent_dark); gfx_text(cx + 8, cy + 5, "Sample", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 60, cy + 2, 46, 12, s_oscope_live ? COL_GREEN : th->win_border);
        gfx_text(cx + 68, cy + 5, "Live", s_oscope_live ? COL_BLACK : COL_WHITE, 0, true);
        gfx_text(cx + 112, cy + 5, "IO4", th->text_dim, 0, true);

        int gx = cx + 4, gy = cy + 17, gw = cw - 8, gh = ch - 21;
        gfx_fill_rect(gx, gy, gw, gh, RGB565(8, 14, 10));
        gfx_draw_rect(gx, gy, gw, gh, th->win_border);
        for (int i = 1; i < 128 && i < gw; i++) {
            int y0 = gy + gh - 2 - (s_adc_buf[i - 1] * (gh - 4)) / 4096;
            int y1 = gy + gh - 2 - (s_adc_buf[i] * (gh - 4)) / 4096;
            gfx_line(gx + i - 1, y0, gx + i, y1, COL_GREEN);
        }
    } else if (id == APP_UART || id == APP_CHAT) {
        char (*lines)[28] = (id == APP_UART) ? s_uart_lines : s_chat_lines;
        int cnt = (id == APP_UART) ? s_uart_cnt : s_chat_cnt;
        const char *in = (id == APP_UART) ? s_uart_in : s_chat_in;
        gfx_fill_rect(cx + 2, cy + 2, cw - 4, ch - 18, RGB565(14, 18, 24));
        for (int i = 0; i < cnt; i++) gfx_text(cx + 5, cy + 4 + i * 10, lines[i], COL_CYAN, 0, true);
        snprintf(buf, sizeof(buf), "> %s_", in);
        gfx_text(cx + 4, cy + ch - 12, buf, COL_WHITE, 0, true);
    } else if (id == APP_VAULT) {
        gfx_text(cx + 4, cy + 4, "AES-128 Hardware Vault", th->accent, 0, true);
        snprintf(buf, sizeof(buf), "PIN: %s  (%s)", s_vlt_pin, s_vlt_msg);
        gfx_text(cx + 4, cy + 16, buf, COL_YELLOW, 0, true);
        gfx_fill_rect(cx + 4, cy + 28, 48, 13, th->accent_dark); gfx_text(cx + 8, cy + 31, "Unlock", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 56, cy + 28, 44, 13, COL_GREEN); gfx_text(cx + 64, cy + 31, "Save", COL_BLACK, 0, true);
        gfx_fill_rect(cx + 104, cy + 28, 44, 13, COL_CLOSE_BTN); gfx_text(cx + 112, cy + 31, "Lock", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 4, cy + 46, cw - 8, ch - 50, RGB565(14, 18, 24));
        gfx_text(cx + 8, cy + 52, s_vlt_unlocked ? s_vlt_text : "**** ENCRYPTED ****", s_vlt_unlocked ? COL_GREEN : th->text_dim, 0, true);
    } else if (id == APP_TETRIS) {
        snprintf(buf, sizeof(buf), "Score:%d", s_tet_score);
        gfx_text(cx + 4, cy + 3, buf, COL_YELLOW, 0, true);
        int gx = cx + 22, gy = cy + 14, cs = 7;
        gfx_fill_rect(gx, gy, TET_W * cs, TET_H * cs, RGB565(12, 16, 22));
        gfx_draw_rect(gx - 1, gy - 1, TET_W * cs + 2, TET_H * cs + 2, th->win_border);
        for (int r = 0; r < TET_H; r++)
            for (int c = 0; c < TET_W; c++)
                if (s_tet_grid[r][c]) gfx_fill_rect(gx + c * cs, gy + r * cs, cs - 1, cs - 1, COL_ACCENT);
        uint16_t m = s_tet_shapes[s_tet_kind][s_tet_rot & 3];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                if (m & (0x8000 >> (r * 4 + c)))
                    gfx_fill_rect(gx + (s_tet_x + c) * cs, gy + (s_tet_y + r) * cs, cs - 1, cs - 1, COL_CYAN);
        if (s_tet_dead) gfx_text(gx + 6, gy + 48, "OVER(Click)", COL_WHITE, COL_RED, false);
    } else if (id == APP_PONG) {
        snprintf(buf, sizeof(buf), "You %d : %d AI", s_pong_s1, s_pong_s2);
        gfx_text(cx + 34, cy + 3, buf, COL_YELLOW, 0, true);
        int gx = cx + 4, gy = cy + 14, gw = cw - 8, gh = ch - 18;
        gfx_fill_rect(gx, gy, gw, gh, RGB565(12, 16, 22));
        gfx_fill_rect(gx + 4, gy + s_pong_py, 4, 22, COL_CYAN);
        gfx_fill_rect(gx + gw - 8, gy + s_pong_ay, 4, 22, COL_RED);
        gfx_fill_rect(gx + s_pong_bx, gy + s_pong_by, 5, 5, COL_WHITE);
    } else if (id == APP_TIMER) {
        snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)(s_tmr_sec / 60), (unsigned long)(s_tmr_sec % 60));
        gfx_text(cx + 42, cy + 18, buf, COL_CYAN, 0, true);
        gfx_text(cx + 30, cy + 32, s_tmr_pomo ? "Pomodoro 25m" : "Stopwatch", th->text_dim, 0, true);
        gfx_fill_rect(cx + 6, cy + 50, 44, 15, s_tmr_run ? COL_RED : COL_GREEN);
        gfx_text(cx + 12, cy + 54, s_tmr_run ? "Stop" : "Start", COL_BLACK, 0, true);
        gfx_fill_rect(cx + 54, cy + 50, 40, 15, th->accent_dark); gfx_text(cx + 60, cy + 54, "Rst", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 98, cy + 50, 40, 15, th->accent_dark); gfx_text(cx + 104, cy + 54, "25m", COL_WHITE, 0, true);
    } else if (id == APP_BENCH) {
        static const char *bcol[10] = {"Blk","Brn","Red","Org","Yel","Grn","Blu","Vio","Gry","Wht"};
        gfx_text(cx + 4, cy + 4, "Resistor Band Calc:", th->accent, 0, true);
        gfx_fill_rect(cx + 6,  cy + 18, 34, 14, th->accent_dark); gfx_text(cx + 12, cy + 21, bcol[s_res_b1], COL_WHITE, 0, true);
        gfx_fill_rect(cx + 44, cy + 18, 34, 14, th->accent_dark); gfx_text(cx + 50, cy + 21, bcol[s_res_b2], COL_WHITE, 0, true);
        gfx_fill_rect(cx + 82, cy + 18, 34, 14, th->accent_dark); gfx_text(cx + 88, cy + 21, bcol[s_res_mul], COL_WHITE, 0, true);
        uint32_t ohms = (uint32_t)(s_res_b1 * 10 + s_res_b2);
        for (int i = 0; i < s_res_mul && i < 6; i++) ohms *= 10;
        if (ohms >= 1000000) snprintf(buf, sizeof(buf), "= %lu.%lu MOhm", (unsigned long)(ohms/1000000), (unsigned long)((ohms%1000000)/100000));
        else if (ohms >= 1000) snprintf(buf, sizeof(buf), "= %lu.%lu kOhm", (unsigned long)(ohms/1000), (unsigned long)((ohms%1000)/100));
        else snprintf(buf, sizeof(buf), "= %lu Ohm", (unsigned long)ohms);
        gfx_text(cx + 6, cy + 40, buf, COL_GREEN, 0, true);
        gfx_text(cx + 6, cy + 58, "Ohm's Law @ 3.3V:", th->text_dim, 0, true);
        snprintf(buf, sizeof(buf), "I = %.2f mA", ohms ? (3300.0f / ohms) : 0.0f);
        gfx_text(cx + 6, cy + 70, buf, COL_YELLOW, 0, true);
    } else if (id == APP_MUSIC) {
        static const char *tunes[4] = { "1. Retro Arp", "2. Coin Chime", "3. Alert Siren", "4. Stop" };
        gfx_text(cx + 4, cy + 4, "Chiptune Synth:", th->accent, 0, true);
        for (int i = 0; i < 4; i++) {
            int by = cy + 18 + i * 18;
            gfx_fill_rect(cx + 6, by, cw - 12, 14, (s_mus_idx == i) ? th->accent : th->accent_dark);
            gfx_text(cx + 12, by + 3, tunes[i], COL_WHITE, 0, true);
        }
    } else if (id == APP_BMP) {
        FILE *f = fopen("/fs/shot.bmp", "rb");
        if (!f) {
            gfx_text(cx + 8, cy + 16, "No /fs/shot.bmp", COL_YELLOW, 0, true);
            gfx_text(cx + 8, cy + 30, "Click [SS] on taskbar", th->text_dim, 0, true);
        } else {
            fseek(f, 54, SEEK_SET);
            uint8_t row[320 * 3];
            for (int y = 239; y >= 0; y--) {
                if (fread(row, 1, 320 * 3, f) != 320 * 3) break;
                if (y % 2 != 0) continue;
                int dy = cy + (y / 2);
                if (dy >= cy + ch) continue;
                for (int x = 0; x < 320; x += 2) {
                    int dx = cx + 4 + (x / 2);
                    if (dx < cx + cw) gfx_pixel(dx, dy, RGB565(row[x*3+2], row[x*3+1], row[x*3]));
                }
            }
            fclose(f);
        }
    } else if (id == APP_SENSORS) {
        const char *tabs[3] = { "I2C", "Analog", "Sonar" };
        for (int i = 0; i < 3; i++) {
            int bx = cx + 3 + i * 44;
            gfx_fill_rect(bx, cy + 2, 42, 12, (s_sns_tab == i) ? th->accent : th->accent_dark);
            gfx_text(bx + 5, cy + 5, tabs[i], COL_WHITE, 0, true);
        }
        if (s_sns_tab == 0) {
            int sda = 0, scl = 0; sensors_i2c_pins(&sda, &scl);
            gfx_fill_rect(cx + 3, cy + 16, 46, 11, th->win_border); gfx_text(cx + 8, cy + 18, "Scan", COL_WHITE, 0, true);
            snprintf(buf, sizeof(buf), "SDA%d/SCL%d", sda, scl);
            gfx_fill_rect(cx + 52, cy + 16, 66, 11, th->win_border); gfx_text(cx + 55, cy + 18, buf, COL_WHITE, 0, true);
            int cnt = sensors_i2c_count();
            if (cnt == 0) {
                gfx_text(cx + 4, cy + 34, "Plug I2C sensor & Scan", th->text_dim, 0, true);
            } else {
                for (int i = 0; i < cnt && i < 4; i++) {
                    const sns_i2c_dev_t *d = sensors_i2c_get(i);
                    snprintf(buf, sizeof(buf), "%s:", d->name);
                    gfx_text(cx + 4, cy + 32 + i * 18, buf, COL_CYAN, 0, true);
                    gfx_text(cx + 8, cy + 41 + i * 18, d->reading, COL_GREEN, 0, true);
                }
            }
        } else if (s_sns_tab == 1) {
            static const int pnums[6] = { 1, 2, 4, 5, 6, 7 };
            uint16_t mvs[6]; sensors_read_adc_mv(mvs);
            uint8_t dmask = sensors_read_digital_mask();
            for (int i = 0; i < 6; i++) {
                int ry = cy + 18 + i * 14;
                snprintf(buf, sizeof(buf), "IO%d %u.%02uV %s", pnums[i], mvs[i] / 1000, (mvs[i] % 1000) / 10,
                         (dmask & (1 << i)) ? "HI" : "LO");
                gfx_text(cx + 4, ry, buf, th->text, 0, true);
                int bw = (mvs[i] * 56) / 3300;
                gfx_draw_rect(cx + 98, ry, 58, 7, th->win_border);
                gfx_fill_rect(cx + 99, ry + 1, bw, 5, COL_GREEN);
            }
        } else {
            gfx_text(cx + 4, cy + 20, "HC-SR04 (T:IO5 E:IO6)", th->text_dim, 0, true);
            if (s_sonar_cm >= 0) snprintf(buf, sizeof(buf), "Dist: %d cm", s_sonar_cm);
            else snprintf(buf, sizeof(buf), "Dist: --- (timeout)");
            gfx_text(cx + 12, cy + 42, buf, COL_CYAN, 0, true);
        }
    } else if (id == APP_DOOM) {
        doom_draw(cx, cy, cw, ch);
    } else if (id == APP_ARCADE) {
        arcade_draw(cx, cy, cw, ch);
    } else if (id == APP_RENDER3D) {
        render3d_draw(cx, cy, cw, ch);
    } else if (id == APP_MEDIA) {
        media_draw(cx, cy, cw, ch);
    } else if (id == APP_SMARTHOME) {
        smarthome_draw(cx, cy, cw, ch);
    } else if (id == APP_GPS) {
        gps_draw(cx, cy, cw, ch);
    } else if (id == APP_CHIP8) {
        chip8_draw(cx, cy, cw, ch);
    } else if (id == APP_REWIND) {
        rewind_draw(cx, cy, cw, ch);
    }
}

bool apps_extra_click(int id, int cx, int cy, int cw, int ch, int mx, int my) {
    if (id == APP_RGBLED) {
        for (int i = 0; i < 3; i++) {
            int ry = cy + 18 + i * 20;
            if (my >= ry && my < ry + 14) {
                if (mx >= cx + 22 && mx < cx + 42) s_rgb[i] = (s_rgb[i] >= 16) ? s_rgb[i] - 16 : 0;
                if (mx >= cx + 74 && mx < cx + 94) s_rgb[i] = (s_rgb[i] <= 239) ? s_rgb[i] + 16 : 255;
                s_rgb_rainbow = false;
                hw_rgb_set(s_rgb[0], s_rgb[1], s_rgb[2]);
            }
        }
        if (my >= cy + 82 && my < cy + 97) {
            if (mx < cx + 70) s_rgb_rainbow = !s_rgb_rainbow;
            else { s_rgb_rainbow = false; s_rgb[0] = s_rgb[1] = s_rgb[2] = 0; hw_rgb_set(0, 0, 0); }
        }
    } else if (id == APP_OSCOPE) {
        if (my >= cy + 2 && my < cy + 14) {
            if (mx < cx + 58) hw_oscope_sample(s_adc_buf, 128);
            else if (mx < cx + 108) s_oscope_live = !s_oscope_live;
        }
    } else if (id == APP_VAULT) {
        if (my >= cy + 28 && my < cy + 41) {
            if (mx < cx + 54) {
                s_vlt_unlocked = hw_vault_load(s_vlt_pin, s_vlt_text, sizeof(s_vlt_text));
                s_vlt_len = (int)strlen(s_vlt_text);
                snprintf(s_vlt_msg, sizeof(s_vlt_msg), s_vlt_unlocked ? "Unlocked" : "Bad PIN");
            } else if (mx < cx + 102 && s_vlt_unlocked) {
                hw_vault_save(s_vlt_pin, s_vlt_text);
                snprintf(s_vlt_msg, sizeof(s_vlt_msg), "Saved!");
                vdisp_beep(800, 40);
            } else if (mx >= cx + 104) {
                s_vlt_unlocked = false;
                snprintf(s_vlt_msg, sizeof(s_vlt_msg), "Locked");
            }
        }
    } else if (id == APP_TETRIS && s_tet_dead) {
        tet_reset();
    } else if (id == APP_TIMER) {
        if (my >= cy + 50 && my < cy + 65) {
            if (mx < cx + 52) s_tmr_run = !s_tmr_run;
            else if (mx < cx + 96) { s_tmr_run = false; s_tmr_pomo = false; s_tmr_sec = 0; }
            else { s_tmr_pomo = true; s_tmr_sec = 25 * 60; s_tmr_run = true; }
        }
    } else if (id == APP_BENCH) {
        if (my >= cy + 18 && my < cy + 32) {
            if (mx < cx + 42) s_res_b1 = (s_res_b1 + 1) % 10;
            else if (mx < cx + 80) s_res_b2 = (s_res_b2 + 1) % 10;
            else s_res_mul = (s_res_mul + 1) % 6;
        }
    } else if (id == APP_MUSIC) {
        int idx = (my - (cy + 18)) / 18;
        if (idx >= 0 && idx < 3) { s_mus_idx = idx; s_mus_step = 0; s_mus_ms = 0; }
        else if (idx == 3) s_mus_idx = -1;
    } else if (id == APP_SENSORS) {
        if (my >= cy + 2 && my < cy + 14) {
            int ti = (mx - (cx + 3)) / 44;
            if (ti >= 0 && ti < 3) s_sns_tab = ti;
        } else if (s_sns_tab == 0 && my >= cy + 16 && my < cy + 27) {
            if (mx < cx + 50) { sensors_scan_i2c(); vdisp_beep(800, 35); }
            else if (mx < cx + 120) { sensors_set_i2c_pair((sensors_get_i2c_pair() + 1) % 4); }
        }
    } else if (id == APP_DOOM) {
        doom_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_ARCADE) {
        return arcade_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_RENDER3D) {
        render3d_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_MEDIA) {
        media_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_SMARTHOME) {
        smarthome_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_GPS) {
        gps_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_CHIP8) {
        chip8_click(cx, cy, cw, ch, mx, my);
    } else if (id == APP_REWIND) {
        rewind_click(cx, cy, cw, ch, mx, my);
    }
    return false;
}

bool apps_extra_key(int id, uint8_t ch) {
    if (id == APP_UART || id == APP_CHAT) {
        char *in = (id == APP_UART) ? s_uart_in : s_chat_in;
        int *len = (id == APP_UART) ? &s_uart_in_len : &s_chat_in_len;
        if (ch == '\r' || ch == '\n') {
            if (id == APP_UART) { hw_uart_send(in); hw_uart_send("\n"); push_line(s_uart_lines, &s_uart_cnt, in); }
            else { hw_espnow_send(in); push_line(s_chat_lines, &s_chat_cnt, in); }
            *len = 0; in[0] = '\0'; return true;
        } else if (ch == '\b' || ch == 127) {
            if (*len > 0) { in[--(*len)] = '\0'; return true; }
        } else if (ch >= 0x20 && ch <= 0x7E && *len < 22) {
            in[(*len)++] = (char)ch; in[*len] = '\0'; return true;
        }
    } else if (id == APP_VAULT && s_vlt_unlocked) {
        if (ch == '\b' || ch == 127) { if (s_vlt_len > 0) { s_vlt_text[--s_vlt_len] = '\0'; return true; } }
        else if (ch >= 0x20 && ch <= 0x7E && s_vlt_len < 60) { s_vlt_text[s_vlt_len++] = (char)ch; s_vlt_text[s_vlt_len] = '\0'; return true; }
    } else if (id == APP_TETRIS && !s_tet_dead) {
        if (ch == 0x13 || ch == 'a') { if (!tet_hit(s_tet_x - 1, s_tet_y, s_tet_rot)) s_tet_x--; }
        else if (ch == 0x14 || ch == 'd') { if (!tet_hit(s_tet_x + 1, s_tet_y, s_tet_rot)) s_tet_x++; }
        else if (ch == 0x11 || ch == 'w') { if (!tet_hit(s_tet_x, s_tet_y, s_tet_rot + 1)) s_tet_rot = (s_tet_rot + 1) & 3; }
        else if (ch == 0x12 || ch == 's') { if (!tet_hit(s_tet_x, s_tet_y + 1, s_tet_rot)) s_tet_y++; }
        return true;
    } else if (id == APP_PONG) {
        if ((ch == 0x11 || ch == 'w') && s_pong_py > 4) s_pong_py -= 6;
        if ((ch == 0x12 || ch == 's') && s_pong_py < 70) s_pong_py += 6;
        return true;
    } else if (id == APP_DOOM) {
        return doom_key(ch);
    } else if (id == APP_ARCADE) {
        return arcade_key(ch);
    } else if (id == APP_RENDER3D) {
        return render3d_key(ch);
    } else if (id == APP_MEDIA) {
        return media_key(ch);
    } else if (id == APP_CHIP8) {
        return chip8_key(ch);
    } else if (id == APP_REWIND) {
        return rewind_key(ch);
    }
    return false;
}

bool apps_extra_tick(int active_id) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    bool dirty = false;

    char tmp[48];
    if (hw_uart_read(tmp, sizeof(tmp)) > 0) { push_line(s_uart_lines, &s_uart_cnt, tmp); dirty = true; }
    if (hw_espnow_pop(tmp, sizeof(tmp))) { push_line(s_chat_lines, &s_chat_cnt, tmp); vdisp_beep(900, 30); dirty = true; }

    if (s_rgb_rainbow) {
        s_rgb_phase += 5;
        hw_rgb_set(s_rgb_phase, (uint8_t)(s_rgb_phase + 85), (uint8_t)(s_rgb_phase + 170));
    }
    if (s_mus_idx >= 0 && now - s_mus_ms >= 140) {
        s_mus_ms = now;
        static const uint16_t m[3][6] = {
            {440, 554, 659, 880, 659, 554}, {988, 1319, 0, 988, 1319, 0}, {800, 600, 800, 600, 800, 600}
        };
        uint16_t f = m[s_mus_idx][s_mus_step];
        if (f) vdisp_beep(f, 90);
        if (++s_mus_step >= 6) s_mus_idx = -1;
    }
    if (s_tmr_run && now - s_tmr_ms >= 1000) {
        s_tmr_ms = now;
        if (s_tmr_pomo) { if (s_tmr_sec > 0) s_tmr_sec--; else { s_tmr_run = false; vdisp_beep(880, 200); } }
        else s_tmr_sec++;
        if (active_id == APP_TIMER) dirty = true;
    }
    if (active_id == APP_OSCOPE && s_oscope_live) { hw_oscope_sample(s_adc_buf, 128); dirty = true; }
    if (active_id == APP_SENSORS && now - s_sns_ms >= 400) {
        s_sns_ms = now;
        if (s_sns_tab == 0) sensors_poll_i2c();
        else if (s_sns_tab == 2) s_sonar_cm = sensors_read_hcsr04_cm();
        dirty = true;
    }
    if (active_id == APP_PONG && now - s_pong_ms >= 45) {
        s_pong_ms = now;
        s_pong_bx += s_pong_dx; s_pong_by += s_pong_dy;
        if (s_pong_by <= 2 || s_pong_by >= 92) s_pong_dy = -s_pong_dy;
        if (s_pong_bx <= 8 && s_pong_by >= s_pong_py && s_pong_by <= s_pong_py + 22) { s_pong_dx = 2; vdisp_beep(600, 20); }
        if (s_pong_bx >= 130 && s_pong_by >= s_pong_ay && s_pong_by <= s_pong_ay + 22) { s_pong_dx = -2; vdisp_beep(500, 20); }
        if (s_pong_bx < 0) { s_pong_s2++; s_pong_bx = 70; s_pong_dx = 2; }
        if (s_pong_bx > 138) { s_pong_s1++; s_pong_bx = 70; s_pong_dx = -2; }
        if (s_pong_by > s_pong_ay + 11 && s_pong_ay < 72) s_pong_ay += 2;
        else if (s_pong_by < s_pong_ay + 11 && s_pong_ay > 2) s_pong_ay -= 2;
        dirty = true;
    }
    if (active_id == APP_TETRIS && !s_tet_dead && now - s_tet_ms >= 350) {
        s_tet_ms = now;
        if (!tet_hit(s_tet_x, s_tet_y + 1, s_tet_rot)) {
            s_tet_y++;
        } else {
            uint16_t m = s_tet_shapes[s_tet_kind][s_tet_rot & 3];
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    if (m & (0x8000 >> (r * 4 + c)) && s_tet_y + r >= 0)
                        s_tet_grid[s_tet_y + r][s_tet_x + c] = 1;
            for (int r = TET_H - 1; r >= 0; r--) {
                bool full = true;
                for (int c = 0; c < TET_W; c++) if (!s_tet_grid[r][c]) full = false;
                if (full) {
                    s_tet_score += 100; vdisp_beep(880, 40);
                    for (int rr = r; rr > 0; rr--) memcpy(s_tet_grid[rr], s_tet_grid[rr - 1], TET_W);
                    memset(s_tet_grid[0], 0, TET_W);
                    r++;
                }
            }
            s_tet_x = 3; s_tet_y = 0; s_tet_kind = rand() % 4; s_tet_rot = 0;
            if (tet_hit(s_tet_x, s_tet_y, s_tet_rot)) { s_tet_dead = true; vdisp_beep(180, 200); }
        }
        dirty = true;
    }
    if (active_id == APP_DOOM && doom_tick()) dirty = true;
    if (active_id == APP_RENDER3D && render3d_tick()) dirty = true;
    if (active_id == APP_MEDIA && media_tick()) dirty = true;
    if (active_id == APP_SMARTHOME && smarthome_tick()) dirty = true;
    if (active_id == APP_GPS && gps_tick()) dirty = true;
    if (active_id == APP_CHIP8 && chip8_tick()) dirty = true;
    if (active_id == APP_REWIND && rewind_tick()) dirty = true;
    return dirty;
}
