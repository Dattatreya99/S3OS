#pragma once
#include <stdint.h>
#include <stdbool.h>

#define SNS_MAX_I2C 8

typedef struct {
    uint8_t addr;
    char name[18];
    char reading[32];
} sns_i2c_dev_t;

void sensors_init(void);
void sensors_set_i2c_pair(int pair_idx);
int  sensors_get_i2c_pair(void);
void sensors_i2c_pins(int *sda, int *scl);

void sensors_scan_i2c(void);
void sensors_poll_i2c(void);
int  sensors_i2c_count(void);
const sns_i2c_dev_t *sensors_i2c_get(int idx);

// Multi-channel ADC1 voltage (mV) on GPIO 1,2,4,5,6,7
void sensors_read_adc_mv(uint16_t mv_out[6]);

// Digital pin levels (bitmask for GPIO 1,2,4,5,6,7)
uint8_t sensors_read_digital_mask(void);

// Built-in Ultrasonic HC-SR04 (Trig=IO5, Echo=IO6) -> cm (-1 if timeout)
int sensors_read_hcsr04_cm(void);
