#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void hw_extras_init(void);

// Onboard WS2812 RGB LED (GPIO48)
void hw_rgb_set(uint8_t r, uint8_t g, uint8_t b);

// ADC1 Oscilloscope (GPIO4 / ADC1_CH3)
void hw_oscope_sample(uint16_t *out, int count);

// UART1 External Serial (TX=17, RX=18, 115200)
void hw_uart_send(const char *str);
int  hw_uart_read(char *out, int max_len);

// ESP-NOW Mesh Chat
void hw_espnow_init(void);
bool hw_espnow_send(const char *msg);
bool hw_espnow_pop(char *out, int max_len);

// Hardware AES-128 Vault (/fs/vault.enc)
bool hw_vault_save(const char *pin, const char *plain);
bool hw_vault_load(const char *pin, char *out, size_t max_sz);

// Screenshot to /fs/shot.bmp
bool hw_save_screenshot_bmp(const char *fname);
