#include "web_srv.h"
#include "gfx.h"
#include "esp_http_server.h"
#include <stdlib.h>
#include <string.h>

static httpd_handle_t s_srv = NULL;
static volatile bool s_has_click = false;
static volatile int s_cx = 0, s_cy = 0;

static const char INDEX_HTML[] =
"<!doctype html><html><body style='margin:0;background:#111;color:#fff;font-family:monospace;text-align:center'>"
"<h3>S3OS Phone Remote Desktop</h3>"
"<canvas id='c' width='320' height='240' style='width:95vw;max-width:640px;image-rendering:pixelated;border:1px solid #48f'></canvas>"
"<script>"
"const c=document.getElementById('c'),x=c.getContext('2d'),im=x.createImageData(320,240);"
"c.onclick=e=>{const r=c.getBoundingClientRect();"
"const px=Math.floor((e.clientX-r.left)*320/r.width),py=Math.floor((e.clientY-r.top)*240/r.height);"
"fetch(`/click?x=${px}&y=${py}`);};"
"async function loop(){try{const r=await fetch('/fb');const b=new Uint16Array(await r.arrayBuffer());"
"const d=im.data;for(let i=0;i<76800;i++){const p=b[i];"
"d[i*4]=((p>>11)&31)<<3;d[i*4+1]=((p>>5)&63)<<2;d[i*4+2]=(p&31)<<3;d[i*4+3]=255;}"
"x.putImageData(im,0,0);}catch(e){}setTimeout(loop,250);}loop();"
"</script></body></html>";

static esp_err_t h_index(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_fb(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/octet-stream");
    const uint16_t *fb = gfx_framebuffer();
    return httpd_resp_send(req, (const char *)fb, SCREEN_W * SCREEN_H * 2);
}

static esp_err_t h_click(httpd_req_t *req) {
    char q[48];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char xs[8] = {0}, ys[8] = {0};
        if (httpd_query_key_value(q, "x", xs, sizeof(xs)) == ESP_OK &&
            httpd_query_key_value(q, "y", ys, sizeof(ys)) == ESP_OK) {
            s_cx = atoi(xs);
            s_cy = atoi(ys);
            s_has_click = true;
        }
    }
    return httpd_resp_sendstr(req, "OK");
}

void web_srv_start(void) {
    if (s_srv) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    if (httpd_start(&s_srv, &cfg) == ESP_OK) {
        httpd_uri_t u1 = { .uri = "/", .method = HTTP_GET, .handler = h_index };
        httpd_uri_t u2 = { .uri = "/fb", .method = HTTP_GET, .handler = h_fb };
        httpd_uri_t u3 = { .uri = "/click", .method = HTTP_GET, .handler = h_click };
        httpd_register_uri_handler(s_srv, &u1);
        httpd_register_uri_handler(s_srv, &u2);
        httpd_register_uri_handler(s_srv, &u3);
    }
}

bool web_srv_running(void) { return s_srv != NULL; }

bool web_srv_pop_click(int *x, int *y) {
    if (!s_has_click) return false;
    *x = s_cx; *y = s_cy;
    s_has_click = false;
    return true;
}
