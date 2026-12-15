#include "smarthome.h"
#include "gfx.h"
#include "theme.h"
#include "net.h"
#include "apps.h"
#include "vdisp.h"
#include "driver/gpio.h"
#include "mqtt_client.h"
#include "esp_timer.h"
#include <stdio.h>
#include <string.h>

static const int s_pins[4] = { 4, 5, 6, 7 };
static const char *s_names[4] = { "Light", "Fan", "Relay1", "Relay2" };
static bool s_state[4] = { false, false, false, false };
static bool s_rule_en = true;
static bool s_mqtt_on = false;
static bool s_mqtt_conn = false;
static esp_mqtt_client_handle_t s_mqtt = NULL;
static uint64_t s_last_ms = 0;
static uint64_t s_pub_ms = 0;

static void set_dev(int idx, bool on) {
    if (idx < 0 || idx >= 4) return;
    s_state[idx] = on;
    gpio_set_direction(s_pins[idx], GPIO_MODE_OUTPUT);
    gpio_set_level(s_pins[idx], on ? 1 : 0);
}

static void mqtt_evt(void *arg, esp_event_base_t base, int32_t eid, void *edata) {
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)edata;
    if (eid == MQTT_EVENT_CONNECTED) {
        s_mqtt_conn = true;
        esp_mqtt_client_subscribe(s_mqtt, "s3os/cmd", 0);
    } else if (eid == MQTT_EVENT_DISCONNECTED) {
        s_mqtt_conn = false;
    } else if (eid == MQTT_EVENT_DATA && ev->data_len >= 2) {
        char c0 = ev->data[0], c1 = ev->data[1];
        bool on = (c1 == '1');
        if (c0 == 'L') set_dev(0, on);
        else if (c0 == 'F') set_dev(1, on);
        else if (c0 == 'R') set_dev(2, on);
        else if (c0 == 'A') set_dev(3, on);
    }
}

static void toggle_mqtt(void) {
    if (s_mqtt_on) {
        if (s_mqtt) { esp_mqtt_client_stop(s_mqtt); esp_mqtt_client_destroy(s_mqtt); s_mqtt = NULL; }
        s_mqtt_on = false; s_mqtt_conn = false;
        return;
    }
    if (!net_is_connected()) { vdisp_beep(220, 60); return; }
    esp_mqtt_client_config_t cfg = { .broker.address.uri = "mqtt://broker.hivemq.com:1883" };
    s_mqtt = esp_mqtt_client_init(&cfg);
    if (s_mqtt) {
        esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_evt, NULL);
        esp_mqtt_client_start(s_mqtt);
        s_mqtt_on = true;
    }
}

void smarthome_init(void) {
    for (int i = 0; i < 4; i++) set_dev(i, false);
}

void smarthome_draw(int cx, int cy, int cw, int ch) {
    const theme_t *th = theme_get();
    char buf[40];
    snprintf(buf, sizeof(buf), "SmartHome | %.1fC", apps_get_soc_temp());
    gfx_text(cx + 6, cy + 4, buf, COL_CYAN, 0, true);

    gfx_fill_rect(cx + cw - 52, cy + 2, 48, 13, s_mqtt_conn ? COL_GREEN : (s_mqtt_on ? COL_YELLOW : th->accent_dark));
    gfx_text(cx + cw - 46, cy + 5, s_mqtt_conn ? "MQTT*" : "MQTT", (s_mqtt_conn || s_mqtt_on) ? COL_BLACK : COL_WHITE, 0, true);

    int tw = (cw - 18) / 2, th_h = (ch - 48) / 2;
    for (int i = 0; i < 4; i++) {
        int col = i & 1, row = i >> 1;
        int tx = cx + 6 + col * (tw + 6);
        int ty = cy + 20 + row * (th_h + 6);
        uint16_t bg = s_state[i] ? RGB565(30, 125, 70) : th->taskbar;
        gfx_fill_rect(tx, ty, tw, th_h, bg);
        gfx_draw_rect(tx, ty, tw, th_h, s_state[i] ? COL_GREEN : th->win_border);
        gfx_text(tx + 6, ty + 6, s_names[i], COL_WHITE, 0, true);
        snprintf(buf, sizeof(buf), "IO%d: %s", s_pins[i], s_state[i] ? "ON" : "OFF");
        gfx_text(tx + 6, ty + 18, buf, s_state[i] ? COL_YELLOW : th->text_dim, 0, true);
    }

    int ry = cy + ch - 18;
    gfx_fill_rect(cx + 6, ry, cw - 12, 14, s_rule_en ? th->accent_dark : th->taskbar);
    gfx_draw_rect(cx + 6, ry, cw - 12, 14, th->win_border);
    snprintf(buf, sizeof(buf), "Rule: T>38C->Fan [%s]", s_rule_en ? "ON" : "OFF");
    gfx_text(cx + 10, ry + 3, buf, COL_WHITE, 0, true);
}

void smarthome_click(int cx, int cy, int cw, int ch, int mx, int my) {
    if (my >= cy + 2 && my < cy + 16 && mx >= cx + cw - 52) {
        toggle_mqtt();
        vdisp_beep(720, 25);
        return;
    }
    if (my >= cy + ch - 18) {
        s_rule_en = !s_rule_en;
        vdisp_beep(660, 20);
        return;
    }
    int tw = (cw - 18) / 2, th_h = (ch - 48) / 2;
    for (int i = 0; i < 4; i++) {
        int col = i & 1, row = i >> 1;
        int tx = cx + 6 + col * (tw + 6);
        int ty = cy + 20 + row * (th_h + 6);
        if (mx >= tx && mx < tx + tw && my >= ty && my < ty + th_h) {
            set_dev(i, !s_state[i]);
            vdisp_beep(s_state[i] ? 880 : 440, 25);
            return;
        }
    }
}

bool smarthome_tick(void) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_last_ms < 1000) return false;
    s_last_ms = now;
    bool dirty = false;

    if (s_rule_en) {
        bool want_fan = (apps_get_soc_temp() > 38.0f);
        if (s_state[1] != want_fan) { set_dev(1, want_fan); dirty = true; }
    }
    if (s_mqtt_conn && s_mqtt && now - s_pub_ms >= 5000) {
        s_pub_ms = now;
        char msg[80];
        snprintf(msg, sizeof(msg), "{\"L\":%d,\"F\":%d,\"R1\":%d,\"R2\":%d,\"T\":%.1f}",
                 s_state[0], s_state[1], s_state[2], s_state[3], apps_get_soc_temp());
        esp_mqtt_client_publish(s_mqtt, "s3os/state", msg, 0, 0, 0);
    }
    return dirty;
}
