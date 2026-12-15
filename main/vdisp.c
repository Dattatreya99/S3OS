#include "vdisp.h"
#include "gfx.h"
#include "fs.h"
#include "theme.h"
#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#define PROTO_MAGIC_0 0xAA
#define PROTO_MAGIC_1 0x55
#define CMD_RECT_RLE  0x01
#define CMD_BEEP      0x02
#define CMD_HTTP_REQ  0x03
#define CMD_FILE_PULL 0x04
#define CMD_WEB_GFX   0x05
#define CMD_PCM_AUDIO 0x06

// Worst-case RLE buffer + previous-frame delta buffer in PSRAM
static uint8_t *s_tx_buf = NULL;
static uint16_t *s_prev_fb = NULL;
static size_t s_tx_cap = 0;
static uint32_t s_frames_sent = 0;
static uint32_t s_bytes_sent = 0;
static bool s_host_connected = false;
static bool s_force_full = true;

// Incoming packet state machine
static uint8_t s_rx_pkt[9];
static int s_rx_pos = 0;

bool vdisp_init(void) {
    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 8192,
        .tx_buffer_size = 4096,
    };
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) {
        return false;
    }

    s_tx_cap = SCREEN_W * SCREEN_H * 2 + (SCREEN_W * SCREEN_H) / 64 + 64;
    s_tx_buf = heap_caps_malloc(s_tx_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_tx_buf) {
        s_tx_buf = heap_caps_malloc(s_tx_cap, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    s_prev_fb = heap_caps_malloc(SCREEN_W * SCREEN_H * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_force_full = true;
    return s_tx_buf != NULL;
}

static bool write_all(const uint8_t *data, size_t len) {
    size_t off = 0;
    int retries = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 1024) chunk = 1024;
        int written = usb_serial_jtag_write_bytes(data + off, chunk, pdMS_TO_TICKS(25));
        if (written > 0) {
            off += (size_t)written;
            retries = 0;
        } else {
            if (++retries > 20) {
                s_host_connected = false;
                return false; // Host disconnected
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
    }
    return true;
}

// Zero-division sequential PackBits-style RGB565 RLE over a 2D rect
static size_t rle_encode_rect(int x, int y, int w, int h, uint8_t *out) {
    const uint16_t *fb = gfx_framebuffer();
    const int skip = SCREEN_W - w;
    const uint16_t *p = fb + y * SCREEN_W + x;
    int col = 0, rem = w * h;
    size_t op = 0;

    while (rem > 0) {
        uint16_t c0 = *p;
        const uint16_t *rp = p;
        int rcol = col, run = 0;
        while (run < rem && run < 129 && *rp == c0) {
            run++;
            rp++;
            if (++rcol == w) { rcol = 0; rp += skip; }
        }
        if (run >= 2) {
            out[op++] = (uint8_t)(128 + (run - 2));
            out[op++] = (uint8_t)(c0 & 0xFF);
            out[op++] = (uint8_t)(c0 >> 8);
            p = rp; col = rcol; rem -= run;
        } else {
            size_t hdr_pos = op++;
            int lit = 0;
            while (lit < rem && lit < 128) {
                uint16_t cur = *p;
                if (lit > 0 && rem - lit >= 2) {
                    const uint16_t *np = p + 1 + ((col + 1 == w) ? skip : 0);
                    if (*np == cur) break;
                }
                out[op++] = (uint8_t)(cur & 0xFF);
                out[op++] = (uint8_t)(cur >> 8);
                lit++;
                p++;
                if (++col == w) { col = 0; p += skip; }
            }
            out[hdr_pos] = (uint8_t)(lit - 1);
            rem -= lit;
        }
    }
    return op;
}

void vdisp_flush(void) {
    if (!s_host_connected) return;
    int cnt = gfx_dirty_count();
    if (cnt == 0) return;

    const uint16_t *fb = gfx_framebuffer();
    for (int i = 0; i < cnt; i++) {
        int x, y, w, h;
        if (!gfx_get_dirty_at(i, &x, &y, &w, &h)) continue;

        if (s_prev_fb && !s_force_full) {
            int min_x = x + w, max_x = x - 1, min_y = y + h, max_y = y - 1;
            for (int ry = y; ry < y + h; ry++) {
                const uint16_t *crow = fb + ry * SCREEN_W + x;
                uint16_t *prow = s_prev_fb + ry * SCREEN_W + x;
                for (int rx = 0; rx < w; rx++) {
                    if (crow[rx] != prow[rx]) {
                        if (x + rx < min_x) min_x = x + rx;
                        if (x + rx > max_x) max_x = x + rx;
                        if (ry < min_y) min_y = ry;
                        if (ry > max_y) max_y = ry;
                    }
                }
            }
            if (max_x < min_x || max_y < min_y) continue; // unchanged!
            x = min_x; y = min_y; w = max_x - min_x + 1; h = max_y - min_y + 1;
        }

        if (s_prev_fb) {
            for (int ry = y; ry < y + h; ry++) {
                memcpy(s_prev_fb + ry * SCREEN_W + x, fb + ry * SCREEN_W + x, (size_t)w * sizeof(uint16_t));
            }
        }

        size_t rle_len = rle_encode_rect(x, y, w, h, s_tx_buf + 15);
        s_tx_buf[0] = PROTO_MAGIC_0;
        s_tx_buf[1] = PROTO_MAGIC_1;
        s_tx_buf[2] = CMD_RECT_RLE;
        s_tx_buf[3] = (uint8_t)(x & 0xFF);
        s_tx_buf[4] = (uint8_t)(x >> 8);
        s_tx_buf[5] = (uint8_t)(y & 0xFF);
        s_tx_buf[6] = (uint8_t)(y >> 8);
        s_tx_buf[7] = (uint8_t)(w & 0xFF);
        s_tx_buf[8] = (uint8_t)(w >> 8);
        s_tx_buf[9] = (uint8_t)(h & 0xFF);
        s_tx_buf[10] = (uint8_t)(h >> 8);
        s_tx_buf[11] = (uint8_t)(rle_len & 0xFF);
        s_tx_buf[12] = (uint8_t)((rle_len >> 8) & 0xFF);
        s_tx_buf[13] = (uint8_t)((rle_len >> 16) & 0xFF);
        s_tx_buf[14] = (uint8_t)((rle_len >> 24) & 0xFF);
        s_tx_buf[15 + rle_len] = 0x55;
        s_tx_buf[16 + rle_len] = 0xAA;

        if (write_all(s_tx_buf, 17 + rle_len)) {
            s_frames_sent++;
            s_bytes_sent += (uint32_t)(17 + rle_len);
        }
    }
    s_force_full = false;
    gfx_clear_dirty();
}

void vdisp_beep(uint16_t freq_hz, uint16_t dur_ms) {
    if (!s_host_connected || !theme_sound_enabled()) return;
    uint8_t pkt[9] = {
        PROTO_MAGIC_0, PROTO_MAGIC_1, CMD_BEEP,
        (uint8_t)(freq_hz & 0xFF), (uint8_t)(freq_hz >> 8),
        (uint8_t)(dur_ms & 0xFF), (uint8_t)(dur_ms >> 8),
        0x55, 0xAA
    };
    write_all(pkt, sizeof(pkt));
}

void vdisp_send_pcm(const int16_t *samples, uint16_t count, uint16_t sample_rate) {
    if (!s_host_connected || !theme_sound_enabled() || !samples || count == 0) return;
    if (count > 512) count = 512;
    uint16_t byte_len = (uint16_t)(count * 2);
    uint8_t hdr[7] = {
        PROTO_MAGIC_0, PROTO_MAGIC_1, CMD_PCM_AUDIO,
        (uint8_t)(sample_rate & 0xFF), (uint8_t)(sample_rate >> 8),
        (uint8_t)(byte_len & 0xFF), (uint8_t)(byte_len >> 8)
    };
    uint8_t ftr[2] = { 0x55, 0xAA };
    write_all(hdr, sizeof(hdr));
    write_all((const uint8_t *)samples, byte_len);
    write_all(ftr, sizeof(ftr));
}

void vdisp_http_request(const char *url) {
    if (!s_host_connected || !url) return;
    size_t ulen = strlen(url);
    if (ulen > 120) ulen = 120;
    uint8_t pkt[130];
    pkt[0] = PROTO_MAGIC_0;
    pkt[1] = PROTO_MAGIC_1;
    pkt[2] = CMD_HTTP_REQ;
    pkt[3] = (uint8_t)(ulen & 0xFF);
    pkt[4] = (uint8_t)(ulen >> 8);
    memcpy(pkt + 5, url, ulen);
    pkt[5 + ulen] = 0x55;
    pkt[6 + ulen] = 0xAA;
    write_all(pkt, 7 + ulen);
}

static char s_http_rx[2048];
static int  s_http_rx_len = 0;
static char s_host_info[64] = "No host info yet";
static uint16_t *s_web_img = NULL;
static int s_web_w = 0, s_web_h = 0;

void vdisp_web_gfx_request(const char *url) {
    if (!s_host_connected || !url) return;
    size_t ulen = strlen(url);
    if (ulen > 120) ulen = 120;
    uint8_t pkt[130];
    pkt[0] = PROTO_MAGIC_0; pkt[1] = PROTO_MAGIC_1; pkt[2] = CMD_WEB_GFX;
    pkt[3] = (uint8_t)(ulen & 0xFF); pkt[4] = (uint8_t)(ulen >> 8);
    memcpy(pkt + 5, url, ulen);
    pkt[5 + ulen] = 0x55; pkt[6 + ulen] = 0xAA;
    write_all(pkt, 7 + ulen);
}

const uint16_t *vdisp_web_img(int *w_out, int *h_out) {
    if (w_out) *w_out = s_web_w;
    if (h_out) *h_out = s_web_h;
    return s_web_img;
}

const char *vdisp_http_data(int *len_out) {
    if (len_out) *len_out = s_http_rx_len;
    return s_http_rx;
}

const char *vdisp_host_info(void) {
    return s_host_info;
}

void vdisp_send_file_pull(const char *name, const char *data, uint16_t len) {
    if (!s_host_connected || !name || !data) return;
    size_t nlen = strlen(name);
    if (nlen > 23) nlen = 23;
    if (len > 1020) len = 1020;
    uint8_t hdr[6] = {
        PROTO_MAGIC_0, PROTO_MAGIC_1, CMD_FILE_PULL,
        (uint8_t)nlen, (uint8_t)(len & 0xFF), (uint8_t)(len >> 8)
    };
    uint8_t ftr[2] = { 0x55, 0xAA };
    write_all(hdr, sizeof(hdr));
    write_all((const uint8_t *)name, nlen);
    write_all((const uint8_t *)data, len);
    write_all(ftr, sizeof(ftr));
}

// File drop, HTTP rx, Host info, & Web Img state
static uint8_t s_f_step = 0; // 0=normal, 1..3=file, 4..5=http, 6..7=host, 8..9=web_img
static uint8_t s_f_nlen = 0;
static uint16_t s_f_dlen = 0;
static uint16_t s_f_pos = 0;
static uint32_t s_img_pos = 0, s_img_total = 0;
static char s_f_name[24];
static char s_f_data[1024];

bool vdisp_poll_input(input_event_t *evt) {
    uint8_t b;
    while (usb_serial_jtag_read_bytes(&b, 1, 0) == 1) {
        if (s_f_step == 8) {
            s_rx_pkt[s_rx_pos++] = b;
            if (s_rx_pos == 4) {
                s_web_w = s_rx_pkt[0] | (s_rx_pkt[1] << 8);
                s_web_h = s_rx_pkt[2] | (s_rx_pkt[3] << 8);
                s_img_total = (uint32_t)s_web_w * (uint32_t)s_web_h * 2U;
                s_img_pos = 0;
                if (s_img_total == 0 || s_img_total > 240U * 128U * 2U) {
                    s_f_step = 0; s_rx_pos = 0;
                } else {
                    if (!s_web_img) s_web_img = heap_caps_malloc(240 * 128 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    s_f_step = s_web_img ? 9 : 0;
                }
            }
            continue;
        } else if (s_f_step == 9) {
            ((uint8_t *)s_web_img)[s_img_pos++] = b;
            uint32_t rem = s_img_total - s_img_pos;
            if (rem > 0) {
                int got = usb_serial_jtag_read_bytes(((uint8_t *)s_web_img) + s_img_pos, rem > 4096 ? 4096 : rem, 0);
                if (got > 0) s_img_pos += (uint32_t)got;
            }
            if (s_img_pos >= s_img_total) {
                s_f_step = 0; s_rx_pos = 0;
                evt->type = INPUT_WEB_IMG;
                return true;
            }
            continue;
        } else if (s_f_step == 6) {
            s_f_nlen = b;
            s_f_pos = 0;
            if (s_f_nlen == 0 || s_f_nlen >= sizeof(s_host_info)) { s_f_step = 0; s_rx_pos = 0; }
            else s_f_step = 7;
            continue;
        } else if (s_f_step == 7) {
            s_host_info[s_f_pos++] = (char)b;
            if (s_f_pos == s_f_nlen) {
                s_host_info[s_f_nlen] = '\0';
                s_f_step = 0; s_rx_pos = 0;
                evt->type = INPUT_HOST_INFO;
                return true;
            }
            continue;
        } else if (s_f_step == 4) {
            s_rx_pkt[s_rx_pos++] = b;
            if (s_rx_pos == 2) {
                s_f_dlen = (uint16_t)(s_rx_pkt[0] | (s_rx_pkt[1] << 8));
                s_f_pos = 0;
                if (s_f_dlen >= sizeof(s_http_rx)) s_f_dlen = sizeof(s_http_rx) - 1;
                if (s_f_dlen == 0) {
                    s_http_rx[0] = '\0'; s_http_rx_len = 0;
                    s_f_step = 0; s_rx_pos = 0;
                    evt->type = INPUT_HTTP_DATA;
                    return true;
                }
                s_f_step = 5;
            }
            continue;
        } else if (s_f_step == 5) {
            s_http_rx[s_f_pos++] = (char)b;
            if (s_f_pos == s_f_dlen) {
                s_http_rx[s_f_dlen] = '\0';
                s_http_rx_len = s_f_dlen;
                s_f_step = 0; s_rx_pos = 0;
                evt->type = INPUT_HTTP_DATA;
                return true;
            }
            continue;
        } else if (s_f_step == 1) {
            s_rx_pkt[s_rx_pos++] = b;
            if (s_rx_pos == 3) {
                s_f_nlen = s_rx_pkt[0];
                s_f_dlen = (uint16_t)(s_rx_pkt[1] | (s_rx_pkt[2] << 8));
                s_f_pos = 0;
                if (s_f_nlen == 0 || s_f_nlen >= 24 || s_f_dlen >= sizeof(s_f_data)) {
                    s_f_step = 0; s_rx_pos = 0;
                } else {
                    s_f_step = 2;
                }
            }
            continue;
        } else if (s_f_step == 2) {
            s_f_name[s_f_pos++] = (char)b;
            if (s_f_pos == s_f_nlen) {
                s_f_name[s_f_nlen] = '\0';
                s_f_pos = 0;
                s_f_step = (s_f_dlen > 0) ? 3 : 0;
                if (s_f_dlen == 0) {
                    fs_write(s_f_name, "", 0);
                    evt->type = INPUT_FILE_DROP;
                    s_rx_pos = 0;
                    return true;
                }
            }
            continue;
        } else if (s_f_step == 3) {
            s_f_data[s_f_pos++] = (char)b;
            if (s_f_pos == s_f_dlen) {
                fs_write(s_f_name, s_f_data, s_f_dlen);
                s_f_step = 0;
                s_rx_pos = 0;
                evt->type = INPUT_FILE_DROP;
                return true;
            }
            continue;
        }

        if (s_rx_pos == 0) {
            if (b == PROTO_MAGIC_0) s_rx_pkt[s_rx_pos++] = b;
        } else if (s_rx_pos == 1) {
            if (b == PROTO_MAGIC_1) s_rx_pkt[s_rx_pos++] = b;
            else s_rx_pos = (b == PROTO_MAGIC_0) ? 1 : 0;
        } else {
            s_rx_pkt[s_rx_pos++] = b;
            if (s_rx_pos == 3 && s_rx_pkt[2] == INPUT_FILE_DROP) {
                s_f_step = 1;
                s_rx_pos = 0;
                continue;
            }
            if (s_rx_pos == 3 && s_rx_pkt[2] == INPUT_HTTP_DATA) {
                s_f_step = 4;
                s_rx_pos = 0;
                continue;
            }
            if (s_rx_pos == 3 && s_rx_pkt[2] == INPUT_HOST_INFO) {
                s_f_step = 6;
                s_rx_pos = 0;
                continue;
            }
            if (s_rx_pos == 3 && s_rx_pkt[2] == INPUT_WEB_IMG) {
                s_f_step = 8;
                s_rx_pos = 0;
                continue;
            }
            if (s_rx_pos == 9) {
                s_rx_pos = 0;
                evt->type = (input_type_t)s_rx_pkt[2];
                evt->a = (int16_t)(s_rx_pkt[3] | (s_rx_pkt[4] << 8));
                evt->b = (int16_t)(s_rx_pkt[5] | (s_rx_pkt[6] << 8));
                evt->c = (uint16_t)(s_rx_pkt[7] | (s_rx_pkt[8] << 8));
                s_host_connected = true;
                if (evt->type == INPUT_REFRESH) s_force_full = true;
                return true;
            }
        }
    }
    return false;
}

uint32_t vdisp_frames_sent(void) { return s_frames_sent; }
uint32_t vdisp_bytes_sent(void) { return s_bytes_sent; }
