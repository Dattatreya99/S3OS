#include "apps.h"
#include "esp_attr.h"
#include "apps_extra.h"
#include "hw_extras.h"
#include "gfx.h"
#include "vdisp.h"
#include "fs.h"
#include "net.h"
#include "ble.h"
#include "vm.h"
#include "js.h"
#include "elf_ldr.h"
#include "theme.h"
#include "sensors.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/temperature_sensor.h"
#include "driver/i2c_master.h"
#include "esp_flash.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

static app_open_fn s_open_cb = NULL;
static app_power_fn s_power_cb = NULL;
static temperature_sensor_handle_t s_temp_hdl = NULL;

// --- Terminal ---
#define TERM_LINES 11
#define TERM_COLS  34
static char s_term_buf[TERM_LINES][TERM_COLS + 1];
static int  s_term_count = 0;
static char s_term_in[40];
static int  s_term_in_len = 0;
EXT_RAM_BSS_ATTR static char s_term_hist[8][40];
static int  s_term_hcnt = 0, s_term_hpos = 0;

// --- Notepad & Shared Clipboard ---
#define NOTE_MAX 512
static char s_note_file[24] = "readme.txt";
EXT_RAM_BSS_ATTR static char s_note_buf[NOTE_MAX];
static int  s_note_len = 0;
static char s_note_status[24] = "";
static char s_clipboard[128] = "";

// --- File Explorer ---
EXT_RAM_BSS_ATTR static fs_entry_t s_files[FS_MAX_FILES];
static int s_file_count = 0;
static int s_file_sel = 0;

// --- Wi-Fi UI ---
static int  s_wifi_sel = -1;
static char s_wifi_pass[32] = "";
static int  s_wifi_pass_len = 0;

// --- Sketch ---
#define SKETCH_W 140
#define SKETCH_H 96
static uint16_t *s_sketch_buf = NULL;
static uint16_t  s_sketch_col = 0;

// --- Snake ---
#define SNK_W 18
#define SNK_H 12
#define SNK_CELL 8
static int8_t  s_snk_x[64], s_snk_y[64];
static int     s_snk_len = 3;
static int8_t  s_snk_dx = 1, s_snk_dy = 0;
static int8_t  s_food_x = 12, s_food_y = 6;
static int     s_snk_score = 0, s_snk_hi = 0;
static bool    s_snk_dead = false;
static uint64_t s_snk_last_ms = 0;

// --- Minesweeper (10x8) ---
#define MN_W 10
#define MN_H 8
#define MN_CELL 13
static uint8_t s_mn_mine[MN_H][MN_W];
static uint8_t s_mn_rev[MN_H][MN_W]; // 0=hidden, 1=open, 2=flag
static bool    s_mn_dead = false;
static bool    s_mn_win = false;

// --- Calculator ---
static char s_calc_disp[16] = "0";
static long s_calc_acc = 0;
static char s_calc_op = 0;
static bool s_calc_new = true;

// --- GPIO Studio ---
static const int s_gpio_pins[6] = { 1, 2, 4, 5, 6, 7 };
static uint8_t s_gpio_out[6] = { 0 };
static int s_pwm_duty = 0; // 0, 25, 50, 75, 100% on IO4
static bool s_pwm_init = false;

static void set_pwm_io4(int pct) {
    s_pwm_duty = pct;
    if (!s_pwm_init) {
        ledc_timer_config_t tc = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                                   .timer_num = LEDC_TIMER_0, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK };
        ledc_timer_config(&tc);
        ledc_channel_config_t cc = { .gpio_num = 4, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
                                     .timer_sel = LEDC_TIMER_0, .duty = 0 };
        ledc_channel_config(&cc);
        s_pwm_init = true;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, (uint32_t)((pct * 255) / 100));
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

// --- Starfield ---
#define NUM_STARS 48
static int16_t s_star_x[NUM_STARS], s_star_y[NUM_STARS], s_star_z[NUM_STARS];

// --- Browser ---
static char s_br_url[64] = "example.com";
static int  s_br_url_len = 11;
static char s_br_hist[6][64];
static int  s_br_hist_n = 0;
static char s_br_title[32] = "S3OS Browser";
static char s_br_text[2048] = "Type URL & press Enter or Go.\nBookmarks: info.cern.ch\n           example.com\n           wttr.in/?format=3";
static int  s_br_scroll = 0;
static bool s_br_gfx_mode = false;
static bool s_br_gfx_ready = false;

// --- External Devices (I2C + Chip ID) ---
static const int s_i2c_sda[3] = { 8, 4, 1 };
static const int s_i2c_scl[3] = { 9, 5, 2 };
static int s_i2c_pair = 0;
static uint8_t s_i2c_found[16];
static int s_i2c_count = 0;
static bool s_i2c_scanned = false;
static bool s_dev_ble_mode = false;
static uint32_t s_flash_mb = 16;
static uint8_t s_mac[6] = {0};

static const char *i2c_identify(uint8_t addr) {
    if (addr == 0x3C || addr == 0x3D) return "SSD1306 OLED";
    if (addr == 0x68) return "MPU6050/DS3231";
    if (addr == 0x69) return "MPU6050/BMI160";
    if (addr == 0x76 || addr == 0x77) return "BME280/BMP280";
    if (addr == 0x27 || addr == 0x3F) return "PCF8574 LCD";
    if (addr == 0x48) return "ADS1115/LM75";
    if (addr == 0x57) return "AT24C32 EEPROM";
    if (addr == 0x29) return "VL53L0X ToF";
    if (addr == 0x1E) return "HMC5883L Mag";
    if (addr == 0x40) return "INA219/SHT20";
    if (addr == 0x44) return "SHT30 Sensor";
    return "Unknown I2C";
}

static void run_i2c_scan(void) {
    s_i2c_count = 0;
    s_i2c_scanned = true;
    i2c_master_bus_config_t cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = s_i2c_scl[s_i2c_pair],
        .sda_io_num = s_i2c_sda[s_i2c_pair],
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus = NULL;
    if (i2c_new_master_bus(&cfg, &bus) != ESP_OK) return;
    for (uint8_t a = 0x03; a <= 0x77 && s_i2c_count < 16; a++) {
        if (i2c_master_probe(bus, a, 12) == ESP_OK &&
            i2c_master_probe(bus, a, 12) == ESP_OK) {
            s_i2c_found[s_i2c_count++] = a;
        }
    }
    i2c_del_master_bus(bus);
}

static void browser_go(void) {
    if (s_br_hist_n == 0 || strcmp(s_br_hist[s_br_hist_n - 1], s_br_url) != 0) {
        if (s_br_hist_n < 6) snprintf(s_br_hist[s_br_hist_n++], 64, "%s", s_br_url);
    }
    s_br_scroll = 0;
    s_br_gfx_ready = false;
    if (s_br_gfx_mode) {
        snprintf(s_br_title, sizeof(s_br_title), "Gfx Proxy...");
        snprintf(s_br_text, sizeof(s_br_text), "Rendering %s...", s_br_url);
        vdisp_web_gfx_request(s_br_url);
        return;
    }
    if (net_is_connected()) {
        snprintf(s_br_title, sizeof(s_br_title), "Wi-Fi...");
        int st = net_browser_fetch(s_br_url, s_br_title, sizeof(s_br_title), s_br_text, sizeof(s_br_text));
        if (st >= 200 && st < 400) vdisp_beep(780, 40);
        else vdisp_beep(300, 60);
    } else {
        snprintf(s_br_title, sizeof(s_br_title), "USB-Net...");
        snprintf(s_br_text, sizeof(s_br_text), "Fetching %s\nvia USB-Net bridge...", s_br_url);
        vdisp_http_request(s_br_url);
    }
}

void apps_on_http_data(void) {
    int len = 0;
    const char *raw = vdisp_http_data(&len);
    s_br_scroll = 0;
    s_br_gfx_ready = false;
    snprintf(s_br_text, sizeof(s_br_text), "%.*s", len, raw);
    snprintf(s_br_title, sizeof(s_br_title), "USB-Net OK");
    vdisp_beep(780, 40);
}

void apps_on_web_img(void) {
    s_br_gfx_ready = true;
    snprintf(s_br_title, sizeof(s_br_title), "Gfx OK");
    vdisp_beep(840, 40);
}

static void term_print(const char *line) {
    if (s_term_count < TERM_LINES) {
        strncpy(s_term_buf[s_term_count], line, TERM_COLS);
        s_term_buf[s_term_count][TERM_COLS] = '\0';
        s_term_count++;
    } else {
        for (int i = 0; i < TERM_LINES - 1; i++) memcpy(s_term_buf[i], s_term_buf[i + 1], TERM_COLS + 1);
        strncpy(s_term_buf[TERM_LINES - 1], line, TERM_COLS);
        s_term_buf[TERM_LINES - 1][TERM_COLS] = '\0';
    }
}

void apps_refresh_files(void) {
    s_file_count = fs_list(s_files, FS_MAX_FILES);
    if (s_file_sel >= s_file_count) s_file_sel = s_file_count > 0 ? s_file_count - 1 : 0;
}

static void notepad_load(const char *name) {
    strncpy(s_note_file, name, sizeof(s_note_file) - 1);
    s_note_file[sizeof(s_note_file) - 1] = '\0';
    int n = fs_read(name, s_note_buf, NOTE_MAX);
    if (n < 0) {
        s_note_buf[0] = '\0'; s_note_len = 0;
        snprintf(s_note_status, sizeof(s_note_status), "New file");
    } else {
        s_note_len = n;
        snprintf(s_note_status, sizeof(s_note_status), "Loaded %dB", n);
    }
}

static void snake_reset(void) {
    s_snk_len = 3;
    s_snk_x[0] = 6; s_snk_y[0] = 6;
    s_snk_x[1] = 5; s_snk_y[1] = 6;
    s_snk_x[2] = 4; s_snk_y[2] = 6;
    s_snk_dx = 1; s_snk_dy = 0;
    s_food_x = 12; s_food_y = 6;
    s_snk_score = 0; s_snk_dead = false;
}

static void mines_reset(void) {
    memset(s_mn_mine, 0, sizeof(s_mn_mine));
    memset(s_mn_rev, 0, sizeof(s_mn_rev));
    s_mn_dead = false; s_mn_win = false;
    int placed = 0;
    while (placed < 10) {
        int r = rand() % MN_H, c = rand() % MN_W;
        if (!s_mn_mine[r][c]) { s_mn_mine[r][c] = 1; placed++; }
    }
}

static int mines_adj(int r, int c) {
    int cnt = 0;
    for (int dr = -1; dr <= 1; dr++)
        for (int dc = -1; dc <= 1; dc++) {
            int nr = r + dr, nc = c + dc;
            if (nr >= 0 && nr < MN_H && nc >= 0 && nc < MN_W && s_mn_mine[nr][nc]) cnt++;
        }
    return cnt;
}

static void mines_reveal(int r, int c) {
    if (r < 0 || r >= MN_H || c < 0 || c >= MN_W || s_mn_rev[r][c] != 0) return;
    s_mn_rev[r][c] = 1;
    if (s_mn_mine[r][c]) { s_mn_dead = true; vdisp_beep(180, 220); return; }
    if (mines_adj(r, c) == 0) {
        for (int dr = -1; dr <= 1; dr++)
            for (int dc = -1; dc <= 1; dc++)
                if (dr || dc) mines_reveal(r + dr, c + dc);
    }
}

static void run_vm_file(const char *name) {
    if (strstr(name, ".elf")) {
        elf_ldr_run(name, term_print);
        return;
    }
    if (strstr(name, ".js")) {
        vm_pkg_close();
        if (js_load_file(name, term_print) && s_open_cb) s_open_cb(APP_VMGFX);
        return;
    }
    if (strstr(name, ".s3app")) {
        js_close();
        if (vm_load_pkg(name, term_print) && s_open_cb) s_open_cb(APP_VMGFX);
        return;
    }
    char buf[512];
    if (fs_read(name, buf, sizeof(buf)) < 0) {
        term_print("script not found");
        return;
    }
    js_close();
    vm_run_script(buf, term_print);
    if (vm_has_gfx() && s_open_cb) s_open_cb(APP_VMGFX);
}

static void term_exec(const char *cmd) {
    char line[48];
    snprintf(line, sizeof(line), "> %.36s", cmd);
    term_print(line);

    if (strcmp(cmd, "help") == 0) {
        term_print("apps, open <app>, mem, ps, df");
        term_print("ls, cat, write, rm, cp, run");
        term_print("help hw | help net | help os");
    } else if (strcmp(cmd, "help hw") == 0) {
        term_print("gpio <p> <0|1>, gpioread <p>");
        term_print("pwm <pct>, rgb <r> <g> <b>");
        term_print("adc, temp, beep <hz> <ms>");
    } else if (strcmp(cmd, "help net") == 0) {
        term_print("wifi, wscan, wconn <s> <p>");
        term_print("ping <h>, http <h>, ble");
        term_print("install <u> <f>, ota <u>");
    } else if (strcmp(cmd, "help os") == 0) {
        term_print("theme <0-3>, wall <0-2>, snd <0|1>");
        term_print("setpin <4d>, uptime, time");
        term_print("sleep, reboot, shutdown, clear");
    } else if (strcmp(cmd, "apps") == 0) {
        term_print("term sys files notes wifi snk");
        term_print("mines calc gpio sketch set");
        term_print("web dev rgb oscope uart chat");
        term_print("vault tet pong tmr bnc mus bmp");
        term_print("sens doom arc r3d med home");
    } else if (strncmp(cmd, "open ", 5) == 0) {
        static const char *k[] = {
            "term","sys","files","notes","wifi","snk","mines","calc","gpio","sketch",
            "set","vmgfx","web","dev","rgb","oscope","uart","chat","vault","tet",
            "pong","tmr","bnc","mus","bmp","sens","doom","arc","r3d","med","home"
        };
        const char *q = cmd + 5;
        int found = -1;
        for (int i = 0; i < APP_COUNT; i++) {
            if (strncasecmp(q, k[i], strlen(k[i])) == 0 || strcasecmp(q, k[i]) == 0) { found = i; break; }
        }
        if (found < 0) {
            if (strcasecmp(q, "terminal") == 0) found = APP_TERMINAL;
            else if (strcasecmp(q, "browser") == 0) found = APP_BROWSER;
            else if (strcasecmp(q, "arcade") == 0) found = APP_ARCADE;
            else if (strcasecmp(q, "render3d") == 0) found = APP_RENDER3D;
            else if (strcasecmp(q, "media") == 0) found = APP_MEDIA;
            else if (strcasecmp(q, "smarthome") == 0) found = APP_SMARTHOME;
            else if (strcasecmp(q, "sensors") == 0) found = APP_SENSORS;
            else if (strcasecmp(q, "settings") == 0) found = APP_SETTINGS;
        }
        if (found >= 0 && s_open_cb) { s_open_cb((app_id_t)found); term_print("opened."); }
        else term_print("unknown app (try 'apps')");
    } else if (strcmp(cmd, "df") == 0) {
        size_t t = 0, u = 0; fs_info(&t, &u);
        snprintf(line, sizeof(line), "FS: %u / %u KB used", (unsigned)u, (unsigned)t);
        term_print(line);
    } else if (strncmp(cmd, "touch ", 6) == 0) {
        term_print(fs_write(cmd + 6, "", 0) ? "created." : "err");
        apps_refresh_files();
    } else if (strncmp(cmd, "write ", 6) == 0) {
        const char *sp = strchr(cmd + 6, ' ');
        if (!sp) term_print("use: write <file> <text>");
        else {
            char fn[24]; size_t l = (size_t)(sp - (cmd + 6));
            if (l > 23) l = 23;
            memcpy(fn, cmd + 6, l); fn[l] = '\0';
            term_print(fs_write(fn, sp + 1, strlen(sp + 1)) ? "written." : "write err");
            apps_refresh_files();
        }
    } else if (strncmp(cmd, "cp ", 3) == 0) {
        const char *sp = strchr(cmd + 3, ' ');
        if (!sp) term_print("use: cp <src> <dst>");
        else {
            char src[24], buf[512]; size_t l = (size_t)(sp - (cmd + 3));
            if (l > 23) l = 23;
            memcpy(src, cmd + 3, l); src[l] = '\0';
            int n = fs_read(src, buf, sizeof(buf));
            if (n < 0) term_print("src not found");
            else { term_print(fs_write(sp + 1, buf, (size_t)n) ? "copied." : "cp err"); apps_refresh_files(); }
        }
    } else if (strncmp(cmd, "gpio ", 5) == 0) {
        int p = 0, v = 0;
        if (sscanf(cmd + 5, "%d %d", &p, &v) == 2) {
            gpio_set_direction(p, GPIO_MODE_OUTPUT); gpio_set_level(p, v ? 1 : 0);
            snprintf(line, sizeof(line), "IO%d = %d", p, v ? 1 : 0); term_print(line);
        } else term_print("use: gpio <pin> <0|1>");
    } else if (strncmp(cmd, "gpioread ", 9) == 0) {
        int p = atoi(cmd + 9);
        gpio_set_direction(p, GPIO_MODE_INPUT);
        snprintf(line, sizeof(line), "IO%d reads %d", p, gpio_get_level(p)); term_print(line);
    } else if (strncmp(cmd, "pwm ", 4) == 0) {
        int pct = atoi(cmd + 4);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        set_pwm_io4(pct);
        snprintf(line, sizeof(line), "PWM IO4 = %d%%", pct); term_print(line);
    } else if (strncmp(cmd, "rgb ", 4) == 0) {
        int r = 0, g = 0, b = 0;
        if (sscanf(cmd + 4, "%d %d %d", &r, &g, &b) == 3) {
            hw_rgb_set((uint8_t)r, (uint8_t)g, (uint8_t)b);
            term_print("RGB set.");
        } else term_print("use: rgb <r> <g> <b>");
    } else if (strncmp(cmd, "beep ", 5) == 0) {
        int f = 800, d = 50;
        sscanf(cmd + 5, "%d %d", &f, &d);
        vdisp_beep((uint16_t)f, (uint16_t)d);
    } else if (strcmp(cmd, "temp") == 0) {
        snprintf(line, sizeof(line), "SoC Temp: %.1f C", apps_get_soc_temp());
        term_print(line);
    } else if (strcmp(cmd, "adc") == 0) {
        uint16_t m[6]; sensors_read_adc_mv(m);
        snprintf(line, sizeof(line), "ADC 1:%u 2:%u 3:%u 4:%u mV", m[0], m[1], m[2], m[3]);
        term_print(line);
    } else if (strcmp(cmd, "uptime") == 0) {
        uint32_t s = (uint32_t)(esp_timer_get_time() / 1000000ULL);
        snprintf(line, sizeof(line), "Up: %um %us", (unsigned)(s / 60), (unsigned)(s % 60));
        term_print(line);
    } else if (strcmp(cmd, "time") == 0) {
        time_t nt; struct tm tm; time(&nt); localtime_r(&nt, &tm);
        snprintf(line, sizeof(line), "Time: %02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        term_print(line);
    } else if (strncmp(cmd, "theme ", 6) == 0) {
        theme_set(atoi(cmd + 6), true); term_print("theme updated");
    } else if (strncmp(cmd, "wall ", 5) == 0) {
        int w = atoi(cmd + 5) % 3;
        while (theme_wallpaper() != w) theme_cycle_wallpaper(true);
        term_print("wallpaper updated");
    } else if (strncmp(cmd, "snd ", 4) == 0) {
        theme_set_sound(atoi(cmd + 4) != 0, true); term_print("sound updated");
    } else if (strcmp(cmd, "wscan") == 0) {
        net_scan_start(); term_print("Wi-Fi scanning...");
    } else if (strncmp(cmd, "wconn ", 6) == 0) {
        const char *sp = strchr(cmd + 6, ' ');
        if (!sp) term_print("use: wconn <ssid> <pass>");
        else {
            char ss[33]; size_t l = (size_t)(sp - (cmd + 6));
            if (l > 32) l = 32;
            memcpy(ss, cmd + 6, l); ss[l] = '\0';
            net_connect(ss, sp + 1); term_print("Connecting Wi-Fi...");
        }
    } else if (strcmp(cmd, "ble") == 0) {
        ble_scan_start(); term_print("BLE scanning...");
    } else if (strcmp(cmd, "ls") == 0) {
        apps_refresh_files();
        for (int i = 0; i < s_file_count; i++) {
            snprintf(line, sizeof(line), " %-18.18s %4uB", s_files[i].name, (unsigned)s_files[i].size);
            term_print(line);
        }
    } else if (strncmp(cmd, "cat ", 4) == 0) {
        char buf[160];
        if (fs_read(cmd + 4, buf, sizeof(buf)) < 0) term_print("not found");
        else {
            char *p = buf;
            while (*p) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                term_print(p);
                if (!nl) break;
                p = nl + 1;
            }
        }
    } else if (strncmp(cmd, "rm ", 3) == 0) {
        term_print(fs_delete(cmd + 3) ? "deleted." : "not found");
        apps_refresh_files();
    } else if (strncmp(cmd, "ren ", 4) == 0) {
        const char *sp = strchr(cmd + 4, ' ');
        if (!sp) term_print("use: ren <old> <new>");
        else {
            char oldn[24]; size_t l = (size_t)(sp - (cmd + 4));
            if (l > 23) l = 23;
            memcpy(oldn, cmd + 4, l); oldn[l] = '\0';
            term_print(fs_rename(oldn, sp + 1) ? "renamed." : "rename err");
            apps_refresh_files();
        }
    } else if (strncmp(cmd, "ota ", 4) == 0) {
        term_print("Starting OTA...");
        if (!net_ota_update(cmd + 4)) term_print("OTA failed");
    } else if (strncmp(cmd, "install ", 8) == 0) {
        const char *sp = strchr(cmd + 8, ' ');
        if (!sp) term_print("use: install <url> <file>");
        else {
            char url[64]; size_t ul = (size_t)(sp - (cmd + 8));
            if (ul > 63) ul = 63;
            memcpy(url, cmd + 8, ul); url[ul] = '\0';
            term_print(net_install_url(url, sp + 1) ? "installed!" : "install err");
            apps_refresh_files();
        }
    } else if (strncmp(cmd, "run ", 4) == 0) {
        run_vm_file(cmd + 4);
    } else if (strcmp(cmd, "mem") == 0) {
        snprintf(line, sizeof(line), "SRAM:%uKB PSRAM:%uKB",
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        term_print(line);
    } else if (strcmp(cmd, "ps") == 0) {
        TaskStatus_t ts[10];
        UBaseType_t n = uxTaskGetSystemState(ts, 10, NULL);
        for (UBaseType_t i = 0; i < n && i < 6; i++) {
            snprintf(line, sizeof(line), "%-12.12s p%u stk:%u",
                     ts[i].pcTaskName, (unsigned)ts[i].uxCurrentPriority,
                     (unsigned)ts[i].usStackHighWaterMark);
            term_print(line);
        }
    } else if (strcmp(cmd, "wifi") == 0) {
        char ip[20]; net_get_ip(ip, sizeof(ip));
        snprintf(line, sizeof(line), net_is_connected() ? "IP: %s" : "Disconnected", ip);
        term_print(line);
    } else if (strncmp(cmd, "ping ", 5) == 0) {
        int ms = net_ping_host(cmd + 5);
        if (ms >= 0) snprintf(line, sizeof(line), "TCP %.20s: %dms", cmd + 5, ms);
        else snprintf(line, sizeof(line), "ping err (%d)", ms);
        term_print(line);
    } else if (strncmp(cmd, "http ", 5) == 0) {
        char resp[128];
        int n = net_http_get(cmd + 5, resp, sizeof(resp));
        if (n > 0) {
            char *nl = strchr(resp, '\r'); if (nl) *nl = '\0';
            term_print(resp);
        } else term_print("http err");
    } else if (strcmp(cmd, "clear") == 0) {
        s_term_count = 0;
    } else if (strncmp(cmd, "echo ", 5) == 0) {
        term_print(cmd + 5);
    } else if (strncmp(cmd, "setpin ", 7) == 0) {
        if (strlen(cmd + 7) == 4) { theme_set_pin(cmd + 7, true); term_print("PIN updated"); }
        else term_print("use: setpin 1234");
    } else if (strncmp(cmd, "copy ", 5) == 0) {
        snprintf(s_clipboard, sizeof(s_clipboard), "%s", cmd + 5);
        term_print("copied.");
    } else if (strcmp(cmd, "paste") == 0) {
        term_print(s_clipboard[0] ? s_clipboard : "(empty)");
    } else if (strcmp(cmd, "reboot") == 0) {
        if (s_power_cb) s_power_cb(1);
    } else if (strcmp(cmd, "sleep") == 0) {
        if (s_power_cb) s_power_cb(0);
    } else if (strcmp(cmd, "shutdown") == 0) {
        if (s_power_cb) s_power_cb(2);
    } else if (cmd[0] != '\0') {
        term_print("unknown cmd (try 'help')");
    }
}

static void calc_press(char k) {
    if (k >= '0' && k <= '9') {
        if (s_calc_new || strcmp(s_calc_disp, "0") == 0) {
            s_calc_disp[0] = k; s_calc_disp[1] = '\0'; s_calc_new = false;
        } else if (strlen(s_calc_disp) < 12) {
            size_t l = strlen(s_calc_disp);
            s_calc_disp[l] = k; s_calc_disp[l + 1] = '\0';
        }
    } else if (k == 'C') {
        strcpy(s_calc_disp, "0"); s_calc_acc = 0; s_calc_op = 0; s_calc_new = true;
    } else if (k == '+' || k == '-' || k == '*' || k == '/' || k == '=') {
        long cur = atol(s_calc_disp);
        if (s_calc_op == '+') s_calc_acc += cur;
        else if (s_calc_op == '-') s_calc_acc -= cur;
        else if (s_calc_op == '*') s_calc_acc *= cur;
        else if (s_calc_op == '/') s_calc_acc = cur ? (s_calc_acc / cur) : 0;
        else s_calc_acc = cur;
        snprintf(s_calc_disp, sizeof(s_calc_disp), "%ld", s_calc_acc);
        s_calc_op = (k == '=') ? 0 : k;
        s_calc_new = true;
    }
}

void apps_init(app_open_fn open_cb, app_power_fn power_cb) {
    s_open_cb = open_cb;
    s_power_cb = power_cb;
    temperature_sensor_config_t tcfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&tcfg, &s_temp_hdl) == ESP_OK) {
        temperature_sensor_enable(s_temp_hdl);
    }
    s_sketch_col = COL_CYAN;
    s_sketch_buf = heap_caps_malloc(SKETCH_W * SKETCH_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_sketch_buf) {
        for (int i = 0; i < SKETCH_W * SKETCH_H; i++) s_sketch_buf[i] = RGB565(18, 22, 30);
    }
    for (int i = 0; i < 6; i++) {
        gpio_reset_pin(s_gpio_pins[i]);
        gpio_set_direction(s_gpio_pins[i], GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level(s_gpio_pins[i], 0);
    }
    char hi[16];
    if (fs_read("snake.hi", hi, sizeof(hi)) > 0) s_snk_hi = atoi(hi);
    uint32_t fsz = 0;
    if (esp_flash_get_size(NULL, &fsz) == ESP_OK) s_flash_mb = fsz / (1024 * 1024);
    esp_read_mac(s_mac, ESP_MAC_WIFI_STA);
    apps_refresh_files();
    notepad_load("readme.txt");
    snake_reset();
    mines_reset();
    hw_extras_init();
    apps_extra_init();

    term_print("S3OS v0.4 // N16R8 16MB+8MB");
    term_print("Try 'run art.bas' or 'help'");
}

void apps_new_note(const char *name) {
    notepad_load(name);
    if (s_open_cb) s_open_cb(APP_NOTEPAD);
}

float apps_get_soc_temp(void) {
    float t = 0.0f;
    if (s_temp_hdl) temperature_sensor_get_celsius(s_temp_hdl, &t);
    return t;
}

void apps_on_close(app_id_t id) {
    if (id == APP_VMGFX) js_close();
    else if (id >= APP_RGBLED) apps_extra_close(id);
}

void apps_draw(app_id_t id, int cx, int cy, int cw, int ch) {
    if (id >= APP_RGBLED) { apps_extra_draw(id, cx, cy, cw, ch); return; }
    const theme_t *th = theme_get();
    if (id == APP_TERMINAL) {
        gfx_fill_rect(cx, cy, cw, ch, RGB565(14, 18, 24));
        int ty = cy + 4;
        for (int i = 0; i < s_term_count; i++) {
            gfx_text(cx + 4, ty, s_term_buf[i], COL_GREEN, 0, true);
            ty += 9;
        }
        char prompt[44];
        snprintf(prompt, sizeof(prompt), "$ %s_", s_term_in);
        gfx_text(cx + 4, cy + ch - 11, prompt, COL_WHITE, 0, true);
    } else if (id == APP_SYSMON) {
        size_t sram_f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL), sram_t = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
        size_t ps_f = heap_caps_get_free_size(MALLOC_CAP_SPIRAM), ps_t = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
        size_t fs_t = 0, fs_u = 0; fs_info(&fs_t, &fs_u);
        char buf[36];
        gfx_text(cx + 5, cy + 4, "S3 240MHz | Dual Core", th->accent, 0, true);
        int sp = sram_t ? (int)(100 - (sram_f * 100) / sram_t) : 0;
        snprintf(buf, sizeof(buf), "SRAM : %u/%u KB", (unsigned)((sram_t - sram_f) / 1024), (unsigned)(sram_t / 1024));
        gfx_text(cx + 5, cy + 16, buf, th->text, 0, true);
        gfx_draw_rect(cx + 5, cy + 25, cw - 10, 6, th->win_border);
        gfx_fill_rect(cx + 6, cy + 26, ((cw - 12) * sp) / 100, 4, th->accent);

        int pp = ps_t ? (int)(100 - (ps_f * 100) / ps_t) : 0;
        snprintf(buf, sizeof(buf), "PSRAM: %u/%u KB", (unsigned)((ps_t - ps_f) / 1024), (unsigned)(ps_t / 1024));
        gfx_text(cx + 5, cy + 35, buf, th->text, 0, true);
        gfx_draw_rect(cx + 5, cy + 44, cw - 10, 6, th->win_border);
        gfx_fill_rect(cx + 6, cy + 45, ((cw - 12) * pp) / 100, 4, COL_GREEN);

        snprintf(buf, sizeof(buf), "Flash: %u/%u KB | %.1fC", (unsigned)fs_u, (unsigned)fs_t, apps_get_soc_temp());
        gfx_text(cx + 5, cy + 54, buf, th->text_dim, 0, true);
        TaskStatus_t ts[6];
        UBaseType_t n = uxTaskGetSystemState(ts, 6, NULL);
        gfx_text(cx + 5, cy + 66, "Tasks:", COL_YELLOW, 0, true);
        for (UBaseType_t i = 0; i < n && i < 4; i++) {
            snprintf(buf, sizeof(buf), "%-10.10s p%u", ts[i].pcTaskName, (unsigned)ts[i].uxCurrentPriority);
            gfx_text(cx + 5, cy + 76 + (int)i * 9, buf, th->text_dim, 0, true);
        }
    } else if (id == APP_FILES) {
        const char *btns[5] = { "New", "Open", "Run", "Del", "Pull" };
        for (int i = 0; i < 5; i++) {
            int bx = cx + 3 + i * 32;
            gfx_fill_rect(bx, cy + 2, 30, 12, th->accent_dark);
            gfx_draw_rect(bx, cy + 2, 30, 12, th->accent);
            gfx_text(bx + 3, cy + 5, btns[i], COL_WHITE, 0, true);
        }
        for (int i = 0; i < s_file_count && i < 8; i++) {
            int ry = cy + 17 + i * 11;
            if (i == s_file_sel) gfx_fill_rect(cx + 2, ry - 1, cw - 4, 10, th->accent_dark);
            char row[48];
            snprintf(row, sizeof(row), "%-15.15s %4uB", s_files[i].name, (unsigned)s_files[i].size);
            gfx_text(cx + 4, ry, row, i == s_file_sel ? COL_WHITE : th->text, 0, true);
        }
        size_t ft = 0, fu = 0; fs_info(&ft, &fu);
        char fbuf[32]; snprintf(fbuf, sizeof(fbuf), "/fs: %u/%u KB", (unsigned)fu, (unsigned)ft);
        gfx_text(cx + 4, cy + ch - 10, fbuf, th->text_dim, 0, true);
    } else if (id == APP_NOTEPAD) {
        gfx_fill_rect(cx + 2, cy + 2, cw - 114, 12, th->taskbar);
        gfx_text(cx + 5, cy + 5, s_note_file, th->accent, 0, true);
        gfx_fill_rect(cx + cw - 110, cy + 2, 22, 12, th->accent_dark);
        gfx_text(cx + cw - 107, cy + 5, "Cp", COL_WHITE, 0, true);
        gfx_fill_rect(cx + cw - 86, cy + 2, 22, 12, th->accent_dark);
        gfx_text(cx + cw - 83, cy + 5, "Ps", COL_WHITE, 0, true);
        gfx_fill_rect(cx + cw - 62, cy + 2, 28, 12, COL_GREEN);
        gfx_text(cx + cw - 59, cy + 5, "Save", COL_BLACK, 0, true);
        gfx_fill_rect(cx + cw - 32, cy + 2, 28, 12, COL_CYAN);
        gfx_text(cx + cw - 29, cy + 5, "Run", COL_BLACK, 0, true);
        gfx_fill_rect(cx + 2, cy + 16, cw - 4, ch - 28, RGB565(16, 20, 28));
        int tx = cx + 5, ty = cy + 19;
        for (int i = 0; i < s_note_len; i++) {
            char c = s_note_buf[i];
            if (c == '\n') { tx = cx + 5; ty += 9; }
            else {
                if (tx < cx + cw - 10 && ty < cy + ch - 18) gfx_char(tx, ty, c, COL_TEXT, 0, true);
                tx += 6;
            }
        }
        gfx_char(tx, ty, '_', COL_YELLOW, 0, true);
        gfx_text(cx + 5, cy + ch - 10, s_note_status, th->text_dim, 0, true);
    } else if (id == APP_WIFI) {
        gfx_fill_rect(cx + 4, cy + 2, 42, 12, th->accent_dark);
        gfx_draw_rect(cx + 4, cy + 2, 42, 12, th->accent);
        gfx_text(cx + 10, cy + 5, "Scan", COL_WHITE, 0, true);
        char ip[20]; net_get_ip(ip, sizeof(ip));
        gfx_text(cx + 52, cy + 5, net_is_scanning() ? "Scanning..." : (net_is_connected() ? ip : "Offline"), COL_YELLOW, 0, true);

        net_ap_t aps[6];
        int n = net_get_aps(aps, 6);
        for (int i = 0; i < n; i++) {
            int ry = cy + 18 + i * 11;
            if (i == s_wifi_sel) gfx_fill_rect(cx + 2, ry - 1, cw - 4, 10, th->accent_dark);
            char row[32];
            snprintf(row, sizeof(row), "%-14.14s %4d", aps[i].ssid[0] ? aps[i].ssid : "<hidden>", aps[i].rssi);
            gfx_text(cx + 4, ry, row, i == s_wifi_sel ? COL_WHITE : th->text, 0, true);
        }
        if (s_wifi_sel >= 0 && s_wifi_sel < n) {
            gfx_fill_rect(cx + 4, cy + ch - 16, cw - 56, 12, RGB565(16, 20, 28));
            char pw[24]; snprintf(pw, sizeof(pw), "pw:%.18s_", s_wifi_pass);
            gfx_text(cx + 6, cy + ch - 13, pw, COL_WHITE, 0, true);
            gfx_fill_rect(cx + cw - 48, cy + ch - 16, 44, 12, COL_GREEN);
            gfx_text(cx + cw - 44, cy + ch - 13, "Join", COL_BLACK, 0, true);
        }
    } else if (id == APP_SNAKE) {
        char hdr[32];
        snprintf(hdr, sizeof(hdr), "Score:%d  Best:%d", s_snk_score, s_snk_hi);
        gfx_text(cx + 4, cy + 2, hdr, COL_YELLOW, 0, true);
        int gx = cx + 4, gy = cy + 13;
        gfx_fill_rect(gx, gy, SNK_W * SNK_CELL, SNK_H * SNK_CELL, RGB565(12, 16, 22));
        gfx_draw_rect(gx - 1, gy - 1, SNK_W * SNK_CELL + 2, SNK_H * SNK_CELL + 2, th->win_border);
        gfx_fill_rect(gx + s_food_x * SNK_CELL + 1, gy + s_food_y * SNK_CELL + 1, SNK_CELL - 2, SNK_CELL - 2, COL_RED);
        for (int i = 0; i < s_snk_len; i++) {
            gfx_fill_rect(gx + s_snk_x[i] * SNK_CELL + 1, gy + s_snk_y[i] * SNK_CELL + 1,
                          SNK_CELL - 2, SNK_CELL - 2, i == 0 ? COL_CYAN : COL_GREEN);
        }
        if (s_snk_dead) gfx_text(gx + 22, gy + 40, "GAME OVER (Click)", COL_WHITE, COL_RED, false);
    } else if (id == APP_MINES) {
        gfx_text(cx + 4, cy + 2, s_mn_dead ? "BOOM! Click" : "L:Open R:Flag", s_mn_dead ? COL_RED : th->text_dim, 0, true);
        int gx = cx + 6, gy = cy + 13;
        for (int r = 0; r < MN_H; r++) {
            for (int c = 0; c < MN_W; c++) {
                int bx = gx + c * MN_CELL, by = gy + r * MN_CELL;
                if (s_mn_rev[r][c] == 1) {
                    gfx_fill_rect(bx, by, MN_CELL - 1, MN_CELL - 1, RGB565(22, 26, 34));
                    if (s_mn_mine[r][c]) gfx_char(bx + 3, by + 2, '*', COL_RED, 0, true);
                    else {
                        int adj = mines_adj(r, c);
                        if (adj > 0) gfx_char(bx + 3, by + 2, (char)('0' + adj), COL_CYAN, 0, true);
                    }
                } else {
                    gfx_fill_rect(bx, by, MN_CELL - 1, MN_CELL - 1, th->win_border);
                    if (s_mn_rev[r][c] == 2) gfx_char(bx + 3, by + 2, 'F', COL_YELLOW, 0, true);
                }
            }
        }
    } else if (id == APP_CALC) {
        gfx_fill_rect(cx + 4, cy + 3, cw - 8, 16, RGB565(14, 18, 24));
        gfx_text(cx + 8, cy + 8, s_calc_disp, COL_GREEN, 0, true);
        static const char keys[4][4] = {
            {'7','8','9','/'}, {'4','5','6','*'}, {'1','2','3','-'}, {'C','0','=','+'}
        };
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                int bx = cx + 4 + c * 26, by = cy + 23 + r * 21;
                gfx_fill_rect(bx, by, 23, 18, th->accent_dark);
                gfx_draw_rect(bx, by, 23, 18, th->win_border);
                gfx_char(bx + 9, by + 5, keys[r][c], COL_WHITE, 0, true);
            }
        }
    } else if (id == APP_GPIO) {
        gfx_text(cx + 4, cy + 3, "Click pin to toggle:", th->text_dim, 0, true);
        for (int i = 0; i < 6; i++) {
            int col = i % 2, row = i / 2;
            int bx = cx + 6 + col * 72, by = cy + 16 + row * 22;
            bool on = s_gpio_out[i] != 0;
            gfx_fill_rect(bx, by, 66, 17, on ? COL_GREEN : th->win_border);
            char lbl[16]; snprintf(lbl, sizeof(lbl), "IO%d: %s", s_gpio_pins[i], on ? "HI" : "LO");
            gfx_text(bx + 6, by + 5, lbl, on ? COL_BLACK : COL_WHITE, 0, true);
        }
        char pbuf[24]; snprintf(pbuf, sizeof(pbuf), "PWM IO4: %d%% (5kHz)", s_pwm_duty);
        gfx_fill_rect(cx + 6, cy + 82, cw - 12, 14, s_pwm_duty > 0 ? COL_CYAN : th->accent_dark);
        gfx_text(cx + 12, cy + 85, pbuf, s_pwm_duty > 0 ? COL_BLACK : COL_WHITE, 0, true);
    } else if (id == APP_SKETCH) {
        static const uint16_t cols[5] = { COL_CYAN, COL_GREEN, COL_YELLOW, COL_RED, COL_WHITE };
        for (int i = 0; i < 5; i++) {
            int bx = cx + 4 + i * 18;
            gfx_fill_rect(bx, cy + 2, 14, 10, cols[i]);
            if (s_sketch_col == cols[i]) gfx_draw_rect(bx - 1, cy + 1, 16, 12, COL_WHITE);
        }
        gfx_fill_rect(cx + cw - 36, cy + 2, 32, 10, COL_CLOSE_BTN);
        gfx_text(cx + cw - 33, cy + 4, "CLR", COL_WHITE, 0, true);
        if (s_sketch_buf) {
            gfx_blit_rgb565(cx + 4, cy + 15, SKETCH_W, SKETCH_H, s_sketch_buf);
        }
    } else if (id == APP_SETTINGS) {
        static const char *tnames[THEME_COUNT] = { "Dark Tech", "Retro 95", "Matrix", "Amber CRT" };
        gfx_text(cx + 6, cy + 4, "Theme (saved):", th->text, 0, true);
        for (int i = 0; i < THEME_COUNT; i++) {
            int by = cy + 16 + i * 17;
            bool act = (i == theme_get_idx());
            gfx_fill_rect(cx + 6, by, cw - 12, 14, act ? th->accent : th->accent_dark);
            gfx_text(cx + 12, by + 4, tnames[i], COL_WHITE, 0, true);
        }
        int sy = cy + 86;
        bool snd = theme_sound_enabled();
        gfx_fill_rect(cx + 4, sy, 38, 15, snd ? COL_GREEN : th->win_border);
        gfx_text(cx + 7, sy + 4, snd ? "Snd:1" : "Snd:0", snd ? COL_BLACK : COL_WHITE, 0, true);

        int slp = theme_auto_sleep_sec();
        char sbuf[12];
        if (slp == 0) snprintf(sbuf, sizeof(sbuf), "Slp:0");
        else snprintf(sbuf, sizeof(sbuf), "Slp:%d", slp);
        gfx_fill_rect(cx + 44, sy, 42, 15, th->accent_dark);
        gfx_text(cx + 47, sy + 4, sbuf, COL_WHITE, 0, true);

        bool pn = theme_pin_enabled();
        gfx_fill_rect(cx + 88, sy, 40, 15, pn ? COL_YELLOW : th->win_border);
        gfx_text(cx + 91, sy + 4, pn ? "PIN:1" : "PIN:0", pn ? COL_BLACK : COL_WHITE, 0, true);
        static const char *wnames[3] = { "Wall: Grid", "Wall: Sunset", "Wall: Stars" };
        gfx_fill_rect(cx + 4, sy + 18, cw - 8, 14, th->accent_dark);
        gfx_text(cx + 12, sy + 21, wnames[theme_wallpaper() % 3], COL_WHITE, 0, true);
    } else if (id == APP_VMGFX) {
        uint16_t *vfb = vm_canvas();
        if (vfb) {
            gfx_blit_rgb565(cx + 2, cy + 2, VM_GFX_W, VM_GFX_H, vfb);
        }
    } else if (id == APP_BROWSER) {
        gfx_fill_rect(cx + 2, cy + 2, cw - 34, 12, RGB565(14, 18, 24));
        char ubuf[38]; snprintf(ubuf, sizeof(ubuf), "%.34s_", s_br_url);
        gfx_text(cx + 4, cy + 5, ubuf, COL_CYAN, 0, true);
        gfx_fill_rect(cx + cw - 30, cy + 2, 26, 12, th->accent);
        gfx_text(cx + cw - 24, cy + 5, "Go", COL_WHITE, 0, true);

        // Quick bookmark bar + [Gfx] mode toggle
        static const char *bms[3] = { "example", "cern", "wttr" };
        for (int i = 0; i < 3; i++) {
            int bx = cx + 2 + i * 50;
            gfx_fill_rect(bx, cy + 16, 48, 11, th->accent_dark);
            gfx_text(bx + 3, cy + 18, bms[i], COL_WHITE, 0, true);
        }
        gfx_fill_rect(cx + 154, cy + 16, 32, 11, s_br_gfx_mode ? COL_GREEN : th->win_border);
        gfx_text(cx + 158, cy + 18, "Gfx", s_br_gfx_mode ? COL_BLACK : COL_WHITE, 0, true);
        gfx_text(cx + 190, cy + 18, net_is_connected() ? "[WiFi]" : "[USB]", COL_GREEN, 0, true);

        int iw = 0, ih = 0;
        const uint16_t *wimg = vdisp_web_img(&iw, &ih);
        if (s_br_gfx_mode && s_br_gfx_ready && wimg) {
            gfx_blit_rgb565(cx + 2, cy + 29, iw, ih, wimg);
        } else {
            gfx_fill_rect(cx + 2, cy + 29, cw - 4, ch - 43, RGB565(16, 20, 28));
            int max_c = (cw - 10) / 6;
            int line_no = 0, ty = cy + 32;
            const char *p = s_br_text;
            while (*p && ty < cy + ch - 20) {
                char line[48]; int lc = 0;
                while (*p && *p != '\n' && lc < max_c && lc < 46) line[lc++] = *p++;
                line[lc] = '\0';
                if (*p == '\n') p++;
                if (line_no >= s_br_scroll) {
                    gfx_text(cx + 5, ty, line, COL_TEXT, 0, true);
                    ty += 9;
                }
                line_no++;
            }
        }
        // Bottom nav: [<] [Up] [Dn] + title
        gfx_fill_rect(cx + 2, cy + ch - 12, 18, 10, th->accent_dark); gfx_text(cx + 8, cy + ch - 10, "<", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 22, cy + ch - 12, 22, 10, th->accent_dark); gfx_text(cx + 26, cy + ch - 10, "Up", COL_WHITE, 0, true);
        gfx_fill_rect(cx + 46, cy + ch - 12, 22, 10, th->accent_dark); gfx_text(cx + 50, cy + ch - 10, "Dn", COL_WHITE, 0, true);
        gfx_text(cx + 72, cy + ch - 10, s_br_title[0] ? s_br_title : "Ready", th->text_dim, 0, true);
    } else if (id == APP_DEVICES) {
        char buf[44];
        snprintf(buf, sizeof(buf), "Chip: ESP32-S3 | %luMB Flash", (unsigned long)s_flash_mb);
        gfx_text(cx + 4, cy + 3, buf, th->accent, 0, true);
        snprintf(buf, sizeof(buf), "Host: %.26s", vdisp_host_info());
        gfx_text(cx + 4, cy + 13, buf, COL_CYAN, 0, true);
        snprintf(buf, sizeof(buf), "MAC : %02X:%02X:%02X:%02X:%02X:%02X",
                 s_mac[0], s_mac[1], s_mac[2], s_mac[3], s_mac[4], s_mac[5]);
        gfx_text(cx + 4, cy + 23, buf, th->text_dim, 0, true);

        gfx_fill_rect(cx + 4, cy + 34, 52, 12, th->accent_dark);
        gfx_draw_rect(cx + 4, cy + 34, 52, 12, th->accent);
        gfx_text(cx + 7, cy + 37, "Scan I2C", COL_WHITE, 0, true);

        gfx_fill_rect(cx + 58, cy + 34, 54, 12, th->accent_dark);
        gfx_draw_rect(cx + 58, cy + 34, 54, 12, th->accent);
        gfx_text(cx + 61, cy + 37, ble_is_scanning() ? "BLE..." : "Scan BLE", COL_WHITE, 0, true);

        snprintf(buf, sizeof(buf), "SDA%d/%d", s_i2c_sda[s_i2c_pair], s_i2c_scl[s_i2c_pair]);
        gfx_fill_rect(cx + 114, cy + 34, 54, 12, th->win_border);
        gfx_text(cx + 117, cy + 37, buf, COL_WHITE, 0, true);

        if (s_dev_ble_mode) {
            ble_dev_t bdevs[5];
            int bn = ble_get_devs(bdevs, 5);
            if (bn == 0) gfx_text(cx + 4, cy + 52, ble_is_scanning() ? "Scanning BLE..." : "No BLE devices", COL_YELLOW, 0, true);
            for (int i = 0; i < bn; i++) {
                snprintf(buf, sizeof(buf), "%-14.14s %4ddBm", bdevs[i].name, bdevs[i].rssi);
                gfx_text(cx + 4, cy + 52 + i * 10, buf, COL_GREEN, 0, true);
            }
        } else if (!s_i2c_scanned) {
            gfx_text(cx + 4, cy + 52, "Click Scan I2C or Scan BLE", th->text_dim, 0, true);
        } else if (s_i2c_count == 0) {
            gfx_text(cx + 4, cy + 52, "No I2C devices found (0x03-77)", COL_YELLOW, 0, true);
        } else {
            for (int i = 0; i < s_i2c_count && i < 5; i++) {
                snprintf(buf, sizeof(buf), "0x%02X: %s", s_i2c_found[i], i2c_identify(s_i2c_found[i]));
                gfx_text(cx + 4, cy + 52 + i * 10, buf, COL_GREEN, 0, true);
            }
        }
    }
}

bool apps_click(app_id_t id, int cx, int cy, int cw, int ch, int mx, int my, bool right_btn) {
    if (id >= APP_RGBLED) {
        if (apps_extra_click(id, cx, cy, cw, ch, mx, my) && s_open_cb) s_open_cb(APP_VMGFX);
        return false;
    }
    if (id == APP_FILES) {
        if (my >= cy + 2 && my < cy + 14) {
            int bi = (mx - (cx + 3)) / 32;
            if (bi == 0) {
                char nn[20]; snprintf(nn, sizeof(nn), "note%d.txt", s_file_count + 1);
                notepad_load(nn);
                if (s_open_cb) s_open_cb(APP_NOTEPAD);
            } else if (bi == 1 && s_file_sel < s_file_count) {
                notepad_load(s_files[s_file_sel].name);
                if (s_open_cb) s_open_cb(APP_NOTEPAD);
            } else if (bi == 2 && s_file_sel < s_file_count) {
                run_vm_file(s_files[s_file_sel].name);
                if (!js_active() && !vm_pkg_active() && !vm_has_gfx() && s_open_cb) s_open_cb(APP_TERMINAL);
            } else if (bi == 3 && s_file_sel < s_file_count) {
                fs_delete(s_files[s_file_sel].name);
                apps_refresh_files();
            } else if (bi == 4 && s_file_sel < s_file_count) {
                char pbuf[1024];
                int n = fs_read(s_files[s_file_sel].name, pbuf, sizeof(pbuf));
                if (n >= 0) {
                    vdisp_send_file_pull(s_files[s_file_sel].name, pbuf, (uint16_t)n);
                    vdisp_beep(920, 40);
                }
            }
            return false;
        }
        int idx = (my - (cy + 16)) / 11;
        if (idx >= 0 && idx < s_file_count) s_file_sel = idx;
    } else if (id == APP_NOTEPAD) {
        if (my >= cy + 2 && my < cy + 14) {
            if (mx >= cx + cw - 110 && mx < cx + cw - 88) {
                snprintf(s_clipboard, sizeof(s_clipboard), "%.127s", s_note_buf);
                snprintf(s_note_status, sizeof(s_note_status), "Copied");
            } else if (mx >= cx + cw - 86 && mx < cx + cw - 64) {
                size_t cl = strlen(s_clipboard);
                if (s_note_len + (int)cl < NOTE_MAX - 1) {
                    memcpy(s_note_buf + s_note_len, s_clipboard, cl);
                    s_note_len += (int)cl; s_note_buf[s_note_len] = '\0';
                }
            } else if (mx >= cx + cw - 62 && mx < cx + cw - 34) {
                if (fs_write(s_note_file, s_note_buf, (size_t)s_note_len)) {
                    snprintf(s_note_status, sizeof(s_note_status), "Saved %dB!", s_note_len);
                    apps_refresh_files();
                    vdisp_beep(780, 40);
                }
            } else if (mx >= cx + cw - 32) {
                fs_write(s_note_file, s_note_buf, (size_t)s_note_len);
                if (strstr(s_note_file, ".js")) {
                    vm_pkg_close();
                    if (js_load_file(s_note_file, NULL) && s_open_cb) s_open_cb(APP_VMGFX);
                } else {
                    js_close();
                    if (vm_load_pkg(s_note_file, NULL) && s_open_cb) s_open_cb(APP_VMGFX);
                }
                vdisp_beep(880, 35);
            }
        }
    } else if (id == APP_WIFI) {
        if (my >= cy + 2 && my < cy + 14 && mx >= cx + 4 && mx < cx + 46) {
            net_scan_start();
            return false;
        }
        net_ap_t aps[6];
        int n = net_get_aps(aps, 6);
        if (s_wifi_sel >= 0 && my >= cy + ch - 16 && mx >= cx + cw - 48) {
            net_connect(aps[s_wifi_sel].ssid, s_wifi_pass);
            vdisp_beep(660, 50);
            return false;
        }
        int idx = (my - (cy + 17)) / 11;
        if (idx >= 0 && idx < n) { s_wifi_sel = idx; s_wifi_pass_len = 0; s_wifi_pass[0] = '\0'; }
    } else if (id == APP_SNAKE) {
        if (s_snk_dead) snake_reset();
    } else if (id == APP_MINES) {
        if (s_mn_dead) { mines_reset(); return false; }
        int c = (mx - (cx + 6)) / MN_CELL, r = (my - (cy + 13)) / MN_CELL;
        if (r >= 0 && r < MN_H && c >= 0 && c < MN_W) {
            if (right_btn) {
                if (s_mn_rev[r][c] != 1) s_mn_rev[r][c] = (s_mn_rev[r][c] == 2) ? 0 : 2;
            } else if (s_mn_rev[r][c] == 0) {
                mines_reveal(r, c);
                vdisp_beep(520, 25);
            }
        }
    } else if (id == APP_CALC) {
        static const char keys[4][4] = {
            {'7','8','9','/'}, {'4','5','6','*'}, {'1','2','3','-'}, {'C','0','=','+'}
        };
        int c = (mx - (cx + 4)) / 26, r = (my - (cy + 23)) / 21;
        if (r >= 0 && r < 4 && c >= 0 && c < 4) { calc_press(keys[r][c]); vdisp_beep(600, 20); }
    } else if (id == APP_GPIO) {
        for (int i = 0; i < 6; i++) {
            int col = i % 2, row = i / 2;
            int bx = cx + 6 + col * 72, by = cy + 16 + row * 22;
            if (mx >= bx && mx < bx + 66 && my >= by && my < by + 17) {
                s_gpio_out[i] ^= 1;
                gpio_set_level(s_gpio_pins[i], s_gpio_out[i]);
                vdisp_beep(s_gpio_out[i] ? 700 : 400, 25);
            }
        }
        if (my >= cy + 82 && my < cy + 96) {
            set_pwm_io4((s_pwm_duty + 25) % 125);
            vdisp_beep(600 + s_pwm_duty * 4, 25);
        }
    } else if (id == APP_SKETCH) {
        static const uint16_t cols[5] = { COL_CYAN, COL_GREEN, COL_YELLOW, COL_RED, COL_WHITE };
        if (my >= cy + 2 && my < cy + 12) {
            for (int k = 0; k < 5; k++) {
                int bx = cx + 4 + k * 18;
                if (mx >= bx && mx < bx + 14) { s_sketch_col = cols[k]; return false; }
            }
            if (mx >= cx + cw - 36 && s_sketch_buf) {
                for (int p = 0; p < SKETCH_W * SKETCH_H; p++) s_sketch_buf[p] = RGB565(18, 22, 30);
                return false;
            }
        }
        return true;
    } else if (id == APP_SETTINGS) {
        for (int i = 0; i < THEME_COUNT; i++) {
            int by = cy + 16 + i * 17;
            if (my >= by && my < by + 14) { theme_set(i, true); vdisp_beep(800, 35); return false; }
        }
        if (my >= cy + 86 && my < cy + 102) {
            if (mx < cx + 42) {
                theme_set_sound(!theme_sound_enabled(), true);
                if (theme_sound_enabled()) vdisp_beep(880, 40);
            } else if (mx < cx + 86) {
                theme_cycle_auto_sleep(true);
                vdisp_beep(660, 30);
            } else {
                theme_toggle_pin(true);
                vdisp_beep(760, 30);
            }
        } else if (my >= cy + 104 && my < cy + 118) {
            theme_cycle_wallpaper(true);
            vdisp_beep(820, 30);
        }
    } else if (id == APP_BROWSER) {
        if (my >= cy + 2 && my < cy + 14 && mx >= cx + cw - 30) {
            browser_go();
        } else if (my >= cy + 16 && my < cy + 27) {
            if (mx >= cx + 154 && mx < cx + 186) {
                s_br_gfx_mode = !s_br_gfx_mode;
                browser_go();
            } else {
                static const char *urls[3] = { "example.com", "info.cern.ch", "wttr.in/?format=3" };
                int bi = (mx - (cx + 2)) / 50;
                if (bi >= 0 && bi < 3) {
                    snprintf(s_br_url, sizeof(s_br_url), "%s", urls[bi]);
                    s_br_url_len = (int)strlen(s_br_url);
                    browser_go();
                }
            }
        } else if (my >= cy + ch - 12) {
            if (mx < cx + 20 && s_br_hist_n > 1) {
                s_br_hist_n--;
                snprintf(s_br_url, sizeof(s_br_url), "%s", s_br_hist[s_br_hist_n - 1]);
                s_br_url_len = (int)strlen(s_br_url);
                browser_go();
            } else if (mx >= cx + 22 && mx < cx + 44 && s_br_scroll > 0) s_br_scroll--;
            else if (mx >= cx + 46 && mx < cx + 68) s_br_scroll++;
        }
    } else if (id == APP_DEVICES) {
        if (my >= cy + 34 && my < cy + 46) {
            if (mx >= cx + 4 && mx < cx + 56) { s_dev_ble_mode = false; run_i2c_scan(); vdisp_beep(700, 35); }
            else if (mx >= cx + 58 && mx < cx + 112) { s_dev_ble_mode = true; ble_scan_start(); vdisp_beep(820, 35); }
            else if (mx >= cx + 114 && mx < cx + 168) { s_i2c_pair = (s_i2c_pair + 1) % 3; }
        }
    } else if (id == APP_VMGFX) {
        if (js_active()) js_click(mx - (cx + 2), my - (cy + 2));
        else vm_pkg_click(mx - (cx + 2), my - (cy + 2));
    } else if (id == APP_VMGFX) {
        if (js_active()) js_key(ch);
        else vm_pkg_key(ch);
        return true;
    }
    return false;
}

void apps_drag(app_id_t id, int cx, int cy, int mx, int my) {
    if (id != APP_SKETCH || !s_sketch_buf) return;
    int sx = mx - (cx + 4), sy = my - (cy + 15);
    if (sx >= 1 && sx < SKETCH_W - 1 && sy >= 1 && sy < SKETCH_H - 1) {
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++)
                s_sketch_buf[(sy + dy) * SKETCH_W + (sx + dx)] = s_sketch_col;
    }
}

bool apps_key(app_id_t id, uint8_t ch) {
    if (id >= APP_RGBLED) return apps_extra_key(id, ch);
    if (id == APP_TERMINAL) {
        if (ch == '\r' || ch == '\n') {
            s_term_in[s_term_in_len] = '\0';
            if (s_term_in[0]) {
                snprintf(s_term_hist[s_term_hcnt & 7], 40, "%s", s_term_in);
                s_term_hcnt++; s_term_hpos = s_term_hcnt;
            }
            term_exec(s_term_in);
            s_term_in_len = 0; s_term_in[0] = '\0'; return true;
        } else if (ch == 0x11 && s_term_hpos > 0 && s_term_hpos > s_term_hcnt - 8) {
            s_term_hpos--;
            snprintf(s_term_in, sizeof(s_term_in), "%s", s_term_hist[s_term_hpos & 7]);
            s_term_in_len = (int)strlen(s_term_in); return true;
        } else if (ch == 0x12 && s_term_hpos < s_term_hcnt) {
            s_term_hpos++;
            if (s_term_hpos == s_term_hcnt) { s_term_in[0] = '\0'; s_term_in_len = 0; }
            else { snprintf(s_term_in, sizeof(s_term_in), "%s", s_term_hist[s_term_hpos & 7]); s_term_in_len = (int)strlen(s_term_in); }
            return true;
        } else if (ch == '\b' || ch == 127) {
            if (s_term_in_len > 0) { s_term_in[--s_term_in_len] = '\0'; return true; }
        } else if (ch >= 0x20 && ch <= 0x7E && s_term_in_len < (int)sizeof(s_term_in) - 1) {
            s_term_in[s_term_in_len++] = (char)ch; s_term_in[s_term_in_len] = '\0'; return true;
        }
    } else if (id == APP_NOTEPAD) {
        if (ch == '\r') ch = '\n';
        if (ch == '\b' || ch == 127) {
            if (s_note_len > 0) { s_note_buf[--s_note_len] = '\0'; return true; }
        } else if ((ch == '\n' || (ch >= 0x20 && ch <= 0x7E)) && s_note_len < NOTE_MAX - 1) {
            s_note_buf[s_note_len++] = (char)ch; s_note_buf[s_note_len] = '\0'; return true;
        }
    } else if (id == APP_WIFI && s_wifi_sel >= 0) {
        if (ch == '\b' || ch == 127) {
            if (s_wifi_pass_len > 0) { s_wifi_pass[--s_wifi_pass_len] = '\0'; return true; }
        } else if (ch >= 0x20 && ch <= 0x7E && s_wifi_pass_len < (int)sizeof(s_wifi_pass) - 1) {
            s_wifi_pass[s_wifi_pass_len++] = (char)ch; s_wifi_pass[s_wifi_pass_len] = '\0'; return true;
        }
    } else if (id == APP_CALC) {
        if ((ch >= '0' && ch <= '9') || ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '=' || ch == 'c' || ch == 'C') {
            calc_press(ch == 'c' ? 'C' : (char)ch); return true;
        } else if (ch == '\r') { calc_press('='); return true; }
    } else if (id == APP_SNAKE) {
        if ((ch == 0x11 || ch == 'w') && s_snk_dy == 0) { s_snk_dx = 0; s_snk_dy = -1; }
        else if ((ch == 0x12 || ch == 's') && s_snk_dy == 0) { s_snk_dx = 0; s_snk_dy = 1; }
        else if ((ch == 0x13 || ch == 'a') && s_snk_dx == 0) { s_snk_dx = -1; s_snk_dy = 0; }
        else if ((ch == 0x14 || ch == 'd') && s_snk_dx == 0) { s_snk_dx = 1; s_snk_dy = 0; }
        return true;
    } else if (id == APP_BROWSER) {
        if (ch == '\r' || ch == '\n') { browser_go(); return true; }
        if (ch == 0x11 && s_br_scroll > 0) { s_br_scroll--; return true; }
        if (ch == 0x12) { s_br_scroll++; return true; }
        if (ch >= '1' && ch <= '4') {
            char tag[5]; snprintf(tag, sizeof(tag), "[%c] ", ch);
            const char *found = strstr(s_br_text, tag);
            if (found) {
                found += 4;
                int ui = 0;
                while (found[ui] && found[ui] != '\n' && ui < 62) { s_br_url[ui] = found[ui]; ui++; }
                s_br_url[ui] = '\0'; s_br_url_len = ui;
                browser_go();
                return true;
            }
        }
        if (ch == '\b' || ch == 127) {
            if (s_br_url_len > 0) { s_br_url[--s_br_url_len] = '\0'; return true; }
        } else if (ch >= 0x20 && ch <= 0x7E && s_br_url_len < (int)sizeof(s_br_url) - 1) {
            s_br_url[s_br_url_len++] = (char)ch; s_br_url[s_br_url_len] = '\0'; return true;
        }
    } else if (id == APP_VMGFX) {
        if (js_active()) js_key(ch);
        else vm_pkg_key(ch);
        return true;
    }
    return false;
}

bool apps_tick(void) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (s_snk_dead || now - s_snk_last_ms < 160) return false;
    s_snk_last_ms = now;
    int8_t nx = s_snk_x[0] + s_snk_dx, ny = s_snk_y[0] + s_snk_dy;
    if (nx < 0 || nx >= SNK_W || ny < 0 || ny >= SNK_H) { s_snk_dead = true; vdisp_beep(200, 200); return true; }
    for (int i = 0; i < s_snk_len; i++) {
        if (s_snk_x[i] == nx && s_snk_y[i] == ny) { s_snk_dead = true; vdisp_beep(200, 200); return true; }
    }
    bool ate = (nx == s_food_x && ny == s_food_y);
    if (ate && s_snk_len < 63) s_snk_len++;
    for (int i = s_snk_len - 1; i > 0; i--) { s_snk_x[i] = s_snk_x[i - 1]; s_snk_y[i] = s_snk_y[i - 1]; }
    s_snk_x[0] = nx; s_snk_y[0] = ny;
    if (ate) {
        vdisp_beep(880, 40);
        s_snk_score += 10;
        if (s_snk_score > s_snk_hi) {
            s_snk_hi = s_snk_score;
            char hi[16]; snprintf(hi, sizeof(hi), "%d", s_snk_hi);
            fs_write("snake.hi", hi, strlen(hi));
        }
        s_food_x = (int8_t)(rand() % SNK_W); s_food_y = (int8_t)(rand() % SNK_H);
    }
    return true;
}

void apps_screensaver_init(void) {
    for (int i = 0; i < NUM_STARS; i++) {
        s_star_x[i] = (int16_t)((rand() % 320) - 160);
        s_star_y[i] = (int16_t)((rand() % 240) - 120);
        s_star_z[i] = (int16_t)(1 + (rand() % 64));
    }
}

void apps_screensaver_draw(void) {
    gfx_fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BLACK);
    for (int i = 0; i < NUM_STARS; i++) {
        s_star_z[i] -= 2;
        if (s_star_z[i] <= 1) {
            s_star_x[i] = (int16_t)((rand() % 320) - 160);
            s_star_y[i] = (int16_t)((rand() % 240) - 120);
            s_star_z[i] = 64;
        }
        int sx = 160 + (s_star_x[i] * 64) / s_star_z[i];
        int sy = 120 + (s_star_y[i] * 64) / s_star_z[i];
        if (sx >= 0 && sx < SCREEN_W && sy >= 0 && sy < SCREEN_H) {
            uint8_t br = (uint8_t)(255 - s_star_z[i] * 3);
            gfx_pixel(sx, sy, RGB565(br, br, 255));
        }
    }
    gfx_text(86, 224, "S3OS // Move mouse to wake", RGB565(80, 100, 140), 0, true);
}
