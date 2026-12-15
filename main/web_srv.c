#include "web_srv.h"
#include "gfx.h"
#include "fs.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static httpd_handle_t s_srv = NULL;
static volatile bool s_has_click = false;
static volatile int s_cx = 0, s_cy = 0;
static volatile bool s_has_key = false;
static volatile uint8_t s_key = 0;
static volatile bool s_has_run = false;
static char s_run_name[24] = "";

static const char INDEX_HTML[] =
"<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>"
"<style>body{margin:8px;background:#111;color:#eee;font-family:monospace}button,input{background:#223;color:#fff;border:1px solid #48f;padding:4px 8px;margin:2px}"
"textarea{width:100%;max-width:640px;height:140px;background:#181c24;color:#6f8;border:1px solid #48f;font-family:monospace}</style></head><body>"
"<h3>S3OS Companion Portal</h3>"
"<canvas id='c' width='480' height='320' tabindex='0' style='width:95vw;max-width:960px;image-rendering:pixelated;border:1px solid #48f'></canvas>"
"<div><input id='fn' value='my.s3app' size='14'><button onclick='save(0)'>Save</button><button onclick='save(1)'>Save&Run</button>"
"<button onclick='ls()'>Refresh</button> <input type='file' id='uf' onchange='up()'></div>"
"<textarea id='ed'>#NAME: MyApp\nCLS 0\nTEXT 10,10,\"Hello Web!\",5\n</textarea>"
"<div id='fl'></div>"
"<div>OTA .bin: <input type='file' id='of' accept='.bin'><button onclick='ota()'>Flash OTA</button><span id='os'></span></div>"
"<script>"
"const c=document.getElementById('c'),x=c.getContext('2d'),im=x.createImageData(480,320);"
"c.onclick=e=>{c.focus();const r=c.getBoundingClientRect();"
"fetch(`/click?x=${Math.floor((e.clientX-r.left)*480/r.width)}&y=${Math.floor((e.clientY-r.top)*320/r.height)}`);};"
"c.onkeydown=e=>{e.preventDefault();let k=e.key==='Enter'?13:e.key==='Backspace'?8:(e.key.length===1?e.key.charCodeAt(0):0);if(k)fetch(`/key?k=${k}`);};"
"async function loop(){try{const r=await fetch('/fb');const b=new Uint16Array(await r.arrayBuffer());"
"const d=im.data;for(let i=0;i<153600;i++){const p=b[i];d[i*4]=((p>>11)&31)<<3;d[i*4+1]=((p>>5)&63)<<2;d[i*4+2]=(p&31)<<3;d[i*4+3]=255;}"
"x.putImageData(im,0,0);}catch(e){}setTimeout(loop,250);}loop();"
"async function ls(){const r=await(await fetch('/api/ls')).json();"
"document.getElementById('fl').innerHTML=r.map(f=>`${f.n} (${f.s}B) <button onclick=\"ed('${f.n}')\">Edit</button><button onclick=\"runf('${f.n}')\">Run</button><button onclick=\"rmf('${f.n}')\">Del</button>`).join('<br>');}ls();"
"async function ed(n){document.getElementById('fn').value=n;document.getElementById('ed').value=await(await fetch('/api/cat?name='+encodeURIComponent(n))).text();}"
"async function runf(n){await fetch('/api/run?name='+encodeURIComponent(n));}"
"async function rmf(n){await fetch('/api/rm?name='+encodeURIComponent(n));ls();}"
"async function save(run){const n=document.getElementById('fn').value;await fetch('/api/upload?name='+encodeURIComponent(n),{method:'POST',body:document.getElementById('ed').value});ls();if(run)runf(n);}"
"async function up(){const f=document.getElementById('uf').files[0];if(!f)return;await fetch('/api/upload?name='+encodeURIComponent(f.name),{method:'POST',body:await f.arrayBuffer()});ls();}"
"async function ota(){const f=document.getElementById('of').files[0];if(!f)return;document.getElementById('os').innerText='Flashing...';const r=await fetch('/api/ota',{method:'POST',body:f});document.getElementById('os').innerText=await r.text();}"
"</script></body></html>";

static void get_qparam(httpd_req_t *req, const char *key, char *out, size_t sz) {
    out[0] = '\0';
    char q[64];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        httpd_query_key_value(q, key, out, sz);
    }
}

static esp_err_t h_index(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_fb(httpd_req_t *req) {
    httpd_resp_set_type(req, "application/octet-stream");
    return httpd_resp_send(req, (const char *)gfx_framebuffer(), SCREEN_W * SCREEN_H * 2);
}

static esp_err_t h_click(httpd_req_t *req) {
    char xs[8], ys[8];
    get_qparam(req, "x", xs, sizeof(xs));
    get_qparam(req, "y", ys, sizeof(ys));
    s_cx = atoi(xs); s_cy = atoi(ys); s_has_click = true;
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_key(httpd_req_t *req) {
    char ks[8];
    get_qparam(req, "k", ks, sizeof(ks));
    s_key = (uint8_t)atoi(ks); s_has_key = true;
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_ls(httpd_req_t *req) {
    fs_entry_t ents[FS_MAX_FILES];
    int n = fs_list(ents, FS_MAX_FILES);
    char *json = malloc(1024);
    if (!json) return httpd_resp_send_500(req);
    size_t op = 0;
    op += snprintf(json + op, 1024 - op, "[");
    for (int i = 0; i < n && op < 960; i++) {
        op += snprintf(json + op, 1024 - op, "%s{\"n\":\"%s\",\"s\":%u}",
                       i ? "," : "", ents[i].name, (unsigned)ents[i].size);
    }
    snprintf(json + op, 1024 - op, "]");
    httpd_resp_set_type(req, "application/json");
    esp_err_t rc = httpd_resp_sendstr(req, json);
    free(json);
    return rc;
}

static esp_err_t h_cat(httpd_req_t *req) {
    char name[24]; get_qparam(req, "name", name, sizeof(name));
    char *buf = malloc(1024);
    if (!buf) return httpd_resp_send_500(req);
    int n = fs_read(name, buf, 1024);
    if (n < 0) { free(buf); return httpd_resp_send_404(req); }
    httpd_resp_set_type(req, "text/plain");
    esp_err_t rc = httpd_resp_send(req, buf, n);
    free(buf);
    return rc;
}

static esp_err_t h_upload(httpd_req_t *req) {
    char name[24]; get_qparam(req, "name", name, sizeof(name));
    if (!name[0] || req->content_len > 2048) return httpd_resp_send_500(req);
    char *buf = malloc(req->content_len + 1);
    if (!buf) return httpd_resp_send_500(req);
    int r = httpd_req_recv(req, buf, req->content_len);
    bool ok = (r >= 0) && fs_write(name, buf, (size_t)r);
    free(buf);
    return httpd_resp_sendstr(req, ok ? "OK" : "ERR");
}

static esp_err_t h_rm(httpd_req_t *req) {
    char name[24]; get_qparam(req, "name", name, sizeof(name));
    return httpd_resp_sendstr(req, fs_delete(name) ? "OK" : "ERR");
}

static esp_err_t h_run(httpd_req_t *req) {
    char name[24]; get_qparam(req, "name", name, sizeof(name));
    snprintf(s_run_name, sizeof(s_run_name), "%s", name);
    s_has_run = true;
    return httpd_resp_sendstr(req, "OK");
}

static esp_err_t h_ota(httpd_req_t *req) {
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return httpd_resp_send_500(req);
    esp_ota_handle_t h = 0;
    if (esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) return httpd_resp_send_500(req);
    char *buf = malloc(1024);
    if (!buf) { esp_ota_abort(h); return httpd_resp_send_500(req); }
    int rem = req->content_len;
    while (rem > 0) {
        int r = httpd_req_recv(req, buf, rem > 1024 ? 1024 : rem);
        if (r <= 0) { free(buf); esp_ota_abort(h); return httpd_resp_send_500(req); }
        esp_ota_write(h, buf, r);
        rem -= r;
    }
    free(buf);
    if (esp_ota_end(h) == ESP_OK && esp_ota_set_boot_partition(part) == ESP_OK) {
        httpd_resp_sendstr(req, "OTA OK! Rebooting...");
        esp_restart();
        return ESP_OK;
    }
    return httpd_resp_send_500(req);
}

void web_srv_start(void) {
    if (s_srv) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    if (httpd_start(&s_srv, &cfg) == ESP_OK) {
        httpd_uri_t uris[10] = {
            { .uri = "/",           .method = HTTP_GET,  .handler = h_index },
            { .uri = "/fb",         .method = HTTP_GET,  .handler = h_fb },
            { .uri = "/click",      .method = HTTP_GET,  .handler = h_click },
            { .uri = "/key",        .method = HTTP_GET,  .handler = h_key },
            { .uri = "/api/ls",     .method = HTTP_GET,  .handler = h_ls },
            { .uri = "/api/cat",    .method = HTTP_GET,  .handler = h_cat },
            { .uri = "/api/upload", .method = HTTP_POST, .handler = h_upload },
            { .uri = "/api/rm",     .method = HTTP_GET,  .handler = h_rm },
            { .uri = "/api/run",    .method = HTTP_GET,  .handler = h_run },
            { .uri = "/api/ota",    .method = HTTP_POST, .handler = h_ota },
        };
        for (int i = 0; i < 10; i++) httpd_register_uri_handler(s_srv, &uris[i]);
    }
}

bool web_srv_running(void) { return s_srv != NULL; }
bool web_srv_pop_click(int *x, int *y) { if (!s_has_click) return false; *x = s_cx; *y = s_cy; s_has_click = false; return true; }
bool web_srv_pop_key(uint8_t *ch) { if (!s_has_key) return false; *ch = s_key; s_has_key = false; return true; }
bool web_srv_pop_run(char *name, size_t sz) { if (!s_has_run) return false; snprintf(name, sz, "%s", s_run_name); s_has_run = false; return true; }
