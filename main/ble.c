#include "ble.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_gap.h"
#include <string.h>
#include <stdio.h>

static bool s_ble_ok = false;
static bool s_scanning = false;
static ble_dev_t s_devs[BLE_MAX_DEVS];
static int s_dev_cnt = 0;

static void parse_name(const uint8_t *data, uint8_t len, char *out, size_t out_sz) {
    out[0] = '\0';
    int i = 0;
    while (i + 1 < len) {
        uint8_t flen = data[i];
        if (flen == 0 || i + 1 + flen > len) break;
        uint8_t ftype = data[i + 1];
        if (ftype == 0x08 || ftype == 0x09) {
            size_t nl = flen - 1;
            if (nl >= out_sz) nl = out_sz - 1;
            memcpy(out, &data[i + 2], nl);
            out[nl] = '\0';
            return;
        }
        i += 1 + flen;
    }
}

static int gap_evt(struct ble_gap_event *ev, void *arg) {
    if (ev->type == BLE_GAP_EVENT_DISC) {
        const uint8_t *addr = ev->disc.addr.val;
        char name[20];
        parse_name(ev->disc.data, ev->disc.length_data, name, sizeof(name));
        for (int i = 0; i < s_dev_cnt; i++) {
            if (memcmp(s_devs[i].addr, addr, 6) == 0) {
                s_devs[i].rssi = ev->disc.rssi;
                if (name[0]) snprintf(s_devs[i].name, sizeof(s_devs[i].name), "%s", name);
                return 0;
            }
        }
        if (s_dev_cnt < BLE_MAX_DEVS) {
            memcpy(s_devs[s_dev_cnt].addr, addr, 6);
            s_devs[s_dev_cnt].rssi = ev->disc.rssi;
            snprintf(s_devs[s_dev_cnt].name, sizeof(s_devs[s_dev_cnt].name), "%s", name[0] ? name : "BLE Device");
            s_dev_cnt++;
        }
    } else if (ev->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        s_scanning = false;
    }
    return 0;
}

static void ble_sync_cb(void) {
    s_ble_ok = true;
}

static void nimble_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool ble_init(void) {
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = ble_sync_cb;
    nimble_port_freertos_init(nimble_task);
    return true;
}

void ble_scan_start(void) {
    if (!s_ble_ok || s_scanning) return;
    s_dev_cnt = 0;
    struct ble_gap_disc_params dp = {
        .passive = 1,
        .filter_duplicates = 0,
    };
    if (ble_gap_disc(BLE_OWN_ADDR_PUBLIC, 3000, &dp, gap_evt, NULL) == 0) {
        s_scanning = true;
    }
}

bool ble_is_scanning(void) { return s_scanning; }

int ble_get_devs(ble_dev_t *out, int max_devs) {
    int n = s_dev_cnt < max_devs ? s_dev_cnt : max_devs;
    for (int i = 0; i < n; i++) out[i] = s_devs[i];
    return n;
}
