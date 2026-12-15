#include "render3d.h"
#include "gfx.h"
#include "theme.h"
#include "fs.h"
#include "vdisp.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ZB_W 240
#define MAX_ZB_H 160

typedef struct { float x, y, z; } vec3_t;
typedef struct { float x, y, z, sc, ry; } keyframe_t;

static uint16_t *s_zbuf = NULL;
EXT_RAM_BSS_ATTR static float s_sin_lut[256];
static bool  s_lut_ok = false;

static inline float fast_sin(float a) {
    float idx = a * (256.0f / (2.0f * (float)M_PI));
    int i = ((int)idx) & 255;
    return s_sin_lut[i];
}
static inline float fast_cos(float a) {
    float idx = a * (256.0f / (2.0f * (float)M_PI));
    int i = ((int)idx + 64) & 255;
    return s_sin_lut[i];
}
static int   s_scene = 0;      // 0=Luxo, 1=Torus, 2=Lathe, 3=Studio
static bool  s_wire = false;
static bool  s_paused = false;
static float s_time = 0.0f;
static float s_cam_yaw = 0.35f;
static float s_cam_pitch = 0.32f;
static int   s_tri_count = 0;
static uint64_t s_last_ms = 0;

EXT_RAM_BSS_ATTR static keyframe_t s_kf[4];
static int   s_kf_cur = 0;
static int   s_kf_shape = 0;   // 0=Cube, 1=Sphere, 2=Cone
static int   s_kf_col = 2;     // 0=Red, 1=Blue, 2=Gold, 3=Green
static bool  s_studio_edit = true;

static vec3_t v_sub(vec3_t a, vec3_t b) { return (vec3_t){a.x - b.x, a.y - b.y, a.z - b.z}; }
static vec3_t v_cross(vec3_t a, vec3_t b) {
    return (vec3_t){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static float v_dot(vec3_t a, vec3_t b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static vec3_t v_norm(vec3_t a) {
    float l = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z);
    return (l > 1e-5f) ? (vec3_t){a.x / l, a.y / l, a.z / l} : (vec3_t){0, 1, 0};
}

static vec3_t cam_xform(vec3_t p) {
    // Rotate around Y (yaw), then X (pitch), then push back Z
    float cy = fast_cos(s_cam_yaw), sy = fast_sin(s_cam_yaw);
    float x1 = p.x * cy + p.z * sy;
    float z1 = -p.x * sy + p.z * cy;
    float cp = fast_cos(s_cam_pitch), sp = fast_sin(s_cam_pitch);
    float y2 = p.y * cp - z1 * sp;
    float z2 = p.y * sp + z1 * cp + 4.4f;
    return (vec3_t){x1, y2, z2};
}

static uint16_t shade_color(uint8_t r, uint8_t g, uint8_t b, vec3_t n, float spec_pow) {
    vec3_t L = v_norm((vec3_t){0.55f, 0.78f, -0.45f});
    float diff = v_dot(n, L);
    if (diff < 0.0f) diff = 0.0f;
    float amb = 0.22f;
    float spec = 0.0f;
    if (spec_pow > 0.0f && diff > 0.0f) {
        vec3_t H = v_norm((vec3_t){L.x, L.y, L.z - 1.0f});
        float ndh = v_dot(n, H);
        if (ndh > 0.0f) spec = powf(ndh, spec_pow) * 0.65f;
    }
    float k = amb + diff * 0.78f;
    int rr = (int)(r * k + 255.0f * spec);
    int gg = (int)(g * k + 255.0f * spec);
    int bb = (int)(b * k + 255.0f * spec);
    if (rr > 255) rr = 255;
    if (gg > 255) gg = 255;
    if (bb > 255) bb = 255;
    return RGB565((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
}

static void draw_tri(int cx, int cy, int vw, int vh,
                     vec3_t p0, vec3_t p1, vec3_t p2,
                     uint8_t r, uint8_t g, uint8_t b, float spec_pow, bool cull) {
    vec3_t c0 = cam_xform(p0), c1 = cam_xform(p1), c2 = cam_xform(p2);
    if (c0.z < 0.4f || c1.z < 0.4f || c2.z < 0.4f) return;

    vec3_t n = v_norm(v_cross(v_sub(c1, c0), v_sub(c2, c0)));
    if (cull && n.z >= 0.0f) return;
    if (!cull && n.z > 0.0f) { n.x = -n.x; n.y = -n.y; n.z = -n.z; }

    float fov = (float)vh * 1.15f;
    float sx0 = vw * 0.5f + (c0.x / c0.z) * fov;
    float sy0 = vh * 0.52f - (c0.y / c0.z) * fov;
    float sx1 = vw * 0.5f + (c1.x / c1.z) * fov;
    float sy1 = vh * 0.52f - (c1.y / c1.z) * fov;
    float sx2 = vw * 0.5f + (c2.x / c2.z) * fov;
    float sy2 = vh * 0.52f - (c2.y / c2.z) * fov;

    s_tri_count++;

    if (s_wire) {
        uint16_t wc = RGB565(r, g, b);
        gfx_line(cx + (int)sx0, cy + (int)sy0, cx + (int)sx1, cy + (int)sy1, wc);
        gfx_line(cx + (int)sx1, cy + (int)sy1, cx + (int)sx2, cy + (int)sy2, wc);
        gfx_line(cx + (int)sx2, cy + (int)sy2, cx + (int)sx0, cy + (int)sy0, wc);
        return;
    }

    int minx = (int)floorf(fminf(sx0, fminf(sx1, sx2)));
    int maxx = (int)ceilf(fmaxf(sx0, fmaxf(sx1, sx2)));
    int miny = (int)floorf(fminf(sy0, fminf(sy1, sy2)));
    int maxy = (int)ceilf(fmaxf(sy0, fmaxf(sy1, sy2)));
    if (minx < 0) minx = 0;
    if (maxx >= vw) maxx = vw - 1;
    if (miny < 0) miny = 0;
    if (maxy >= vh) maxy = vh - 1;
    if (minx > maxx || miny > maxy) return;

    float area = (sx1 - sx0) * (sy2 - sy0) - (sy1 - sy0) * (sx2 - sx0);
    if (fabsf(area) < 0.5f) return;
    float inv_a = 1.0f / area;

    uint16_t col = shade_color(r, g, b, n, spec_pow);
    uint16_t *fb = gfx_framebuffer();

    for (int y = miny; y <= maxy; y++) {
        int py = cy + y;
        if (py < 0 || py >= SCREEN_H) continue;
        float fy = (float)y + 0.5f;
        for (int x = minx; x <= maxx; x++) {
            int px = cx + x;
            if (px < 0 || px >= SCREEN_W) continue;
            float fx = (float)x + 0.5f;
            float w0 = ((sx1 - fx) * (sy2 - fy) - (sy1 - fy) * (sx2 - fx)) * inv_a;
            float w1 = ((sx2 - fx) * (sy0 - fy) - (sy2 - fy) * (sx0 - fx)) * inv_a;
            float w2 = 1.0f - w0 - w1;
            if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                float z = w0 * c0.z + w1 * c1.z + w2 * c2.z;
                uint16_t zi = (uint16_t)(z * 2048.0f);
                int zidx = y * vw + x;
                if (zi < s_zbuf[zidx]) {
                    s_zbuf[zidx] = zi;
                    fb[py * SCREEN_W + px] = col;
                }
            }
        }
    }
}

static void draw_box(int cx, int cy, int vw, int vh,
                     vec3_t ctr, vec3_t sz, float ry,
                     uint8_t r, uint8_t g, uint8_t b, float spec) {
    static const vec3_t v[8] = {
        {-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},
        {-1,-1, 1},{1,-1, 1},{1,1, 1},{-1,1, 1}
    };
    static const uint8_t f[12][3] = {
        {0,2,1},{0,3,2}, {4,5,6},{4,6,7},
        {0,1,5},{0,5,4}, {2,3,7},{2,7,6},
        {1,2,6},{1,6,5}, {3,0,4},{3,4,7}
    };
    vec3_t wv[8];
    float c = fast_cos(ry), s = fast_sin(ry);
    for (int i = 0; i < 8; i++) {
        float lx = v[i].x * sz.x, ly = v[i].y * sz.y, lz = v[i].z * sz.z;
        wv[i] = (vec3_t){ctr.x + lx * c + lz * s, ctr.y + ly, ctr.z - lx * s + lz * c};
    }
    for (int i = 0; i < 12; i++) {
        draw_tri(cx, cy, vw, vh, wv[f[i][0]], wv[f[i][1]], wv[f[i][2]], r, g, b, spec, true);
    }
}

static void draw_sphere(int cx, int cy, int vw, int vh,
                        vec3_t ctr, vec3_t rad, int segs, int rings,
                        uint8_t r, uint8_t g, uint8_t b, float spec, bool luxo_ball) {
    for (int i = 0; i < rings; i++) {
        float t0 = (float)i / rings * (float)M_PI;
        float t1 = (float)(i + 1) / rings * (float)M_PI;
        for (int j = 0; j < segs; j++) {
            float p0 = (float)j / segs * 2.0f * (float)M_PI;
            float p1 = (float)(j + 1) / segs * 2.0f * (float)M_PI;
            vec3_t a = {ctr.x + rad.x * sinf(t0) * cosf(p0), ctr.y + rad.y * cosf(t0), ctr.z + rad.z * sinf(t0) * sinf(p0)};
            vec3_t bv = {ctr.x + rad.x * sinf(t1) * cosf(p0), ctr.y + rad.y * cosf(t1), ctr.z + rad.z * sinf(t1) * sinf(p0)};
            vec3_t c = {ctr.x + rad.x * sinf(t1) * cosf(p1), ctr.y + rad.y * cosf(t1), ctr.z + rad.z * sinf(t1) * sinf(p1)};
            vec3_t d = {ctr.x + rad.x * sinf(t0) * cosf(p1), ctr.y + rad.y * cosf(t0), ctr.z + rad.z * sinf(t0) * sinf(p1)};
            uint8_t cr = r, cg = g, cb = b;
            if (luxo_ball) {
                if (i == rings / 2) { cr = 45; cg = 110; cb = 235; }
                else if (j % 4 == 0) { cr = 235; cg = 55; cb = 55; }
            }
            if (i > 0) draw_tri(cx, cy, vw, vh, a, bv, c, cr, cg, cb, spec, true);
            if (i < rings - 1) draw_tri(cx, cy, vw, vh, a, c, d, cr, cg, cb, spec, true);
        }
    }
}

static void draw_cone(int cx, int cy, int vw, int vh,
                      vec3_t base, vec3_t tip, float r_base, float r_tip, int segs,
                      uint8_t r, uint8_t g, uint8_t b) {
    vec3_t axis = v_norm(v_sub(tip, base));
    vec3_t up = (fabsf(axis.y) < 0.9f) ? (vec3_t){0, 1, 0} : (vec3_t){1, 0, 0};
    vec3_t u = v_norm(v_cross(up, axis));
    vec3_t v = v_cross(axis, u);
    for (int i = 0; i < segs; i++) {
        float a0 = (float)i / segs * 2.0f * (float)M_PI;
        float a1 = (float)(i + 1) / segs * 2.0f * (float)M_PI;
        float c0 = fast_cos(a0), s0 = fast_sin(a0), c1 = fast_cos(a1), s1 = fast_sin(a1);
        vec3_t b0 = {base.x + (u.x * c0 + v.x * s0) * r_base, base.y + (u.y * c0 + v.y * s0) * r_base, base.z + (u.z * c0 + v.z * s0) * r_base};
        vec3_t b1 = {base.x + (u.x * c1 + v.x * s1) * r_base, base.y + (u.y * c1 + v.y * s1) * r_base, base.z + (u.z * c1 + v.z * s1) * r_base};
        vec3_t t0 = {tip.x + (u.x * c0 + v.x * s0) * r_tip, tip.y + (u.y * c0 + v.y * s0) * r_tip, tip.z + (u.z * c0 + v.z * s0) * r_tip};
        vec3_t t1 = {tip.x + (u.x * c1 + v.x * s1) * r_tip, tip.y + (u.y * c1 + v.y * s1) * r_tip, tip.z + (u.z * c1 + v.z * s1) * r_tip};
        draw_tri(cx, cy, vw, vh, b0, t0, t1, r, g, b, 24.0f, false);
        draw_tri(cx, cy, vw, vh, b0, t1, b1, r, g, b, 24.0f, false);
    }
}

static void draw_floor(int cx, int cy, int vw, int vh) {
    for (int z = -2; z < 2; z++) {
        for (int x = -2; x < 2; x++) {
            float x0 = x * 0.9f, x1 = (x + 1) * 0.9f;
            float z0 = z * 0.9f, z1 = (z + 1) * 0.9f;
            bool chk = ((x + z) & 1) == 0;
            uint8_t c = chk ? 120 : 52;
            vec3_t p0 = {x0, -1.0f, z0}, p1 = {x1, -1.0f, z0}, p2 = {x1, -1.0f, z1}, p3 = {x0, -1.0f, z1};
            draw_tri(cx, cy, vw, vh, p0, p2, p1, c, c, (uint8_t)(c + 12), 0.0f, false);
            draw_tri(cx, cy, vw, vh, p0, p3, p2, c, c, (uint8_t)(c + 12), 0.0f, false);
        }
    }
}

void render3d_init(void) {
    if (!s_lut_ok) {
        for (int i = 0; i < 256; i++) s_sin_lut[i] = sinf((float)i * (2.0f * (float)M_PI / 256.0f));
        s_lut_ok = true;
    }
    s_time = 0.0f;
    s_kf[0] = (keyframe_t){-0.9f, -0.4f, 0.0f, 0.35f, 0.0f};
    s_kf[1] = (keyframe_t){ 0.0f,  0.5f, 0.0f, 0.50f, 1.5f};
    s_kf[2] = (keyframe_t){ 0.9f, -0.4f, 0.0f, 0.35f, 3.1f};
    s_kf[3] = (keyframe_t){ 0.0f, -0.5f, 0.3f, 0.42f, 4.7f};
    char buf[128];
    if (fs_read("anim3d.dat", buf, sizeof(buf)) == (int)(sizeof(s_kf) + 8)) {
        memcpy(s_kf, buf, sizeof(s_kf));
        s_kf_shape = (unsigned char)buf[sizeof(s_kf)] % 3;
        s_kf_col   = (unsigned char)buf[sizeof(s_kf) + 1] % 4;
    }
}

void render3d_free(void) {
    if (s_zbuf) { free(s_zbuf); s_zbuf = NULL; }
}

void render3d_draw(int cx, int cy, int cw, int ch) {
    if (!s_zbuf) {
        s_zbuf = heap_caps_malloc(MAX_ZB_W * MAX_ZB_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_zbuf) s_zbuf = malloc(MAX_ZB_W * MAX_ZB_H * sizeof(uint16_t));
    }
    int hud_h = 26;
    int vh = ch - hud_h;
    int vw = (cw > MAX_ZB_W) ? MAX_ZB_W : cw;
    if (vh > MAX_ZB_H) vh = MAX_ZB_H;
    if (!s_zbuf || vw < 40 || vh < 40) return;

    s_tri_count = 0;
    for (int i = 0; i < vw * vh; i++) s_zbuf[i] = 0xFFFF;
    gfx_fill_rect(cx, cy, vw, vh, RGB565(12, 16, 28));

    draw_floor(cx, cy, vw, vh);

    if (s_scene == 0) {
        // Scene 1: Pixar-style Luxo Lamp & Bouncing Star Ball
        float bt = fabsf(sinf(s_time * 2.2f));
        float squash = (bt < 0.16f) ? (0.72f + bt * 1.75f) : 1.0f;
        float bx = 0.72f, by = -1.0f + 0.36f * squash + bt * 1.15f, bz = 0.1f;
        draw_sphere(cx, cy, vw, vh, (vec3_t){bx, by, bz},
                    (vec3_t){0.36f / sqrtf(squash), 0.36f * squash, 0.36f / sqrtf(squash)},
                    10, 6, 245, 210, 50, 32.0f, true);

        // Articulated Luxo Lamp leaning toward the ball
        float lean = 0.25f + bt * 0.25f;
        vec3_t base0 = {-0.75f, -1.0f, 0.0f}, base1 = {-0.75f, -0.88f, 0.0f};
        vec3_t elbow = {-0.95f, -0.15f, 0.0f};
        vec3_t head  = {-0.35f + lean * 0.2f, 0.45f + bt * 0.2f, 0.0f};
        vec3_t shade_tip = {head.x + 0.34f, head.y - 0.22f - (1.0f - bt) * 0.12f, 0.05f};
        draw_cone(cx, cy, vw, vh, base0, base1, 0.38f, 0.32f, 8, 210, 215, 225);
        draw_cone(cx, cy, vw, vh, base1, elbow, 0.06f, 0.05f, 6, 200, 205, 215);
        draw_cone(cx, cy, vw, vh, elbow, head,  0.05f, 0.05f, 6, 200, 205, 215);
        draw_cone(cx, cy, vw, vh, head, shade_tip, 0.09f, 0.28f, 10, 220, 225, 235);
        draw_sphere(cx, cy, vw, vh, (vec3_t){(head.x + shade_tip.x) * 0.52f, (head.y + shade_tip.y) * 0.52f, 0.03f},
                    (vec3_t){0.11f, 0.11f, 0.11f}, 6, 4, 255, 240, 110, 0.0f, false);
    } else if (s_scene == 1) {
        // Scene 2: Shaded 3D Torus + Orbiting Cube
        int Rseg = 14, rseg = 8;
        float R = 0.85f, r = 0.32f;
        float rx = s_time * 0.9f, ry = s_time * 1.3f;
        float cx0 = cosf(rx), sx0 = sinf(rx), cy0 = cosf(ry), sy0 = sinf(ry);
        for (int i = 0; i < Rseg; i++) {
            float u0 = (float)i / Rseg * 2.0f * (float)M_PI;
            float u1 = (float)(i + 1) / Rseg * 2.0f * (float)M_PI;
            for (int j = 0; j < rseg; j++) {
                float v0 = (float)j / rseg * 2.0f * (float)M_PI;
                float v1 = (float)(j + 1) / rseg * 2.0f * (float)M_PI;
                float us[4] = {u0, u1, u1, u0}, vs[4] = {v0, v0, v1, v1};
                vec3_t q[4];
                for (int k = 0; k < 4; k++) {
                    float px = (R + r * cosf(vs[k])) * cosf(us[k]);
                    float py = r * sinf(vs[k]);
                    float pz = (R + r * cosf(vs[k])) * sinf(us[k]);
                    float y1 = py * cx0 - pz * sx0, z1 = py * sx0 + pz * cx0;
                    q[k] = (vec3_t){px * cy0 + z1 * sy0, y1 + 0.15f, -px * sy0 + z1 * cy0};
                }
                draw_tri(cx, cy, vw, vh, q[0], q[1], q[2], 65, 175, 245, 36.0f, true);
                draw_tri(cx, cy, vw, vh, q[0], q[2], q[3], 65, 175, 245, 36.0f, true);
            }
        }
        draw_box(cx, cy, vw, vh, (vec3_t){cosf(s_time * 1.8f) * 1.4f, 0.25f, sinf(s_time * 1.8f) * 1.4f},
                 (vec3_t){0.22f, 0.22f, 0.22f}, s_time * 2.0f, 245, 185, 55, 24.0f);
    } else if (s_scene == 2) {
        static const float prof_r[7] = {0.35f, 0.55f, 0.65f, 0.48f, 0.25f, 0.34f, 0.40f};
        static const float prof_y[7] = {-0.95f,-0.55f,-0.10f, 0.30f, 0.65f, 0.90f, 1.05f};
        int segs = 12;
        for (int i = 0; i < 6; i++) {
            for (int j = 0; j < segs; j++) {
                float a0 = (float)j / segs * 2.0f * (float)M_PI + s_time * 0.5f;
                float a1 = (float)(j + 1) / segs * 2.0f * (float)M_PI + s_time * 0.5f;
                vec3_t p0 = {prof_r[i] * cosf(a0), prof_y[i], prof_r[i] * sinf(a0)};
                vec3_t p1 = {prof_r[i] * cosf(a1), prof_y[i], prof_r[i] * sinf(a1)};
                vec3_t p2 = {prof_r[i+1] * cosf(a1), prof_y[i+1], prof_r[i+1] * sinf(a1)};
                vec3_t p3 = {prof_r[i+1] * cosf(a0), prof_y[i+1], prof_r[i+1] * sinf(a0)};
                draw_tri(cx, cy, vw, vh, p0, p1, p2, 230, 85, 70, 32.0f, true);
                draw_tri(cx, cy, vw, vh, p0, p2, p3, 230, 85, 70, 32.0f, true);
            }
        }
        draw_box(cx, cy, vw, vh, (vec3_t){cosf(s_time) * 1.2f, -0.3f, sinf(s_time) * 1.2f},
                 (vec3_t){0.2f, 0.2f, 0.2f}, s_time, 70, 220, 140, 20.0f);
    } else {
        // Scene 4: Interactive Keyframe Animation Studio
        keyframe_t cur;
        if (s_studio_edit) {
            cur = s_kf[s_kf_cur];
        } else {
            float ft = fmodf(s_time * 0.7f, 4.0f);
            int i0 = (int)ft & 3;
            int i1 = (i0 + 1) & 3;
            float u = ft - (int)ft;
            u = u * u * (3.0f - 2.0f * u); // smoothstep easing
            cur.x  = s_kf[i0].x  + (s_kf[i1].x  - s_kf[i0].x)  * u;
            cur.y  = s_kf[i0].y  + (s_kf[i1].y  - s_kf[i0].y)  * u;
            cur.z  = s_kf[i0].z  + (s_kf[i1].z  - s_kf[i0].z)  * u;
            cur.sc = s_kf[i0].sc + (s_kf[i1].sc - s_kf[i0].sc) * u;
            cur.ry = s_kf[i0].ry + (s_kf[i1].ry - s_kf[i0].ry) * u;
        }
        static const uint8_t cols[4][3] = {{235,65,65},{65,165,245},{245,200,55},{65,220,120}};
        uint8_t cr = cols[s_kf_col][0], cg = cols[s_kf_col][1], cb = cols[s_kf_col][2];
        if (s_kf_shape == 0) {
            draw_box(cx, cy, vw, vh, (vec3_t){cur.x, cur.y, cur.z},
                     (vec3_t){cur.sc, cur.sc, cur.sc}, cur.ry, cr, cg, cb, 28.0f);
        } else if (s_kf_shape == 1) {
            draw_sphere(cx, cy, vw, vh, (vec3_t){cur.x, cur.y, cur.z},
                        (vec3_t){cur.sc, cur.sc, cur.sc}, 10, 6, cr, cg, cb, 32.0f, false);
        } else {
            draw_cone(cx, cy, vw, vh, (vec3_t){cur.x, cur.y - cur.sc, cur.z},
                      (vec3_t){cur.x, cur.y + cur.sc, cur.z}, cur.sc * 0.9f, 0.02f, 10, cr, cg, cb);
        }
        if (s_studio_edit) {
            gfx_text(cx + 4, cy + 4, "Click stage to pose K", COL_YELLOW, 0, true);
        }
    }

    // HUD
    int hy = cy + vh;
    const theme_t *th = theme_get();
    gfx_fill_rect(cx, hy, cw, hud_h, th->taskbar);
    gfx_hline(cx, hy, cw, th->win_border);

    char buf[32];
    const char *snames[4] = { "Luxo", "Torus", "Lathe", "Studio" };
    if (s_scene < 3) {
        snprintf(buf, sizeof(buf), "%s %dtri", snames[s_scene], s_tri_count);
        gfx_text(cx + 4, hy + 2, buf, COL_CYAN, 0, true);
        gfx_text(cx + cw - 52, hy + 2, s_wire ? "[WIRE]" : "[SHADE]", COL_YELLOW, 0, true);
        int by = hy + 12;
        const char *btns[6] = { "Luxo", "Torus", "Lathe", "Anim", "Wire", ">" };
        int bxs[6] = { 4, 38, 76, 114, 152, 188 };
        int bws[6] = { 32, 36, 36, 36, 34, 22 };
        for (int i = 0; i < 6; i++) {
            bool act = (i == s_scene) || (i == 4 && s_wire);
            gfx_fill_rect(cx + bxs[i], by, bws[i], 12, act ? th->accent : th->accent_dark);
            gfx_text(cx + bxs[i] + 3, by + 2, btns[i], COL_WHITE, 0, true);
        }
    } else {
        gfx_text(cx + 4, hy + 2, s_studio_edit ? "EDIT" : "PLAY", s_studio_edit ? COL_YELLOW : COL_GREEN, 0, true);
        const char *tbtns[4] = { s_studio_edit ? "Play" : "Edit", "Shp", "Col", "Save" };
        int tbxs[4] = { 40, 76, 108, 140 };
        for (int i = 0; i < 4; i++) {
            gfx_fill_rect(cx + tbxs[i], hy + 1, 30, 10, th->accent_dark);
            gfx_text(cx + tbxs[i] + 3, hy + 2, tbtns[i], COL_WHITE, 0, true);
        }
        int by = hy + 12;
        const char *bbtns[8] = { "Luxo", "Torus", "Lathe", "Anim", "K1", "K2", "K3", "K4" };
        int bbxs[8] = { 4, 36, 72, 108, 144, 166, 188, 210 };
        int bbws[8] = { 30, 34, 34, 34, 20, 20, 20, 20 };
        for (int i = 0; i < 8; i++) {
            bool act = (i == 3) || (i >= 4 && (i - 4) == s_kf_cur);
            gfx_fill_rect(cx + bbxs[i], by, bbws[i], 12, act ? th->accent : th->accent_dark);
            gfx_text(cx + bbxs[i] + 2, by + 2, bbtns[i], COL_WHITE, 0, true);
        }
    }
}

void render3d_click(int cx, int cy, int cw, int ch, int mx, int my) {
    int vh = ch - 26;
    if (vh > MAX_ZB_H) vh = MAX_ZB_H;
    int vw = (cw > MAX_ZB_W) ? MAX_ZB_W : cw;
    int rx = mx - cx, ry = my - cy;
    if (ry >= 0 && ry < vh) {
        if (s_scene == 3 && s_studio_edit) {
            s_kf[s_kf_cur].x = ((float)rx / (float)vw - 0.5f) * 2.6f;
            s_kf[s_kf_cur].y = (0.52f - (float)ry / (float)vh) * 2.2f;
            s_kf[s_kf_cur].ry += 0.6f;
            vdisp_beep(660, 20);
        } else {
            s_paused = !s_paused;
        }
        return;
    }
    if (s_scene < 3) {
        if (ry >= vh + 12) {
            if (rx >= 4 && rx < 36) s_scene = 0;
            else if (rx >= 38 && rx < 74) s_scene = 1;
            else if (rx >= 76 && rx < 112) s_scene = 2;
            else if (rx >= 114 && rx < 150) s_scene = 3;
            else if (rx >= 152 && rx < 186) s_wire = !s_wire;
            else if (rx >= 188 && rx < 210) s_cam_yaw += 0.22f;
        }
    } else {
        if (ry >= vh && ry < vh + 12) {
            if (rx >= 40 && rx < 70) { s_studio_edit = !s_studio_edit; s_time = 0.0f; }
            else if (rx >= 76 && rx < 106) s_kf_shape = (s_kf_shape + 1) % 3;
            else if (rx >= 108 && rx < 138) s_kf_col = (s_kf_col + 1) % 4;
            else if (rx >= 140 && rx < 170) {
                char buf[sizeof(s_kf) + 8];
                memset(buf, 0, sizeof(buf));
                memcpy(buf, s_kf, sizeof(s_kf));
                buf[sizeof(s_kf)] = (char)s_kf_shape;
                buf[sizeof(s_kf) + 1] = (char)s_kf_col;
                fs_write("anim3d.dat", buf, sizeof(buf));
                vdisp_beep(880, 40);
            }
        } else if (ry >= vh + 12) {
            if (rx >= 4 && rx < 34) s_scene = 0;
            else if (rx >= 36 && rx < 70) s_scene = 1;
            else if (rx >= 72 && rx < 106) s_scene = 2;
            else if (rx >= 108 && rx < 142) s_scene = 3;
            else if (rx >= 144 && rx < 164) s_kf_cur = 0;
            else if (rx >= 166 && rx < 186) s_kf_cur = 1;
            else if (rx >= 188 && rx < 208) s_kf_cur = 2;
            else if (rx >= 210 && rx < 230) s_kf_cur = 3;
        }
    }
}

bool render3d_key(uint8_t ch) {
    if (ch == '1') { s_scene = 0; return true; }
    if (ch == '2') { s_scene = 1; return true; }
    if (ch == '3') { s_scene = 2; return true; }
    if (ch == '4') { s_scene = 3; return true; }
    if (ch == 'w' || ch == 'W') { s_wire = !s_wire; return true; }
    if (ch == ' ') {
        if (s_scene == 3) { s_studio_edit = !s_studio_edit; s_time = 0.0f; }
        else s_paused = !s_paused;
        return true;
    }
    if (ch == 0x13 || ch == 'a') { s_cam_yaw -= 0.18f; return true; }
    if (ch == 0x14 || ch == 'd') { s_cam_yaw += 0.18f; return true; }
    if (ch == 0x11) { s_cam_pitch += 0.12f; return true; }
    if (ch == 0x12) { s_cam_pitch -= 0.12f; return true; }
    return false;
}

bool render3d_tick(void) {
    if (s_paused) return false;
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_last_ms < 55) return false;
    s_last_ms = now;
    s_time += 0.09f;
    return true;
}
