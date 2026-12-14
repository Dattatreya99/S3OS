#include "hw_extras.h"
#include "gfx.h"
#include "fs.h"
#include "driver/rmt_tx.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "mbedtls/aes.h"
#include <string.h>
#include <stdio.h>

// --- RMT WS2812 (GPIO48) ---
static rmt_channel_handle_t s_led_chan = NULL;
static rmt_encoder_handle_t s_led_enc = NULL;

// --- ADC1 (GPIO4 = CH3) ---
static adc_oneshot_unit_handle_t s_adc = NULL;

// --- ESP-NOW queue ---
#define ESPNOW_Q_SZ 6
static char s_now_q[ESPNOW_Q_SZ][48];
static volatile int s_now_head = 0, s_now_tail = 0;
static bool s_now_ok = false;

static void espnow_rx_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    int next = (s_now_head + 1) % ESPNOW_Q_SZ;
    if (next == s_now_tail) return;
    int cl = len > 46 ? 46 : len;
    memcpy(s_now_q[s_now_head], data, cl);
    s_now_q[s_now_head][cl] = '\0';
    s_now_head = next;
}

void hw_extras_init(void) {
    // 1. WS2812 RMT on GPIO48
    rmt_tx_channel_config_t tx_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = 48,
        .mem_block_symbols = 64,
        .resolution_hz = 10000000, // 10MHz = 100ns tick
        .trans_queue_depth = 2,
    };
    if (rmt_new_tx_channel(&tx_cfg, &s_led_chan) == ESP_OK) {
        rmt_bytes_encoder_config_t enc_cfg = {
            .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
            .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
            .flags.msb_first = 1,
        };
        if (rmt_new_bytes_encoder(&enc_cfg, &s_led_enc) == ESP_OK) {
            rmt_enable(s_led_chan);
            hw_rgb_set(0, 0, 0);
        }
    }

    // 2. ADC1_CH3 (GPIO4)
    adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&ucfg, &s_adc) == ESP_OK) {
        adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
        adc_oneshot_config_channel(s_adc, ADC_CHANNEL_3, &ccfg);
    }

    // 3. UART1 (TX=17, RX=18)
    uart_config_t u_cfg = {
        .baud_rate = 115200, .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    if (uart_driver_install(UART_NUM_1, 512, 0, 0, NULL, 0) == ESP_OK) {
        uart_param_config(UART_NUM_1, &u_cfg);
        uart_set_pin(UART_NUM_1, 17, 18, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    }
}

void hw_rgb_set(uint8_t r, uint8_t g, uint8_t b) {
    if (!s_led_chan || !s_led_enc) return;
    uint8_t grb[3] = { g, r, b };
    rmt_transmit_config_t tcfg = { .loop_count = 0 };
    rmt_transmit(s_led_chan, s_led_enc, grb, 3, &tcfg);
}

void hw_oscope_sample(uint16_t *out, int count) {
    if (!s_adc) { memset(out, 0, count * sizeof(uint16_t)); return; }
    for (int i = 0; i < count; i++) {
        int raw = 0;
        adc_oneshot_read(s_adc, ADC_CHANNEL_3, &raw);
        out[i] = (uint16_t)raw;
    }
}

void hw_uart_send(const char *str) {
    uart_write_bytes(UART_NUM_1, str, strlen(str));
}

int hw_uart_read(char *out, int max_len) {
    int n = uart_read_bytes(UART_NUM_1, (uint8_t *)out, max_len - 1, 0);
    if (n > 0) out[n] = '\0';
    return n;
}

void hw_espnow_init(void) {
    if (s_now_ok) return;
    if (esp_now_init() != ESP_OK) return;
    esp_now_register_recv_cb(espnow_rx_cb);
    esp_now_peer_info_t peer = {0};
    memset(peer.peer_addr, 0xFF, 6);
    peer.channel = 0;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    s_now_ok = true;
}

bool hw_espnow_send(const char *msg) {
    if (!s_now_ok) hw_espnow_init();
    if (!s_now_ok) return false;
    uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    return esp_now_send(bcast, (const uint8_t *)msg, strlen(msg)) == ESP_OK;
}

bool hw_espnow_pop(char *out, int max_len) {
    if (s_now_tail == s_now_head) return false;
    snprintf(out, max_len, "%s", s_now_q[s_now_tail]);
    s_now_tail = (s_now_tail + 1) % ESPNOW_Q_SZ;
    return true;
}

static void derive_key(const char *pin, uint8_t key[16]) {
    memset(key, 0x5A, 16);
    for (int i = 0; pin[i] && i < 16; i++) key[i] ^= (uint8_t)pin[i];
}

bool hw_vault_save(const char *pin, const char *plain) {
    uint8_t key[16]; derive_key(pin, key);
    uint8_t blk_in[128] = {0}, blk_out[128] = {0};
    snprintf((char *)blk_in, sizeof(blk_in), "VLT:%s", plain);
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 128);
    for (int off = 0; off < 128; off += 16) {
        mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, blk_in + off, blk_out + off);
    }
    mbedtls_aes_free(&aes);
    return fs_write("vault.enc", (const char *)blk_out, 128);
}

bool hw_vault_load(const char *pin, char *out, size_t max_sz) {
    char raw[130];
    if (fs_read("vault.enc", raw, sizeof(raw)) < 128) {
        // First run: seed default encrypted vault with current PIN
        hw_vault_save(pin, "Secret note");
        snprintf(out, max_sz, "Secret note");
        return true;
    }
    uint8_t key[16]; derive_key(pin, key);
    uint8_t blk_out[128] = {0};
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_dec(&aes, key, 128);
    for (int off = 0; off < 128; off += 16) {
        mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_DECRYPT, (const uint8_t *)raw + off, blk_out + off);
    }
    mbedtls_aes_free(&aes);
    if (memcmp(blk_out, "VLT:", 4) != 0) return false;
    snprintf(out, max_sz, "%s", (char *)(blk_out + 4));
    return true;
}

bool hw_save_screenshot_bmp(const char *fname) {
    char path[48];
    snprintf(path, sizeof(path), "/fs/%s", fname);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    uint32_t row_sz = SCREEN_W * 3;
    uint32_t img_sz = row_sz * SCREEN_H;
    uint8_t hdr[54] = {
        'B','M', 0,0,0,0, 0,0, 0,0, 54,0,0,0,
        40,0,0,0, (uint8_t)(SCREEN_W&0xFF),(uint8_t)(SCREEN_W>>8),0,0,
        (uint8_t)(SCREEN_H&0xFF),(uint8_t)(SCREEN_H>>8),0,0, 1,0, 24,0,
        0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0
    };
    uint32_t fsz = 54 + img_sz;
    memcpy(hdr + 2, &fsz, 4);
    memcpy(hdr + 34, &img_sz, 4);
    fwrite(hdr, 1, 54, f);
    const uint16_t *fb = gfx_framebuffer();
    uint8_t row[SCREEN_W * 3];
    for (int y = SCREEN_H - 1; y >= 0; y--) {
        for (int x = 0; x < SCREEN_W; x++) {
            uint16_t p = fb[y * SCREEN_W + x];
            row[x * 3 + 0] = (uint8_t)((p & 0x1F) << 3);
            row[x * 3 + 1] = (uint8_t)(((p >> 5) & 0x3F) << 2);
            row[x * 3 + 2] = (uint8_t)(((p >> 11) & 0x1F) << 3);
        }
        fwrite(row, 1, row_sz, f);
    }
    fclose(f);
    return true;
}
