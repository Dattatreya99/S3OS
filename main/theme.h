#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    const char *name;
    uint16_t bg;
    uint16_t bg_grid;
    uint16_t taskbar;
    uint16_t win_bg;
    uint16_t win_border;
    uint16_t title_act;
    uint16_t title_inact;
    uint16_t accent;
    uint16_t accent_dark;
    uint16_t text;
    uint16_t text_dim;
} theme_t;

#define THEME_COUNT 4

void theme_init(void);
void theme_set(int idx, bool persist);
int  theme_get_idx(void);
const theme_t *theme_get(void);
bool theme_sound_enabled(void);
void theme_set_sound(bool on, bool persist);
int  theme_auto_sleep_sec(void);
void theme_cycle_auto_sleep(bool persist);
bool theme_pin_enabled(void);
void theme_toggle_pin(bool persist);
const char *theme_get_pin(void);
void theme_set_pin(const char *pin4, bool persist);
int  theme_wallpaper(void);
void theme_cycle_wallpaper(bool persist);
