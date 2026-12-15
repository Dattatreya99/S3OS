#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    INPUT_NONE = 0,
    INPUT_MOUSE_MOVE = 1,
    INPUT_MOUSE_BTN  = 2,
    INPUT_KEY        = 3,
    INPUT_REFRESH    = 4,
    INPUT_FILE_DROP  = 5,
    INPUT_HTTP_DATA  = 6,
    INPUT_HOST_INFO  = 7,
    INPUT_WEB_IMG    = 8,
} input_type_t;

typedef struct {
    input_type_t type;
    int16_t a;
    int16_t b;
    uint16_t c;
} input_event_t;

bool vdisp_init(void);
void vdisp_flush(void);
void vdisp_beep(uint16_t freq_hz, uint16_t dur_ms);
void vdisp_send_pcm(const int16_t *samples, uint16_t count, uint16_t sample_rate);
void vdisp_http_request(const char *url);
void vdisp_web_gfx_request(const char *url);
void vdisp_send_file_pull(const char *name, const char *data, uint16_t len);
const char *vdisp_http_data(int *len_out);
const uint16_t *vdisp_web_img(int *w_out, int *h_out);
const char *vdisp_host_info(void);
bool vdisp_poll_input(input_event_t *evt);
uint32_t vdisp_frames_sent(void);
uint32_t vdisp_bytes_sent(void);
