#include "net.h"
#include "fs.h"
#include "web_srv.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static bool s_net_ok = false;
static bool s_scanning = false;
static bool s_connected = false;
static bool s_sntp_started = false;
static char s_ip_str[20] = "0.0.0.0";
EXT_RAM_BSS_ATTR static net_ap_t s_aps[NET_MAX_APS];
static int s_ap_count = 0;

static void wifi_evt_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t num = NET_MAX_APS;
        wifi_ap_record_t recs[NET_MAX_APS];
        if (esp_wifi_scan_get_ap_records(&num, recs) == ESP_OK) {
            s_ap_count = (int)num;
            for (int i = 0; i < s_ap_count; i++) {
                memcpy(s_aps[i].ssid, recs[i].ssid, 32);
                s_aps[i].ssid[32] = '\0';
                s_aps[i].rssi = recs[i].rssi;
                s_aps[i].channel = recs[i].primary;
                s_aps[i].open = (recs[i].authmode == WIFI_AUTH_OPEN);
            }
        }
        s_scanning = false;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_connected = false;
        snprintf(s_ip_str, sizeof(s_ip_str), "0.0.0.0");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
        s_connected = true;
        web_srv_start();
        if (!s_sntp_started) {
            s_sntp_started = true;
            setenv("TZ", "IST-5:30", 1);
            tzset();
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
        }
    }
}

bool net_init(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        ret = nvs_flash_init();
    }
    if (ret != ESP_OK) return false;

    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) return false;

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_evt_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_evt_handler, NULL, NULL);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    s_net_ok = true;

    // Auto-connect if saved Wi-Fi credentials exist
    char wcfg[80];
    if (fs_read("wifi.cfg", wcfg, sizeof(wcfg)) > 0) {
        char *nl = strchr(wcfg, '\n');
        if (nl) {
            *nl = '\0';
            net_connect(wcfg, nl + 1);
        }
    }
    return true;
}

void net_scan_start(void) {
    if (!s_net_ok || s_scanning) return;
    wifi_scan_config_t sc = { .show_hidden = false };
    if (esp_wifi_scan_start(&sc, false) == ESP_OK) s_scanning = true;
}

bool net_is_scanning(void) { return s_scanning; }

int net_get_aps(net_ap_t *out, int max_aps) {
    int n = s_ap_count < max_aps ? s_ap_count : max_aps;
    for (int i = 0; i < n; i++) out[i] = s_aps[i];
    return n;
}

void net_connect(const char *ssid, const char *pass) {
    if (!s_net_ok) return;
    char wcfg[80];
    int wl = snprintf(wcfg, sizeof(wcfg), "%s\n%s", ssid, pass ? pass : "");
    if (wl > 0) fs_write("wifi.cfg", wcfg, (size_t)wl);

    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
    if (pass) strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_connect();
}

bool net_is_connected(void) { return s_connected; }
void net_get_ip(char *buf, size_t sz) { snprintf(buf, sz, "%s", s_ip_str); }

bool net_time_synced(void) {
    time_t now = 0;
    time(&now);
    return now > 1700000000;
}

int net_ping_host(const char *host) {
    if (!s_connected) return -1;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    int64_t t0 = esp_timer_get_time();
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) return -2;
    int sock = socket(res->ai_family, res->ai_socktype, 0);
    if (sock < 0) { freeaddrinfo(res); return -3; }
    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int rc = connect(sock, res->ai_addr, res->ai_addrlen);
    int ms = (int)((esp_timer_get_time() - t0) / 1000);
    close(sock);
    freeaddrinfo(res);
    return (rc == 0) ? ms : -4;
}

int net_http_get(const char *host, char *out, size_t out_sz) {
    if (!s_connected || out_sz == 0) return -1;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, "80", &hints, &res) != 0 || !res) return -2;
    int sock = socket(res->ai_family, res->ai_socktype, 0);
    if (sock < 0) { freeaddrinfo(res); return -3; }
    struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (connect(sock, res->ai_addr, res->ai_addrlen) != 0) {
        close(sock); freeaddrinfo(res); return -4;
    }
    freeaddrinfo(res);
    char req[128];
    int rl = snprintf(req, sizeof(req), "GET / HTTP/1.0\r\nHost: %s\r\n\r\n", host);
    send(sock, req, rl, 0);
    int n = recv(sock, out, (int)out_sz - 1, 0);
    close(sock);
    if (n > 0) out[n] = '\0';
    return n;
}

void net_html_to_text(const char *html, int len, char *title_out, size_t title_sz,
                      char *text_out, size_t text_sz) {
    if (title_out && title_sz > 0) title_out[0] = '\0';
    if (text_sz == 0) return;

    bool in_tag = false, in_skip = false;
    size_t op = 0;
    char prev_ch = '\n';

    for (int i = 0; i < len && op < text_sz - 1; i++) {
        char c = html[i];
        if (!in_tag && c == '<') {
            in_tag = true;
            if (i + 7 < len && strncasecmp(&html[i], "<title>", 7) == 0 && title_out && title_sz > 1) {
                const char *ts = &html[i + 7];
                const char *te = strcasestr(ts, "</title>");
                if (te) {
                    size_t tl = (size_t)(te - ts);
                    if (tl >= title_sz) tl = title_sz - 1;
                    memcpy(title_out, ts, tl);
                    title_out[tl] = '\0';
                }
            } else if (i + 7 < len && (strncasecmp(&html[i], "<script", 7) == 0 ||
                                       strncasecmp(&html[i], "<style", 6) == 0)) {
                in_skip = true;
            } else if (i + 8 < len && (strncasecmp(&html[i], "</script", 8) == 0 ||
                                       strncasecmp(&html[i], "</style", 7) == 0)) {
                in_skip = false;
            } else if (i + 3 < len && (strncasecmp(&html[i], "<br", 3) == 0 ||
                                       strncasecmp(&html[i], "<p>", 3) == 0 ||
                                       strncasecmp(&html[i], "<p ", 3) == 0 ||
                                       strncasecmp(&html[i], "<li", 3) == 0 ||
                                       strncasecmp(&html[i], "<h", 2) == 0)) {
                if (prev_ch != '\n') { text_out[op++] = '\n'; prev_ch = '\n'; }
            }
            continue;
        }
        if (in_tag) {
            if (c == '>') in_tag = false;
            continue;
        }
        if (in_skip) continue;

        if (c == '\r' || c == '\t') c = ' ';
        if (c == '\n') {
            if (prev_ch != '\n') { text_out[op++] = '\n'; prev_ch = '\n'; }
        } else if (c == ' ') {
            if (prev_ch != ' ' && prev_ch != '\n') { text_out[op++] = ' '; prev_ch = ' '; }
        } else if ((unsigned char)c >= 0x20 && (unsigned char)c <= 0x7E) {
            text_out[op++] = c;
            prev_ch = c;
        }
    }
    text_out[op] = '\0';
}

int net_browser_fetch(const char *url_in, char *title_out, size_t title_sz,
                      char *text_out, size_t text_sz) {
    if (!s_connected) {
        snprintf(text_out, text_sz, "Wi-Fi offline.\nOpen Wi-Fi app to join.");
        return -1;
    }
    char full_url[128];
    if (strncmp(url_in, "http://", 7) == 0 || strncmp(url_in, "https://", 8) == 0) {
        snprintf(full_url, sizeof(full_url), "%s", url_in);
    } else {
        snprintf(full_url, sizeof(full_url), "http://%s", url_in);
    }

    esp_http_client_config_t cfg = {
        .url = full_url,
        .timeout_ms = 5000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "S3OS/0.5 (ESP32-S3)",
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return -2;

    if (esp_http_client_open(cli, 0) != ESP_OK) {
        esp_http_client_cleanup(cli);
        snprintf(text_out, text_sz, "Connect failed:\n%s", full_url);
        return -3;
    }
    esp_http_client_fetch_headers(cli);
    int status = esp_http_client_get_status_code(cli);

    char *raw = malloc(16384);
    if (!raw) { esp_http_client_close(cli); esp_http_client_cleanup(cli); return -4; }
    int total = 0;
    while (total < 16383) {
        int r = esp_http_client_read(cli, raw + total, 16383 - total);
        if (r <= 0) break;
        total += r;
    }
    raw[total] = '\0';
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);

    net_html_to_text(raw, total, title_out, title_sz, text_out, text_sz);
    free(raw);
    return status;
}

bool net_ota_update(const char *url) {
    if (!s_connected || !url) return false;
    esp_http_client_config_t hcfg = {
        .url = url,
        .timeout_ms = 10000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_https_ota_config_t ocfg = { .http_config = &hcfg };
    if (esp_https_ota(&ocfg) == ESP_OK) {
        esp_restart();
        return true;
    }
    return false;
}

bool net_install_url(const char *url, const char *filename) {
    if (!s_connected || !url || !filename) return false;
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 6000,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (!cli) return false;
    if (esp_http_client_open(cli, 0) != ESP_OK) { esp_http_client_cleanup(cli); return false; }
    esp_http_client_fetch_headers(cli);
    char *buf = malloc(2048);
    if (!buf) { esp_http_client_close(cli); esp_http_client_cleanup(cli); return false; }
    int total = 0;
    while (total < 2047) {
        int r = esp_http_client_read(cli, buf + total, 2047 - total);
        if (r <= 0) break;
        total += r;
    }
    esp_http_client_close(cli);
    esp_http_client_cleanup(cli);
    bool ok = (total > 0) && fs_write(filename, buf, (size_t)total);
    free(buf);
    return ok;
}
