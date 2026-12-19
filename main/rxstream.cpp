// The radio's receive audio for web pages, for operating remotely (the SSB / CW page's Listen button).
// TCP port 8002, GET /audio: 8 kHz, 16-bit, mono PCM (little-endian), about 128 kbit/s, either as a WebSocket
// (binary messages of up to 50 ms; when the request asks for the upgrade) or as an endless plain HTTP body. The
// WebSocket is there because some security programs that scan web traffic hold an endless download back; the page
// tries it first. The page plays it with about 0.3 s of buffer. One listener at a time: a new one takes over.
// Its own port so the web server (one request at a time) never waits on it.
#include "auth.h"
#include "rxstream.h"
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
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

// SHA-1 and base64, only for the WebSocket handshake (RFC 6455: base64(SHA-1(key + GUID)))
static void sha1(const uint8_t* msg, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
    size_t total = ((len + 8) / 64 + 1) * 64;
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) {
            uint32_t v = 0;
            for (int k = 0; k < 4; k++) {
                size_t p = off + i * 4 + k;
                uint8_t b = p < len ? msg[p] : p == len ? 0x80 : 0;
                if (p >= total - 8) b = (uint8_t)(((uint64_t)len * 8) >> (8 * (total - 1 - p)));
                v = (v << 8) | b;
            }
            w[i] = v;
        }
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 20; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}

static void base64(const uint8_t* in, size_t n, char* out) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[o++] = T[(v >> 18) & 63];
        out[o++] = T[(v >> 12) & 63];
        out[o++] = i + 1 < n ? T[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? T[v & 63] : '=';
    }
    out[o] = 0;
}

// The value of a request header (case-insensitive name), or "" if missing.
static bool header(const char* req, const char* name, char* out, size_t cap) {
    size_t nl = strlen(name);
    for (const char* p = strstr(req, "\r\n"); p; p = strstr(p + 2, "\r\n")) {
        const char* l = p + 2;
        if (strncasecmp(l, name, nl) == 0 && l[nl] == ':') {
            l += nl + 1;
            while (*l == ' ') l++;
            size_t k = 0;
            while (l[k] && l[k] != '\r' && k + 1 < cap) { out[k] = l[k]; k++; }
            out[k] = 0;
            return true;
        }
    }
    out[0] = 0;
    return false;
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
    if (auth_required()) {                            // secure login on: the page adds ?k=<its login token>
        const char* k = strstr(req, "k=");
        char tok[40] = {};
        const char* eol = strstr(req, " HTTP/");
        if (k && (!eol || k < eol)) { size_t i = 0; k += 2; while (i < 32 && isxdigit((unsigned char)k[i])) { tok[i] = k[i]; i++; } }
        if (!auth_token_ok(tok)) {
            char d[200];
            snprintf(d, sizeof d, "HTTP/1.1 401 Unauthorized\r\n%sConnection: close\r\nContent-Length: 0\r\n\r\n", cors);
            sendAll(c, d, strlen(d));
            return;
        }
    }
    char h[320], key[64], up[32];
    bool ws = header(req, "Upgrade", up, sizeof up) && strcasecmp(up, "websocket") == 0 &&
              header(req, "Sec-WebSocket-Key", key, sizeof key) && key[0];
    if (ws) {
        char cat[128];
        snprintf(cat, sizeof cat, "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
        uint8_t dg[20];
        sha1((const uint8_t*)cat, strlen(cat), dg);
        char acc[32];
        base64(dg, 20, acc);
        snprintf(h, sizeof h, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                              "Sec-WebSocket-Accept: %s\r\n\r\n", acc);
    } else {
        snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\n"
                              "X-Sample-Rate: 8000\r\n%sConnection: close\r\n\r\n", cors);
    }
    if (!sendAll(c, h, strlen(h))) return;
    timeval stv = {3, 0};
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof stv);
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    ESP_LOGI(TAG, "listener connected (%s)", ws ? "WebSocket" : "plain stream");
    // One piece of audio: as a WebSocket binary message (header 0x82, length) or as it is.
    auto put = [&](const int16_t* p, uint32_t n) {
        if (ws) {
            uint8_t hd[4] = {0x82, 0, 0, 0};
            size_t hl = 2, len = n * 2;
            if (len < 126) hd[1] = (uint8_t)len;
            else { hd[1] = 126; hd[2] = (uint8_t)(len >> 8); hd[3] = (uint8_t)len; hl = 4; }
            if (!sendAll(c, hd, hl)) return false;
        }
        return sendAll(c, p, n * 2);
    };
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
            if (!put(buf, 400)) break;
            continue;
        }
        quiet = 0;
        bool okSend = true;
        while (r != w && okSend) {
            uint32_t n = w - r;
            if (n > 400) n = 400;
            for (uint32_t i = 0; i < n; i++) buf[i] = s_ring[(r + i) % RING];
            okSend = put(buf, n);
            r += n;
        }
        if (!okSend) break;
    }
    if (ws) {
        static const uint8_t bye[2] = {0x88, 0};               // WebSocket close
        send(c, bye, 2, 0);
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
