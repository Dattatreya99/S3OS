#include "arcade.h"
#include "gfx.h"
#include "theme.h"
#include "fs.h"
#include "js.h"
#include "vm.h"
#include "vdisp.h"
#include "esp_attr.h"
#include <stdio.h>
#include <string.h>

static const char *s_flappy_js =
"//NAME:Flappy Bird\n"
"function init() {\n"
"  by = 50; bv = 0; px = 155; gap = 36; sc = 0; best = 0; dead = 0;\n"
"}\n"
"function flap() {\n"
"  if (dead == 1) { init(); } else { bv = -4; beep(700, 20); }\n"
"}\n"
"function onKey() { flap(); }\n"
"function onClick() { flap(); }\n"
"function draw() {\n"
"  cls(0);\n"
"  if (dead == 0) {\n"
"    if (t % 2 == 0) { bv = bv + 1; }\n"
"    if (bv > 4) { bv = 4; }\n"
"    by = by + bv;\n"
"    px = px - 2;\n"
"    if (px < -14) {\n"
"      px = 160; gap = 18 + rand(52); sc = sc + 1;\n"
"      if (sc > best) { best = sc; }\n"
"      beep(920, 25);\n"
"    }\n"
"    if (by < 2) { by = 2; }\n"
"    if (by > 104) { dead = 1; beep(150, 120); }\n"
"    if (px < 38) {\n"
"      if (px + 14 > 28) {\n"
"        if (by < gap) { dead = 1; beep(150, 120); }\n"
"        if (by + 8 > gap + 34) { dead = 1; beep(150, 120); }\n"
"      }\n"
"    }\n"
"  }\n"
"  rect(px, 0, 14, gap, 3);\n"
"  rect(px, gap + 34, 14, 112 - gap - 34, 3);\n"
"  rect(28, by, 10, 8, 6);\n"
"  rect(35, by + 2, 2, 2, 2);\n"
"  text(4, 4, \"SCR:\", 1);\n"
"  text(30, 4, sc, 6);\n"
"  if (dead == 1) {\n"
"    rect(34, 42, 92, 26, 2);\n"
"    text(46, 46, \"GAME OVER\", 1);\n"
"    text(40, 56, \"CLICK/KEY\", 6);\n"
"  }\n"
"}\n";

static const char *s_breakout_js =
"//NAME:Breakout\n"
"function init() {\n"
"  pad = 64; bx = 80; by = 78; dx = 2; dy = -2; sc = 0; lives = 3; dead = 0;\n"
"  for (i = 0; i < 24; i = i + 1) { aset(0, i, 1); }\n"
"}\n"
"function onKey() {\n"
"  if (dead == 1) { init(); }\n"
"  if (key == 19) { pad = pad - 12; }\n"
"  if (key == 97) { pad = pad - 12; }\n"
"  if (key == 20) { pad = pad + 12; }\n"
"  if (key == 100) { pad = pad + 12; }\n"
"  if (pad < 2) { pad = 2; }\n"
"  if (pad > 128) { pad = 128; }\n"
"}\n"
"function onClick() {\n"
"  if (dead == 1) { init(); } else { pad = mx - 15; }\n"
"  if (pad < 2) { pad = 2; }\n"
"  if (pad > 128) { pad = 128; }\n"
"}\n"
"function draw() {\n"
"  cls(0);\n"
"  if (dead == 0) {\n"
"    bx = bx + dx; by = by + dy;\n"
"    if (bx < 2) { dx = 2; beep(400, 12); }\n"
"    if (bx > 154) { dx = -2; beep(400, 12); }\n"
"    if (by < 12) { dy = 2; beep(400, 12); }\n"
"    if (by > 98) {\n"
"      if (bx + 4 >= pad) {\n"
"        if (bx <= pad + 30) { dy = -2; beep(620, 15); }\n"
"      }\n"
"    }\n"
"    if (by > 110) {\n"
"      lives = lives - 1; bx = 80; by = 78; dy = -2; beep(180, 80);\n"
"      if (lives <= 0) { dead = 1; }\n"
"    }\n"
"    for (i = 0; i < 24; i = i + 1) {\n"
"      if (arr(0, i) == 1) {\n"
"        rx = 4 + (i % 8) * 19; ry = 16 + (i / 8) * 10;\n"
"        if (bx + 4 > rx) { if (bx < rx + 17) {\n"
"          if (by + 4 > ry) { if (by < ry + 8) {\n"
"            aset(0, i, 0); dy = -dy; sc = sc + 10; beep(840, 18);\n"
"          } }\n"
"        } }\n"
"      }\n"
"    }\n"
"  }\n"
"  for (i = 0; i < 24; i = i + 1) {\n"
"    if (arr(0, i) == 1) {\n"
"      rx = 4 + (i % 8) * 19; ry = 16 + (i / 8) * 10;\n"
"      c = 2 + (i / 8) * 2;\n"
"      rect(rx, ry, 17, 7, c);\n"
"    }\n"
"  }\n"
"  rect(pad, 102, 30, 5, 5);\n"
"  rect(bx, by, 4, 4, 1);\n"
"  text(4, 2, \"SC:\", 1); text(24, 2, sc, 6);\n"
"  text(105, 2, \"HP:\", 1); text(125, 2, lives, 3);\n"
"  if (dead == 1) { rect(36, 48, 88, 20, 2); text(48, 54, \"GAME OVER\", 1); }\n"
"}\n";

static const char *s_invaders_js =
"//NAME:Space Inv\n"
"function init() {\n"
"  sx = 74; bx = 0; by = -10; ax = 12; ay = 16; adx = 1; sc = 0; dead = 0;\n"
"  for (i = 0; i < 18; i = i + 1) { aset(0, i, 1); }\n"
"}\n"
"function shoot() {\n"
"  if (dead == 1) { init(); }\n"
"  if (by < 0) { bx = sx + 5; by = 92; beep(780, 15); }\n"
"}\n"
"function onKey() {\n"
"  if (key == 19) { sx = sx - 8; }\n"
"  if (key == 97) { sx = sx - 8; }\n"
"  if (key == 20) { sx = sx + 8; }\n"
"  if (key == 100) { sx = sx + 8; }\n"
"  if (key == 32) { shoot(); }\n"
"  if (key == 17) { shoot(); }\n"
"  if (sx < 4) { sx = 4; }\n"
"  if (sx > 144) { sx = 144; }\n"
"}\n"
"function onClick() { sx = mx - 6; shoot(); }\n"
"function draw() {\n"
"  cls(0);\n"
"  if (dead == 0) {\n"
"    if (by >= 0) { by = by - 5; }\n"
"    if (t % 4 == 0) {\n"
"      ax = ax + adx * 3;\n"
"      if (ax > 36) { adx = -1; ay = ay + 4; }\n"
"      if (ax < 4) { adx = 1; ay = ay + 4; }\n"
"    }\n"
"    for (i = 0; i < 18; i = i + 1) {\n"
"      if (arr(0, i) == 1) {\n"
"        ex = ax + (i % 6) * 20; ey = ay + (i / 6) * 12;\n"
"        if (ey > 90) { dead = 1; beep(120, 150); }\n"
"        if (by >= 0) {\n"
"          if (bx + 2 > ex) { if (bx < ex + 12) {\n"
"            if (by + 5 > ey) { if (by < ey + 8) {\n"
"              aset(0, i, 0); by = -10; sc = sc + 20; beep(950, 20);\n"
"            } }\n"
"          } }\n"
"        }\n"
"      }\n"
"    }\n"
"  }\n"
"  for (i = 0; i < 18; i = i + 1) {\n"
"    if (arr(0, i) == 1) {\n"
"      ex = ax + (i % 6) * 20; ey = ay + (i / 6) * 12;\n"
"      rect(ex, ey, 12, 8, 3 + (i / 6) * 2);\n"
"      rect(ex + 2, ey + 2, 2, 2, 0); rect(ex + 8, ey + 2, 2, 2, 0);\n"
"    }\n"
"  }\n"
"  if (by >= 0) { rect(bx, by, 2, 6, 6); }\n"
"  rect(sx, 98, 12, 6, 5); rect(sx + 5, 95, 2, 3, 1);\n"
"  text(4, 2, \"SCORE:\", 1); text(44, 2, sc, 6);\n"
"  if (dead == 1) { rect(36, 46, 88, 20, 2); text(48, 52, \"INVADED!\", 1); }\n"
"}\n";

static const char *s_demo3d_js =
"//NAME:3D Cubes JS\n"
"function init() { a = 0; }\n"
"function onKey() { a = a + 20; }\n"
"function onClick() { a = a + 30; beep(600, 20); }\n"
"function draw() {\n"
"  cls(0);\n"
"  a = a + 4;\n"
"  x1 = cos(a) * 12 / 100; z1 = sin(a) * 12 / 100;\n"
"  box3d(0, 0, 0, 6, a, 5);\n"
"  box3d(x1, 4, z1, 3, a * 2, 6);\n"
"  text(4, 2, \"3D JS ENGINE\", 1);\n"
"}\n";

static const char *s_dodge_js =
"//NAME:Meteor Dodge\n"
"function init() {\n"
"  px = 74; sc = 0; dead = 0;\n"
"  for (i = 0; i < 6; i = i + 1) {\n"
"    aset(0, i, 8 + rand(140)); aset(1, i, -rand(80));\n"
"  }\n"
"}\n"
"function onKey() {\n"
"  if (dead == 1) { init(); }\n"
"  if (key == 19) { px = px - 10; }\n"
"  if (key == 97) { px = px - 10; }\n"
"  if (key == 20) { px = px + 10; }\n"
"  if (key == 100) { px = px + 10; }\n"
"  if (px < 4) { px = 4; }\n"
"  if (px > 144) { px = 144; }\n"
"}\n"
"function onClick() { if (dead == 1) { init(); } else { px = mx - 6; } }\n"
"function draw() {\n"
"  cls(0);\n"
"  if (dead == 0) {\n"
"    sc = sc + 1;\n"
"    for (i = 0; i < 6; i = i + 1) {\n"
"      mx2 = arr(0, i); my2 = arr(1, i) + 3;\n"
"      if (my2 > 112) { my2 = -10; mx2 = 6 + rand(144); }\n"
"      aset(0, i, mx2); aset(1, i, my2);\n"
"      if (my2 + 8 > 96) { if (my2 < 104) {\n"
"        if (mx2 + 8 > px) { if (mx2 < px + 12) { dead = 1; beep(140, 120); } }\n"
"      } }\n"
"    }\n"
"  }\n"
"  for (i = 0; i < 6; i = i + 1) {\n"
"    circle(arr(0, i) + 4, arr(1, i) + 4, 4, 2);\n"
"  }\n"
"  rect(px, 96, 12, 8, 5);\n"
"  text(4, 2, \"DIST:\", 1); text(38, 2, sc, 6);\n"
"  if (dead == 1) { rect(36, 46, 88, 20, 2); text(46, 52, \"CRASHED!\", 1); }\n"
"}\n";

EXT_RAM_BSS_ATTR static char s_js_games[12][FS_NAME_LEN];
EXT_RAM_BSS_ATTR static char s_js_titles[12][20];
static int  s_js_cnt = 0;
static int  s_sel = 0;

static void seed_if_missing(const char *name, const char *code) {
    char tmp[8];
    if (fs_read(name, tmp, sizeof(tmp)) < 0) {
        fs_write(name, code, strlen(code));
    }
}

static void refresh_games(void) {
    fs_entry_t entries[FS_MAX_FILES];
    int n = fs_list(entries, FS_MAX_FILES);
    s_js_cnt = 0;
    for (int i = 0; i < n && s_js_cnt < 12; i++) {
        size_t len = strlen(entries[i].name);
        if (len > 3 && strcmp(entries[i].name + len - 3, ".js") == 0) {
            snprintf(s_js_games[s_js_cnt], FS_NAME_LEN, "%.*s", FS_NAME_LEN - 1, entries[i].name);
            char hdr[48] = {0};
            snprintf(s_js_titles[s_js_cnt], 20, "%.19s", entries[i].name);
            if (fs_read(entries[i].name, hdr, sizeof(hdr) - 1) > 0 && strncmp(hdr, "//NAME:", 7) == 0) {
                char *nl = strpbrk(hdr + 7, "\r\n");
                if (nl) *nl = '\0';
                const char *nm = hdr + 7;
                while (*nm == ' ') nm++;
                snprintf(s_js_titles[s_js_cnt], 20, "%.19s", nm);
            }
            s_js_cnt++;
        }
    }
    if (s_sel >= s_js_cnt) s_sel = 0;
}

void arcade_init(void) {
    seed_if_missing("flappy.js", s_flappy_js);
    seed_if_missing("breakout.js", s_breakout_js);
    seed_if_missing("invaders.js", s_invaders_js);
    seed_if_missing("dodge.js", s_dodge_js);
    seed_if_missing("demo3d.js", s_demo3d_js);
    refresh_games();
}

void arcade_draw(int cx, int cy, int cw, int ch) {
    const theme_t *th = theme_get();
    gfx_text(cx + 4, cy + 4, "S3OS JS Game Engine", COL_CYAN, 0, true);
    gfx_text(cx + 4, cy + 14, "Runtime /fs/*.js Carts", th->text_dim, 0, true);

    gfx_fill_rect(cx + cw - 42, cy + 3, 38, 12, th->accent_dark);
    gfx_text(cx + cw - 39, cy + 5, "Scan", COL_WHITE, 0, true);

    int y0 = cy + 26;
    int max_vis = (ch - 42) / 16;
    if (max_vis > s_js_cnt) max_vis = s_js_cnt;

    for (int i = 0; i < max_vis; i++) {
        int ry = y0 + i * 16;
        bool sel = (i == s_sel);
        gfx_fill_rect(cx + 4, ry, cw - 8, 14, sel ? th->accent : th->taskbar);
        gfx_draw_rect(cx + 4, ry, cw - 8, 14, sel ? COL_YELLOW : th->win_border);
        gfx_text(cx + 8, ry + 3, s_js_titles[i], COL_WHITE, 0, true);
        gfx_fill_rect(cx + cw - 38, ry + 1, 30, 12, COL_GREEN);
        gfx_text(cx + cw - 34, ry + 3, "PLAY", COL_BLACK, 0, true);
    }

    if (s_js_cnt == 0) {
        gfx_text(cx + 8, y0 + 8, "No .js games in /fs", COL_RED, 0, true);
    }
    gfx_text(cx + 4, cy + ch - 12, "Upload .js via Web/Term", th->text_dim, 0, true);
}

bool arcade_click(int cx, int cy, int cw, int ch, int mx, int my) {
    if (mx >= cx + cw - 42 && my >= cy + 3 && my < cy + 16) {
        refresh_games();
        vdisp_beep(660, 25);
        return false;
    }
    int y0 = cy + 26;
    int idx = (my - y0) / 16;
    if (my >= y0 && idx >= 0 && idx < s_js_cnt) {
        s_sel = idx;
        vm_pkg_close();
        if (js_load_file(s_js_games[idx], NULL)) {
            vdisp_beep(880, 35);
            return true; // signal WM to open APP_VMGFX
        }
    }
    return false;
}

bool arcade_key(uint8_t ch) {
    if (s_js_cnt == 0) return false;
    if (ch == 0x11 || ch == 'w') { s_sel = (s_sel > 0) ? s_sel - 1 : s_js_cnt - 1; return true; }
    if (ch == 0x12 || ch == 's') { s_sel = (s_sel + 1) % s_js_cnt; return true; }
    return false;
}
