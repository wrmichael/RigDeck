#include <atomic>
#include <map>
#include <vector>
// HTTP server: the control page plus a small JSON API the page polls.
#include "platform.h"
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cctype>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_log.h"

static const char* TAG = "web";
#if CONFIG_IDF_TARGET_ESP32P4
void wifichip_register(httpd_handle_t srv);
void ota_register(httpd_handle_t srv);
#include "sdlog.h"
#include "parks_srv.h"
#include "mapfile.h"          // wifi_chip.cpp: firmware upload for the Wi-Fi chip
#endif
#include "peers_net.h"
#include "screenshot.h"
#include "dsi_guard.h"
#include "https_srv.h"
#include "auth.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_IC7100_DISPLAY
#include "ui.h"
#endif
static App* s_app;
// gzip-compressed at build time (main/CMakeLists.txt, tools/gzip_file.py), sent as Content-Encoding: gzip
extern const char index_html_start[] asm("_binary_index_html_gz_start");
extern const char index_html_end[] asm("_binary_index_html_gz_end");
extern const char multi_html_start[] asm("_binary_multi_html_gz_start");
extern const char multi_html_end[] asm("_binary_multi_html_gz_end");
extern const uint8_t icon_png_start[] asm("_binary_icon_png_start");
extern const uint8_t icon_png_end[] asm("_binary_icon_png_end");

// The page's icon, for the browser tab and a phone's home screen (browsers ask for these names on their own).
static esp_err_t hIcon(httpd_req_t* req) {
    httpd_resp_set_type(req, "image/png");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, (const char*)icon_png_start, icon_png_end - icon_png_start);
}

static std::string urlDecode(const char* s, size_t n) {
    std::string o;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            char h[3] = {s[i + 1], s[i + 2], 0};
            o += (char)strtol(h, nullptr, 16);
            i += 2;
        } else o += s[i];
    }
    return o;
}

static void parseForm(const std::string& body, std::map<std::string, std::string>& out) {
    size_t p = 0;
    while (p < body.size()) {
        size_t amp = body.find('&', p);
        if (amp == std::string::npos) amp = body.size();
        size_t eq = body.find('=', p);
        if (eq != std::string::npos && eq < amp)
            out[urlDecode(body.data() + p, eq - p)] = urlDecode(body.data() + eq + 1, amp - eq - 1);
        p = amp + 1;
    }
}

static std::string query(httpd_req_t* req) {
    size_t len = httpd_req_get_url_query_len(req);
    if (len == 0 || len > 1024) return "";
    std::string q(len + 1, 0);
    if (httpd_req_get_url_query_str(req, &q[0], len + 1) != ESP_OK) return "";
    q.resize(len);
    return q;
}

// What the web server is doing right now, for the internal-RAM low-point tracer (app_main.cpp).
std::atomic<const char*> g_webNow{nullptr};
struct WebBusy { WebBusy(const char* w) { g_webNow = w; } ~WebBusy() { g_webNow = nullptr; } };

static esp_err_t sendJson(httpd_req_t* req, const std::string& js) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, js.data(), js.size());
}

static esp_err_t hIndex(httpd_req_t* req) {
    WebBusy wb("sending the page");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

// All stations in one window: each RigDeck's own page in a frame (the list is kept in the browser).
static esp_err_t hMulti(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, multi_html_start, multi_html_end - multi_html_start);
}

// GET /api/health: small status for the all-stations page, readable from any page (it may be another RigDeck's
// or a file on a computer). Nothing in it changes anything or is private.
static esp_err_t hHealth(httpd_req_t* req) {
    std::string js = s_app->healthJson();
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, js.data(), js.size());
}

// Short of internal DMA-capable RAM (the network's send buffers come from it; 0 kB on the mobile unit while Share
// ran, 2026-12-25): the page's frequent polls get a small "busy" answer and ask again a few seconds later, so the
// RAM goes to what is being done (a secure page, an email) instead of a ~6 kB state reply.
static bool dmaShort(httpd_req_t* req) {
    size_t dma = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (dma >= 8 * 1024) return false;
    static int64_t lastLog = -100000;
    int64_t now = esp_timer_get_time() / 1000;
    if (now - lastLog > 10000) { lastLog = now; ESP_LOGW(TAG, "short of memory (DMA-capable %u kB): polls answered busy", (unsigned)(dma / 1024)); }
    httpd_resp_set_status(req, "503 Service Unavailable");
    httpd_resp_set_hdr(req, "Retry-After", "3");
    httpd_resp_send(req, "busy", 4);
    return true;
}

static esp_err_t hState(httpd_req_t* req) {
    WebBusy wb("state");
#if CONFIG_ESP_HTTPS_SERVER_ENABLE
    https_seen(req->handle);                         // a secure page is open: keep the HTTPS server
#endif
    if (dmaShort(req)) return ESP_OK;
    std::map<std::string, std::string> a;
    parseForm(query(req), a);
    // An open, visible control page is the remote control point: the operator is present (TX watchdog).
    // A hidden tab, minimised window or locked phone sends act=0 and lets the watchdog count down.
    if (a["act"] == "1") s_app->activity();
    return sendJson(req, s_app->stateJson((uint32_t)strtoul(a["since"].c_str(), nullptr, 10),
                                           (uint32_t)strtoul(a["psk"].c_str(), nullptr, 10), a["cfg"] == "1",
                                           (uint32_t)strtoul(a["cwd"].c_str(), nullptr, 10),
                                           (uint32_t)strtoul(a["jt"].c_str(), nullptr, 10)));
}

static esp_err_t hSpec(httpd_req_t* req) { WebBusy wb("spectrum"); if (dmaShort(req)) return ESP_OK; return sendJson(req, s_app->spectrumJson()); }

static esp_err_t hCmd(httpd_req_t* req) {
    WebBusy wb("command");
    if (req->content_len > 4096) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "too long");   // the whole Settings form fits
    std::string body(req->content_len, 0);
    size_t got = 0;
    while (got < body.size()) {
        int r = httpd_req_recv(req, &body[got], body.size() - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    std::map<std::string, std::string> a;
    parseForm(body, a);
    std::string c = a["c"];
    a.erase("c");
#if CONFIG_IC7100_DISPLAY
    if (c == "dsi") {                                 // the screen's video feed (dsi_guard.c): op=stat | resync | qos (v=0/1)
        const std::string& op = a["op"];
        if (op == "resync") dsi_guard_resync_by_hand("web page");
        else if (op == "qos") dsi_guard_qos(a["v"] != "0");
#ifdef RD_DSI_FLOOD
        else if (op == "starve") dsi_guard_starve(atoi(a["ms"].c_str()));
        else if (op == "auto") dsi_guard_auto(a["v"] != "0");
#endif
        char j[140];
        snprintf(j, sizeof j, "{\"ok\":true,\"underruns\":%u,\"resyncs\":%u,\"during\":%u,\"qos\":%d}", (unsigned)dsi_guard_underruns(),
                 (unsigned)dsi_guard_resyncs(), (unsigned)dsi_guard_resync_underruns(), dsi_guard_qos_on() ? 1 : 0);
        return sendJson(req, j);
    }
#endif
    return sendJson(req, s_app->command(c, a));
}

// FM repeaters: a CHIRP CSV file as the request body (?replace=1 replaces the list), and the list as a CHIRP CSV.
static esp_err_t hRptImport(httpd_req_t* req) {
    WebBusy wb("repeater import");
    if (req->content_len > 512 * 1024) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "file too big (512 kB at most)");
    std::string body(req->content_len, 0);
    size_t got = 0;
    while (got < body.size()) {
        int r = httpd_req_recv(req, &body[got], body.size() - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    std::map<std::string, std::string> a;
    parseForm(query(req), a);
    return sendJson(req, s_app->rptImport(body, a["replace"] == "1"));
}
static esp_err_t hRptExport(httpd_req_t* req) {
    WebBusy wb("repeater export");
    std::string csv = s_app->rptExport();
    httpd_resp_set_type(req, "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"repeaters.csv\"");
    return httpd_resp_send(req, csv.data(), csv.size());
}

// Listening: the received audio since byte position ?pos=N, as 12 kHz 8-bit mu-law. The first 4 bytes are the
// new end position (little endian); the page asks again a few times a second.
static esp_err_t hAudio(httpd_req_t* req) {
    WebBusy wb("audio");
    std::map<std::string, std::string> a;
    parseForm(query(req), a);
    static std::vector<uint8_t> buf;                 // the server runs one request at a time
    uint32_t end = s_app->audioRead((uint32_t)strtoul(a["pos"].c_str(), nullptr, 10), buf, 12000);
    uint8_t hdr[4] = {(uint8_t)end, (uint8_t)(end >> 8), (uint8_t)(end >> 16), (uint8_t)(end >> 24)};
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (httpd_resp_send_chunk(req, (const char*)hdr, 4) != ESP_OK) return ESP_FAIL;
    if (!buf.empty() && httpd_resp_send_chunk(req, (const char*)buf.data(), buf.size()) != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// The all-stations page (/multi, served by another RigDeck or opened from a file) may read the log: a page on the home
// network or a file ("null"), not any web site.
static void allowLanPage(httpd_req_t* req) {
    static char o[64];                               // kept until the reply is sent (the server runs one request at a time)
    size_t n = httpd_req_get_hdr_value_len(req, "Origin");
    if (!n || n >= sizeof o || httpd_req_get_hdr_value_str(req, "Origin", o, sizeof o) != ESP_OK) return;
    bool ok = !strcmp(o, "null");
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!ok && sscanf(o, "http://%u.%u.%u.%u", &a, &b, &c, &d) == 4)
        ok = a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31);
    if (ok) httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", o);
}

static esp_err_t hLog(httpd_req_t* req) {
    WebBusy wb("log download");
    allowLanPage(req);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment");   // the page supplies a dated file name
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    bool archive = req->user_ctx != nullptr;
    FILE* f = fopen(s_app->logFile(archive).c_str(), "r");
    if (!f) {                                        // nothing logged yet: still a valid, empty ADIF file
        std::string h = adifHeader();
        return httpd_resp_send(req, h.data(), h.size());
    }
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) { fclose(f); return ESP_FAIL; }
    fclose(f);
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// POST /api/mic: phone microphone (Talk on the SSB / CW tab), 8 kHz 16-bit little-endian samples, about 0.1 s a
// request; "?stop=1" ends the transmission. The page uses the https address: browsers give a page the
// microphone only there.
static esp_err_t hMic(httpd_req_t* req) {
    WebBusy wb("talk");
    char q[24] = {};
    if (httpd_req_get_url_query_str(req, q, sizeof q) == ESP_OK && strstr(q, "stop=1")) {
        s_app->micStop();
        return sendJson(req, "{\"ok\":true}");
    }
    std::vector<int16_t> pcm(2048);                  // 4 kB: from PSRAM (bigger than CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL)
    size_t cap = pcm.size() * 2, got = 0, left = req->content_len;
    char skip[64];
    while (left > 0) {                               // anything past 4 kB is read and dropped
        char* to = got < cap ? (char*)pcm.data() + got : skip;
        size_t room = got < cap ? cap - got : sizeof skip;
        int r = httpd_req_recv(req, to, left < room ? left : room);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) return ESP_FAIL;
        if (got < cap) got += r;
        left -= r;
    }
    std::string e = s_app->micData(pcm.data(), got / 2);
    if (!e.empty()) return sendJson(req, "{\"ok\":false,\"err\":\"" + e + "\"}");
    return sendJson(req, "{\"ok\":true}");
}

#if CONFIG_ESP_HTTPS_SERVER_ENABLE
// Share: start the secure page. Short of internal DMA-capable RAM (mobile unit away from home, 2026-12-20: 2-6 kB
// where 12 kB were thought enough; 2026-12-27: it started at 14 kB and every connection then failed, so 20 kB): stop any transmission (FT8 / FT4, CW, tune) and its buffers, wait up to 5 s for the RAM
// to come back and try once more; if it does not, say how much there is and that a restart frees it.
static bool shareStart(const char* why, std::string* err) {
    if (https_start(why, err)) return true;
    auto dmaFree = [] { return (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024); };
    if (dmaFree() >= 20) return false;                 // another reason: keep its message
    bool tx = s_app->txActive();
    s_app->command("halt", {});
    s_app->command("cwstop", {});
    ESP_LOGW(TAG, "Share: internal DMA-capable RAM %u kB, below 20 kB: %s, waiting up to 5 s",
             dmaFree(), tx ? "transmission stopped" : "nothing was transmitting");
    for (int i = 0; i < 10 && dmaFree() < 20; i++) vTaskDelay(pdMS_TO_TICKS(500));
    if (https_start(why, err)) return true;
    if (err && dmaFree() < 20)
        *err = "RigDeck is short of memory for the secure page (" + std::to_string(dmaFree()) + " kB of the 20 kB it "
               "needs" + (tx ? ", even with transmitting stopped" : "") + "). Restart RigDeck to free it, then Share again.";
    return false;
}

// POST /api/https?start=1: start the HTTPS server (Share from the plain page) and answer with the secure address
// of the page asking, the address it used (home network or hotspot). ?stop=1 from the secure page: done with it.
static esp_err_t hHttps(httpd_req_t* req) {
    WebBusy wb("https");
    char q[24] = {};
    httpd_req_get_url_query_str(req, q, sizeof q);
    if (strstr(q, "stop=1")) {
        if (https_is(req->handle)) https_stop_soon();
        return sendJson(req, "{\"ok\":true}");
    }
    std::string why;
    if (!shareStart("asked by the page", &why))
        return sendJson(req, "{\"ok\":false,\"err\":\"" + (why.empty() ? std::string("the secure page could not be started") : why) + "\"}");
    char ip[48] = "";
    struct sockaddr_storage sa;
    socklen_t sl = sizeof sa;
    int fd = httpd_req_to_sockfd(req);
    if (getsockname(fd, (struct sockaddr*)&sa, &sl) == 0) {
        if (sa.ss_family == AF_INET) inet_ntop(AF_INET, &((struct sockaddr_in*)&sa)->sin_addr, ip, sizeof ip);
#if LWIP_IPV6
        else if (sa.ss_family == AF_INET6) {
            const struct sockaddr_in6* a6 = (const struct sockaddr_in6*)&sa;
            const uint8_t* b = (const uint8_t*)&a6->sin6_addr;
            static const uint8_t v4map[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
            if (!memcmp(b, v4map, 12)) snprintf(ip, sizeof ip, "%u.%u.%u.%u", b[12], b[13], b[14], b[15]);
        }
#endif
    }
    return sendJson(req, std::string("{\"ok\":true,\"addr\":\"") + ip + "\"}");
}
#endif

// GET /screenshot.bmp: the touch screen as it is now (7B), for the guide and articles. 16-bit BMP (RGB565 with
// bit masks, rows top first), sent from the PSRAM copy a few rows at a time. 404 on the NANO (no screen).
bool (*screenshot_take_fn)(screenshot_t* s) = nullptr;
void (*screenshot_free_fn)(screenshot_t* s) = nullptr;

static esp_err_t hScreenshot(httpd_req_t* req) {
    WebBusy wb("screenshot");
    screenshot_t s = {};
    if (!screenshot_take_fn || !screenshot_take_fn(&s)) {
        httpd_resp_set_status(req, "404 Not Found");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, screenshot_take_fn ? "screenshot failed (no memory?)" : "no touch screen on this board");
    }
    const uint32_t row = (uint32_t)s.w * 2, img = row * (uint32_t)s.h, off = 14 + 40 + 12;
    uint8_t hd[14 + 40 + 12] = {};
    auto put32 = [&](int at, uint32_t v) { for (int i = 0; i < 4; i++) hd[at + i] = (uint8_t)(v >> (8 * i)); };
    hd[0] = 'B'; hd[1] = 'M';
    put32(2, off + img); put32(10, off);
    put32(14, 40); put32(18, (uint32_t)s.w); put32(22, (uint32_t)(-s.h));   // negative height: top row first
    hd[26] = 1; hd[28] = 16; put32(30, 3);                                     // 1 plane, 16 bit, BI_BITFIELDS
    put32(34, img); put32(38, 2835); put32(42, 2835);                         // 72 dpi
    put32(54, 0xF800); put32(58, 0x07E0); put32(62, 0x001F);                  // RGB565 masks
    httpd_resp_set_type(req, "image/bmp");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t e = httpd_resp_send_chunk(req, (const char*)hd, sizeof hd);
    for (int y = 0; e == ESP_OK && y < s.h; y += 8) {                        // 8 rows = 16 kB a chunk (1024 wide)
        int n = s.h - y < 8 ? s.h - y : 8;
        if ((uint32_t)s.stride == row) e = httpd_resp_send_chunk(req, (const char*)s.data + (size_t)y * s.stride, (size_t)row * n);
        else for (int k = 0; k < n && e == ESP_OK; k++) e = httpd_resp_send_chunk(req, (const char*)s.data + (size_t)(y + k) * s.stride, row);
    }
    screenshot_free_fn(&s);
    if (e != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(req, nullptr, 0);
}

// Every page and request, on the HTTP server (port 80) and the HTTPS server (port 443) alike.
static void registerAll(httpd_handle_t srv) {
    static const httpd_uri_t uris[] = {
        {"/", HTTP_GET, hIndex, nullptr},
        {"/multi", HTTP_GET, hMulti, nullptr},
        {"/api/state", HTTP_GET, hState, nullptr},
        {"/api/health", HTTP_GET, hHealth, nullptr},
        {"/api/spec", HTTP_GET, hSpec, nullptr},
        {"/api/cmd", HTTP_POST, hCmd, nullptr},
        {"/log.adi", HTTP_GET, hLog, nullptr},
        {"/archive.adi", HTTP_GET, hLog, (void*)1},
        {"/api/audio", HTTP_GET, hAudio, nullptr},
        {"/screenshot.bmp", HTTP_GET, hScreenshot, nullptr},
        {"/api/mic", HTTP_POST, hMic, nullptr},
        {"/api/rptimport", HTTP_POST, hRptImport, nullptr},
        {"/repeaters.csv", HTTP_GET, hRptExport, nullptr},
#if CONFIG_ESP_HTTPS_SERVER_ENABLE
        {"/api/https", HTTP_POST, hHttps, nullptr},
#endif
        {"/favicon.ico", HTTP_GET, hIcon, nullptr},
        {"/icon.png", HTTP_GET, hIcon, nullptr},
        {"/apple-touch-icon.png", HTTP_GET, hIcon, nullptr},
        {"/apple-touch-icon-precomposed.png", HTTP_GET, hIcon, nullptr},
    };
    for (auto& u : uris) httpd_register_uri_handler(srv, &u);
    auth_register(srv);
    peers_register(srv);
#if CONFIG_IDF_TARGET_ESP32P4
    wifichip_register(srv);
    ota_register(srv);
    sdlog_register(srv);
    usbdiag_register(srv);
    mapfile_register(srv);
    k0dog_register(srv);
    parks_register(srv);
    mailer_register(srv, *s_app);
    worklist_register(srv, *s_app);
#endif
}

void web_start(App& app) {
    s_app = &app;
    auth_init(app);
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 10240;
    cfg.max_uri_handlers = 48;
    cfg.recv_wait_timeout = 30;                      // a firmware upload pauses while the Wi-Fi chip erases
    cfg.lru_purge_enable = true;
    httpd_handle_t srv = nullptr;
    if (httpd_start(&srv, &cfg) != ESP_OK) { ESP_LOGE(TAG, "HTTP server failed to start"); return; }
    registerAll(srv);
#if CONFIG_ESP_HTTPS_SERVER_ENABLE
    https_init(registerAll);                         // started only when needed (Share, Talk on): https_srv.cpp
#if CONFIG_IC7100_DISPLAY
    // Share on the touch screen: started in a task of its own with an internal stack (the LVGL task's stack is in
    // PSRAM, and making a certificate writes flash, which asserts on a PSRAM stack)
    static std::atomic<int> s_shState{1};
    static std::string s_shErr;
    ui_https_start_fn = [] {
        if (s_shState.load() == 0) return;
        s_shState = 0;
        if (xTaskCreate([](void*) {
                std::string why;
                bool ok = shareStart("Share on the touch screen", &why);
                s_shErr = why;
                s_shState = ok ? 1 : -1;
                vTaskDelete(nullptr);
            }, "share", 6144, nullptr, 3, nullptr) != pdPASS) { s_shErr = "not enough memory"; s_shState = -1; }
    };
    ui_https_state_fn = [](std::string* err) {
        int s = s_shState.load();
        if (s == 1 && !https_running()) s = -1;
        if (err && s < 0) *err = s_shErr;
        return s;
    };
#endif
#endif
}
