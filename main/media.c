#include "media.h"
#include "media_samples.h"
#include "gfx.h"
#include "theme.h"
#include "fs.h"
#include "vdisp.h"
#include "esp32s3/rom/tjpgd.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_MEDIA_FILES 12
#define JPG_BUF_MAX (128 * 1024)
#define TJPGD_WORK_SZ 4096

static int s_tab = 0; // 0=Audio, 1=Photo, 2=Video

// --- Audio (.wav PCM) ---
EXT_RAM_BSS_ATTR static char s_wavs[MAX_MEDIA_FILES][FS_NAME_LEN];
static int   s_wav_cnt = 0, s_wav_idx = 0;
static FILE *s_wav_fp = NULL;
static uint32_t s_wav_rate = 11025, s_wav_data_sz = 0, s_wav_pos = 0;
static uint16_t s_wav_ch = 1, s_wav_bps = 16;
static bool  s_aud_play = false;
static uint64_t s_aud_ms = 0;
static uint8_t s_eq[12] = {0};

// --- Photo (.jpg/.jpeg/.bmp) ---
EXT_RAM_BSS_ATTR static char s_pics[MAX_MEDIA_FILES][FS_NAME_LEN];
static int   s_pic_cnt = 0, s_pic_idx = 0;
static uint16_t *s_pic_fb = NULL;
static int   s_pic_w = 0, s_pic_h = 0, s_pic_loaded = -1;

// --- Video (.mjp/.mjpeg) ---
EXT_RAM_BSS_ATTR static char s_vids[MAX_MEDIA_FILES][FS_NAME_LEN];
static int   s_vid_cnt = 0, s_vid_idx = 0, s_vid_frame = 0;
static FILE *s_vid_fp = NULL;
static bool  s_vid_play = false;
static uint64_t s_vid_ms = 0;

static uint8_t *s_jpg_buf = NULL;
static uint8_t *s_jpg_work = NULL;

static bool ends_with_ci(const char *s, const char *ext) {
    size_t ls = strlen(s), le = strlen(ext);
    return (ls > le && strcasecmp(s + ls - le, ext) == 0);
}

static void scan_media(void) {
    fs_entry_t entries[FS_MAX_FILES];
    int n = fs_list(entries, FS_MAX_FILES);
    s_wav_cnt = s_pic_cnt = s_vid_cnt = 0;
    for (int i = 0; i < n; i++) {
        const char *nm = entries[i].name;
        if (ends_with_ci(nm, ".wav") && s_wav_cnt < MAX_MEDIA_FILES) {
            snprintf(s_wavs[s_wav_cnt++], FS_NAME_LEN, "%.*s", FS_NAME_LEN - 1, nm);
        } else if ((ends_with_ci(nm, ".jpg") || ends_with_ci(nm, ".jpeg") || ends_with_ci(nm, ".bmp")) && s_pic_cnt < MAX_MEDIA_FILES) {
            snprintf(s_pics[s_pic_cnt++], FS_NAME_LEN, "%.*s", FS_NAME_LEN - 1, nm);
        } else if ((ends_with_ci(nm, ".mjp") || ends_with_ci(nm, ".mjpeg")) && s_vid_cnt < MAX_MEDIA_FILES) {
            snprintf(s_vids[s_vid_cnt++], FS_NAME_LEN, "%.*s", FS_NAME_LEN - 1, nm);
        }
    }
    if (s_wav_idx >= s_wav_cnt) s_wav_idx = 0;
    if (s_pic_idx >= s_pic_cnt) s_pic_idx = 0;
    if (s_vid_idx >= s_vid_cnt) s_vid_idx = 0;
}

static void seed_demo_wav(void) {
    FILE *chk = fopen("/fs/synth.wav", "rb");
    if (chk) { fclose(chk); return; }
    FILE *f = fopen("/fs/synth.wav", "wb");
    if (!f) return;
    uint32_t rate = 11025, secs = 3, nsamp = rate * secs, dsz = nsamp * 2, fsz = 36 + dsz;
    uint8_t hdr[44] = {
        'R','I','F','F', (uint8_t)fsz,(uint8_t)(fsz>>8),(uint8_t)(fsz>>16),(uint8_t)(fsz>>24),
        'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 1,0,
        (uint8_t)rate,(uint8_t)(rate>>8),0,0, (uint8_t)(rate*2),(uint8_t)((rate*2)>>8),(uint8_t)((rate*2)>>16),0,
        2,0, 16,0, 'd','a','t','a',
        (uint8_t)dsz,(uint8_t)(dsz>>8),(uint8_t)(dsz>>16),(uint8_t)(dsz>>24)
    };
    fwrite(hdr, 1, 44, f);
    int16_t buf[256];
    static const float chord[4] = {220.0f, 277.18f, 329.63f, 440.0f};
    for (uint32_t i = 0; i < nsamp; i += 256) {
        uint32_t cnt = (nsamp - i < 256) ? (nsamp - i) : 256;
        for (uint32_t k = 0; k < cnt; k++) {
            float t = (float)(i + k) / (float)rate;
            int step = (int)(t * 4.0f) & 3;
            float env = expf(-fmodf(t, 0.25f) * 6.0f);
            float s = sinf(2.0f * (float)M_PI * chord[step] * t) * 0.45f
                    + sinf(2.0f * (float)M_PI * (chord[step] * 0.5f) * t) * 0.35f
                    + sinf(2.0f * (float)M_PI * 110.0f * t) * 0.20f;
            buf[k] = (int16_t)(s * env * 14000.0f);
        }
        fwrite(buf, 2, cnt, f);
    }
    fclose(f);
}

// --- ROM TJpgDec callbacks ---
typedef struct {
    const uint8_t *src;
    size_t len, pos;
    uint16_t *dst;
    int dst_w, dst_h;
} jpg_ctx_t;

static UINT jpg_in_fn(JDEC *jd, BYTE *buff, UINT nbyte) {
    jpg_ctx_t *ctx = (jpg_ctx_t *)jd->device;
    size_t rem = ctx->len - ctx->pos;
    if (nbyte > rem) nbyte = (UINT)rem;
    if (buff) memcpy(buff, ctx->src + ctx->pos, nbyte);
    ctx->pos += nbyte;
    return nbyte;
}

static UINT jpg_out_fn(JDEC *jd, void *bitmap, JRECT *rect) {
    jpg_ctx_t *ctx = (jpg_ctx_t *)jd->device;
    const uint8_t *rgb = (const uint8_t *)bitmap;
    for (int y = rect->top; y <= rect->bottom; y++) {
        for (int x = rect->left; x <= rect->right; x++) {
            if (x < ctx->dst_w && y < ctx->dst_h) {
                ctx->dst[y * ctx->dst_w + x] = RGB565(rgb[0], rgb[1], rgb[2]);
            }
            rgb += 3;
        }
    }
    return 1;
}

static bool decode_jpeg_mem(const uint8_t *data, size_t len, uint16_t *dst, int max_w, int max_h, int *out_w, int *out_h) {
    if (!s_jpg_work) return false;
    JDEC jdec;
    jpg_ctx_t ctx = { .src = data, .len = len, .pos = 0, .dst = dst, .dst_w = max_w, .dst_h = max_h };
    if (jd_prepare(&jdec, jpg_in_fn, s_jpg_work, TJPGD_WORK_SZ, &ctx) != JDR_OK) return false;
    uint8_t scale = 0;
    while (scale < 3 && (((int)jdec.width >> scale) > max_w || ((int)jdec.height >> scale) > max_h)) scale++;
    *out_w = (int)jdec.width >> scale;
    *out_h = (int)jdec.height >> scale;
    if (*out_w > max_w) *out_w = max_w;
    if (*out_h > max_h) *out_h = max_h;
    return jd_decomp(&jdec, jpg_out_fn, scale) == JDR_OK;
}

static void load_photo(int idx) {
    if (idx < 0 || idx >= s_pic_cnt || !s_pic_fb || !s_jpg_buf) return;
    s_pic_loaded = idx;
    s_pic_w = s_pic_h = 0;
    char path[36];
    snprintf(path, sizeof(path), "/fs/%s", s_pics[idx]);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(s_jpg_buf, 1, JPG_BUF_MAX, f);
    fclose(f);
    if (n < 16) return;

    if (ends_with_ci(s_pics[idx], ".bmp") && s_jpg_buf[0] == 'B' && s_jpg_buf[1] == 'M' && n > 54) {
        int off = s_jpg_buf[10] | (s_jpg_buf[11] << 8);
        int bw = s_jpg_buf[18] | (s_jpg_buf[19] << 8);
        int bh = s_jpg_buf[22] | (s_jpg_buf[23] << 8);
        if (s_jpg_buf[28] == 24 && bw > 0 && bh > 0 && bw <= 248 && bh <= 144) {
            int row_sz = ((bw * 3 + 3) & ~3);
            for (int r = 0; r < bh; r++) {
                int pos = off + (bh - 1 - r) * row_sz;
                if (pos + bw * 3 > (int)n) break;
                for (int c = 0; c < bw; c++) {
                    s_pic_fb[r * 248 + c] = RGB565(s_jpg_buf[pos + c*3 + 2], s_jpg_buf[pos + c*3 + 1], s_jpg_buf[pos + c*3]);
                }
            }
            s_pic_w = bw; s_pic_h = bh;
        }
    } else {
        decode_jpeg_mem(s_jpg_buf, n, s_pic_fb, 248, 144, &s_pic_w, &s_pic_h);
    }
}

static void open_wav(int idx) {
    if (s_wav_fp) { fclose(s_wav_fp); s_wav_fp = NULL; }
    s_wav_pos = s_wav_data_sz = 0;
    if (idx < 0 || idx >= s_wav_cnt) return;
    char path[36];
    snprintf(path, sizeof(path), "/fs/%s", s_wavs[idx]);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint8_t hdr[44];
    if (fread(hdr, 1, 44, f) != 44 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(f); return;
    }
    s_wav_ch = hdr[22] | (hdr[23] << 8);
    s_wav_rate = hdr[24] | (hdr[25] << 8) | (hdr[26] << 16) | (hdr[27] << 24);
    s_wav_bps = hdr[34] | (hdr[35] << 8);
    s_wav_data_sz = hdr[40] | (hdr[41] << 8) | (hdr[42] << 16) | (hdr[43] << 24);
    if (s_wav_rate < 4000 || s_wav_rate > 48000) s_wav_rate = 11025;
    s_wav_fp = f;
}

static bool read_next_mjpeg_frame(void) {
    if (!s_vid_fp || !s_jpg_buf || !s_pic_fb) return false;
    int c1 = fgetc(s_vid_fp), c2 = fgetc(s_vid_fp);
    while (c1 != EOF && c2 != EOF) {
        if (c1 == 0xFF && c2 == 0xD8) break;
        c1 = c2; c2 = fgetc(s_vid_fp);
    }
    if (c1 != 0xFF || c2 != 0xD8) { fseek(s_vid_fp, 0, SEEK_SET); s_vid_frame = 0; return false; }
    size_t len = 0;
    s_jpg_buf[len++] = 0xFF; s_jpg_buf[len++] = 0xD8;
    int prev = 0, cur;
    while (len < JPG_BUF_MAX - 2 && (cur = fgetc(s_vid_fp)) != EOF) {
        s_jpg_buf[len++] = (uint8_t)cur;
        if (prev == 0xFF && cur == 0xD9) break;
        prev = cur;
    }
    s_vid_frame++;
    return decode_jpeg_mem(s_jpg_buf, len, s_pic_fb, 248, 144, &s_pic_w, &s_pic_h);
}

static void seed_blob(const char *path, const uint8_t *data, size_t len) {
    FILE *chk = fopen(path, "rb");
    if (chk) { fclose(chk); return; }
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(data, 1, len, f); fclose(f); }
}

static void ensure_media_bufs(void) {
    if (!s_pic_fb)   s_pic_fb   = heap_caps_malloc(248 * 144 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_jpg_buf)  s_jpg_buf  = heap_caps_malloc(JPG_BUF_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_jpg_work) s_jpg_work = heap_caps_malloc(TJPGD_WORK_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void media_init(void) {
    seed_demo_wav();
    seed_blob("/fs/sunset.jpg", s_sunset_jpg, sizeof(s_sunset_jpg));
    seed_blob("/fs/galaxy.jpg", s_galaxy_jpg, sizeof(s_galaxy_jpg));
    seed_blob("/fs/demo.mjp",   s_demo_mjp,   sizeof(s_demo_mjp));
    scan_media();
}

void media_free(void) {
    s_aud_play = false; s_vid_play = false;
    if (s_wav_fp) { fclose(s_wav_fp); s_wav_fp = NULL; }
    if (s_vid_fp) { fclose(s_vid_fp); s_vid_fp = NULL; }
    if (s_pic_fb)   { free(s_pic_fb);   s_pic_fb = NULL; }
    if (s_jpg_buf)  { free(s_jpg_buf);  s_jpg_buf = NULL; }
    if (s_jpg_work) { free(s_jpg_work); s_jpg_work = NULL; }
    s_pic_loaded = -1;
}

void media_draw(int cx, int cy, int cw, int ch) {
    ensure_media_bufs();
    const theme_t *th = theme_get();
    const char *tabs[3] = { "Audio", "Photo", "Video" };
    for (int i = 0; i < 3; i++) {
        gfx_fill_rect(cx + 4 + i * 54, cy + 3, 50, 14, (s_tab == i) ? th->accent : th->taskbar);
        gfx_draw_rect(cx + 4 + i * 54, cy + 3, 50, 14, th->win_border);
        gfx_text(cx + 12 + i * 54, cy + 6, tabs[i], COL_WHITE, 0, true);
    }
    gfx_fill_rect(cx + cw - 42, cy + 3, 38, 14, th->accent_dark);
    gfx_text(cx + cw - 39, cy + 6, "Scan", COL_WHITE, 0, true);

    if (s_tab == 0) {
        if (s_wav_cnt == 0) {
            gfx_text(cx + 8, cy + 30, "No .wav in /fs", COL_RED, 0, true);
        } else {
            char buf[36];
            snprintf(buf, sizeof(buf), "WAV: %s (%luHz)", s_wavs[s_wav_idx], (unsigned long)s_wav_rate);
            gfx_text(cx + 8, cy + 24, buf, COL_CYAN, 0, true);
            uint32_t pct = s_wav_data_sz ? (s_wav_pos * 100) / s_wav_data_sz : 0;
            snprintf(buf, sizeof(buf), "PCM %u%% (%u/%u KB)", (unsigned)pct, (unsigned)(s_wav_pos / 1024), (unsigned)(s_wav_data_sz / 1024));
            gfx_text(cx + 8, cy + 36, buf, th->text_dim, 0, true);
        }
        int ex = cx + 8, ey = cy + 50, ew = cw - 16, eh = ch - 82;
        gfx_fill_rect(ex, ey, ew, eh, COL_BLACK);
        gfx_draw_rect(ex, ey, ew, eh, th->win_border);
        int bw = (ew - 14) / 12;
        for (int i = 0; i < 12; i++) {
            int bh = (s_eq[i] * (eh - 6)) / 100;
            uint16_t bc = (bh > (eh * 2) / 3) ? COL_RED : (bh > eh / 3 ? COL_YELLOW : COL_GREEN);
            if (bh > 1) gfx_fill_rect(ex + 6 + i * bw, ey + eh - 3 - bh, bw - 3, bh, bc);
        }
        int by = cy + ch - 22;
        const char *btns[4] = { "Prev", s_aud_play ? "Pause" : "Play", "Next", "Stop" };
        for (int i = 0; i < 4; i++) {
            gfx_fill_rect(cx + 8 + i * 58, by, 52, 16, (i == 1 && s_aud_play) ? COL_GREEN : th->accent_dark);
            gfx_text(cx + 16 + i * 58, by + 4, btns[i], (i == 1 && s_aud_play) ? COL_BLACK : COL_WHITE, 0, true);
        }
    } else if (s_tab == 1) {
        int vx = cx + 6, vy = cy + 20, vw = cw - 12, vh = ch - 46;
        gfx_fill_rect(vx, vy, vw, vh, COL_BLACK);
        gfx_draw_rect(vx, vy, vw, vh, th->win_border);
        if (s_pic_cnt == 0) {
            gfx_text(vx + 8, vy + 24, "No .jpg/.bmp in /fs", COL_YELLOW, 0, true);
            gfx_text(vx + 8, vy + 38, "Upload via Web Portal!", th->text_dim, 0, true);
        } else {
            if (s_pic_loaded != s_pic_idx) load_photo(s_pic_idx);
            if (s_pic_w > 0 && s_pic_h > 0 && s_pic_fb) {
                int ox = vx + (vw - s_pic_w) / 2, oy = vy + (vh - s_pic_h) / 2;
                uint16_t *fb = gfx_framebuffer();
                for (int r = 0; r < s_pic_h && oy + r < vy + vh - 1; r++) {
                    if (oy + r <= vy) continue;
                    memcpy(&fb[(oy + r) * SCREEN_W + ox], &s_pic_fb[r * 248], (size_t)s_pic_w * 2);
                }
            }
            char buf[32];
            snprintf(buf, sizeof(buf), "%s %dx%d", s_pics[s_pic_idx], s_pic_w, s_pic_h);
            gfx_text(vx + 4, vy + vh - 10, buf, COL_CYAN, 0, true);
        }
        int by = cy + ch - 22;
        const char *btns[2] = { "Prev", "Next" };
        for (int i = 0; i < 2; i++) {
            gfx_fill_rect(cx + 8 + i * 64, by, 56, 16, th->accent_dark);
            gfx_text(cx + 20 + i * 64, by + 4, btns[i], COL_WHITE, 0, true);
        }
    } else {
        int vx = cx + 6, vy = cy + 20, vw = cw - 12, vh = ch - 46;
        gfx_fill_rect(vx, vy, vw, vh, COL_BLACK);
        gfx_draw_rect(vx, vy, vw, vh, th->win_border);
        if (s_vid_cnt == 0) {
            gfx_text(vx + 8, vy + 24, "No .mjp/.mjpeg in /fs", COL_YELLOW, 0, true);
            gfx_text(vx + 8, vy + 38, "Upload MJPEG via Web!", th->text_dim, 0, true);
        } else {
            if (s_pic_w > 0 && s_pic_h > 0 && s_pic_fb) {
                int ox = vx + (vw - s_pic_w) / 2, oy = vy + (vh - s_pic_h) / 2;
                uint16_t *fb = gfx_framebuffer();
                for (int r = 0; r < s_pic_h && oy + r < vy + vh - 1; r++) {
                    if (oy + r <= vy) continue;
                    memcpy(&fb[(oy + r) * SCREEN_W + ox], &s_pic_fb[r * 248], (size_t)s_pic_w * 2);
                }
            }
            char buf[32];
            snprintf(buf, sizeof(buf), "%s F:%d", s_vids[s_vid_idx], s_vid_frame);
            gfx_text(vx + 4, vy + 4, buf, COL_WHITE, 0, true);
        }
        int by = cy + ch - 22;
        const char *btns[3] = { s_vid_play ? "Pause" : "Play", "Step>", "Next" };
        for (int i = 0; i < 3; i++) {
            gfx_fill_rect(cx + 8 + i * 64, by, 56, 16, (i == 0 && s_vid_play) ? COL_GREEN : th->accent_dark);
            gfx_text(cx + 16 + i * 64, by + 4, btns[i], (i == 0 && s_vid_play) ? COL_BLACK : COL_WHITE, 0, true);
        }
    }
}

void media_click(int cx, int cy, int cw, int ch, int mx, int my) {
    ensure_media_bufs();
    if (my >= cy + 3 && my < cy + 17) {
        if (mx >= cx + cw - 42) { scan_media(); s_pic_loaded = -1; vdisp_beep(660, 20); return; }
        int ti = (mx - (cx + 4)) / 54;
        if (ti >= 0 && ti < 3) {
            s_tab = ti; scan_media();
            if (s_tab == 1) s_pic_loaded = -1;
            if (s_tab == 2 && s_vid_cnt > 0 && !s_vid_fp) {
                char path[36]; snprintf(path, sizeof(path), "/fs/%s", s_vids[s_vid_idx]);
                s_vid_fp = fopen(path, "rb"); s_vid_frame = 0;
                read_next_mjpeg_frame();
            }
            vdisp_beep(700, 20);
        }
        return;
    }
    int by = cy + ch - 22;
    if (my < by || my >= by + 16) return;

    if (s_tab == 0 && s_wav_cnt > 0) {
        int bi = (mx - (cx + 8)) / 58;
        if (bi == 0) { s_wav_idx = (s_wav_idx + s_wav_cnt - 1) % s_wav_cnt; open_wav(s_wav_idx); }
        else if (bi == 1) { if (!s_wav_fp) open_wav(s_wav_idx); s_aud_play = !s_aud_play; s_aud_ms = 0; }
        else if (bi == 2) { s_wav_idx = (s_wav_idx + 1) % s_wav_cnt; open_wav(s_wav_idx); }
        else if (bi == 3) { s_aud_play = false; open_wav(s_wav_idx); memset(s_eq, 0, sizeof(s_eq)); }
    } else if (s_tab == 1 && s_pic_cnt > 0) {
        int bi = (mx - (cx + 8)) / 64;
        if (bi == 0) s_pic_idx = (s_pic_idx + s_pic_cnt - 1) % s_pic_cnt;
        else if (bi == 1) s_pic_idx = (s_pic_idx + 1) % s_pic_cnt;
    } else if (s_tab == 2 && s_vid_cnt > 0) {
        int bi = (mx - (cx + 8)) / 64;
        if (!s_vid_fp) {
            char path[36]; snprintf(path, sizeof(path), "/fs/%s", s_vids[s_vid_idx]);
            s_vid_fp = fopen(path, "rb"); s_vid_frame = 0;
        }
        if (bi == 0) s_vid_play = !s_vid_play;
        else if (bi == 1) { s_vid_play = false; read_next_mjpeg_frame(); }
        else if (bi == 2) {
            if (s_vid_fp) { fclose(s_vid_fp); s_vid_fp = NULL; }
            s_vid_idx = (s_vid_idx + 1) % s_vid_cnt; s_vid_frame = 0;
        }
    }
}

bool media_key(uint8_t ch) {
    if (ch == ' ') {
        if (s_tab == 0) { if (!s_wav_fp) open_wav(s_wav_idx); s_aud_play = !s_aud_play; }
        else if (s_tab == 2) s_vid_play = !s_vid_play;
        return true;
    }
    return false;
}

bool media_tick(void) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    bool dirty = false;

    if (s_aud_play && s_wav_fp) {
        uint32_t chunk_ms = (512 * 1000) / s_wav_rate;
        if (s_aud_ms == 0 || now - s_aud_ms >= chunk_ms) {
            s_aud_ms = now;
            int16_t pcm[512];
            size_t got = fread(pcm, 2, 512, s_wav_fp);
            if (got == 0) {
                fseek(s_wav_fp, 44, SEEK_SET);
                s_wav_pos = 0;
                got = fread(pcm, 2, 512, s_wav_fp);
            }
            if (got > 0) {
                s_wav_pos += (uint32_t)(got * 2);
                vdisp_send_pcm(pcm, (uint16_t)got, (uint16_t)s_wav_rate);
                for (int i = 0; i < 12; i++) {
                    int idx = (i * (int)got) / 12;
                    int amp = abs(pcm[idx]) / 180;
                    s_eq[i] = (uint8_t)(amp > 98 ? 98 : amp);
                }
                if (s_tab == 0) dirty = true;
            }
        }
    }
    if (s_tab == 2 && s_vid_play && s_vid_fp && now - s_vid_ms >= 65) {
        s_vid_ms = now;
        if (read_next_mjpeg_frame()) dirty = true;
    }
    return dirty;
}
