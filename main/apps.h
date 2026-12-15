#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    APP_TERMINAL = 0,
    APP_SYSMON   = 1,
    APP_FILES    = 2,
    APP_NOTEPAD  = 3,
    APP_WIFI     = 4,
    APP_SNAKE    = 5,
    APP_MINES    = 6,
    APP_CALC     = 7,
    APP_GPIO     = 8,
    APP_SKETCH   = 9,
    APP_SETTINGS = 10,
    APP_VMGFX    = 11,
    APP_BROWSER  = 12,
    APP_DEVICES  = 13,
    APP_RGBLED   = 14,
    APP_OSCOPE   = 15,
    APP_UART     = 16,
    APP_CHAT     = 17,
    APP_VAULT    = 18,
    APP_TETRIS   = 19,
    APP_PONG     = 20,
    APP_TIMER    = 21,
    APP_BENCH    = 22,
    APP_MUSIC    = 23,
    APP_BMP      = 24,
    APP_SENSORS  = 25,
    APP_DOOM     = 26,
    APP_ARCADE   = 27,
    APP_RENDER3D = 28,
    APP_MEDIA    = 29,
    APP_SMARTHOME= 30,
    APP_GPS      = 31,
    APP_CHIP8    = 32,
    APP_REWIND   = 33,
    APP_COUNT    = 34,
} app_id_t;

typedef void (*app_open_fn)(app_id_t id);
typedef void (*app_power_fn)(int mode); // 0=sleep, 1=reboot, 2=shutdown

void apps_init(app_open_fn open_cb, app_power_fn power_cb);
void apps_new_note(const char *name);
float apps_get_soc_temp(void);
void apps_refresh_files(void);
void apps_on_http_data(void);
void apps_on_web_img(void);
void apps_on_close(app_id_t id);
void apps_draw(app_id_t id, int cx, int cy, int cw, int ch);
bool apps_click(app_id_t id, int cx, int cy, int cw, int ch, int mx, int my, bool right_btn);
void apps_drag(app_id_t id, int cx, int cy, int mx, int my);
bool apps_key(app_id_t id, uint8_t ch);
bool apps_tick(void);

void apps_screensaver_init(void);
void apps_screensaver_draw(void);
