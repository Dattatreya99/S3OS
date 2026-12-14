#include "sensors.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include <stdio.h>
#include <string.h>

static const int s_sda_pins[4] = { 8, 4, 1, 17 };
static const int s_scl_pins[4] = { 9, 5, 2, 18 };
static int s_pair = 0;

static sns_i2c_dev_t s_devs[SNS_MAX_I2C];
static int s_dev_cnt = 0;
static i2c_master_bus_handle_t s_bus = NULL;

// ADC1 channels for GPIO 1,2,4,5,6,7 on ESP32-S3:
// GPIO1=CH0, GPIO2=CH1, GPIO4=CH3, GPIO5=CH4, GPIO6=CH5, GPIO7=CH6
static const int s_gpio_pins[6] = { 1, 2, 4, 5, 6, 7 };
static const adc_channel_t s_adc_chs[6] = {
    ADC_CHANNEL_0, ADC_CHANNEL_1, ADC_CHANNEL_3,
    ADC_CHANNEL_4, ADC_CHANNEL_5, ADC_CHANNEL_6
};
static adc_oneshot_unit_handle_t s_adc = NULL;

void sensors_init(void) {
    adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = ADC_UNIT_1 };
    if (adc_oneshot_new_unit(&ucfg, &s_adc) == ESP_OK) {
        adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12 };
        for (int i = 0; i < 6; i++) {
            adc_oneshot_config_channel(s_adc, s_adc_chs[i], &ccfg);
        }
    }
}

void sensors_set_i2c_pair(int pair_idx) {
    if (pair_idx < 0 || pair_idx >= 4) return;
    s_pair = pair_idx;
    if (s_bus) { i2c_del_master_bus(s_bus); s_bus = NULL; }
    s_dev_cnt = 0;
}

int sensors_get_i2c_pair(void) { return s_pair; }
void sensors_i2c_pins(int *sda, int *scl) { *sda = s_sda_pins[s_pair]; *scl = s_scl_pins[s_pair]; }

static bool i2c_reg_read(uint8_t addr, uint8_t reg, uint8_t *out, size_t len) {
    if (!s_bus) return false;
    i2c_device_config_t dcfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_bus, &dcfg, &dev) != ESP_OK) return false;
    esp_err_t rc = i2c_master_transmit_receive(dev, &reg, 1, out, len, 25);
    i2c_master_bus_rm_device(dev);
    return rc == ESP_OK;
}

static bool i2c_write_bytes(uint8_t addr, const uint8_t *buf, size_t len) {
    if (!s_bus) return false;
    i2c_device_config_t dcfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(s_bus, &dcfg, &dev) != ESP_OK) return false;
    esp_err_t rc = i2c_master_transmit(dev, buf, len, 25);
    i2c_master_bus_rm_device(dev);
    return rc == ESP_OK;
}

static void identify_and_init(sns_i2c_dev_t *d) {
    uint8_t id = 0;
    if ((d->addr == 0x76 || d->addr == 0x77) && i2c_reg_read(d->addr, 0xD0, &id, 1)) {
        if (id == 0x60) snprintf(d->name, sizeof(d->name), "BME280");
        else if (id == 0x58) snprintf(d->name, sizeof(d->name), "BMP280");
        else snprintf(d->name, sizeof(d->name), "Env 0x%02X", id);
        uint8_t cfg[2] = { 0xF4, 0x27 }; // normal mode
        i2c_write_bytes(d->addr, cfg, 2);
        return;
    }
    if ((d->addr == 0x68 || d->addr == 0x69) && i2c_reg_read(d->addr, 0x75, &id, 1) && (id == 0x68 || id == 0x70)) {
        snprintf(d->name, sizeof(d->name), "MPU6050 IMU");
        uint8_t wake[2] = { 0x6B, 0x00 }; // wake up
        i2c_write_bytes(d->addr, wake, 2);
        return;
    }
    if (d->addr == 0x68) { snprintf(d->name, sizeof(d->name), "DS3231 RTC"); return; }
    if (d->addr == 0x3C || d->addr == 0x3D) { snprintf(d->name, sizeof(d->name), "SSD1306 OLED"); return; }
    if (d->addr == 0x44 || d->addr == 0x45) { snprintf(d->name, sizeof(d->name), "SHT30 T/H"); return; }
    if (d->addr == 0x23 || d->addr == 0x5C) {
        snprintf(d->name, sizeof(d->name), "BH1750 Lux");
        uint8_t cmd = 0x10; i2c_write_bytes(d->addr, &cmd, 1);
        return;
    }
    if (d->addr == 0x40 || d->addr == 0x41) { snprintf(d->name, sizeof(d->name), "INA219 Pwr"); return; }
    if (d->addr >= 0x48 && d->addr <= 0x4B) { snprintf(d->name, sizeof(d->name), "ADS1115 ADC"); return; }
    if (d->addr == 0x29) { snprintf(d->name, sizeof(d->name), "VL53L0X ToF"); return; }
    snprintf(d->name, sizeof(d->name), "I2C 0x%02X", d->addr);
}

void sensors_scan_i2c(void) {
    if (!s_bus) {
        i2c_master_bus_config_t cfg = {
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .i2c_port = I2C_NUM_0,
            .scl_io_num = s_scl_pins[s_pair],
            .sda_io_num = s_sda_pins[s_pair],
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        if (i2c_new_master_bus(&cfg, &s_bus) != ESP_OK) return;
    }
    s_dev_cnt = 0;
    for (uint8_t a = 0x03; a <= 0x77 && s_dev_cnt < SNS_MAX_I2C; a++) {
        if (i2c_master_probe(s_bus, a, 12) == ESP_OK &&
            i2c_master_probe(s_bus, a, 12) == ESP_OK) {
            s_devs[s_dev_cnt].addr = a;
            snprintf(s_devs[s_dev_cnt].reading, 32, "...");
            identify_and_init(&s_devs[s_dev_cnt]);
            s_dev_cnt++;
        }
    }
    sensors_poll_i2c();
}

void sensors_poll_i2c(void) {
    if (!s_bus) return;
    for (int i = 0; i < s_dev_cnt; i++) {
        sns_i2c_dev_t *d = &s_devs[i];
        uint8_t b[6] = {0};
        if (strcmp(d->name, "MPU6050 IMU") == 0) {
            if (i2c_reg_read(d->addr, 0x3B, b, 6)) {
                int16_t ax = (int16_t)((b[0] << 8) | b[1]);
                int16_t ay = (int16_t)((b[2] << 8) | b[3]);
                int16_t az = (int16_t)((b[4] << 8) | b[5]);
                snprintf(d->reading, 32, "X:%.1f Y:%.1f Z:%.1fg", ax / 16384.0f, ay / 16384.0f, az / 16384.0f);
            }
        } else if (strcmp(d->name, "DS3231 RTC") == 0) {
            if (i2c_reg_read(d->addr, 0x00, b, 3)) {
                int ss = (b[0] & 0x0F) + ((b[0] >> 4) * 10);
                int mm = (b[1] & 0x0F) + ((b[1] >> 4) * 10);
                int hh = (b[2] & 0x0F) + (((b[2] >> 4) & 3) * 10);
                snprintf(d->reading, 32, "RTC %02d:%02d:%02d", hh, mm, ss);
            }
        } else if (strncmp(d->name, "BMP280", 6) == 0 || strncmp(d->name, "BME280", 6) == 0) {
            if (i2c_reg_read(d->addr, 0xF7, b, 6)) {
                uint32_t raw_p = ((uint32_t)b[0] << 12) | ((uint32_t)b[1] << 4) | (b[2] >> 4);
                uint32_t raw_t = ((uint32_t)b[3] << 12) | ((uint32_t)b[4] << 4) | (b[5] >> 4);
                snprintf(d->reading, 32, "Traw:%lu Praw:%lu", (unsigned long)raw_t, (unsigned long)raw_p);
            }
        } else if (strcmp(d->name, "INA219 Pwr") == 0) {
            if (i2c_reg_read(d->addr, 0x02, b, 2)) {
                uint16_t bv = (uint16_t)(((b[0] << 8) | b[1]) >> 3) * 4;
                snprintf(d->reading, 32, "Bus: %u.%03u V", bv / 1000, bv % 1000);
            }
        } else if (strcmp(d->name, "ADS1115 ADC") == 0) {
            if (i2c_reg_read(d->addr, 0x00, b, 2)) {
                int16_t v = (int16_t)((b[0] << 8) | b[1]);
                snprintf(d->reading, 32, "Raw: %d", v);
            }
        } else {
            // Generic plug-and-play raw register readout for any unknown I2C sensor
            if (i2c_reg_read(d->addr, 0x00, b, 4)) {
                snprintf(d->reading, 32, "R0:%02X %02X %02X %02X", b[0], b[1], b[2], b[3]);
            } else {
                snprintf(d->reading, 32, "ACK OK");
            }
        }
    }
}

int sensors_i2c_count(void) { return s_dev_cnt; }
const sns_i2c_dev_t *sensors_i2c_get(int idx) { return (idx >= 0 && idx < s_dev_cnt) ? &s_devs[idx] : NULL; }

void sensors_read_adc_mv(uint16_t mv_out[6]) {
    for (int i = 0; i < 6; i++) {
        int raw = 0;
        if (s_adc && adc_oneshot_read(s_adc, s_adc_chs[i], &raw) == ESP_OK) {
            mv_out[i] = (uint16_t)((raw * 3300) / 4095);
        } else {
            mv_out[i] = 0;
        }
    }
}

uint8_t sensors_read_digital_mask(void) {
    uint8_t m = 0;
    for (int i = 0; i < 6; i++) {
        if (gpio_get_level(s_gpio_pins[i])) m |= (1 << i);
    }
    return m;
}

int sensors_read_hcsr04_cm(void) {
    gpio_set_direction(5, GPIO_MODE_OUTPUT);
    gpio_set_direction(6, GPIO_MODE_INPUT);
    gpio_set_level(5, 0); esp_rom_delay_us(2);
    gpio_set_level(5, 1); esp_rom_delay_us(10);
    gpio_set_level(5, 0);

    int64_t t0 = esp_timer_get_time();
    while (gpio_get_level(6) == 0) {
        if (esp_timer_get_time() - t0 > 15000) return -1;
    }
    int64_t ts = esp_timer_get_time();
    while (gpio_get_level(6) == 1) {
        if (esp_timer_get_time() - ts > 25000) return -1;
    }
    return (int)((esp_timer_get_time() - ts) / 58);
}
