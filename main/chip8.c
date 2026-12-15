#include "chip8.h"
#include "gfx.h"
#include "theme.h"
#include "fs.h"
#include "vdisp.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    uint8_t  mem[4096];
    uint8_t  V[16];
    uint16_t I, PC, stack[16];
    uint8_t  SP, delay_t, sound_t;
    uint8_t  gfx[64 * 32];
    uint8_t  keys[16];
    uint64_t key_release_ms[16];
} chip8_vm_t;

static chip8_vm_t *s_vm = NULL;
static char s_roms[8][FS_NAME_LEN];
static int  s_rom_cnt = 0, s_rom_idx = 0;
static bool s_running = false;
static uint64_t s_last_ms = 0, s_timer_ms = 0;

static const uint8_t s_font[80] = {
    0xF0,0x90,0x90,0x90,0xF0, 0x20,0x60,0x20,0x20,0x70, 0xF0,0x10,0xF0,0x80,0xF0, 0xF0,0x10,0xF0,0x10,0xF0,
    0x90,0x90,0xF0,0x10,0x10, 0xF0,0x80,0xF0,0x10,0xF0, 0xF0,0x80,0xF0,0x90,0xF0, 0xF0,0x10,0x20,0x40,0x40,
    0xF0,0x90,0xF0,0x90,0xF0, 0xF0,0x90,0xF0,0x10,0xF0, 0xF0,0x90,0xF0,0x90,0x90, 0xE0,0x90,0xE0,0x90,0xE0,
    0xF0,0x80,0x80,0x80,0xF0, 0xE0,0x90,0x90,0x90,0xE0, 0xF0,0x80,0xF0,0x80,0xF0, 0xF0,0x80,0xF0,0x80,0x80
};

// Classic Maze (random diagonal lines) & Bounce Ball CHIP-8 ROMs
static const uint8_t s_rom_maze[] = {
    0xA2,0x1E,0xC2,0x01,0x32,0x01,0xA2,0x1A,0xD0,0x14,0x70,0x04,0x30,0x40,0x12,0x00,
    0x60,0x00,0x71,0x04,0x31,0x20,0x12,0x00,0x12,0x18,0x80,0x40,0x20,0x10,0x20,0x40,0x80,0x10
};

static const uint8_t s_rom_bounce[] = {
    // Draws a bouncing 4x4 ball + player paddle controlled by keys 4/6 (A/D)
    0x60,0x1E, 0x61,0x0F, 0x62,0x01, 0x63,0x01, 0x64,0x1C, // V0=x, V1=y, V2=dx, V3=dy, V4=padX
    0x00,0xE0, // 0x20A: CLS
    0xA2,0x4A, 0xD0,0x14, // draw ball (4px) at V0,V1
    0xA2,0x4E, 0x65,0x1E, 0xD4,0x51, // draw paddle at V4, 30
    0x66,0x04, 0xE6,0x9E, 0x74,0xFE, // if key 4: padX -= 2
    0x66,0x06, 0xE6,0x9E, 0x74,0x02, // if key 6: padX += 2
    0x80,0x24, 0x81,0x34, // V0+=dx, V1+=dy
    0x40,0x3B, 0x62,0xFF, 0x40,0x01, 0x62,0x01, // bounce X
    0x41,0x1C, 0x63,0xFF, 0x41,0x01, 0x63,0x01, // bounce Y
    0x67,0x02, 0xF7,0x15, // DT=2
    0xF7,0x07, 0x37,0x00, 0x12,0x38, // wait DT
    0x12,0x0A, // loop
    0xF0,0x90,0x90,0xF0, // 0x24A: 4x4 ball sprite
    0xFF,0x00 // 0x24E: 8x1 paddle sprite
};

static void seed_ch8(const char *name, const uint8_t *data, size_t len) {
    char p[36]; snprintf(p, sizeof(p), "/fs/%s", name);
    FILE *chk = fopen(p, "rb");
    if (chk) { fclose(chk); return; }
    FILE *f = fopen(p, "wb");
    if (f) { fwrite(data, 1, len, f); fclose(f); }
}

static void scan_ch8(void) {
    fs_entry_t entries[FS_MAX_FILES];
    int n = fs_list(entries, FS_MAX_FILES);
    s_rom_cnt = 0;
    for (int i = 0; i < n && s_rom_cnt < 8; i++) {
        size_t l = strlen(entries[i].name);
        if (l > 4 && strcasecmp(entries[i].name + l - 4, ".ch8") == 0) {
            snprintf(s_roms[s_rom_cnt++], FS_NAME_LEN, "%.*s", FS_NAME_LEN - 1, entries[i].name);
        }
    }
}

static bool load_rom(int idx) {
    if (idx < 0 || idx >= s_rom_cnt) return false;
    if (!s_vm) s_vm = heap_caps_malloc(sizeof(chip8_vm_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_vm) s_vm = malloc(sizeof(chip8_vm_t));
    if (!s_vm) return false;
    memset(s_vm, 0, sizeof(chip8_vm_t));
    memcpy(s_vm->mem, s_font, sizeof(s_font));
    s_vm->PC = 0x200;

    char p[36]; snprintf(p, sizeof(p), "/fs/%s", s_roms[idx]);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    fread(s_vm->mem + 0x200, 1, 4096 - 0x200, f);
    fclose(f);
    s_rom_idx = idx;
    s_running = true;
    return true;
}

static void step_cpu(void) {
    if (!s_vm || s_vm->PC >= 4094) return;
    uint16_t op = (uint16_t)((s_vm->mem[s_vm->PC] << 8) | s_vm->mem[s_vm->PC + 1]);
    s_vm->PC += 2;
    uint16_t nnn = op & 0x0FFF;
    uint8_t  x = (op >> 8) & 0xF, y = (op >> 4) & 0xF, n = op & 0xF, kk = op & 0xFF;

    switch (op & 0xF000) {
        case 0x0000:
            if (op == 0x00E0) memset(s_vm->gfx, 0, sizeof(s_vm->gfx));
            else if (op == 0x00EE && s_vm->SP > 0) s_vm->PC = s_vm->stack[--s_vm->SP];
            break;
        case 0x1000: s_vm->PC = nnn; break;
        case 0x2000: if (s_vm->SP < 16) { s_vm->stack[s_vm->SP++] = s_vm->PC; s_vm->PC = nnn; } break;
        case 0x3000: if (s_vm->V[x] == kk) s_vm->PC += 2; break;
        case 0x4000: if (s_vm->V[x] != kk) s_vm->PC += 2; break;
        case 0x5000: if (s_vm->V[x] == s_vm->V[y]) s_vm->PC += 2; break;
        case 0x6000: s_vm->V[x] = kk; break;
        case 0x7000: s_vm->V[x] += kk; break;
        case 0x8000:
            if (n == 0) s_vm->V[x] = s_vm->V[y];
            else if (n == 1) s_vm->V[x] |= s_vm->V[y];
            else if (n == 2) s_vm->V[x] &= s_vm->V[y];
            else if (n == 3) s_vm->V[x] ^= s_vm->V[y];
            else if (n == 4) { uint16_t s = s_vm->V[x] + s_vm->V[y]; s_vm->V[0xF] = (s > 255); s_vm->V[x] = (uint8_t)s; }
            else if (n == 5) { s_vm->V[0xF] = (s_vm->V[x] >= s_vm->V[y]); s_vm->V[x] -= s_vm->V[y]; }
            else if (n == 6) { s_vm->V[0xF] = s_vm->V[x] & 1; s_vm->V[x] >>= 1; }
            else if (n == 7) { s_vm->V[0xF] = (s_vm->V[y] >= s_vm->V[x]); s_vm->V[x] = s_vm->V[y] - s_vm->V[x]; }
            else if (n == 0xE) { s_vm->V[0xF] = (s_vm->V[x] >> 7) & 1; s_vm->V[x] <<= 1; }
            break;
        case 0x9000: if (s_vm->V[x] != s_vm->V[y]) s_vm->PC += 2; break;
        case 0xA000: s_vm->I = nnn; break;
        case 0xB000: s_vm->PC = nnn + s_vm->V[0]; break;
        case 0xC000: s_vm->V[x] = (uint8_t)(rand() & kk); break;
        case 0xD000: {
            uint8_t px0 = s_vm->V[x] & 63, py0 = s_vm->V[y] & 31;
            s_vm->V[0xF] = 0;
            for (int r = 0; r < n; r++) {
                uint8_t row = (s_vm->I + r < 4096) ? s_vm->mem[s_vm->I + r] : 0;
                for (int c = 0; c < 8; c++) {
                    if (row & (0x80 >> c)) {
                        int idx = ((py0 + r) & 31) * 64 + ((px0 + c) & 63);
                        if (s_vm->gfx[idx]) s_vm->V[0xF] = 1;
                        s_vm->gfx[idx] ^= 1;
                    }
                }
            }
            break;
        }
        case 0xE000:
            if (kk == 0x9E && s_vm->keys[s_vm->V[x] & 0xF]) s_vm->PC += 2;
            else if (kk == 0xA1 && !s_vm->keys[s_vm->V[x] & 0xF]) s_vm->PC += 2;
            break;
        case 0xF000:
            if (kk == 0x07) s_vm->V[x] = s_vm->delay_t;
            else if (kk == 0x15) s_vm->delay_t = s_vm->V[x];
            else if (kk == 0x18) s_vm->sound_t = s_vm->V[x];
            else if (kk == 0x1E) s_vm->I += s_vm->V[x];
            else if (kk == 0x29) s_vm->I = (uint16_t)((s_vm->V[x] & 0xF) * 5);
            else if (kk == 0x33 && s_vm->I + 2 < 4096) {
                s_vm->mem[s_vm->I] = s_vm->V[x] / 100;
                s_vm->mem[s_vm->I + 1] = (s_vm->V[x] / 10) % 10;
                s_vm->mem[s_vm->I + 2] = s_vm->V[x] % 10;
            } else if (kk == 0x55 && s_vm->I + x < 4096) {
                for (int i = 0; i <= x; i++) s_vm->mem[s_vm->I + i] = s_vm->V[i];
            } else if (kk == 0x65 && s_vm->I + x < 4096) {
                for (int i = 0; i <= x; i++) s_vm->V[i] = s_vm->mem[s_vm->I + i];
            }
            break;
    }
}

void chip8_init(void) {
    seed_ch8("bounce.ch8", s_rom_bounce, sizeof(s_rom_bounce));
    seed_ch8("maze.ch8", s_rom_maze, sizeof(s_rom_maze));
    scan_ch8();
}

void chip8_free(void) {
    s_running = false;
    if (s_vm) { free(s_vm); s_vm = NULL; }
}

void chip8_draw(int cx, int cy, int cw, int ch) {
    if (!s_vm && s_rom_cnt > 0) load_rom(s_rom_idx);
    const theme_t *th = theme_get();
    gfx_text(cx + 4, cy + 4, s_rom_cnt ? s_roms[s_rom_idx] : "No .ch8", COL_CYAN, 0, true);

    gfx_fill_rect(cx + cw - 82, cy + 2, 38, 12, th->accent_dark);
    gfx_text(cx + cw - 79, cy + 4, "Next", COL_WHITE, 0, true);
    gfx_fill_rect(cx + cw - 40, cy + 2, 36, 12, th->accent_dark);
    gfx_text(cx + cw - 36, cy + 4, "Rst", COL_WHITE, 0, true);

    int gx = cx + (cw - 192) / 2, gy = cy + 18;
    gfx_fill_rect(gx, gy, 192, 96, COL_BLACK);
    if (s_vm) {
        for (int y = 0; y < 32; y++) {
            for (int x = 0; x < 64; x++) {
                if (s_vm->gfx[y * 64 + x]) gfx_fill_rect(gx + x * 3, gy + y * 3, 3, 3, COL_GREEN);
            }
        }
    }
    gfx_draw_rect(gx - 1, gy - 1, 194, 98, th->win_border);

    int by = cy + ch - 20;
    gfx_fill_rect(cx + 8, by, 44, 15, th->accent_dark); gfx_text(cx + 22, by + 4, "<-", COL_WHITE, 0, true);
    gfx_fill_rect(cx + 58, by, 44, 15, th->accent_dark); gfx_text(cx + 72, by + 4, "->", COL_WHITE, 0, true);
    gfx_text(cx + 110, by + 4, "A/D or Arrows", th->text_dim, 0, true);
}

static void pulse_key(uint8_t k) {
    if (!s_vm || k >= 16) return;
    s_vm->keys[k] = 1;
    s_vm->key_release_ms[k] = (uint64_t)(esp_timer_get_time() / 1000ULL) + 180;
}

void chip8_click(int cx, int cy, int cw, int ch, int mx, int my) {
    if (my >= cy + 2 && my < cy + 15) {
        if (mx >= cx + cw - 82 && mx < cx + cw - 44 && s_rom_cnt > 0) load_rom((s_rom_idx + 1) % s_rom_cnt);
        else if (mx >= cx + cw - 40 && s_rom_cnt > 0) load_rom(s_rom_idx);
        vdisp_beep(700, 20);
        return;
    }
    int by = cy + ch - 20;
    if (my >= by && my < by + 15) {
        if (mx >= cx + 8 && mx < cx + 52) pulse_key(4);
        else if (mx >= cx + 58 && mx < cx + 102) pulse_key(6);
    }
}

bool chip8_key(uint8_t ch) {
    if (ch == 'a' || ch == 'A' || ch == 0x13) { pulse_key(4); return true; }
    if (ch == 'd' || ch == 'D' || ch == 0x14) { pulse_key(6); return true; }
    if (ch == 'w' || ch == 'W' || ch == 0x11) { pulse_key(2); return true; }
    if (ch == 's' || ch == 'S' || ch == 0x12) { pulse_key(8); return true; }
    if (ch == ' ') { pulse_key(5); return true; }
    return false;
}

bool chip8_tick(void) {
    if (!s_running || !s_vm) return false;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_last_ms < 25) return false;
    s_last_ms = now;

    for (int i = 0; i < 16; i++) {
        if (s_vm->keys[i] && now >= s_vm->key_release_ms[i]) s_vm->keys[i] = 0;
    }
    for (int i = 0; i < 6; i++) step_cpu();
    if (now - s_timer_ms >= 16) {
        s_timer_ms = now;
        if (s_vm->delay_t > 0) s_vm->delay_t--;
        if (s_vm->sound_t > 0) { s_vm->sound_t--; vdisp_beep(440, 20); }
    }
    return true;
}
