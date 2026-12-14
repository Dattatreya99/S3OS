#pragma once
#include <stdbool.h>
#include <stdint.h>

#define BLE_MAX_DEVS 10

typedef struct {
    char name[20];
    uint8_t addr[6];
    int8_t rssi;
} ble_dev_t;

bool ble_init(void);
void ble_scan_start(void);
bool ble_is_scanning(void);
int  ble_get_devs(ble_dev_t *out, int max_devs);
