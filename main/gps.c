#include "gps.h"
#include "gfx.h"
#include "theme.h"
#include "hw_extras.h"
#include "vdisp.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TRAIL 64

typedef struct { float lat, lon; } gps_pt_t;
EXT_RAM_BSS_ATTR static gps_pt_t s_trail[MAX_TRAIL];
static int   s_trail_cnt = 0;
static float s_lat = 21.1702f, s_lon = 72.8311f;
static float s_alt_m = 14.0f, s_spd_kmh = 0.0f, s_hdg_deg = 0.0f;
static int   s_sats = 0;
static bool  s_fix = false;
static bool  s_sim = true;
static bool  s_rec = false;
static FILE *s_gpx_fp = NULL;
static uint64_t s_last_ms = 0;
static float s_sim_t = 0.0f;

static float nmea_to_deg(const char *s, char hemi) {
    float v = strtof(s, NULL);
    int deg = (int)(v / 100.0f);
    float mins = v - (float)(deg * 100);
    float res = (float)deg + mins / 60.0f;
    if (hemi == 'S' || hemi == 'W') res = -res;
    return res;
}

static void parse_nmea(char *line) {
    if (strncmp(line, "$GPGGA", 6) == 0 || strncmp(line, "$GNGGA", 6) == 0) {
        char *tok[15] = {0}; int n = 0;
        for (char *p = line; *p && n < 15; n++) {
            tok[n] = p;
            char *c = strchr(p, ',');
            if (!c) break;
            *c = '\0'; p = c + 1;
        }
        if (n >= 10 && tok[6] && atoi(tok[6]) > 0) {
            s_fix = true;
            s_lat = nmea_to_deg(tok[2], tok[3][0]);
            s_lon = nmea_to_deg(tok[4], tok[5][0]);
            s_sats = atoi(tok[7]);
            s_alt_m = strtof(tok[9], NULL);
        }
    } else if (strncmp(line, "$GPRMC", 6) == 0 || strncmp(line, "$GNRMC", 6) == 0) {
        char *tok[12] = {0}; int n = 0;
        for (char *p = line; *p && n < 12; n++) {
            tok[n] = p;
            char *c = strchr(p, ',');
            if (!c) break;
            *c = '\0'; p = c + 1;
        }
        if (n >= 9 && tok[2] && tok[2][0] == 'A') {
            s_spd_kmh = strtof(tok[7], NULL) * 1.852f;
            s_hdg_deg = strtof(tok[8], NULL);
        }
    }
}

static void push_trail(float lat, float lon) {
    if (s_trail_cnt < MAX_TRAIL) {
        s_trail[s_trail_cnt++] = (gps_pt_t){ lat, lon };
    } else {
        memmove(s_trail, s_trail + 1, (MAX_TRAIL - 1) * sizeof(gps_pt_t));
        s_trail[MAX_TRAIL - 1] = (gps_pt_t){ lat, lon };
    }
    if (s_rec && s_gpx_fp) {
        fprintf(s_gpx_fp, "<trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele></trkpt>\n", lat, lon, s_alt_m);
        fflush(s_gpx_fp);
    }
}

void gps_init(void) {
    s_trail_cnt = 0;
    push_trail(s_lat, s_lon);
}

void gps_draw(int cx, int cy, int cw, int ch) {
    const theme_t *th = theme_get();
    char buf[44];
    snprintf(buf, sizeof(buf), "%s %dSat %.1fkm/h", s_sim ? "SIM" : (s_fix ? "FIX" : "NOFIX"), s_sats, s_spd_kmh);
    gfx_text(cx + 4, cy + 4, buf, s_sim || s_fix ? COL_GREEN : COL_RED, 0, true);

    snprintf(buf, sizeof(buf), "%.5f, %.5f", s_lat, s_lon);
    gfx_text(cx + 4, cy + 15, buf, COL_CYAN, 0, true);
    snprintf(buf, sizeof(buf), "Alt:%.1fm Hdg:%3.0f", s_alt_m, s_hdg_deg);
    gfx_text(cx + 4, cy + 26, buf, th->text, 0, true);

    // Compass rose on right
    int rcx = cx + cw - 34, rcy = cy + 32, rr = 22;
    gfx_fill_circle(rcx, rcy, rr, COL_BLACK);
    gfx_circle(rcx, rcy, rr, th->win_border);
    gfx_text(rcx - 2, rcy - rr + 2, "N", COL_RED, 0, true);
    float rad = s_hdg_deg * (float)M_PI / 180.0f;
    gfx_line(rcx, rcy, rcx + (int)(sinf(rad) * (rr - 6)), rcy - (int)(cosf(rad) * (rr - 6)), COL_YELLOW);

    // Breadcrumb trail map
    int mx = cx + 4, my = cy + 38, mw = cw - 78, mh = ch - 62;
    gfx_fill_rect(mx, my, mw, mh, RGB565(10, 16, 22));
    gfx_draw_rect(mx, my, mw, mh, th->win_border);
    if (s_trail_cnt > 1) {
        float min_la = s_trail[0].lat, max_la = s_trail[0].lat;
        float min_lo = s_trail[0].lon, max_lo = s_trail[0].lon;
        for (int i = 1; i < s_trail_cnt; i++) {
            if (s_trail[i].lat < min_la) min_la = s_trail[i].lat;
            if (s_trail[i].lat > max_la) max_la = s_trail[i].lat;
            if (s_trail[i].lon < min_lo) min_lo = s_trail[i].lon;
            if (s_trail[i].lon > max_lo) max_lo = s_trail[i].lon;
        }
        float dla = max_la - min_la; if (dla < 0.0005f) dla = 0.0005f;
        float dlo = max_lo - min_lo; if (dlo < 0.0005f) dlo = 0.0005f;
        int px0 = 0, py0 = 0;
        for (int i = 0; i < s_trail_cnt; i++) {
            int px = mx + 6 + (int)(((s_trail[i].lon - min_lo) / dlo) * (mw - 12));
            int py = my + mh - 6 - (int)(((s_trail[i].lat - min_la) / dla) * (mh - 12));
            if (i > 0) gfx_line(px0, py0, px, py, COL_GREEN);
            px0 = px; py0 = py;
        }
        gfx_fill_circle(px0, py0, 3, COL_YELLOW);
    }

    int by = cy + ch - 20;
    gfx_fill_rect(cx + 4, by, 54, 15, s_sim ? COL_ACCENT : th->accent_dark);
    gfx_text(cx + 10, by + 4, s_sim ? "Sim:1" : "UART1", COL_WHITE, 0, true);

    gfx_fill_rect(cx + 64, by, 72, 15, s_rec ? COL_RED : th->accent_dark);
    gfx_text(cx + 70, by + 4, s_rec ? "Stop GPX" : "Rec GPX", COL_WHITE, 0, true);

    gfx_fill_rect(cx + 142, by, 48, 15, th->accent_dark);
    gfx_text(cx + 148, by + 4, "Clear", COL_WHITE, 0, true);
}

void gps_click(int cx, int cy, int cw, int ch, int mx, int my) {
    int by = cy + ch - 20;
    if (my < by || my >= by + 15) return;
    if (mx >= cx + 4 && mx < cx + 58) {
        s_sim = !s_sim;
        vdisp_beep(660, 25);
    } else if (mx >= cx + 64 && mx < cx + 136) {
        if (!s_rec) {
            s_gpx_fp = fopen("/fs/trip.gpx", "wb");
            if (s_gpx_fp) {
                fprintf(s_gpx_fp, "<?xml version=\"1.0\"?><gpx version=\"1.1\"><trk><trkseg>\n");
                s_rec = true;
                vdisp_beep(880, 35);
            }
        } else {
            if (s_gpx_fp) {
                fprintf(s_gpx_fp, "</trkseg></trk></gpx>\n");
                fclose(s_gpx_fp); s_gpx_fp = NULL;
            }
            s_rec = false;
            vdisp_beep(440, 35);
        }
    } else if (mx >= cx + 142 && mx < cx + 190) {
        s_trail_cnt = 0; push_trail(s_lat, s_lon);
    }
}

bool gps_tick(void) {
    uint64_t now = (uint64_t)(esp_timer_get_time() / 1000ULL);
    if (now - s_last_ms < 350) return false;
    s_last_ms = now;

    if (s_sim) {
        s_sim_t += 0.14f;
        s_lat = 21.1702f + sinf(s_sim_t) * 0.0018f;
        s_lon = 72.8311f + cosf(s_sim_t * 0.7f) * 0.0022f;
        s_alt_m = 18.0f + sinf(s_sim_t * 0.5f) * 6.0f;
        s_spd_kmh = 24.5f + cosf(s_sim_t) * 5.0f;
        s_hdg_deg = fmodf(s_sim_t * 57.3f, 360.0f);
        if (s_hdg_deg < 0) s_hdg_deg += 360.0f;
        s_sats = 9;
        push_trail(s_lat, s_lon);
        return true;
    } else {
        char nbuf[96];
        if (hw_uart_read(nbuf, sizeof(nbuf)) > 0) {
            parse_nmea(nbuf);
            if (s_fix) push_trail(s_lat, s_lon);
            return true;
        }
    }
    return false;
}
