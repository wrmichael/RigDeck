// The packet BBS over telnet (Settings, Packet, "BBS over telnet": a TCP port, 0 = off). Up to 3 connections; each
// logs in with a callsign and password set on the web page. Telnet commands from the client are dropped; the
// password is not echoed (WILL ECHO while it is typed). Closed after 15 minutes without input.
#include "bbs_telnet.h"
#include <cstring>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"

static const char* TAG = "bbstel";
static App* s_app = nullptr;

namespace {
enum : uint8_t { IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240, ECHO_OPT = 1, SGA = 3 };

struct Client {
    int fd = -1, id = 0;
    int tel = 0;                    // telnet parser: 0 data, 1 after IAC, 2 after WILL/WONT/DO/DONT, 3 in SB, 4 IAC in SB
    bool hidden = false;
    int64_t lastIn = 0;
};

void sendAll(int fd, const char* p, size_t n) {
    while (n) {
        int w = send(fd, p, n, 0);
        if (w <= 0) return;
        p += w;
        n -= (size_t)w;
    }
}

void closeClient(Client& c, const char* why) {
    if (c.id) s_app->bbsNetDrop(c.id);
    if (c.fd >= 0) close(c.fd);
    if (s_app->logFn) s_app->logFn((std::string("BBS telnet: connection closed (") + why + ")").c_str());
    c = Client();
}

// Text from the BBS to the client: "\n" -> "\r\n", and the echo switched for the password.
void flush(Client& c) {
    bool closed = false, hide = false;
    std::string t = s_app->bbsNetTake(c.id, closed, hide);
    if (hide != c.hidden) {
        const uint8_t e[3] = {IAC, (uint8_t)(hide ? WILL : WONT), ECHO_OPT};
        sendAll(c.fd, (const char*)e, 3);
        c.hidden = hide;
    }
    if (!t.empty()) {
        std::string o;
        o.reserve(t.size() + 16);
        for (char ch : t) {
            if (ch == '\n') o += '\r';
            o += ch;
        }
        sendAll(c.fd, o.data(), o.size());
    }
    if (closed) closeClient(c, "bye");
}

std::string strip(Client& c, const uint8_t* b, int n) {
    std::string o;
    for (int i = 0; i < n; i++) {
        uint8_t x = b[i];
        switch (c.tel) {
            case 0: if (x == IAC) c.tel = 1; else o += (char)x; break;
            case 1:
                if (x == IAC) { o += (char)x; c.tel = 0; }
                else if (x >= WILL && x <= DONT) c.tel = 2;
                else if (x == SB) c.tel = 3;
                else c.tel = 0;
                break;
            case 2: c.tel = 0; break;                       // the option byte
            case 3: if (x == IAC) c.tel = 4; break;
            case 4: c.tel = x == SE ? 0 : 3; break;
        }
    }
    return o;
}

void task(void*) {
    int lis = -1, port = 0;
    Client cl[3];
    uint8_t buf[256];
    for (;;) {
        int want = s_app->cfg.bbsTelnet;
        if (want != port) {
            if (lis >= 0) { close(lis); lis = -1; }
            for (auto& c : cl) if (c.fd >= 0) closeClient(c, "port changed");
            port = want;
            if (port > 0) {
                lis = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                int on = 1;
                setsockopt(lis, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
                sockaddr_in a = {};
                a.sin_family = AF_INET;
                a.sin_port = htons((uint16_t)port);
                a.sin_addr.s_addr = htonl(INADDR_ANY);
                if (lis < 0 || bind(lis, (sockaddr*)&a, sizeof a) != 0 || listen(lis, 2) != 0) {
                    ESP_LOGW(TAG, "port %d not available", port);
                    if (lis >= 0) close(lis);
                    lis = -1;
                } else ESP_LOGI(TAG, "packet BBS over telnet on TCP port %d", port);
            }
        }
        if (lis < 0) { vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(lis, &rd);
        int mx = lis;
        for (auto& c : cl) if (c.fd >= 0) { FD_SET(c.fd, &rd); if (c.fd > mx) mx = c.fd; }
        timeval tv = {0, 100000};
        int r = select(mx + 1, &rd, nullptr, nullptr, &tv);
        int64_t now = esp_timer_get_time() / 1000;
        if (r > 0 && FD_ISSET(lis, &rd)) {
            sockaddr_in pa = {};
            socklen_t pl = sizeof pa;
            int fd = accept(lis, (sockaddr*)&pa, &pl);
            if (fd >= 0) {
                Client* slot = nullptr;
                for (auto& c : cl) if (c.fd < 0) { slot = &c; break; }
                int id = slot ? s_app->bbsNetOpen() : 0;
                if (!id) {
                    const char* m = "RigDeck BBS: not available now (BBS off, no telnet logins set, or full).\r\n";
                    sendAll(fd, m, strlen(m));
                    close(fd);
                } else {
                    int on = 1;
                    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
                    slot->fd = fd;
                    slot->id = id;
                    slot->lastIn = now;
                    const uint8_t sga[3] = {IAC, WILL, SGA};
                    sendAll(fd, (const char*)sga, 3);
                    char ip[16];
                    inet_ntoa_r(pa.sin_addr, ip, sizeof ip);
                    if (s_app->logFn) s_app->logFn((std::string("BBS telnet: connection from ") + ip).c_str());
                }
            }
        }
        for (auto& c : cl) {
            if (c.fd < 0) continue;
            if (r > 0 && FD_ISSET(c.fd, &rd)) {
                int n = recv(c.fd, buf, sizeof buf, 0);
                if (n <= 0) { closeClient(c, "client left"); continue; }
                c.lastIn = now;
                std::string t = strip(c, buf, n);
                if (!t.empty()) s_app->bbsNetIn(c.id, t);
            }
            if (now - c.lastIn > 15 * 60 * 1000) {
                const char* m = "\r\nNo input for 15 minutes: bye.\r\n";
                sendAll(c.fd, m, strlen(m));
                closeClient(c, "idle");
                continue;
            }
            flush(c);
        }
    }
}
}  // namespace

void bbs_telnet_start(App& app) {
    s_app = &app;
    // stack in PSRAM: internal (DMA-capable) memory is short on the 7B boards, and this task only uses the network
    // and the microSD card (no flash writes, which would need an internal stack)
    if (xTaskCreatePinnedToCoreWithCaps(task, "bbstel", 6144, nullptr, 3, nullptr, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        ESP_LOGE("bbstel", "could not start the telnet task");
}
