#include "doom.h"
#include "gfx.h"
#include "vdisp.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define MAP_W 16
#define MAP_H 16
#define MAX_ENT 16
#define NUM_LEVELS 3

typedef enum {
    ENT_NONE = 0,
    ENT_IMP,
    ENT_CACO,
    ENT_MEDKIT,
    ENT_AMMO
} ent_type_t;

typedef struct {
    float x, y;
    ent_type_t type;
    int hp;
    int cd;
    int hit_flash;
    bool alive;
} entity_t;

static const uint8_t s_levels[NUM_LEVELS][MAP_H][MAP_W] = {
    // E1M1: Hangar
    {
        {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
        {1,0,0,0,0,0,2,0,0,0,0,0,0,0,4,1},
        {1,0,0,0,0,0,2,0,0,2,2,0,0,0,0,1},
        {1,0,0,2,2,0,0,0,0,2,0,0,0,2,0,1},
        {1,0,0,2,0,0,0,0,0,0,0,0,0,2,0,1},
        {1,0,0,0,0,0,1,1,0,1,1,0,0,0,0,1},
        {1,2,2,0,0,0,1,0,0,0,1,0,0,0,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,2,2,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,2,0,0,1},
        {1,0,1,1,0,0,3,3,0,0,0,0,0,0,0,1},
        {1,0,1,0,0,0,3,0,0,0,1,1,0,0,0,1},
        {1,0,0,0,0,0,0,0,0,0,1,0,0,0,0,1},
        {1,0,0,0,2,2,0,0,0,0,0,0,0,3,0,1},
        {1,0,0,0,2,0,0,0,0,2,2,0,0,3,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
        {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}
    },
    // E1M2: Tech Lab
    {
        {2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2},
        {2,0,0,0,2,0,0,0,0,0,2,0,0,0,4,2},
        {2,0,2,0,2,0,2,2,2,0,2,0,2,2,0,2},
        {2,0,2,0,0,0,0,0,2,0,0,0,2,0,0,2},
        {2,0,2,2,2,0,1,0,2,2,2,0,2,0,0,2},
        {2,0,0,0,0,0,1,0,0,0,0,0,0,0,0,2},
        {2,2,2,0,1,0,1,1,1,0,3,3,0,2,2,2},
        {2,0,0,0,1,0,0,0,0,0,3,0,0,0,0,2},
        {2,0,3,0,0,0,0,2,0,0,0,0,0,1,0,2},
        {2,0,3,3,0,0,0,2,0,0,1,1,0,1,0,2},
        {2,0,0,0,0,2,0,0,0,0,1,0,0,0,0,2},
        {2,0,1,1,0,2,2,0,0,0,0,0,0,3,0,2},
        {2,0,1,0,0,0,0,0,2,2,0,0,0,3,0,2},
        {2,0,0,0,0,0,0,0,0,0,0,2,0,0,0,2},
        {2,0,0,0,2,0,0,0,0,0,0,2,0,0,0,2},
        {2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2}
    },
    // E1M3: Hell Gate
    {
        {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
        {1,0,0,0,0,0,0,1,4,0,0,0,0,0,0,1},
        {1,0,1,1,0,1,0,1,0,1,0,1,1,1,0,1},
        {1,0,1,0,0,1,0,0,0,1,0,0,0,1,0,1},
        {1,0,0,0,3,3,0,1,0,0,0,3,0,0,0,1},
        {1,1,1,0,3,0,0,1,1,1,0,3,3,0,1,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
        {1,0,1,0,0,1,1,0,0,1,1,0,0,1,0,1},
        {1,0,1,0,0,1,0,0,0,0,1,0,0,1,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
        {1,0,3,3,0,0,1,0,0,1,0,0,3,3,0,1},
        {1,0,0,3,0,0,1,0,0,1,0,0,3,0,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
        {1,0,1,1,0,0,0,1,1,0,0,0,1,1,0,1},
        {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1},
        {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}
    }
};

EXT_RAM_BSS_ATTR static uint8_t s_map[MAP_H][MAP_W];
EXT_RAM_BSS_ATTR static entity_t s_ents[MAX_ENT];
static int s_ent_cnt = 0;

static float s_px = 2.5f, s_py = 14.5f;
static float s_dirx = 0.0f, s_diry = -1.0f;
static float s_planex = 0.66f, s_planey = 0.0f;

static int s_hp = 100;
static int s_ammo = 24;
static int s_kills = 0;
static int s_total_enemies = 0;
static int s_level = 0;
static bool s_dead = false;
static bool s_win = false;
static bool s_show_map = false;
static int s_fire_frames = 0;
static int s_hurt_flash = 0;
static float s_bob = 0.0f;
static uint64_t s_last_tick_ms = 0;

static uint16_t shade_rgb(uint8_t r, uint8_t g, uint8_t b, float shade) {
    if (shade < 0.15f) shade = 0.15f;
    if (shade > 1.0f) shade = 1.0f;
    return RGB565((uint8_t)(r * shade), (uint8_t)(g * shade), (uint8_t)(b * shade));
}

static void add_ent(float x, float y, ent_type_t t) {
    if (s_ent_cnt >= MAX_ENT) return;
    entity_t *e = &s_ents[s_ent_cnt++];
    e->x = x; e->y = y; e->type = t;
    e->hp = (t == ENT_CACO) ? 55 : (t == ENT_IMP ? 30 : 1);
    e->cd = 25 + (s_ent_cnt * 7) % 20;
    e->hit_flash = 0;
    e->alive = true;
    if (t == ENT_IMP || t == ENT_CACO) s_total_enemies++;
}

static void load_level(int lvl) {
    if (lvl >= NUM_LEVELS) lvl = 0;
    s_level = lvl;
    memcpy(s_map, s_levels[lvl], sizeof(s_map));
    s_ent_cnt = 0;
    s_kills = 0;
    s_total_enemies = 0;
    s_dead = false;
    s_win = false;
    s_fire_frames = 0;
    s_hurt_flash = 0;
    s_bob = 0.0f;

    s_px = 2.5f; s_py = 14.5f;
    s_dirx = 0.0f; s_diry = -1.0f;
    s_planex = 0.66f; s_planey = 0.0f;

    if (lvl == 0) {
        add_ent(4.5f, 10.5f, ENT_IMP);
        add_ent(8.5f, 7.5f,  ENT_IMP);
        add_ent(11.5f, 8.5f, ENT_CACO);
        add_ent(10.5f, 3.5f, ENT_IMP);
        add_ent(13.5f, 4.5f, ENT_CACO);
        add_ent(3.5f, 11.5f, ENT_AMMO);
        add_ent(8.5f, 4.5f,  ENT_MEDKIT);
    } else if (lvl == 1) {
        add_ent(5.5f, 12.5f, ENT_IMP);
        add_ent(7.5f, 9.5f,  ENT_CACO);
        add_ent(3.5f, 5.5f,  ENT_IMP);
        add_ent(9.5f, 5.5f,  ENT_CACO);
        add_ent(13.5f, 7.5f, ENT_IMP);
        add_ent(13.5f, 2.5f, ENT_CACO);
        add_ent(5.5f, 5.5f,  ENT_AMMO);
        add_ent(11.5f, 9.5f, ENT_MEDKIT);
    } else {
        add_ent(4.5f, 12.5f, ENT_CACO);
        add_ent(11.5f, 12.5f,ENT_IMP);
        add_ent(7.5f, 9.5f,  ENT_CACO);
        add_ent(3.5f, 6.5f,  ENT_IMP);
        add_ent(12.5f, 6.5f, ENT_CACO);
        add_ent(8.5f, 3.5f,  ENT_CACO);
        add_ent(7.5f, 6.5f,  ENT_AMMO);
        add_ent(8.5f, 11.5f, ENT_MEDKIT);
    }
}

void doom_init(void) {
    s_hp = 100;
    s_ammo = 24;
    load_level(0);
}

static void rotate_player(float angle) {
    float c = cosf(angle), s = sinf(angle);
    float old_dx = s_dirx;
    s_dirx = s_dirx * c - s_diry * s;
    s_diry = old_dx * s + s_diry * c;
    float old_px = s_planex;
    s_planex = s_planex * c - s_planey * s;
    s_planey = old_px * s + s_planey * c;
}

static void move_player(float dx, float dy) {
    if (s_dead || s_win) return;
    float nx = s_px + dx;
    float ny = s_py + dy;
    float pad = 0.22f;
    int tx = (int)(nx + (dx > 0 ? pad : -pad));
    int ty = (int)s_py;
    if (tx >= 0 && tx < MAP_W && ty >= 0 && ty < MAP_H) {
        if (s_map[ty][tx] == 0) s_px = nx;
        else if (s_map[ty][tx] == 4) { s_win = true; vdisp_beep(880, 80); }
    }
    tx = (int)s_px;
    ty = (int)(ny + (dy > 0 ? pad : -pad));
    if (tx >= 0 && tx < MAP_W && ty >= 0 && ty < MAP_H) {
        if (s_map[ty][tx] == 0) s_py = ny;
        else if (s_map[ty][tx] == 4) { s_win = true; vdisp_beep(880, 80); }
    }
    s_bob += 0.65f;

    // Check pickups
    for (int i = 0; i < s_ent_cnt; i++) {
        entity_t *e = &s_ents[i];
        if (!e->alive) continue;
        float ex = e->x - s_px, ey = e->y - s_py;
        if (ex * ex + ey * ey < 0.45f) {
            if (e->type == ENT_MEDKIT && s_hp < 100) {
                s_hp += 25; if (s_hp > 100) s_hp = 100;
                e->alive = false;
                vdisp_beep(660, 40);
            } else if (e->type == ENT_AMMO) {
                s_ammo += 12;
                e->alive = false;
                vdisp_beep(520, 40);
            }
        }
    }
}

static void fire_weapon(void) {
    if (s_dead) { doom_init(); return; }
    if (s_win) { load_level((s_level + 1) % NUM_LEVELS); return; }
    if (s_ammo <= 0 || s_fire_frames > 0) {
        if (s_ammo <= 0) vdisp_beep(120, 25);
        return;
    }
    s_ammo--;
    s_fire_frames = 3;
    vdisp_beep(150, 25);

    // Hitscan: find closest alive enemy near screen center
    float invDet = 1.0f / (s_planex * s_diry - s_dirx * s_planey);
    int best_idx = -1;
    float best_dist = 999.0f;

    for (int i = 0; i < s_ent_cnt; i++) {
        entity_t *e = &s_ents[i];
        if (!e->alive || (e->type != ENT_IMP && e->type != ENT_CACO)) continue;
        float sx = e->x - s_px;
        float sy = e->y - s_py;
        float tx = invDet * (s_diry * sx - s_dirx * sy);
        float ty = invDet * (-s_planey * sx + s_planex * sy);
        if (ty <= 0.2f || ty >= best_dist) continue;
        // Check angular alignment (center of screen)
        if (fabsf(tx / ty) < 0.22f) {
            // Check wall occlusion along center ray
            float dist = sqrtf(sx * sx + sy * sy);
            bool blocked = false;
            for (float d = 0.3f; d < dist - 0.3f; d += 0.25f) {
                int mx = (int)(s_px + (sx / dist) * d);
                int my = (int)(s_py + (sy / dist) * d);
                if (mx < 0 || mx >= MAP_W || my < 0 || my >= MAP_H || s_map[my][mx] > 0) {
                    blocked = true;
                    break;
                }
            }
            if (!blocked) {
                best_dist = ty;
                best_idx = i;
            }
        }
    }

    if (best_idx >= 0) {
        entity_t *e = &s_ents[best_idx];
        int dmg = (best_dist < 2.5f) ? 28 : 18;
        e->hp -= dmg;
        e->hit_flash = 3;
        if (e->hp <= 0) {
            e->alive = false;
            s_kills++;
            vdisp_beep(95, 45);
            if (s_kills >= s_total_enemies) {
                s_win = true;
                vdisp_beep(780, 90);
            }
        } else {
            vdisp_beep(300, 20);
        }
    }
}

// 12x12 procedural sprite pixel check: returns RGB565 or 0 if transparent
static uint16_t sprite_pixel(ent_type_t t, int u, int v, float shade, bool flash) {
    if (u < 0 || u >= 12 || v < 0 || v >= 12) return 0;
    if (t == ENT_MEDKIT) {
        if (u < 2 || u > 9 || v < 3 || v > 10) return 0;
        if ((u >= 5 && u <= 6 && v >= 5 && v <= 8) || (v >= 6 && v <= 7 && u >= 4 && u <= 7))
            return shade_rgb(220, 40, 40, shade);
        return shade_rgb(225, 230, 235, shade);
    }
    if (t == ENT_AMMO) {
        if (u < 2 || u > 9 || v < 4 || v > 10) return 0;
        if (v == 4 || v == 10 || u == 2 || u == 9) return shade_rgb(120, 95, 30, shade);
        if (v == 6 && (u == 4 || u == 6 || u == 7)) return shade_rgb(250, 210, 50, shade);
        return shade_rgb(175, 140, 45, shade);
    }
    if (t == ENT_IMP) {
        // Horns & head
        if ((v == 1 && (u == 3 || u == 8)) || (v == 2 && (u == 4 || u == 7)))
            return flash ? COL_WHITE : shade_rgb(180, 140, 90, shade);
        // Eyes
        if (v == 4 && (u == 4 || u == 7)) return RGB565(255, 40, 40);
        // Body silhouette
        int dx = abs(u * 2 - 11);
        if (v >= 2 && v <= 10 && dx <= (v < 5 ? 5 : (v < 9 ? 7 : 5))) {
            if (v >= 9 && (u == 5 || u == 6)) return 0; // legs gap
            if (flash) return COL_WHITE;
            return (v < 5) ? shade_rgb(155, 75, 45, shade) : shade_rgb(125, 55, 35, shade);
        }
        return 0;
    }
    if (t == ENT_CACO) {
        // Floating horned red sphere
        int dx = u * 2 - 11, dy = v * 2 - 11;
        if (v == 1 && (u == 3 || u == 8)) return flash ? COL_WHITE : shade_rgb(220, 210, 160, shade);
        if (dx * dx + dy * dy <= 95) {
            if (v == 4 && (u == 5 || u == 6)) return RGB565(60, 255, 120); // cyclops eye
            if (v == 7 && u >= 4 && u <= 7) return RGB565(240, 240, 200); // teeth
            if (flash) return COL_WHITE;
            return shade_rgb(205, 45, 55, shade);
        }
        return 0;
    }
    return 0;
}

void doom_draw(int cx, int cy, int cw, int ch) {
    int hud_h = 28;
    int vh = ch - hud_h;
    if (vh < 40 || cw < 40) return;
    if (cw > 240) cw = 240;

    uint16_t *fb = gfx_framebuffer();
    float zbuf[240];
    int half_h = vh / 2;
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);

    // 1. Raycast walls + ceiling/floor
    for (int x = 0; x < cw; x++) {
        float cam_x = 2.0f * x / (float)cw - 1.0f;
        float rdx = s_dirx + s_planex * cam_x;
        float rdy = s_diry + s_planey * cam_x;

        int mx = (int)s_px;
        int my = (int)s_py;
        float ddx = (rdx == 0) ? 1e30f : fabsf(1.0f / rdx);
        float ddy = (rdy == 0) ? 1e30f : fabsf(1.0f / rdy);

        float sdx, sdy;
        int stepx, stepy;
        if (rdx < 0) { stepx = -1; sdx = (s_px - mx) * ddx; }
        else         { stepx =  1; sdx = (mx + 1.0f - s_px) * ddx; }
        if (rdy < 0) { stepy = -1; sdy = (s_py - my) * ddy; }
        else         { stepy =  1; sdy = (my + 1.0f - s_py) * ddy; }

        int hit = 0, side = 0;
        for (int step = 0; step < 32; step++) {
            if (sdx < sdy) { sdx += ddx; mx += stepx; side = 0; }
            else           { sdy += ddy; my += stepy; side = 1; }
            if (mx < 0 || mx >= MAP_W || my < 0 || my >= MAP_H) { hit = 1; break; }
            if (s_map[my][mx] > 0) { hit = s_map[my][mx]; break; }
        }

        float pdist = (side == 0) ? (sdx - ddx) : (sdy - ddy);
        if (pdist < 0.1f) pdist = 0.1f;
        zbuf[x] = pdist;

        int line_h = (int)(vh / pdist);
        int draw_start = -line_h / 2 + half_h;
        int draw_end   =  line_h / 2 + half_h;
        if (draw_start < 0) draw_start = 0;
        if (draw_end >= vh) draw_end = vh - 1;

        float wall_x = (side == 0) ? (s_py + pdist * rdy) : (s_px + pdist * rdx);
        wall_x -= floorf(wall_x);
        int tex_x = (int)(wall_x * 16.0f) & 15;

        float shade = 1.0f / (1.0f + pdist * 0.17f);
        if (side == 1) shade *= 0.72f;
        if (s_hurt_flash > 0) shade *= 1.0f;

        int px = cx + x;
        if (px < 0 || px >= SCREEN_W) continue;

        for (int y = 0; y < vh; y++) {
            int py = cy + y;
            if (py < 0 || py >= SCREEN_H) continue;

            if (y < draw_start) {
                // Ceiling
                uint8_t c = (uint8_t)(22 + (half_h - y) / 4);
                fb[py * SCREEN_W + px] = s_hurt_flash > 0 ? RGB565(90, 15, 15) : RGB565(c, 18, 22);
            } else if (y > draw_end) {
                // Floor
                uint8_t f = (uint8_t)(26 + (y - half_h) / 3);
                fb[py * SCREEN_W + px] = RGB565(f, f - 4, f - 8);
            } else {
                int d = y - (-line_h / 2 + half_h);
                int tex_y = (line_h > 0) ? ((d * 16) / line_h) & 15 : 0;
                uint16_t col;
                if (hit == 1) {
                    // Red brick
                    bool mortar = (tex_y % 4 == 0) || (((tex_x + (tex_y / 4) * 4) & 7) == 0);
                    col = mortar ? shade_rgb(70, 35, 30, shade) : shade_rgb(175, 55, 45, shade);
                } else if (hit == 2) {
                    // Tech steel
                    bool seam = (tex_x == 0 || tex_x == 15 || tex_y == 0 || tex_y == 15);
                    bool stripe = (tex_y == 7 || tex_y == 8) && (tex_x >= 3 && tex_x <= 12);
                    col = stripe ? shade_rgb(55, 185, 240, shade) :
                          seam   ? shade_rgb(55, 65, 80, shade) : shade_rgb(115, 130, 150, shade);
                } else if (hit == 3) {
                    // Bio slime
                    bool drip = ((tex_x + tex_y) % 5 == 0);
                    col = drip ? shade_rgb(70, 210, 75, shade) : shade_rgb(45, 115, 50, shade);
                } else {
                    // Exit portal
                    bool pulse = ((now_ms / 180 + tex_x + tex_y) & 3) == 0;
                    col = pulse ? COL_YELLOW : shade_rgb(50, 220, 235, 0.95f);
                }
                fb[py * SCREEN_W + px] = col;
            }
        }
    }

    // 2. Sort & render sprites
    int order[MAX_ENT];
    float dist2[MAX_ENT];
    int n_vis = 0;
    for (int i = 0; i < s_ent_cnt; i++) {
        if (!s_ents[i].alive) continue;
        float dx = s_px - s_ents[i].x;
        float dy = s_py - s_ents[i].y;
        order[n_vis] = i;
        dist2[n_vis] = dx * dx + dy * dy;
        n_vis++;
    }
    for (int i = 0; i < n_vis - 1; i++) {
        for (int j = i + 1; j < n_vis; j++) {
            if (dist2[j] > dist2[i]) {
                float td = dist2[i]; dist2[i] = dist2[j]; dist2[j] = td;
                int ti = order[i]; order[i] = order[j]; order[j] = ti;
            }
        }
    }

    float invDet = 1.0f / (s_planex * s_diry - s_dirx * s_planey);
    for (int k = 0; k < n_vis; k++) {
        entity_t *e = &s_ents[order[k]];
        float sx = e->x - s_px;
        float sy = e->y - s_py;
        float tx = invDet * (s_diry * sx - s_dirx * sy);
        float ty = invDet * (-s_planey * sx + s_planex * sy);
        if (ty <= 0.15f) continue;

        int spr_x = (int)((cw / 2.0f) * (1.0f + tx / ty));
        int spr_h = abs((int)(vh / ty));
        if (spr_h > vh * 2) spr_h = vh * 2;
        int spr_w = spr_h;

        int sy0 = -spr_h / 2 + half_h;
        int sy1 =  spr_h / 2 + half_h;
        int sx0 = -spr_w / 2 + spr_x;
        int sx1 =  spr_w / 2 + spr_x;

        float shade = 1.0f / (1.0f + ty * 0.15f);
        bool flash = (e->hit_flash > 0);

        for (int stripe = sx0; stripe < sx1; stripe++) {
            if (stripe < 0 || stripe >= cw) continue;
            if (ty >= zbuf[stripe]) continue;
            int u = ((stripe - sx0) * 12) / spr_w;
            int px = cx + stripe;
            if (px < 0 || px >= SCREEN_W) continue;
            for (int y = sy0; y < sy1; y++) {
                if (y < 0 || y >= vh) continue;
                int py = cy + y;
                if (py < 0 || py >= SCREEN_H) continue;
                int v = ((y - sy0) * 12) / spr_h;
                uint16_t col = sprite_pixel(e->type, u, v, shade, flash);
                if (col != 0) fb[py * SCREEN_W + px] = col;
            }
        }
    }

    // 3. Crosshair + First-person weapon
    int midx = cx + cw / 2, midy = cy + vh / 2;
    gfx_hline(midx - 3, midy, 7, COL_GREEN);
    gfx_vline(midx, midy - 3, 7, COL_GREEN);

    int bob_x = (int)(sinf(s_bob) * 3.0f);
    int bob_y = (int)(fabsf(cosf(s_bob)) * 3.0f) + (s_fire_frames > 0 ? 4 : 0);
    int gx = midx - 8 + bob_x;
    int gy = cy + vh - 22 + bob_y;
    if (s_fire_frames > 0) {
        gfx_fill_circle(midx + bob_x, gy - 3, 7, COL_YELLOW);
        gfx_fill_circle(midx + bob_x, gy - 3, 4, COL_WHITE);
    }
    gfx_fill_rect(gx + 4, gy, 8, 18, RGB565(80, 85, 95));
    gfx_fill_rect(gx + 6, gy - 4, 4, 6, RGB565(50, 55, 65));
    gfx_fill_rect(gx + 2, gy + 12, 12, 10, RGB565(115, 70, 40));

    // 4. Optional top-right minimap
    if (s_show_map) {
        int mmx = cx + cw - 50, mmy = cy + 2;
        gfx_fill_rect(mmx, mmy, 48, 48, RGB565(12, 16, 20));
        for (int r = 0; r < MAP_H; r++) {
            for (int c = 0; c < MAP_W; c++) {
                if (s_map[r][c] > 0) {
                    uint16_t mc = (s_map[r][c] == 4) ? COL_CYAN : RGB565(120, 125, 135);
                    gfx_fill_rect(mmx + c * 3, mmy + r * 3, 3, 3, mc);
                }
            }
        }
        for (int i = 0; i < s_ent_cnt; i++) {
            if (!s_ents[i].alive) continue;
            if (s_ents[i].type == ENT_IMP || s_ents[i].type == ENT_CACO) {
                gfx_fill_rect(mmx + (int)(s_ents[i].x * 3) - 1, mmy + (int)(s_ents[i].y * 3) - 1, 2, 2, COL_RED);
            }
        }
        gfx_fill_rect(mmx + (int)(s_px * 3) - 1, mmy + (int)(s_py * 3) - 1, 3, 3, COL_GREEN);
        gfx_draw_rect(mmx, mmy, 48, 48, COL_WIN_BORDER);
    }

    // 5. Status overlays
    if (s_dead) {
        gfx_fill_rect(cx + cw / 2 - 58, cy + vh / 2 - 14, 116, 28, RGB565(90, 10, 10));
        gfx_draw_rect(cx + cw / 2 - 58, cy + vh / 2 - 14, 116, 28, COL_RED);
        gfx_text(cx + cw / 2 - 46, cy + vh / 2 - 8, "YOU DIED!", COL_WHITE, 0, true);
        gfx_text(cx + cw / 2 - 50, cy + vh / 2 + 2, "Click/R: Retry", COL_YELLOW, 0, true);
    } else if (s_win) {
        gfx_fill_rect(cx + cw / 2 - 64, cy + vh / 2 - 14, 128, 28, RGB565(15, 65, 35));
        gfx_draw_rect(cx + cw / 2 - 64, cy + vh / 2 - 14, 128, 28, COL_GREEN);
        gfx_text(cx + cw / 2 - 52, cy + vh / 2 - 8, "AREA CLEARED!", COL_WHITE, 0, true);
        gfx_text(cx + cw / 2 - 56, cy + vh / 2 + 2, "Click/R: Next Lvl", COL_YELLOW, 0, true);
    }

    // 6. Classic Doom HUD bar
    int hy = cy + vh;
    gfx_fill_rect(cx, hy, cw, hud_h, RGB565(48, 50, 56));
    gfx_hline(cx, hy, cw, COL_WIN_BORDER);

    char buf[36];
    uint16_t hp_col = (s_hp > 50) ? COL_GREEN : (s_hp > 25 ? COL_YELLOW : COL_RED);
    snprintf(buf, sizeof(buf), "HP:%d", s_hp);
    gfx_text(cx + 4, hy + 3, buf, hp_col, 0, true);
    snprintf(buf, sizeof(buf), "AM:%d", s_ammo);
    gfx_text(cx + 48, hy + 3, buf, COL_YELLOW, 0, true);
    snprintf(buf, sizeof(buf), "KL:%d/%d", s_kills, s_total_enemies);
    gfx_text(cx + 90, hy + 3, buf, COL_CYAN, 0, true);
    snprintf(buf, sizeof(buf), "E1M%d", s_level + 1);
    gfx_text(cx + cw - 30, hy + 3, buf, COL_WHITE, 0, true);

    // Clickable mini-controls on bottom row
    int by = hy + 13;
    const char *btns[7] = { "<", "^", "v", ">", "FIRE", "MAP", "RST" };
    int bxs[7] = { 4, 24, 44, 64, 88, 126, 160 };
    int bws[7] = { 18, 18, 18, 18, 34, 30, 30 };
    for (int i = 0; i < 7; i++) {
        uint16_t bg = (i == 4) ? RGB565(165, 45, 45) : (i == 5 && s_show_map) ? COL_ACCENT : COL_ACCENT_DARK;
        gfx_fill_rect(cx + bxs[i], by, bws[i], 13, bg);
        gfx_text(cx + bxs[i] + (i < 4 ? 6 : 4), by + 3, btns[i], COL_WHITE, 0, true);
    }
}

void doom_click(int cx, int cy, int cw, int ch, int mx, int my) {
    int hud_h = 28;
    int vh = ch - hud_h;
    int rx = mx - cx, ry = my - cy;

    if (ry >= 0 && ry < vh) {
        fire_weapon();
        return;
    }
    int by = vh + 13;
    if (ry >= by && ry < by + 13) {
        if (rx >= 4 && rx < 22)        rotate_player(-0.22f);
        else if (rx >= 24 && rx < 42)  move_player(s_dirx * 0.30f, s_diry * 0.30f);
        else if (rx >= 44 && rx < 62)  move_player(-s_dirx * 0.28f, -s_diry * 0.28f);
        else if (rx >= 64 && rx < 82)  rotate_player(0.22f);
        else if (rx >= 88 && rx < 122) fire_weapon();
        else if (rx >= 126 && rx < 156) s_show_map = !s_show_map;
        else if (rx >= 160 && rx < 190) doom_init();
    }
}

bool doom_key(uint8_t ch) {
    if (ch == 'w' || ch == 'W' || ch == 0x11) { move_player(s_dirx * 0.30f, s_diry * 0.30f); return true; }
    if (ch == 's' || ch == 'S' || ch == 0x12) { move_player(-s_dirx * 0.28f, -s_diry * 0.28f); return true; }
    if (ch == 'a' || ch == 'A' || ch == 0x13) { rotate_player(-0.20f); return true; }
    if (ch == 'd' || ch == 'D' || ch == 0x14) { rotate_player(0.20f); return true; }
    if (ch == 'q' || ch == 'Q') { move_player(-s_planex * 0.28f, -s_planey * 0.28f); return true; }
    if (ch == 'e' || ch == 'E') { move_player(s_planex * 0.28f, s_planey * 0.28f); return true; }
    if (ch == ' ' || ch == 13 || ch == 'f' || ch == 'F') { fire_weapon(); return true; }
    if (ch == 'm' || ch == 'M') { s_show_map = !s_show_map; return true; }
    if (ch == 'r' || ch == 'R') {
        if (s_win) load_level((s_level + 1) % NUM_LEVELS);
        else doom_init();
        return true;
    }
    return false;
}

bool doom_tick(void) {
    uint64_t now = esp_timer_get_time() / 1000;
    if (now - s_last_tick_ms < 65) return false;
    s_last_tick_ms = now;

    bool dirty = false;
    if (s_fire_frames > 0) { s_fire_frames--; dirty = true; }
    if (s_hurt_flash > 0)  { s_hurt_flash--;  dirty = true; }

    if (!s_dead && !s_win) {
        for (int i = 0; i < s_ent_cnt; i++) {
            entity_t *e = &s_ents[i];
            if (!e->alive) continue;
            if (e->hit_flash > 0) { e->hit_flash--; dirty = true; }
            if (e->type != ENT_IMP && e->type != ENT_CACO) continue;

            float dx = s_px - e->x;
            float dy = s_py - e->y;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist < 6.5f && dist > 0.75f) {
                float spd = (e->type == ENT_CACO) ? 0.045f : 0.032f;
                float nx = e->x + (dx / dist) * spd;
                float ny = e->y + (dy / dist) * spd;
                if (s_map[(int)e->y][(int)nx] == 0) { e->x = nx; dirty = true; }
                if (s_map[(int)ny][(int)e->x] == 0) { e->y = ny; dirty = true; }
            }
            if (dist < 4.5f) {
                if (e->cd > 0) e->cd--;
                else {
                    e->cd = (e->type == ENT_CACO) ? 24 : 32;
                    int dmg = (dist < 1.5f) ? 9 : 5;
                    s_hp -= dmg;
                    s_hurt_flash = 3;
                    vdisp_beep(75, 45);
                    if (s_hp <= 0) { s_hp = 0; s_dead = true; }
                    dirty = true;
                }
            }
        }
    }
    return dirty;
}
