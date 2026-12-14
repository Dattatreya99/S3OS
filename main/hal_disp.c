#include "hal_disp.h"
#include "gfx.h"
#include "vdisp.h"
#include "sdkconfig.h"

#ifdef CONFIG_S3OS_DISP_ST7789
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
static esp_lcd_panel_handle_t s_lcd = NULL;
#endif

#ifdef CONFIG_S3OS_INPUT_I2C_TOUCH
#include "driver/i2c_master.h"
static i2c_master_dev_handle_t s_touch_dev = NULL;
static bool s_touch_down = false;
#endif

bool hal_disp_init(void) {
    // Always keep vdisp active for USB monitor/bridge
    bool ok = vdisp_init();

#ifdef CONFIG_S3OS_INPUT_I2C_TOUCH
    i2c_master_bus_config_t tbus = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_1,
        .scl_io_num = CONFIG_S3OS_TOUCH_SCL,
        .sda_io_num = CONFIG_S3OS_TOUCH_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t thdl = NULL;
    if (i2c_new_master_bus(&tbus, &thdl) == ESP_OK) {
        uint8_t addr = (i2c_master_probe(thdl, 0x38, 10) == ESP_OK) ? 0x38 : 0x15; // FT6236 or CST816
        i2c_device_config_t dcfg = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000 };
        i2c_master_bus_add_device(thdl, &dcfg, &s_touch_dev);
    }
#endif

#ifdef CONFIG_S3OS_DISP_ST7789
    spi_bus_config_t buscfg = {
        .sclk_io_num = CONFIG_S3OS_LCD_SCLK,
        .mosi_io_num = CONFIG_S3OS_LCD_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = SCREEN_W * 40 * sizeof(uint16_t),
    };
    if (spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO) == ESP_OK) {
        esp_lcd_panel_io_handle_t io = NULL;
        esp_lcd_panel_io_spi_config_t iocfg = {
            .dc_gpio_num = CONFIG_S3OS_LCD_DC,
            .cs_gpio_num = CONFIG_S3OS_LCD_CS,
            .pclk_hz = 40 * 1000 * 1000,
            .lcd_cmd_bits = 8,
            .lcd_param_bits = 8,
            .spi_mode = 0,
            .trans_queue_depth = 8,
        };
        if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &iocfg, &io) == ESP_OK) {
            esp_lcd_panel_dev_config_t pcfg = {
                .reset_gpio_num = CONFIG_S3OS_LCD_RST,
                .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                .bits_per_pixel = 16,
            };
            if (esp_lcd_new_panel_st7789(io, &pcfg, &s_lcd) == ESP_OK) {
                esp_lcd_panel_reset(s_lcd);
                esp_lcd_panel_init(s_lcd);
                esp_lcd_panel_swap_xy(s_lcd, true);
                esp_lcd_panel_disp_on_off(s_lcd, true);
            }
        }
    }
#endif
    return ok;
}

void hal_disp_flush(void) {
#ifdef CONFIG_S3OS_DISP_ST7789
    if (s_lcd) {
        int cnt = gfx_dirty_count();
        const uint16_t *fb = gfx_framebuffer();
        for (int i = 0; i < cnt; i++) {
            int x, y, w, h;
            if (!gfx_get_dirty_at(i, &x, &y, &w, &h)) continue;
            // DMA row-wise push for dirty rect
            for (int r = 0; r < h; r++) {
                esp_lcd_panel_draw_bitmap(s_lcd, x, y + r, x + w, y + r + 1, &fb[(y + r) * SCREEN_W + x]);
            }
        }
    }
#endif
    vdisp_flush();
}

void hal_disp_beep(uint16_t freq_hz, uint16_t dur_ms) {
    vdisp_beep(freq_hz, dur_ms);
}

bool hal_input_poll(input_event_t *evt) {
#ifdef CONFIG_S3OS_INPUT_I2C_TOUCH
    if (s_touch_dev) {
        uint8_t reg = 0x02, buf[5] = {0};
        if (i2c_master_transmit_receive(s_touch_dev, &reg, 1, buf, 5, 5) == ESP_OK) {
            uint8_t pts = buf[0] & 0x0F;
            if (pts > 0) {
                int16_t tx = (int16_t)(((buf[1] & 0x0F) << 8) | buf[2]);
                int16_t ty = (int16_t)(((buf[3] & 0x0F) << 8) | buf[4]);
                s_touch_down = true;
                evt->type = INPUT_MOUSE_BTN; evt->a = tx; evt->b = ty; evt->c = 1;
                return true;
            } else if (s_touch_down) {
                s_touch_down = false;
                evt->type = INPUT_MOUSE_BTN; evt->a = 0; evt->b = 0; evt->c = 0;
                return true;
            }
        }
    }
#endif
    return vdisp_poll_input(evt);
}

hal_disp_kind_t hal_disp_kind(void) {
#ifdef CONFIG_S3OS_DISP_ST7789
    return HAL_DISP_ESP_LCD_SPI;
#else
    return HAL_DISP_VIRTUAL;
#endif
}
