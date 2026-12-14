#pragma once
#include "vdisp.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    HAL_DISP_VIRTUAL = 0,
    HAL_DISP_ESP_LCD_SPI = 1,
} hal_disp_kind_t;

bool hal_disp_init(void);
void hal_disp_flush(void);
void hal_disp_beep(uint16_t freq_hz, uint16_t dur_ms);
bool hal_input_poll(input_event_t *evt);
hal_disp_kind_t hal_disp_kind(void);
