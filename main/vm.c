#include "vm.h"
#include "esp_attr.h"
#include "gfx.h"
#include "font.h"
#include "fs.h"
#include "sensors.h"
#include "vdisp.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define VM_MAX_LINES 64
#define VM_LINE_LEN  64

static int s_vars[26];
static uint16_t *s_vm_fb = NULL;
static bool s_vm_used_gfx = false;

// Active .s3app package state
EXT_RAM_BSS_ATTR static char s_pkg_src[1024];
static char s_pkg_title[24] = "AppPkg";
static bool s_pkg_running = false;
static uint64_t s_pkg_last_ms = 0;

static const uint16_t s_pal[8] = {
    COL_BLACK, COL_WHITE, COL_RED, COL_GREEN,
    COL_ACCENT, COL_CYAN, COL_YELLOW, RGB565(220, 70, 220)
};

void vm_init(void) {
    s_vm_fb = heap_caps_malloc(VM_GFX_W * VM_GFX_H * sizeof(uint16_t),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_vm_fb) memset(s_vm_fb, 0, VM_GFX_W * VM_GFX_H * sizeof(uint16_t));
}

uint16_t *vm_canvas(void) { return s_vm_fb; }
bool vm_has_gfx(void) { return s_vm_used_gfx; }

static void vm_px(int x, int y, uint16_t col) {
    if (!s_vm_fb || x < 0 || x >= VM_GFX_W || y < 0 || y >= VM_GFX_H) return;
    s_vm_fb[y * VM_GFX_W + x] = col;
}

static void vm_rect(int x, int y, int w, int h, uint16_t col) {
    for (int py = y; py < y + h; py++)
        for (int px = x; px < x + w; px++)
            vm_px(px, py, col);
}

static void vm_line(int x0, int y0, int x1, int y1, uint16_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        vm_px(x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vm_text(int x, int y, const char *str, uint16_t col) {
    while (*str) {
        const uint8_t *g = font_get_glyph(*str++);
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++)
                if (g[c] & (1 << r)) vm_px(x + c, y + r, col);
        x += 6;
    }
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static int eval_val(const char **pp) {
    const char *p = skip_ws(*pp);
    int val = 0;
    if (isalpha((unsigned char)*p) && !isalpha((unsigned char)p[1])) {
        val = s_vars[toupper((unsigned char)*p) - 'A'];
        p++;
    } else {
        val = (int)strtol(p, (char **)&p, 10);
    }
    p = skip_ws(p);
    while (*p == '+' || *p == '-' || *p == '*' || *p == '/') {
        char op = *p++;
        p = skip_ws(p);
        int rhs = 0;
        if (isalpha((unsigned char)*p) && !isalpha((unsigned char)p[1])) {
            rhs = s_vars[toupper((unsigned char)*p) - 'A'];
            p++;
        } else {
            rhs = (int)strtol(p, (char **)&p, 10);
        }
        if (op == '+') val += rhs;
        else if (op == '-') val -= rhs;
        else if (op == '*') val *= rhs;
        else if (op == '/') val = rhs ? (val / rhs) : 0;
        p = skip_ws(p);
    }
    if (*p == ',') p++;
    *pp = p;
    return val;
}

static void vm_exec_internal(const char *src, vm_out_fn out, bool reset_vars) {
    char lines[VM_MAX_LINES][VM_LINE_LEN];
    int nlines = 0;
    const char *p = src;
    while (*p && nlines < VM_MAX_LINES) {
        int len = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (len < VM_LINE_LEN - 1) lines[nlines][len++] = *p;
            p++;
        }
        lines[nlines][len] = '\0';
        nlines++;
        if (*p == '\r') p++;
        if (*p == '\n') p++;
    }

    if (reset_vars) memset(s_vars, 0, sizeof(s_vars));
    s_vm_used_gfx = false;
    int for_var[8], for_end[8], for_line[8];
    int sp = 0, steps = 0;

    for (int pc = 0; pc < nlines && steps < 500; pc++, steps++) {
        const char *s = skip_ws(lines[pc]);
        if (*s == '\0' || *s == '#') continue;

        if (strncasecmp(s, "PRINT ", 6) == 0 && out) {
            s = skip_ws(s + 6);
            if (*s == '"') {
                s++;
                char buf[48]; int i = 0;
                while (*s && *s != '"' && i < 47) buf[i++] = *s++;
                buf[i] = '\0';
                out(buf);
            } else {
                char buf[24];
                snprintf(buf, sizeof(buf), "%d", eval_val(&s));
                out(buf);
            }
        } else if (strncasecmp(s, "LET ", 4) == 0) {
            s = skip_ws(s + 4);
            if (isalpha((unsigned char)*s)) {
                int vi = toupper((unsigned char)*s) - 'A';
                s = skip_ws(s + 1);
                if (*s == '=') { s++; s_vars[vi] = eval_val(&s); }
            }
        } else if (strncasecmp(s, "FOR ", 4) == 0) {
            s = skip_ws(s + 4);
            if (isalpha((unsigned char)*s) && sp < 8) {
                int vi = toupper((unsigned char)*s) - 'A';
                s = skip_ws(s + 1);
                if (*s == '=') {
                    s++;
                    s_vars[vi] = eval_val(&s);
                    s = skip_ws(s);
                    if (strncasecmp(s, "TO ", 3) == 0) {
                        s += 3;
                        for_var[sp] = vi;
                        for_end[sp] = eval_val(&s);
                        for_line[sp] = pc;
                        sp++;
                    }
                }
            }
        } else if (strncasecmp(s, "NEXT", 4) == 0) {
            if (sp > 0) {
                int vi = for_var[sp - 1];
                s_vars[vi]++;
                if (s_vars[vi] <= for_end[sp - 1]) pc = for_line[sp - 1];
                else sp--;
            }
        } else if (strncasecmp(s, "CLS", 3) == 0) {
            s += 3;
            int c = (*skip_ws(s)) ? (eval_val(&s) & 7) : 0;
            vm_rect(0, 0, VM_GFX_W, VM_GFX_H, s_pal[c]);
            s_vm_used_gfx = true;
        } else if (strncasecmp(s, "PIXEL ", 6) == 0) {
            s += 6;
            int x = eval_val(&s), y = eval_val(&s), c = eval_val(&s) & 7;
            vm_px(x, y, s_pal[c]);
            s_vm_used_gfx = true;
        } else if (strncasecmp(s, "RECT ", 5) == 0) {
            s += 5;
            int x = eval_val(&s), y = eval_val(&s), w = eval_val(&s), h = eval_val(&s), c = eval_val(&s) & 7;
            vm_rect(x, y, w, h, s_pal[c]);
            s_vm_used_gfx = true;
        } else if (strncasecmp(s, "LINE ", 5) == 0) {
            s += 5;
            int x0 = eval_val(&s), y0 = eval_val(&s), x1 = eval_val(&s), y1 = eval_val(&s), c = eval_val(&s) & 7;
            vm_line(x0, y0, x1, y1, s_pal[c]);
            s_vm_used_gfx = true;
        } else if (strncasecmp(s, "TEXT ", 5) == 0) {
            s += 5;
            int x = eval_val(&s), y = eval_val(&s);
            s = skip_ws(s);
            char buf[32] = "";
            if (*s == '"') {
                s++; int i = 0;
                while (*s && *s != '"' && i < 31) buf[i++] = *s++;
                if (*s == '"') s++;
                if (*skip_ws(s) == ',') s = skip_ws(s) + 1;
            } else {
                snprintf(buf, sizeof(buf), "%d", eval_val(&s));
            }
            int c = (*skip_ws(s)) ? (eval_val(&s) & 7) : 1;
            vm_text(x, y, buf, s_pal[c]);
            s_vm_used_gfx = true;
        } else if (strncasecmp(s, "BEEP ", 5) == 0) {
            s += 5;
            int f = eval_val(&s), d = eval_val(&s);
            vdisp_beep((uint16_t)f, (uint16_t)d);
        } else if (strncasecmp(s, "PIN ", 4) == 0) {
            s += 4;
            int pin = eval_val(&s), val = eval_val(&s);
            gpio_set_direction(pin, GPIO_MODE_OUTPUT);
            gpio_set_level(pin, val ? 1 : 0);
        }
    }
}

void vm_run_script(const char *src, vm_out_fn out) {
    s_pkg_running = false;
    vm_exec_internal(src, out, true);
}

bool vm_load_pkg(const char *filename, vm_out_fn out) {
    if (fs_read(filename, s_pkg_src, sizeof(s_pkg_src)) < 0) return false;
    snprintf(s_pkg_title, sizeof(s_pkg_title), "%.18s", filename);
    if (strncmp(s_pkg_src, "#NAME:", 6) == 0) {
        const char *ns = skip_ws(s_pkg_src + 6);
        int i = 0;
        while (ns[i] && ns[i] != '\n' && ns[i] != '\r' && i < 18) { s_pkg_title[i] = ns[i]; i++; }
        s_pkg_title[i] = '\0';
    }
    memset(s_vars, 0, sizeof(s_vars));
    s_vars['M' - 'A'] = 80;
    s_vars['N' - 'A'] = 56;
    s_pkg_running = true;
    s_pkg_last_ms = 0;
    vm_pkg_tick();
    if (out) out(s_pkg_title);
    return true;
}

const char *vm_pkg_name(void) { return s_pkg_title; }
bool vm_pkg_active(void) { return s_pkg_running; }
void vm_pkg_close(void) { s_pkg_running = false; }

void vm_pkg_click(int x, int y) {
    s_vars['M' - 'A'] = x;
    s_vars['N' - 'A'] = y;
    s_pkg_last_ms = 0;
}

void vm_pkg_key(uint8_t ch) {
    s_vars['K' - 'A'] = (int)ch;
    s_pkg_last_ms = 0;
}

bool vm_pkg_tick(void) {
    if (!s_pkg_running) return false;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_pkg_last_ms < 200) return false;
    s_pkg_last_ms = now;

    uint16_t mvs[6]; sensors_read_adc_mv(mvs);
    s_vars['A' - 'A'] = mvs[2]; // GPIO4 mV
    s_vars['T' - 'A'] = (int)(now / 1000ULL);
    vm_exec_internal(s_pkg_src, NULL, false);
    return true;
}
