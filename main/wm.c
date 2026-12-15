#include "wm.h"
#include "esp_attr.h"
#include "gfx.h"
#include "hal_disp.h"
#include "vdisp.h"
#include "vm.h"
#include "js.h"
#include "apps.h"
#include "apps_extra.h"
#include "rewind.h"
#include "hw_extras.h"
#include "web_srv.h"
#include "theme.h"
#include "net.h"
#include "fs.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define TASKBAR_H  18
#define TITLEBAR_H 14
#define MAX_WINDOWS 26

typedef struct {
    bool open;
    bool minimized;
    bool maximized;
    app_id_t id;
    char title[20];
    int x, y, w, h;
    int ox, oy, ow, oh;
} win_t;

EXT_RAM_BSS_ATTR static win_t s_wins[MAX_WINDOWS];
static int s_win_count = 0;

typedef struct {
    uint32_t magic;
    int count;
    struct { uint8_t id; int16_t x, y, w, h; uint8_t min; } w[MAX_WINDOWS];
} rtc_session_t;

RTC_DATA_ATTR static rtc_session_t s_rtc_sess;
static uint32_t s_last_render_ms = 0;
static uint64_t s_shed_ms = 0;

static void save_rtc_session(void) {
    s_rtc_sess.magic = 0x53334F53;
    int c = 0;
    for (int i = 0; i < s_win_count && c < MAX_WINDOWS; i++) {
        if (s_wins[i].open) {
            s_rtc_sess.w[c].id = (uint8_t)s_wins[i].id;
            s_rtc_sess.w[c].x = (int16_t)s_wins[i].x;
            s_rtc_sess.w[c].y = (int16_t)s_wins[i].y;
            s_rtc_sess.w[c].w = (int16_t)s_wins[i].w;
            s_rtc_sess.w[c].h = (int16_t)s_wins[i].h;
            s_rtc_sess.w[c].min = s_wins[i].minimized ? 1 : 0;
            c++;
        }
    }
    s_rtc_sess.count = c;
}
static bool s_start_open = false;
static bool s_screensaver = false;
static bool s_sleeping = false;
static bool s_locked = false;
static char s_pin_in[8] = "";
static int  s_pin_len = 0;
static bool s_vkb_open = false;
static bool s_ctx_open = false;
static int  s_ctx_x = 0, s_ctx_y = 0;

static int s_mx = SCREEN_W / 2, s_my = SCREEN_H / 2;
static int s_old_mx = SCREEN_W / 2, s_old_my = SCREEN_H / 2;
static uint16_t s_cursor_bg[8 * 11];
static bool s_cursor_saved = false;

static uint16_t s_mbtn = 0;
static bool s_dragging = false;
static int s_drag_off_x = 0, s_drag_off_y = 0;
static bool s_sketch_dragging = false;

static bool s_needs_redraw = true;
static bool s_cursor_dirty = false;
static uint64_t s_last_tick_ms = 0;
static uint64_t s_last_ss_ms = 0;
static uint64_t s_last_activity_ms = 0;

static const app_id_t s_desk_apps[5] = { APP_TERMINAL, APP_FILES, APP_BROWSER, APP_SENSORS, APP_SNAKE };
static const char *s_desk_lbls[5]    = { "Term", "Files", "Web", "Sens", "Snake" };

static const char *app_name(app_id_t id) {
    static const char *names[APP_COUNT] = {
        "Terminal", "SysMon", "Files", "Notepad",
        "Wi-Fi", "Snake", "Mines", "Calc",
        "GPIO", "Sketch", "Settings", "VM Gfx",
        "Browser", "Devices", "RGB LED", "Oscope",
        "UART1", "MeshChat", "Vault", "Tetris",
        "Pong", "Timer", "Bench", "Music",
        "BMP View", "Sensors", "Doom", "Arcade", "Render3D", "Media", "SmartHome",
        "GPS Map", "CHIP-8", "TimeTrvl"
    };
    return (id < APP_COUNT) ? names[id] : "App";
}

static void os_power_action(int mode) {
    s_start_open = false;
    s_ctx_open = false;
    if (mode == 0) {
        s_sleeping = true;
        s_needs_redraw = true;
        vdisp_beep(440, 60);
    } else if (mode == 1) {
        gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
        gfx_text(106, 114, "Rebooting S3OS...", COL_CYAN, 0, true);
        vdisp_flush();
        vdisp_beep(520, 60);
        vTaskDelay(pdMS_TO_TICKS(150));
        fs_unmount();
        esp_restart();
    } else if (mode == 2) {
        gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
        gfx_text(90, 108, "Shutting down S3OS...", COL_YELLOW, 0, true);
        gfx_text(74, 122, "Press BOOT (IO0) to wake", COL_TEXT_DIM, 0, true);
        vdisp_flush();
        vdisp_beep(600, 70);
        vTaskDelay(pdMS_TO_TICKS(80));
        vdisp_beep(380, 120);
        vTaskDelay(pdMS_TO_TICKS(200));
        fs_unmount();
        esp_wifi_stop();
        esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
        esp_deep_sleep_start();
    }
}

static void open_or_focus_app(app_id_t id) {
    s_start_open = false;
    s_ctx_open = false;
    s_screensaver = false;
    s_sleeping = false;
    for (int i = 0; i < s_win_count; i++) {
        if (s_wins[i].id == id) {
            win_t w = s_wins[i];
            w.open = true; w.minimized = false;
            for (int j = i; j < s_win_count - 1; j++) s_wins[j] = s_wins[j + 1];
            s_wins[s_win_count - 1] = w;
            s_needs_redraw = true;
            return;
        }
    }
    if (s_win_count >= MAX_WINDOWS) return;

    win_t w = {0};
    w.open = true; w.id = id;
    snprintf(w.title, sizeof(w.title), "%s", app_name(id));
    if (id == APP_TERMINAL)      { w.x = 52;  w.y = 10; w.w = 216; w.h = 136; }
    else if (id == APP_SYSMON)   { w.x = 154; w.y = 18; w.w = 158; w.h = 130; }
    else if (id == APP_FILES)    { w.x = 54;  w.y = 24; w.w = 164; w.h = 138; }
    else if (id == APP_NOTEPAD)  { w.x = 54;  w.y = 28; w.w = 210; w.h = 148; }
    else if (id == APP_WIFI)     { w.x = 66;  w.y = 28; w.w = 188; w.h = 134; }
    else if (id == APP_SNAKE)    { w.x = 80;  w.y = 30; w.w = 156; w.h = 130; }
    else if (id == APP_MINES)    { w.x = 86;  w.y = 34; w.w = 146; w.h = 136; }
    else if (id == APP_CALC)     { w.x = 102; w.y = 36; w.w = 114; w.h = 128; }
    else if (id == APP_GPIO)     { w.x = 90;  w.y = 48; w.w = 156; w.h = 104; }
    else if (id == APP_SETTINGS) { w.x = 94;  w.y = 38; w.w = 136; w.h = 126; }
    else if (id == APP_VMGFX)    { w.x = 76;  w.y = 34; w.w = 168; w.h = 134; }
    else if (id == APP_BROWSER)  { w.x = 48;  w.y = 14; w.w = 248; w.h = 176; }
    else if (id == APP_DEVICES)  { w.x = 68;  w.y = 28; w.w = 212; w.h = 136; }
    else if (id == APP_RGBLED)   { w.x = 84;  w.y = 40; w.w = 132; w.h = 122; }
    else if (id == APP_OSCOPE)   { w.x = 64;  w.y = 36; w.w = 156; w.h = 118; }
    else if (id == APP_TETRIS)   { w.x = 96;  w.y = 22; w.w = 120; w.h = 148; }
    else if (id == APP_PONG)     { w.x = 76;  w.y = 34; w.w = 152; w.h = 122; }
    else if (id == APP_BMP)      { w.x = 66;  w.y = 24; w.w = 172; w.h = 142; }
    else if (id == APP_SENSORS)  { w.x = 60;  w.y = 24; w.w = 172; w.h = 128; }
    else if (id == APP_DOOM)     { w.x = 40;  w.y = 12; w.w = 240; w.h = 180; }
    else if (id == APP_ARCADE)   { w.x = 72;  w.y = 26; w.w = 176; w.h = 152; }
    else if (id == APP_RENDER3D) { w.x = 40;  w.y = 12; w.w = 240; w.h = 180; }
    else if (id == APP_MEDIA)    { w.x = 90;  w.y = 28; w.w = 260; w.h = 190; }
    else if (id == APP_SMARTHOME){ w.x = 120; w.y = 32; w.w = 220; w.h = 160; }
    else if (id == APP_GPS)      { w.x = 90;  w.y = 26; w.w = 240; w.h = 176; }
    else if (id == APP_CHIP8)    { w.x = 100; w.y = 28; w.w = 220; w.h = 156; }
    else if (id == APP_REWIND)   { w.x = 76;  w.y = 18; w.w = 260; w.h = 216; }
    else                         { w.x = 76;  w.y = 44; w.w = 160; w.h = 122; }
    s_wins[s_win_count++] = w;
    save_rtc_session();
    s_needs_redraw = true;
}

static int top_visible_win(void) {
    for (int i = s_win_count - 1; i >= 0; i--) {
        if (s_wins[i].open && !s_wins[i].minimized) return i;
    }
    return -1;
}

static void save_and_draw_cursor(int x, int y) {
    static const uint8_t arrow[11] = {
        0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xF0, 0xD8, 0x8C, 0x0C, 0x00
    };
    uint16_t *fb = gfx_framebuffer();
    for (int r = 0; r < 11; r++) {
        for (int c = 0; c < 8; c++) {
            int px = x + c, py = y + r;
            if (px >= 0 && px < SCREEN_W && py >= 0 && py < SCREEN_H) {
                s_cursor_bg[r * 8 + c] = fb[py * SCREEN_W + px];
            }
        }
    }
    s_cursor_saved = true; s_old_mx = x; s_old_my = y;
    for (int r = 0; r < 11; r++) {
        for (int c = 0; c < 8; c++) {
            if (arrow[r] & (0x80 >> c)) gfx_pixel(x + c, y + r, COL_WHITE);
            else if ((c > 0 && (arrow[r] & (0x80 >> (c - 1)))) ||
                     (r > 0 && (arrow[r - 1] & (0x80 >> c)))) gfx_pixel(x + c, y + r, COL_BLACK);
        }
    }
}

static void restore_cursor_bg(void) {
    if (!s_cursor_saved) return;
    uint16_t *fb = gfx_framebuffer();
    for (int r = 0; r < 11; r++) {
        for (int c = 0; c < 8; c++) {
            int px = s_old_mx + c, py = s_old_my + r;
            if (px >= 0 && px < SCREEN_W && py >= 0 && py < SCREEN_H) {
                fb[py * SCREEN_W + px] = s_cursor_bg[r * 8 + c];
            }
        }
    }
    gfx_mark_dirty(s_old_mx, s_old_my, 8, 11);
}

static void render_desktop(void) {
    const theme_t *th = theme_get();
    int wp = theme_wallpaper();
    int dh = SCREEN_H - TASKBAR_H;
    if (wp == 1) {
        for (int y = 0; y < dh; y += 2) {
            uint8_t r = (uint8_t)(20 + (y * 120) / dh);
            uint8_t g = (uint8_t)(16 + (y * 45) / dh);
            uint8_t b = (uint8_t)(65 - (y * 35) / dh);
            gfx_fill_rect(0, y, SCREEN_W, 2, RGB565(r, g, b));
        }
    } else if (wp == 2) {
        gfx_fill_rect(0, 0, SCREEN_W, dh, RGB565(8, 10, 22));
        for (int i = 0; i < 48; i++) {
            int sx = (i * 73 + 19) % SCREEN_W;
            int sy = (i * 41 + 11) % dh;
            gfx_pixel(sx, sy, (i & 3) == 0 ? COL_CYAN : COL_WHITE);
        }
    } else {
        gfx_fill_rect(0, 0, SCREEN_W, dh, th->bg);
        for (int x = 0; x < SCREEN_W; x += 24) gfx_vline(x, 0, dh, th->bg_grid);
        for (int y = 0; y < dh; y += 24) gfx_hline(0, y, SCREEN_W, th->bg_grid);
    }
    gfx_text(52, SCREEN_H - TASKBAR_H - 14, "S3OS v2 // N16R8", th->bg_grid, 0, true);

    // Desktop Icons
    for (int i = 0; i < 5; i++) {
        int ix = 8, iy = 10 + i * 38;
        gfx_fill_rect(ix + 4, iy, 22, 20, th->accent_dark);
        gfx_draw_rect(ix + 4, iy, 22, 20, th->accent);
        gfx_text(ix + 12, iy + 6, (char[2]){s_desk_lbls[i][0], 0}, COL_WHITE, 0, true);
        gfx_text(ix, iy + 23, s_desk_lbls[i], th->text, 0, true);
    }

    int top_idx = top_visible_win();
    for (int i = 0; i < s_win_count; i++) {
        win_t *w = &s_wins[i];
        if (!w->open || w->minimized) continue;
        bool focused = (i == top_idx);

        if (!w->maximized) gfx_fill_rect(w->x + 2, w->y + 2, w->w, w->h, RGB565(8, 12, 20));
        gfx_fill_rect(w->x, w->y, w->w, w->h, th->win_bg);
        gfx_draw_rect(w->x, w->y, w->w, w->h, focused ? th->accent : th->win_border);

        gfx_fill_rect(w->x + 1, w->y + 1, w->w - 2, TITLEBAR_H - 1,
                      focused ? th->title_act : th->title_inact);
        gfx_text(w->x + 5, w->y + 4, w->title, COL_WHITE, 0, true);

        // [_] Minimize, [+] Maximize, [x] Close
        int mn_b = w->x + w->w - 37;
        gfx_fill_rect(mn_b, w->y + 2, 11, 10, th->win_border);
        gfx_text(mn_b + 3, w->y + 2, "_", COL_WHITE, 0, true);

        int mx_b = w->x + w->w - 25;
        gfx_fill_rect(mx_b, w->y + 2, 11, 10, th->win_border);
        gfx_text(mx_b + 3, w->y + 2, w->maximized ? "-" : "+", COL_WHITE, 0, true);

        int cx_b = w->x + w->w - 13;
        gfx_fill_rect(cx_b, w->y + 2, 11, 10, COL_CLOSE_BTN);
        gfx_text(cx_b + 3, w->y + 2, "x", COL_WHITE, 0, true);

        int cx = w->x + 2, cy = w->y + TITLEBAR_H + 1;
        int cw = w->w - 4, ch = w->h - TITLEBAR_H - 3;
        gfx_set_clip(cx, cy, cw, ch);
        apps_draw(w->id, cx, cy, cw, ch);
        gfx_reset_clip();
    }

    // Start Menu + Power Row (12 rows x 3 cols)
    if (s_start_open) {
        int rows = 12;
        int mh = rows * 14 + 24;
        int my = SCREEN_H - TASKBAR_H - mh;
        gfx_fill_rect(2, my, 214, mh, th->taskbar);
        gfx_draw_rect(2, my, 214, mh, th->accent);
        for (int i = 0; i < 33; i++) {
            int col = i / rows, row = i % rows;
            app_id_t aid = (app_id_t)(i < 11 ? i : i + 1); // skip VM Gfx in menu
            gfx_text(8 + col * 70, my + 5 + row * 14, app_name(aid), th->text, 0, true);
        }
        gfx_text(8 + 2 * 70, my + 5 + 9 * 14, "ScrSaver", COL_YELLOW, 0, true);

        int py = my + mh - 18;
        gfx_hline(5, py - 2, 208, th->win_border);
        gfx_fill_rect(6,   py, 58, 14, th->accent_dark); gfx_text(18,  py + 4, "Sleep", COL_WHITE, 0, true);
        gfx_fill_rect(68,  py, 62, 14, th->accent_dark); gfx_text(78,  py + 4, "Reboot", COL_YELLOW, 0, true);
        gfx_fill_rect(134, py, 74, 14, COL_CLOSE_BTN);   gfx_text(146, py + 4, "Shutdown", COL_WHITE, 0, true);
    }

    // On-screen Virtual Keyboard
    if (s_vkb_open) {
        static const char *krows[3] = { "qwertyuiop", "asdfghjkl<", "zxcvbnm .>" };
        int ky = SCREEN_H - TASKBAR_H - 48;
        gfx_fill_rect(30, ky, 224, 46, th->taskbar);
        gfx_draw_rect(30, ky, 224, 46, th->accent);
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 10; c++) {
                int bx = 34 + c * 22, by = ky + 3 + r * 14;
                gfx_fill_rect(bx, by, 20, 12, th->accent_dark);
                gfx_char(bx + 7, by + 2, krows[r][c], COL_WHITE, 0, true);
            }
        }
    }

    // Right-click Desktop Context Menu
    if (s_ctx_open) {
        static const char *clbls[5] = { "New Note", "Themes", "Refresh", "Sleep", "Shutdown" };
        int cw = 72, ch = 5 * 14 + 6;
        int cx = (s_ctx_x + cw > SCREEN_W) ? SCREEN_W - cw - 2 : s_ctx_x;
        int cy = (s_ctx_y + ch > SCREEN_H - TASKBAR_H) ? SCREEN_H - TASKBAR_H - ch - 2 : s_ctx_y;
        gfx_fill_rect(cx, cy, cw, ch, th->taskbar);
        gfx_draw_rect(cx, cy, cw, ch, th->accent);
        for (int i = 0; i < 5; i++) {
            gfx_text(cx + 6, cy + 4 + i * 14, clbls[i], i == 4 ? COL_RED : th->text, 0, true);
        }
    }

    // Taskbar
    int ty = SCREEN_H - TASKBAR_H;
    gfx_fill_rect(0, ty, SCREEN_W, TASKBAR_H, th->taskbar);
    gfx_hline(0, ty, SCREEN_W, th->win_border);

    gfx_fill_rect(3, ty + 2, 38, 14, s_start_open ? th->accent : th->accent_dark);
    gfx_draw_rect(3, ty + 2, 38, 14, th->accent);
    gfx_text(9, ty + 6, "S3OS", COL_WHITE, 0, true);

    int tx = 45;
    for (int i = 0; i < s_win_count; i++) {
        if (!s_wins[i].open) continue;
        if (tx + 46 > SCREEN_W - 76) break;
        bool act = (i == top_idx);
        gfx_fill_rect(tx, ty + 2, 44, 14, act ? th->title_act : th->win_bg);
        gfx_draw_rect(tx, ty + 2, 44, 14, th->win_border);
        char lbl[7]; snprintf(lbl, sizeof(lbl), "%.6s", s_wins[i].title);
        gfx_text(tx + 4, ty + 6, lbl, act ? COL_WHITE : th->text, 0, true);
        tx += 46;
    }

    // [KB] and [SS] quick buttons before clock
    gfx_fill_rect(SCREEN_W - 74, ty + 2, 18, 14, s_vkb_open ? th->accent : th->win_bg);
    gfx_text(SCREEN_W - 71, ty + 6, "KB", COL_WHITE, 0, true);
    gfx_fill_rect(SCREEN_W - 54, ty + 2, 18, 14, th->win_bg);
    gfx_text(SCREEN_W - 51, ty + 6, "SS", COL_CYAN, 0, true);

    char clk[12];
    if (net_time_synced()) {
        time_t now; struct tm tm_info;
        time(&now); localtime_r(&now, &tm_info);
        snprintf(clk, sizeof(clk), "%02d:%02d", tm_info.tm_hour, tm_info.tm_min);
    } else {
        uint32_t up = (uint32_t)(esp_timer_get_time() / 1000000ULL);
        snprintf(clk, sizeof(clk), "%02lu:%02lu", (unsigned long)(up / 60), (unsigned long)(up % 60));
    }
    gfx_text(SCREEN_W - 34, ty + 6, clk, th->text, 0, true);

    save_and_draw_cursor(s_mx, s_my);
}

static void render_sleep_screen(void) {
    gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
    gfx_text(96, 106, "S3OS Sleeping...", COL_CYAN, 0, true);
    gfx_text(64, 122, "Click or press any key to wake", COL_TEXT_DIM, 0, true);
}

static void render_lock_screen(void) {
    gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BG);
    gfx_text(92, 60, "S3OS Locked (PIN:1234)", COL_CYAN, 0, true);
    char stars[10] = "____";
    for (int i = 0; i < s_pin_len && i < 4; i++) stars[i] = '*';
    gfx_fill_rect(120, 82, 80, 18, COL_BLACK);
    gfx_draw_rect(120, 82, 80, 18, COL_ACCENT);
    gfx_text(146, 87, stars, COL_WHITE, 0, true);
    gfx_text(86, 112, "Type PIN + Enter to unlock", COL_TEXT_DIM, 0, true);
    save_and_draw_cursor(s_mx, s_my);
}

void wm_init(void) {
    setenv("TZ", "IST-5:30", 1);
    tzset();
    gpio_set_direction(GPIO_NUM_0, GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_0, GPIO_PULLUP_ONLY);
    apps_init(open_or_focus_app, os_power_action);
    apps_screensaver_init();
    if (s_rtc_sess.magic == 0x53334F53 && s_rtc_sess.count > 0 && s_rtc_sess.count <= MAX_WINDOWS) {
        for (int i = 0; i < s_rtc_sess.count; i++) {
            app_id_t aid = (app_id_t)s_rtc_sess.w[i].id;
            if (aid < APP_COUNT && aid != APP_VMGFX) {
                open_or_focus_app(aid);
                if (s_win_count > 0) {
                    win_t *w = &s_wins[s_win_count - 1];
                    w->x = s_rtc_sess.w[i].x; w->y = s_rtc_sess.w[i].y;
                    w->w = s_rtc_sess.w[i].w; w->h = s_rtc_sess.w[i].h;
                    w->minimized = (s_rtc_sess.w[i].min != 0);
                }
            }
        }
    } else {
        open_or_focus_app(APP_SYSMON);
        open_or_focus_app(APP_TERMINAL);
    }
    s_locked = theme_pin_enabled();
    s_last_activity_ms = (uint64_t)(esp_timer_get_time() / 1000ULL);
    s_needs_redraw = true;
}

void wm_handle_input(const input_event_t *evt) {
    s_last_activity_ms = (uint64_t)(esp_timer_get_time() / 1000ULL);

    if (evt->type == INPUT_REFRESH) {
        gfx_mark_all_dirty();
        s_needs_redraw = true;
        vdisp_beep(523, 50);
        return;
    }
    if (evt->type == INPUT_FILE_DROP) {
        apps_refresh_files();
        vdisp_beep(920, 50);
        s_needs_redraw = true;
        return;
    }
    if (evt->type == INPUT_HTTP_DATA) {
        apps_on_http_data();
        s_needs_redraw = true;
        return;
    }
    if (evt->type == INPUT_HOST_INFO) {
        s_needs_redraw = true;
        return;
    }
    if (evt->type == INPUT_WEB_IMG) {
        apps_on_web_img();
        s_needs_redraw = true;
        return;
    }

    if (evt->type == INPUT_MOUSE_MOVE || evt->type == INPUT_MOUSE_BTN) {
        int nx = evt->a, ny = evt->b;
        if (nx < 0) nx = 0;
        if (nx >= SCREEN_W) nx = SCREEN_W - 1;
        if (ny < 0) ny = 0;
        if (ny >= SCREEN_H) ny = SCREEN_H - 1;

        if (nx != s_mx || ny != s_my) {
            s_mx = nx; s_my = ny;
            if (s_screensaver) { s_screensaver = false; s_needs_redraw = true; }
            else if (!s_sleeping) s_cursor_dirty = true;
        }
        if (s_dragging && (s_mbtn & 1) && s_win_count > 0) {
            win_t *top = &s_wins[s_win_count - 1];
            if (!top->maximized) {
                top->x = s_mx - s_drag_off_x; top->y = s_my - s_drag_off_y;
                if (top->y < 0) top->y = 0;
                if (top->y > SCREEN_H - TASKBAR_H - TITLEBAR_H) top->y = SCREEN_H - TASKBAR_H - TITLEBAR_H;
                s_needs_redraw = true;
            }
        }
        if (s_sketch_dragging && (s_mbtn & 1) && s_win_count > 0) {
            win_t *top = &s_wins[s_win_count - 1];
            apps_drag(top->id, top->x + 2, top->y + TITLEBAR_H + 1, s_mx, s_my);
            s_needs_redraw = true;
        }

        if (evt->type == INPUT_MOUSE_BTN) {
            uint16_t prev = s_mbtn;
            s_mbtn = evt->c;
            bool left_down  = (s_mbtn & 1) && !(prev & 1);
            bool right_down = (s_mbtn & 2) && !(prev & 2);
            bool left_up    = !(s_mbtn & 1) && (prev & 1);

            if (left_up) {
                if (s_dragging && s_win_count > 0) {
                    win_t *top = &s_wins[s_win_count - 1];
                    if (s_mx < 8) { top->x = 0; top->y = 0; top->w = SCREEN_W / 2; top->h = SCREEN_H - TASKBAR_H; s_needs_redraw = true; }
                    else if (s_mx > SCREEN_W - 8) { top->x = SCREEN_W / 2; top->y = 0; top->w = SCREEN_W / 2; top->h = SCREEN_H - TASKBAR_H; s_needs_redraw = true; }
                    save_rtc_session();
                }
                s_dragging = false; s_sketch_dragging = false;
            }

            if (left_down || right_down) {
                if (s_sleeping)    { s_sleeping = false; s_locked = theme_pin_enabled(); s_pin_len = 0; s_pin_in[0] = '\0'; s_needs_redraw = true; vdisp_beep(620, 40); return; }
                if (s_locked)      { return; }
                if (s_screensaver) { s_screensaver = false; s_needs_redraw = true; return; }

                // Context menu hit-test
                if (s_ctx_open && left_down) {
                    int cw = 72, ch = 5 * 14 + 6;
                    int cx = (s_ctx_x + cw > SCREEN_W) ? SCREEN_W - cw - 2 : s_ctx_x;
                    int cy = (s_ctx_y + ch > SCREEN_H - TASKBAR_H) ? SCREEN_H - TASKBAR_H - ch - 2 : s_ctx_y;
                    if (s_mx >= cx && s_mx < cx + cw && s_my >= cy && s_my < cy + ch) {
                        int idx = (s_my - (cy + 2)) / 14;
                        s_ctx_open = false;
                        if (idx == 0) apps_new_note("note.txt");
                        else if (idx == 1) open_or_focus_app(APP_SETTINGS);
                        else if (idx == 2) { gfx_mark_all_dirty(); s_needs_redraw = true; }
                        else if (idx == 3) os_power_action(0);
                        else if (idx == 4) os_power_action(2);
                        return;
                    }
                    s_ctx_open = false;
                    s_needs_redraw = true;
                }

                // Start menu hit-test (12x3)
                if (s_start_open && left_down) {
                    int rows = 12, mh = rows * 14 + 24, my = SCREEN_H - TASKBAR_H - mh;
                    if (s_mx >= 2 && s_mx < 216 && s_my >= my && s_my < SCREEN_H - TASKBAR_H) {
                        int py = my + mh - 18;
                        if (s_my >= py) {
                            if (s_mx < 66) os_power_action(0);
                            else if (s_mx < 132) os_power_action(1);
                            else os_power_action(2);
                            return;
                        }
                        int col = (s_mx - 4) / 70;
                        int row = (s_my - (my + 2)) / 14;
                        int idx = col * rows + row;
                        if (idx >= 0 && idx < 33) {
                            app_id_t aid = (app_id_t)(idx < 11 ? idx : idx + 1);
                            open_or_focus_app(aid);
                        } else if (idx == 33) {
                            s_start_open = false; s_screensaver = true; s_needs_redraw = true;
                        }
                        return;
                    }
                    s_start_open = false; s_needs_redraw = true;
                }

                // Virtual Keyboard hit-test
                if (s_vkb_open && left_down) {
                    int ky = SCREEN_H - TASKBAR_H - 48;
                    if (s_mx >= 30 && s_mx < 254 && s_my >= ky && s_my < ky + 46) {
                        static const char *krows[3] = { "qwertyuiop", "asdfghjkl<", "zxcvbnm .>" };
                        int c = (s_mx - 34) / 22, r = (s_my - (ky + 3)) / 14;
                        if (r >= 0 && r < 3 && c >= 0 && c < 10) {
                            char ch = krows[r][c];
                            uint8_t key = (ch == '<') ? 8 : (ch == '>') ? 13 : (uint8_t)ch;
                            int top = top_visible_win();
                            if (top >= 0 && apps_key(s_wins[top].id, key)) s_needs_redraw = true;
                        }
                        return;
                    }
                }

                if (s_my >= SCREEN_H - TASKBAR_H && left_down) {
                    if (s_mx >= 3 && s_mx < 41) { s_start_open = !s_start_open; s_needs_redraw = true; return; }
                    if (s_mx >= SCREEN_W - 74 && s_mx < SCREEN_W - 56) { s_vkb_open = !s_vkb_open; s_needs_redraw = true; return; }
                    if (s_mx >= SCREEN_W - 54 && s_mx < SCREEN_W - 36) {
                        hw_save_screenshot_bmp("shot.bmp");
                        apps_refresh_files();
                        vdisp_beep(960, 40);
                        return;
                    }
                    int tx = 45;
                    for (int i = 0; i < s_win_count; i++) {
                        if (!s_wins[i].open) continue;
                        if (tx + 46 > SCREEN_W - 76) break;
                        if (s_mx >= tx && s_mx < tx + 44) {
                            if (i == top_visible_win() && !s_wins[i].minimized) {
                                s_wins[i].minimized = true; s_needs_redraw = true;
                            } else open_or_focus_app(s_wins[i].id);
                            return;
                        }
                        tx += 46;
                    }
                    return;
                }

                for (int i = s_win_count - 1; i >= 0; i--) {
                    win_t *w = &s_wins[i];
                    if (!w->open || w->minimized) continue;
                    if (s_mx >= w->x && s_mx < w->x + w->w && s_my >= w->y && s_my < w->y + w->h) {
                        win_t clicked = *w;
                        for (int j = i; j < s_win_count - 1; j++) s_wins[j] = s_wins[j + 1];
                        s_wins[s_win_count - 1] = clicked;
                        win_t *top = &s_wins[s_win_count - 1];
                        s_needs_redraw = true;

                        if (left_down) {
                            if (s_mx >= top->x + top->w - 13 && s_my < top->y + TITLEBAR_H) { top->open = false; apps_on_close(top->id); save_rtc_session(); return; }
                            if (s_mx >= top->x + top->w - 25 && s_my < top->y + TITLEBAR_H) {
                                if (!top->maximized) {
                                    top->ox = top->x; top->oy = top->y; top->ow = top->w; top->oh = top->h;
                                    top->x = 0; top->y = 0; top->w = SCREEN_W; top->h = SCREEN_H - TASKBAR_H;
                                    top->maximized = true;
                                } else {
                                    top->x = top->ox; top->y = top->oy; top->w = top->ow; top->h = top->oh;
                                    top->maximized = false;
                                }
                                return;
                            }
                            if (s_mx >= top->x + top->w - 37 && s_my < top->y + TITLEBAR_H) { top->minimized = true; return; }
                            if (s_my < top->y + TITLEBAR_H) {
                                s_dragging = true; s_drag_off_x = s_mx - top->x; s_drag_off_y = s_my - top->y;
                                return;
                            }
                        }
                        if (apps_click(top->id, top->x + 2, top->y + TITLEBAR_H + 1,
                                       top->w - 4, top->h - TITLEBAR_H - 3, s_mx, s_my, right_down)) {
                            if (left_down) s_sketch_dragging = true;
                        }
                        return;
                    }
                }

                // Desktop Icons (left click)
                if (left_down && s_mx >= 8 && s_mx < 42) {
                    int idx = (s_my - 10) / 38;
                    if (idx >= 0 && idx < 5) { open_or_focus_app(s_desk_apps[idx]); return; }
                }
                // Right-click empty desktop -> Context Menu
                if (right_down && s_my < SCREEN_H - TASKBAR_H) {
                    s_ctx_open = true; s_ctx_x = s_mx; s_ctx_y = s_my;
                    s_needs_redraw = true;
                }
            }
        }
    } else if (evt->type == INPUT_KEY && evt->c == 1) {
        if (s_sleeping)    { s_sleeping = false; s_locked = theme_pin_enabled(); s_pin_len = 0; s_pin_in[0] = '\0'; s_needs_redraw = true; vdisp_beep(620, 40); return; }
        if (s_locked) {
            uint8_t ch = (uint8_t)evt->a;
            if (ch == '\r' || ch == '\n') {
                if (strcmp(s_pin_in, theme_get_pin()) == 0) { s_locked = false; vdisp_beep(880, 50); }
                else { vdisp_beep(220, 120); }
                s_pin_len = 0; s_pin_in[0] = '\0';
                s_needs_redraw = true;
            } else if ((ch == '\b' || ch == 127) && s_pin_len > 0) {
                s_pin_in[--s_pin_len] = '\0'; s_needs_redraw = true;
            } else if (ch >= '0' && ch <= '9' && s_pin_len < 4) {
                s_pin_in[s_pin_len++] = (char)ch; s_pin_in[s_pin_len] = '\0'; s_needs_redraw = true;
            }
            return;
        }
        if (s_screensaver) { s_screensaver = false; s_needs_redraw = true; return; }
        int top = top_visible_win();
        if (top >= 0 && apps_key(s_wins[top].id, (uint8_t)evt->a)) s_needs_redraw = true;
    }
}

void wm_tick(void) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (s_sleeping) {
        if (gpio_get_level(GPIO_NUM_0) == 0) {
            s_sleeping = false; s_needs_redraw = true; s_last_activity_ms = now;
            vdisp_beep(620, 40);
        }
        return;
    }
    int slp = theme_auto_sleep_sec();
    if (slp > 0 && (now - s_last_activity_ms) >= (uint64_t)slp * 1000ULL) {
        os_power_action(0);
        return;
    }
    if (s_screensaver) {
        if (now - s_last_ss_ms >= 50) { s_last_ss_ms = now; s_needs_redraw = true; }
        return;
    }
    int top = top_visible_win();
    int wpx = 0, wpy = 0;
    if (web_srv_pop_click(&wpx, &wpy)) {
        input_event_t ev = { .type = INPUT_MOUSE_BTN, .a = (int16_t)wpx, .b = (int16_t)wpy, .c = 1 };
        wm_handle_input(&ev);
        ev.c = 0;
        wm_handle_input(&ev);
    }
    uint8_t wk = 0;
    if (web_srv_pop_key(&wk)) {
        input_event_t ev = { .type = INPUT_KEY, .a = (int16_t)wk, .b = 0, .c = 1 };
        wm_handle_input(&ev);
    }
    char rname[24];
    if (web_srv_pop_run(rname, sizeof(rname))) {
        if (strstr(rname, ".js")) {
            vm_pkg_close();
            if (js_load_file(rname, NULL)) open_or_focus_app(APP_VMGFX);
        } else {
            js_close();
            if (vm_load_pkg(rname, NULL)) open_or_focus_app(APP_VMGFX);
        }
    }
    // AGC-style Priority Load-Shedding: throttle heavy background ticks if SRAM < 40KB or render > 45ms
    bool shed = (s_last_render_ms > 45) || (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 40960);
    if (!shed || (now - s_shed_ms >= 250)) {
        if (shed) s_shed_ms = now;
        if (top >= 0 && s_wins[top].id == APP_VMGFX) {
            if (js_tick() || vm_pkg_tick()) s_needs_redraw = true;
        }
        if (top >= 0 && s_wins[top].id == APP_SNAKE && apps_tick()) s_needs_redraw = true;
        if (apps_extra_tick(top >= 0 ? s_wins[top].id : -1)) s_needs_redraw = true;
    }
    if (now - s_last_tick_ms >= 1000) { s_last_tick_ms = now; s_needs_redraw = true; }
}

void wm_render_if_needed(void) {
    if (s_needs_redraw) {
        uint64_t t0 = (uint64_t)(esp_timer_get_time() / 1000ULL);
        s_needs_redraw = false; s_cursor_dirty = false;
        if (s_sleeping) render_sleep_screen();
        else if (s_locked) render_lock_screen();
        else if (s_screensaver) apps_screensaver_draw();
        else render_desktop();
        hal_disp_flush();
        int top = top_visible_win();
        if (!s_sleeping && !s_locked && !s_screensaver) rewind_capture_tick(top >= 0 ? s_wins[top].id : -1);
        s_last_render_ms = (uint32_t)((uint64_t)(esp_timer_get_time() / 1000ULL) - t0);
    } else if (s_cursor_dirty && !s_screensaver && !s_sleeping) {
        s_cursor_dirty = false;
        restore_cursor_bg();
        save_and_draw_cursor(s_mx, s_my);
        hal_disp_flush();
    }
}
