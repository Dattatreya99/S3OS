#include "js.h"
#include "vm.h"
#include "gfx.h"
#include "font.h"
#include "fs.h"
#include "sensors.h"
#include "vdisp.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#define JS_MAX_VARS 48
#define JS_MAX_FUNCS 12
#define JS_SRC_MAX 4096

typedef struct {
    char name[16];
    int32_t val;
} js_var_t;

typedef struct {
    char name[16];
    const char *body;
    int body_len;
} js_func_t;

typedef struct {
    char src[JS_SRC_MAX];
    js_var_t vars[JS_MAX_VARS];
    int var_cnt;
    js_func_t funcs[JS_MAX_FUNCS];
    int func_cnt;
    int32_t arr[4][64];
    bool allow_hw;
    bool faulted;
    char fault_msg[32];
} js_sandbox_t;

static js_sandbox_t *s_sb = NULL;
static char s_title[24] = "JS App";
static bool s_active = false;
static uint64_t s_last_ms = 0;
static js_print_fn s_out = NULL;

#define s_src      (s_sb->src)
#define s_vars     (s_sb->vars)
#define s_var_cnt  (s_sb->var_cnt)
#define s_funcs    (s_sb->funcs)
#define s_func_cnt (s_sb->func_cnt)
#define s_arr      (s_sb->arr)

static void js_rect(int x, int y, int w, int h, uint16_t c);
static void js_text(int x, int y, const char *s, uint16_t col);

static void js_fault(const char *msg) {
    if (!s_sb || s_sb->faulted) return;
    s_sb->faulted = true;
    snprintf(s_sb->fault_msg, sizeof(s_sb->fault_msg), "%s", msg);
    js_rect(8, 34, VM_GFX_W - 16, 44, RGB565(120, 15, 15));
    js_text(16, 40, "SANDBOX FAULT:", COL_YELLOW);
    js_text(16, 54, s_sb->fault_msg, COL_WHITE);
    js_text(16, 66, "Halted safely.", COL_CYAN);
    vdisp_beep(180, 90);
}

static const uint16_t s_pal[8] = {
    COL_BLACK, COL_WHITE, COL_RED, COL_GREEN,
    COL_ACCENT, COL_CYAN, COL_YELLOW, RGB565(220, 70, 220)
};

static uint16_t js_col(int32_t c) {
    return (c >= 0 && c < 8) ? s_pal[c] : (uint16_t)c;
}

static void js_px(int x, int y, uint16_t c) {
    uint16_t *fb = vm_canvas();
    if (!fb || x < 0 || x >= VM_GFX_W || y < 0 || y >= VM_GFX_H) return;
    fb[y * VM_GFX_W + x] = c;
}

static void js_tri3d(float sx0, float sy0, float sx1, float sy1, float sx2, float sy2, uint16_t col) {
    int minx = (int)fminf(sx0, fminf(sx1, sx2)), maxx = (int)ceilf(fmaxf(sx0, fmaxf(sx1, sx2)));
    int miny = (int)fminf(sy0, fminf(sy1, sy2)), maxy = (int)ceilf(fmaxf(sy0, fmaxf(sy1, sy2)));
    if (minx < 0) minx = 0;
    if (maxx >= VM_GFX_W) maxx = VM_GFX_W - 1;
    if (miny < 0) miny = 0;
    if (maxy >= VM_GFX_H) maxy = VM_GFX_H - 1;
    float area = (sx1 - sx0) * (sy2 - sy0) - (sy1 - sy0) * (sx2 - sx0);
    if (area <= 0.5f) return; // backface cull
    float inv = 1.0f / area;
    for (int y = miny; y <= maxy; y++) {
        float fy = y + 0.5f;
        for (int x = minx; x <= maxx; x++) {
            float fx = x + 0.5f;
            float w0 = ((sx1 - fx) * (sy2 - fy) - (sy1 - fy) * (sx2 - fx)) * inv;
            float w1 = ((sx2 - fx) * (sy0 - fy) - (sy2 - fy) * (sx0 - fx)) * inv;
            if (w0 >= 0.0f && w1 >= 0.0f && (w0 + w1) <= 1.0f) js_px(x, y, col);
        }
    }
}

static void js_box3d(float cx, float cy, float cz, float sz, float ry_deg, uint16_t base_col) {
    static const float v[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    static const uint8_t f[12][3] = {{0,2,1},{0,3,2},{4,5,6},{4,6,7},{0,1,5},{0,5,4},{2,3,7},{2,7,6},{1,2,6},{1,6,5},{3,0,4},{3,4,7}};
    float ry = ry_deg * 0.01745329f, c = cosf(ry), s = sinf(ry);
    float px[8], py[8];
    for (int i = 0; i < 8; i++) {
        float lx = v[i][0] * sz, ly = v[i][1] * sz, lz = v[i][2] * sz;
        float wx = cx + lx * c + lz * s, wy = cy + ly, wz = cz - lx * s + lz * c + 3.8f;
        if (wz < 0.5f) wz = 0.5f;
        px[i] = VM_GFX_W * 0.5f + (wx / wz) * 90.0f;
        py[i] = VM_GFX_H * 0.5f - (wy / wz) * 90.0f;
    }
    uint8_t br = ((base_col >> 11) & 0x1F) * 8, bg = ((base_col >> 5) & 0x3F) * 4, bb = (base_col & 0x1F) * 8;
    for (int i = 0; i < 12; i++) {
        float sh = 0.55f + 0.45f * ((i / 2) % 3 == 0 ? 1.0f : ((i / 2) % 3 == 1 ? 0.7f : 0.45f));
        js_tri3d(px[f[i][0]], py[f[i][0]], px[f[i][1]], py[f[i][1]], px[f[i][2]], py[f[i][2]],
                 RGB565((uint8_t)(br * sh), (uint8_t)(bg * sh), (uint8_t)(bb * sh)));
    }
}

static void js_rect(int x, int y, int w, int h, uint16_t c) {
    for (int py = y; py < y + h; py++)
        for (int px = x; px < x + w; px++) js_px(px, py, c);
}

static void js_circle(int cx, int cy, int r, uint16_t c) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) js_px(cx + dx, cy + dy, c);
}

static void js_line(int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        js_px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void js_text(int x, int y, const char *s, uint16_t col) {
    while (*s) {
        const uint8_t *g = font_get_glyph(*s++);
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++)
                if (g[c] & (1 << r)) js_px(x + c, y + r, col);
        x += 6;
    }
}

static js_var_t *find_var(const char *name, bool create) {
    for (int i = 0; i < s_var_cnt; i++) {
        if (strcmp(s_vars[i].name, name) == 0) return &s_vars[i];
    }
    if (create && s_var_cnt < JS_MAX_VARS) {
        snprintf(s_vars[s_var_cnt].name, 16, "%s", name);
        s_vars[s_var_cnt].val = 0;
        return &s_vars[s_var_cnt++];
    }
    return NULL;
}

static const char *skip_ws(const char *p, const char *end) {
    while (p < end) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ';') { p++; continue; }
        if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            while (p < end && *p != '\n') p++;
            continue;
        }
        break;
    }
    return p;
}

static int32_t eval_expr(const char **pp, const char *end);

static int32_t eval_primary(const char **pp, const char *end) {
    const char *p = skip_ws(*pp, end);
    if (p >= end) { *pp = p; return 0; }
    if (*p == '-') { p++; int32_t v = -eval_primary(&p, end); *pp = p; return v; }
    if (*p == '(') {
        p++;
        int32_t v = eval_expr(&p, end);
        p = skip_ws(p, end);
        if (p < end && *p == ')') p++;
        *pp = p;
        return v;
    }
    if (isdigit((unsigned char)*p)) {
        int32_t v = (int32_t)strtol(p, (char **)&p, 0);
        *pp = p;
        return v;
    }
    if (isalpha((unsigned char)*p) || *p == '_') {
        char id[20]; int il = 0;
        while (p < end && (isalnum((unsigned char)*p) || *p == '_') && il < 19) id[il++] = *p++;
        id[il] = '\0';
        p = skip_ws(p, end);
        if (p < end && *p == '(') {
            p++;
            int32_t args[6] = {0}; int argc = 0;
            char str_arg[48] = "";
            while (p < end && *p != ')') {
                p = skip_ws(p, end);
                if (*p == '"' || *p == '\'') {
                    char q = *p++; int si = 0;
                    while (p < end && *p != q && si < 47) str_arg[si++] = *p++;
                    str_arg[si] = '\0';
                    if (p < end && *p == q) p++;
                    args[argc++] = 0;
                } else {
                    args[argc++] = eval_expr(&p, end);
                }
                p = skip_ws(p, end);
                if (p < end && *p == ',') p++;
                if (argc >= 6) break;
            }
            if (p < end && *p == ')') p++;
            *pp = p;

            if (strcmp(id, "cls") == 0) js_rect(0, 0, VM_GFX_W, VM_GFX_H, js_col(args[0]));
            else if (strcmp(id, "rect") == 0) js_rect(args[0], args[1], args[2], args[3], js_col(args[4]));
            else if (strcmp(id, "circle") == 0) js_circle(args[0], args[1], args[2], js_col(args[3]));
            else if (strcmp(id, "line") == 0) js_line(args[0], args[1], args[2], args[3], js_col(args[4]));
            else if (strcmp(id, "pixel") == 0) js_px(args[0], args[1], js_col(args[2]));
            else if (strcmp(id, "box3d") == 0) js_box3d(args[0] * 0.1f, args[1] * 0.1f, args[2] * 0.1f, args[3] * 0.1f, (float)args[4], js_col(args[5]));
            else if (strcmp(id, "text") == 0) {
                char buf[48];
                if (str_arg[0]) snprintf(buf, sizeof(buf), "%s", str_arg);
                else snprintf(buf, sizeof(buf), "%ld", (long)args[2]);
                js_text(args[0], args[1], buf, js_col(args[3]));
            }
            else if (strcmp(id, "sin") == 0) return (int32_t)(sinf(args[0] * 0.01745329f) * 100.0f);
            else if (strcmp(id, "cos") == 0) return (int32_t)(cosf(args[0] * 0.01745329f) * 100.0f);
            else if (strcmp(id, "rand") == 0) return args[0] > 0 ? (rand() % args[0]) : 0;
            else if (strcmp(id, "abs") == 0) return args[0] < 0 ? -args[0] : args[0];
            else if (strcmp(id, "arr") == 0) {
                if (args[0] < 0 || args[0] >= 4 || args[1] < 0 || args[1] >= 64) { js_fault("OOB arr read"); return 0; }
                return s_arr[args[0]][args[1]];
            }
            else if (strcmp(id, "aset") == 0) {
                if (args[0] < 0 || args[0] >= 4 || args[1] < 0 || args[1] >= 64) { js_fault("OOB arr write"); return 0; }
                s_arr[args[0]][args[1]] = args[2]; return args[2];
            }
            else if (strcmp(id, "millis") == 0) return (int32_t)(esp_timer_get_time() / 1000ULL);
            else if (strcmp(id, "adc") == 0) { uint16_t m[6]; sensors_read_adc_mv(m); return m[2]; }
            else if (strcmp(id, "beep") == 0) vdisp_beep((uint16_t)args[0], (uint16_t)args[1]);
            else if (strcmp(id, "pin") == 0) {
                if (!s_sb->allow_hw) { js_fault("PERM: pin denied"); return 0; }
                gpio_set_direction(args[0], GPIO_MODE_OUTPUT); gpio_set_level(args[0], args[1] ? 1 : 0);
            }
            else if (strcmp(id, "print") == 0 && s_out) {
                char buf[48];
                if (str_arg[0]) snprintf(buf, sizeof(buf), "%s", str_arg);
                else snprintf(buf, sizeof(buf), "%ld", (long)args[0]);
                s_out(buf);
            }
            return 0;
        }
        *pp = p;
        js_var_t *v = find_var(id, false);
        return v ? v->val : 0;
    }
    *pp = p;
    return 0;
}

static int32_t eval_mul(const char **pp, const char *end) {
    int32_t v = eval_primary(pp, end);
    while (1) {
        const char *p = skip_ws(*pp, end);
        if (p >= end) break;
        if (*p == '*') { p++; v *= eval_primary(&p, end); *pp = p; }
        else if (*p == '/') { p++; int32_t d = eval_primary(&p, end); v = d ? (v / d) : 0; *pp = p; }
        else if (*p == '%') { p++; int32_t d = eval_primary(&p, end); v = d ? (v % d) : 0; *pp = p; }
        else break;
    }
    return v;
}

static int32_t eval_add(const char **pp, const char *end) {
    int32_t v = eval_mul(pp, end);
    while (1) {
        const char *p = skip_ws(*pp, end);
        if (p >= end) break;
        if (*p == '+' && p + 1 < end && p[1] != '+') { p++; v += eval_mul(&p, end); *pp = p; }
        else if (*p == '-' && p + 1 < end && p[1] != '-') { p++; v -= eval_mul(&p, end); *pp = p; }
        else break;
    }
    return v;
}

static int32_t eval_expr(const char **pp, const char *end) {
    int32_t v = eval_add(pp, end);
    const char *p = skip_ws(*pp, end);
    if (p + 1 < end && p[0] == '=' && p[1] == '=') { p += 2; v = (v == eval_add(&p, end)); *pp = p; }
    else if (p + 1 < end && p[0] == '!' && p[1] == '=') { p += 2; v = (v != eval_add(&p, end)); *pp = p; }
    else if (p + 1 < end && p[0] == '<' && p[1] == '=') { p += 2; v = (v <= eval_add(&p, end)); *pp = p; }
    else if (p + 1 < end && p[0] == '>' && p[1] == '=') { p += 2; v = (v >= eval_add(&p, end)); *pp = p; }
    else if (p < end && *p == '<') { p++; v = (v < eval_add(&p, end)); *pp = p; }
    else if (p < end && *p == '>') { p++; v = (v > eval_add(&p, end)); *pp = p; }
    return v;
}

static const char *find_matching_brace(const char *p, const char *end) {
    int depth = 1;
    while (p < end && depth > 0) {
        if (*p == '{') depth++;
        else if (*p == '}') depth--;
        p++;
    }
    return p;
}

static void exec_block(const char *p, const char *end, int *steps) {
    while (p < end && s_sb && !s_sb->faulted) {
        if ((*steps)++ >= 2500) { js_fault("CPU step limit"); break; }
        p = skip_ws(p, end);
        if (p >= end) break;

        if (*p == '{') {
            const char *b_end = find_matching_brace(p + 1, end);
            exec_block(p + 1, b_end - 1, steps);
            p = b_end;
            continue;
        }
        if (strncmp(p, "function ", 9) == 0) {
            p += 9;
            char fn[16]; int fi = 0;
            while (p < end && (isalnum((unsigned char)*p) || *p == '_') && fi < 15) fn[fi++] = *p++;
            fn[fi] = '\0';
            while (p < end && *p != '{') p++;
            if (p < end && *p == '{') {
                const char *b_start = p + 1;
                const char *b_end = find_matching_brace(b_start, end);
                if (s_func_cnt < JS_MAX_FUNCS) {
                    snprintf(s_funcs[s_func_cnt].name, 16, "%s", fn);
                    s_funcs[s_func_cnt].body = b_start;
                    s_funcs[s_func_cnt].body_len = (int)(b_end - b_start - 1);
                    s_func_cnt++;
                }
                p = b_end;
            }
            continue;
        }
        if (strncmp(p, "if", 2) == 0 && !isalnum((unsigned char)p[2])) {
            p = skip_ws(p + 2, end);
            if (p < end && *p == '(') p++;
            int32_t cond = eval_expr(&p, end);
            p = skip_ws(p, end);
            if (p < end && *p == ')') p++;
            p = skip_ws(p, end);
            if (p < end && *p == '{') {
                const char *b_start = p + 1;
                const char *b_end = find_matching_brace(b_start, end);
                if (cond) exec_block(b_start, b_end - 1, steps);
                p = skip_ws(b_end, end);
                if (p + 4 < end && strncmp(p, "else", 4) == 0 && !isalnum((unsigned char)p[4])) {
                    p = skip_ws(p + 4, end);
                    if (p < end && *p == '{') {
                        const char *eb_end = find_matching_brace(p + 1, end);
                        if (!cond) exec_block(p + 1, eb_end - 1, steps);
                        p = eb_end;
                    }
                }
            }
            continue;
        }
        if (strncmp(p, "for", 3) == 0 && !isalnum((unsigned char)p[3])) {
            p = skip_ws(p + 3, end);
            if (p < end && *p == '(') p++;
            const char *semi1 = memchr(p, ';', (size_t)(end - p));
            if (!semi1) break;
            exec_block(p, semi1, steps);
            const char *cond_s = semi1 + 1;
            const char *semi2 = memchr(cond_s, ';', (size_t)(end - cond_s));
            if (!semi2) break;
            const char *inc_s = semi2 + 1;
            const char *rp = memchr(inc_s, ')', (size_t)(end - inc_s));
            if (!rp) break;
            p = skip_ws(rp + 1, end);
            if (p < end && *p == '{') {
                const char *b_start = p + 1;
                const char *b_end = find_matching_brace(b_start, end);
                int guard = 0;
                while (guard++ < 120 && *steps < 600) {
                    const char *cp = cond_s;
                    if (!eval_expr(&cp, semi2)) break;
                    exec_block(b_start, b_end - 1, steps);
                    exec_block(inc_s, rp, steps);
                }
                p = b_end;
            }
            continue;
        }
        if (strncmp(p, "let ", 4) == 0 || strncmp(p, "var ", 4) == 0) p += 4;
        p = skip_ws(p, end);
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char *save = p;
            char id[20]; int il = 0;
            while (p < end && (isalnum((unsigned char)*p) || *p == '_') && il < 19) id[il++] = *p++;
            id[il] = '\0';
            p = skip_ws(p, end);
            if (p + 1 < end && p[0] == '+' && p[1] == '+') {
                js_var_t *v = find_var(id, true); if (v) v->val++;
                p += 2; continue;
            }
            if (p < end && *p == '=') {
                p++;
                int32_t val = eval_expr(&p, end);
                js_var_t *v = find_var(id, true);
                if (v) v->val = val;
                continue;
            }
            p = save;
        }
        eval_expr(&p, end);
    }
}

static bool call_func(const char *name) {
    for (int i = 0; i < s_func_cnt; i++) {
        if (strcmp(s_funcs[i].name, name) == 0) {
            int steps = 0;
            exec_block(s_funcs[i].body, s_funcs[i].body + s_funcs[i].body_len, &steps);
            return true;
        }
    }
    return false;
}

bool js_load_file(const char *filename, js_print_fn out) {
    if (!s_sb) s_sb = heap_caps_malloc(sizeof(js_sandbox_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_sb) s_sb = malloc(sizeof(js_sandbox_t));
    if (!s_sb) return false;
    memset(s_sb, 0, sizeof(js_sandbox_t));
    if (fs_read(filename, s_src, JS_SRC_MAX) < 0) { free(s_sb); s_sb = NULL; return false; }
    s_out = out;
    s_sb->allow_hw = (strstr(s_src, "//PERM:HW") != NULL);
    snprintf(s_title, sizeof(s_title), "%.18s", filename);
    if (strncmp(s_src, "//NAME:", 7) == 0) {
        const char *ns = s_src + 7;
        while (*ns == ' ') ns++;
        int i = 0;
        while (ns[i] && ns[i] != '\n' && ns[i] != '\r' && i < 18) { s_title[i] = ns[i]; i++; }
        s_title[i] = '\0';
    }
    find_var("mx", true)->val = 80;
    find_var("my", true)->val = 56;
    find_var("key", true)->val = 0;
    find_var("t", true)->val = 0;

    int steps = 0;
    exec_block(s_src, s_src + strlen(s_src), &steps);
    call_func("init");
    call_func("draw");
    s_active = true;
    s_last_ms = 0;
    return true;
}

bool js_active(void) { return s_active; }
void js_close(void) {
    s_active = false;
    if (s_sb) { free(s_sb); s_sb = NULL; }
}
const char *js_app_name(void) { return s_title; }

bool js_tick(void) {
    if (!s_active || !s_sb || s_sb->faulted) return false;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_last_ms < 33) return false; // ~30 FPS animation tick
    s_last_ms = now;
    js_var_t *tv = find_var("t", true);
    if (tv) tv->val++;
    return call_func("draw");
}

void js_click(int x, int y) {
    if (!s_sb || s_sb->faulted) return;
    find_var("mx", true)->val = x;
    find_var("my", true)->val = y;
    call_func("onClick");
}

void js_key(uint8_t ch) {
    if (!s_sb || s_sb->faulted) return;
    find_var("key", true)->val = ch;
    call_func("onKey");
}
