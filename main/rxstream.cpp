// The radio's receive audio for web pages, for operating remotely (the SSB / CW page's Listen button).
// Plain HTTP on TCP port 8002: GET /audio answers with an endless body of 8 kHz, 16-bit, mono PCM (little-endian),
// about 128 kbit/s; the page plays it with about 0.3-0.5 s of buffer. One listener at a time: a new one takes over.
// Its own port so the web server (one request at a time) never waits on it.
#include "rxstream.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "lwip/sockets.h"

static const char* TAG = "rxaudio";
static const int PORT = 8002;
static const uint32_t RING = 16384;                      // 2 s at 8 kHz
static int16_t* s_ring;
static std::atomic<uint32_t> s_w{0};                    // samples written (position mod RING)
static std::atomic<bool> s_on{false};                    // somebody listens
static int s_acc, s_n;                                   // 48 -> 8 kHz: the mean of each 6 samples (the radio's filter
                                                         // has already band-limited the audio)

void rxstream_push48k(const int16_t* x, int n) {
    if (!s_on.load(std::memory_order_relaxed) || !s_ring) return;
    uint32_t w = s_w.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++) {
        s_acc += x[i];
        if (++s_n == 6) {
            s_ring[w % RING] = (int16_t)(s_acc / 6);
            w++;
            s_acc = 0;
            s_n = 0;
        }
    }
    s_w.store(w, std::memory_order_release);
}

static bool sendAll(int fd, const void* p, size_t n) {
    const char* c = (const char*)p;
    while (n) {
        int r = send(fd, c, n, 0);
        if (r <= 0) return false;
        c += r;
        n -= (size_t)r;
    }
    return true;
}

static bool pending(int lis) {                           // a new listener is waiting (it takes over)
    fd_set fs;
    FD_ZERO(&fs);
    FD_SET(lis, &fs);
    timeval tv = {0, 0};
    return select(lis + 1, &fs, nullptr, nullptr, &tv) > 0;
}

static void serve(int c, int lis) {
    timeval tv = {2, 0};
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char req[512];
    int got = 0;
    while (got < (int)sizeof req - 1) {                  // the request head
        int r = recv(c, req + got, sizeof req - 1 - got, 0);
        if (r <= 0) break;
        got += r;
        req[got] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    req[got] = 0;
    static const char cors[] = "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Private-Network: true\r\n";
    if (!strncmp(req, "OPTIONS ", 8)) {
        char h[256];
        snprintf(h, sizeof h, "HTTP/1.1 204 No Content\r\n%sAccess-Control-Allow-Methods: GET\r\nConnection: close\r\n\r\n", cors);
        sendAll(c, h, strlen(h));
        return;
    }
    if (strncmp(req, "GET /audio", 10) != 0) {
        char h[256];
        snprintf(h, sizeof h, "HTTP/1.1 404 Not Found\r\n%sConnection: close\r\nContent-Length: 0\r\n\r\n", cors);
        sendAll(c, h, strlen(h));
        return;
    }
    char h[320];
    snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\n"
                          "X-Sample-Rate: 8000\r\n%sConnection: close\r\n\r\n", cors);
    if (!sendAll(c, h, strlen(h))) return;
    timeval stv = {3, 0};
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof stv);
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    ESP_LOGI(TAG, "listener connected");
    s_on = true;
    uint32_t r = s_w.load(std::memory_order_acquire);
    static int16_t buf[400];                             // 50 ms
    int quiet = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        if (pending(lis)) break;
        uint32_t w = s_w.load(std::memory_order_acquire);
        if (w - r > RING - 2000) r = w - 2400;           // fell far behind (slow link): skip to 0.3 s behind
        if (w == r) {
            if (++quiet < 100) continue;                 // no audio for 2 s (radio unplugged): send 50 ms of silence
            quiet = 0;                                   // now and then, so a closed page is noticed
            memset(buf, 0, sizeof buf);
            if (!sendAll(c, buf, sizeof buf)) break;
            continue;
        }
        quiet = 0;
        bool okSend = true;
        while (r != w && okSend) {
            uint32_t n = w - r;
            if (n > 400) n = 400;
            for (uint32_t i = 0; i < n; i++) buf[i] = s_ring[(r + i) % RING];
            okSend = sendAll(c, buf, n * 2);
            r += n;
        }
        if (!okSend) break;
    }
    s_on = false;
    ESP_LOGI(TAG, "listener gone");
}

static void task(void*) {
    int lis = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int on = 1;
    setsockopt(lis, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (lis < 0 || bind(lis, (sockaddr*)&a, sizeof a) != 0 || listen(lis, 2) != 0) {
        ESP_LOGW(TAG, "port %d not available: no audio for web pages", PORT);
        if (lis >= 0) close(lis);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "receive audio for web pages on TCP port %d", PORT);
    for (;;) {
        int c = accept(lis, nullptr, nullptr);
        if (c < 0) { vTaskDelay(pdMS_TO_TICKS(200)); continue; }
        serve(c, lis);
        shutdown(c, SHUT_RDWR);
        close(c);
    }
}

void rxstream_start() {
    if (!s_ring) s_ring = (int16_t*)calloc(RING, sizeof(int16_t));   // PSRAM on the P4 (malloc prefers it for this size)
    if (!s_ring) { ESP_LOGW(TAG, "no memory: no audio for web pages"); return; }
    xTaskCreate(task, "rxaudio", 4096, nullptr, 4, nullptr);
}
