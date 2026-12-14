#include "gfx.h"
#include "hal_disp.h"
#include "fs.h"
#include "net.h"
#include "ble.h"
#include "vm.h"
#include "theme.h"
#include "wm.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void) {
    if (!gfx_init() || !hal_disp_init()) {
        while (1) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    bool wdt_on = (esp_task_wdt_status(NULL) == ESP_OK);
    if (wdt_on) esp_task_wdt_delete(NULL);
    fs_init();
    if (wdt_on) esp_task_wdt_add(NULL);
    theme_init();
    vm_init();
    net_init();
    ble_init();
    wm_init();

    input_event_t evt;
    while (1) {
        while (hal_input_poll(&evt)) {
            wm_handle_input(&evt);
        }
        wm_tick();
        wm_render_if_needed();
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}
