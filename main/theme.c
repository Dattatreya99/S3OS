#include <stdbool.h>
#include "theme.h"
#include "gfx.h"
#include "fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const theme_t s_themes[THEME_COUNT] = {
    {
        .name = "Dark Tech",
        .bg = RGB565(18, 28, 46),
        .bg_grid = RGB565(26, 40, 64),
        .taskbar = RGB565(14, 18, 28),
        .win_bg = RGB565(30, 34, 44),
        .win_border = RGB565(72, 82, 102),
        .title_act = RGB565(45, 110, 200),
        .title_inact = RGB565(50, 56, 70),
        .accent = RGB565(56, 142, 245),
        .accent_dark = RGB565(32, 92, 175),
        .text = RGB565(235, 240, 248),
        .text_dim = RGB565(150, 160, 180),
    },
    {
        .name = "Retro 95",
        .bg = RGB565(0, 128, 128),
        .bg_grid = RGB565(0, 116, 116),
        .taskbar = RGB565(192, 192, 192),
        .win_bg = RGB565(204, 204, 204),
        .win_border = RGB565(96, 96, 96),
        .title_act = RGB565(0, 0, 128),
        .title_inact = RGB565(128, 128, 128),
        .accent = RGB565(0, 0, 160),
        .accent_dark = RGB565(160, 160, 160),
        .text = RGB565(16, 16, 16),
        .text_dim = RGB565(72, 72, 72),
    },
    {
        .name = "Matrix",
        .bg = RGB565(4, 12, 6),
        .bg_grid = RGB565(10, 34, 14),
        .taskbar = RGB565(6, 16, 8),
        .win_bg = RGB565(10, 20, 12),
        .win_border = RGB565(32, 110, 48),
        .title_act = RGB565(20, 120, 45),
        .title_inact = RGB565(18, 48, 24),
        .accent = RGB565(50, 220, 90),
        .accent_dark = RGB565(18, 75, 32),
        .text = RGB565(140, 255, 160),
        .text_dim = RGB565(65, 150, 80),
    },
    {
        .name = "Amber CRT",
        .bg = RGB565(18, 10, 2),
        .bg_grid = RGB565(36, 20, 4),
        .taskbar = RGB565(24, 14, 4),
        .win_bg = RGB565(28, 18, 6),
        .win_border = RGB565(130, 82, 20),
        .title_act = RGB565(175, 105, 15),
        .title_inact = RGB565(75, 45, 10),
        .accent = RGB565(245, 165, 35),
        .accent_dark = RGB565(95, 55, 10),
        .text = RGB565(255, 200, 90),
        .text_dim = RGB565(170, 115, 40),
    }
};

static int s_theme_idx = 0;
static bool s_sound_on = true;
static int s_auto_sleep = 0; // 0=Off, 30, 60, 120
static bool s_pin_on = false;
static char s_pin_code[8] = "1234";
static int  s_wallpaper = 0; // 0=Grid, 1=Sunset, 2=Stars

static void save_cfg(void) {
    char buf[40];
    snprintf(buf, sizeof(buf), "%d %d %d %d %s %d", s_theme_idx, s_sound_on ? 1 : 0, s_auto_sleep, s_pin_on ? 1 : 0, s_pin_code, s_wallpaper);
    fs_write("theme.cfg", buf, strlen(buf));
}

void theme_init(void) {
    char buf[40];
    if (fs_read("theme.cfg", buf, sizeof(buf)) > 0) {
        int ti = 0, sn = 1, sl = 0, pn = 0, wp = 0;
        char pc[8] = "1234";
        if (sscanf(buf, "%d %d %d %d %7s %d", &ti, &sn, &sl, &pn, pc, &wp) >= 1) {
            if (ti >= 0 && ti < THEME_COUNT) s_theme_idx = ti;
            s_sound_on = (sn != 0);
            s_auto_sleep = sl;
            s_pin_on = (pn != 0);
            if (strlen(pc) == 4) snprintf(s_pin_code, sizeof(s_pin_code), "%s", pc);
            if (wp >= 0 && wp < 3) s_wallpaper = wp;
        }
    }
}

void theme_set(int idx, bool persist) {
    if (idx < 0 || idx >= THEME_COUNT) return;
    s_theme_idx = idx;
    if (persist) save_cfg();
}

int theme_get_idx(void) { return s_theme_idx; }
const theme_t *theme_get(void) { return &s_themes[s_theme_idx]; }
bool theme_sound_enabled(void) { return s_sound_on; }

void theme_set_sound(bool on, bool persist) {
    s_sound_on = on;
    if (persist) save_cfg();
}

int theme_auto_sleep_sec(void) { return s_auto_sleep; }

void theme_cycle_auto_sleep(bool persist) {
    if (s_auto_sleep == 0) s_auto_sleep = 30;
    else if (s_auto_sleep == 30) s_auto_sleep = 60;
    else if (s_auto_sleep == 60) s_auto_sleep = 120;
    else s_auto_sleep = 0;
    if (persist) save_cfg();
}

bool theme_pin_enabled(void) { return s_pin_on; }

void theme_toggle_pin(bool persist) {
    s_pin_on = !s_pin_on;
    if (persist) save_cfg();
}

const char *theme_get_pin(void) { return s_pin_code; }

void theme_set_pin(const char *pin4, bool persist) {
    if (!pin4 || strlen(pin4) != 4) return;
    snprintf(s_pin_code, sizeof(s_pin_code), "%s", pin4);
    if (persist) save_cfg();
}

int theme_wallpaper(void) { return s_wallpaper; }

void theme_cycle_wallpaper(bool persist) {
    s_wallpaper = (s_wallpaper + 1) % 3;
    if (persist) save_cfg();
}
