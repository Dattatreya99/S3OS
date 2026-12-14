#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define NET_MAX_APS 12

typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool open;
} net_ap_t;

bool net_init(void);
void net_scan_start(void);
bool net_is_scanning(void);
int  net_get_aps(net_ap_t *out, int max_aps);

void net_connect(const char *ssid, const char *pass);
bool net_is_connected(void);
void net_get_ip(char *buf, size_t sz);
bool net_time_synced(void);
int  net_ping_host(const char *host);
int  net_http_get(const char *host, char *out, size_t out_sz);
void net_html_to_text(const char *html, int len, char *title_out, size_t title_sz, char *text_out, size_t text_sz);
int  net_browser_fetch(const char *url, char *title_out, size_t title_sz, char *text_out, size_t text_sz);
bool net_ota_update(const char *url);
bool net_install_url(const char *url, const char *filename);
