// Wi-Fi: always an access point (the "hotspot" you connect your phone or laptop to), and optionally
// also a client on an existing network so NTP and a logging PC are reachable.
#include "platform.h"
#include "clock.h"
#include <cstring>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include <cctype>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "ping/ping_sock.h"
#include "netlog.h"
#include "lwip/netdb.h"
#include <atomic>
#include <mutex>
#include <string>

static const char* TAG = "net";
static App* s_app;
static esp_netif_t* s_staNetif = nullptr;
static bool s_want = false;                          // the home network should be joined
static bool s_sntp = false;
static int s_retry = 0;
// Several networks (Settings: home network, network 2, 3, 4): the one being tried, failures on it in a row, and
// whole rounds through the list without a connection (the wait between rounds grows like a single network's).
static int s_netIdx = 0;
static int s_netFails = 0;
static int s_round = 0;
static std::atomic<bool> s_rejoin{false};           // left on purpose to join again: the disconnect is no failure
static std::atomic<int> s_applyIdx{-1};             // a network to set up before the next try (from the retry timer)
// s_st is changed by the Wi-Fi event task, the retry timer (esp_timer task), the join / leave task and the
// signal-strength task: its strings are only touched with s_stMtx held (two tasks assigning one std::string at
// once corrupt the heap). The app's copy is made from a snapshot, outside this lock.
static App::StaStatus s_st;
static std::mutex s_stMtx;
static esp_timer_handle_t s_retryTimer = nullptr;
static std::atomic<int> s_ctlReq{0};                // 0 none, -1 leave, 1 auto connect, n > 1 join network n - 1 (1-based)
static std::atomic<bool> s_ctlBusy{false};

static void publish() {
    App::StaStatus st;
    { std::lock_guard<std::mutex> lk(s_stMtx); st = s_st; }
    std::string s = "AP \"" + s_app->cfg.apSsid + "\" 192.168.4.1";
    if (st.state != "off") s += ", home network " + (st.ip.empty() ? st.state : st.ip);
    s_app->setNetInfo(s);
    s_app->setStaStatus(st);
}

static void setState(const char* state, const std::string& reason = "") {
    {
        std::lock_guard<std::mutex> lk(s_stMtx);
        s_st.state = state;
        s_st.reason = reason;
        if (strcmp(state, "connected")) { s_st.ip.clear(); s_st.rssi = 0; }
    }
    publish();
}

// What a disconnect reason means for the person holding the board (wifi_err_reason_t numbers).
static std::string reasonText(int r) {
    switch (r) {
    case 201: return "network not found: check the name; it must be a 2.4 GHz network";
    case 210: case 211: return "network found but its security type is not supported";
    case 212: return "signal too weak";
    case 15: case 202: case 204: return "wrong password?";
    case 2: case 203: case 205: return "the router refused the connection";
    case 200: return "signal lost";
    default: return "disconnected (reason " + std::to_string(r) + ")";
    }
}

// Link check: while joined, ping the router every 20 s. If it answered earlier on this connection
// and then misses 3 in a row (about a minute), the link is dead even though Wi-Fi still says
// "connected" (seen with the board's older Wi-Fi co-processor firmware): drop it and join again.
// Routers that never answer ping are left alone.
static esp_ping_handle_t s_ping = nullptr;
static esp_timer_handle_t s_dropTimer = nullptr;                 // disconnects outside the ping task
static std::atomic<int> s_pingMiss{0};
static std::atomic<bool> s_pingSeen{false};
static void pingStop() {
    if (!s_ping) return;
    esp_ping_stop(s_ping);
    esp_ping_delete_session(s_ping);
    s_ping = nullptr;
}
static void pingStart(uint32_t gw) {
    pingStop();
    s_pingMiss = 0;
    s_pingSeen = false;
    if (!gw) return;
    esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
    ip_addr_set_ip4_u32(&pc.target_addr, gw);
    pc.count = ESP_PING_COUNT_INFINITE;
    pc.interval_ms = 20000;
    pc.timeout_ms = 3000;
    pc.task_stack_size = 3072;
    esp_ping_callbacks_t cb = {};
    cb.on_ping_success = [](esp_ping_handle_t, void*) { s_pingSeen = true; s_pingMiss = 0; };
    cb.on_ping_timeout = [](esp_ping_handle_t, void*) {
        if (!s_pingSeen) return;
        if (++s_pingMiss == 3) {
            ESP_LOGW(TAG, "home network: router stopped answering for a minute; joining again");
            esp_timer_start_once(s_dropTimer, 100000);  // the disconnect event re-joins
        }
    };
    if (esp_ping_new_session(&pc, &cb, &s_ping) == ESP_OK) esp_ping_start(s_ping);
    else { s_ping = nullptr; ESP_LOGW(TAG, "link check not started"); }
}

static void staConnectNow() {
    if (!s_want) return;
    setState("connecting");
    esp_wifi_connect();
}
// Put network i of the list into the Wi-Fi chip (name, password).
static void staConfig(int i) {
    auto nets = s_app->cfg.staNets();
    if (nets.empty()) return;
    i %= (int)nets.size();
    wifi_config_t sta = {};
    strlcpy((char*)sta.sta.ssid, nets[i].first.c_str(), sizeof sta.sta.ssid);
    strlcpy((char*)sta.sta.password, nets[i].second.c_str(), sizeof sta.sta.password);
    sta.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;        // strongest access point with this name
    sta.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    sta.sta.pmf_cfg.capable = true;
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    { std::lock_guard<std::mutex> lk(s_stMtx); s_st.ssid = nets[i].first; s_st.idx = i + 1; s_st.count = (int)nets.size(); }
    publish();
}
static void onRetryTimer(void*) {
    int i = s_applyIdx.exchange(-1);
    if (i >= 0) {
        auto nets = s_app->cfg.staNets();
        if (!nets.empty()) ESP_LOGI(TAG, "joining \"%s\" (network %d of %d)", nets[i % nets.size()].first.c_str(), i % (int)nets.size() + 1, (int)nets.size());
        staConfig(i);
    }
    staConnectNow();
}

// Signal strength is asked once per connection, from its own short-lived task. The Wi-Fi
// co-processor's older firmware may not answer this request at all (each attempt then blocks for
// 5 s and holds memory), so after one unanswered try it is not asked again until restart.
static bool s_rssiBroken = false;
static void rssiTask(void*) {
    wifi_ap_record_t ap;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = esp_wifi_sta_get_ap_info(&ap);
    if (e == ESP_OK) {
        { std::lock_guard<std::mutex> lk(s_stMtx); s_st.rssi = ap.rssi; }
        publish();
    }
    else if (esp_timer_get_time() - t0 > 2000000) {
        s_rssiBroken = true;
        ESP_LOGW(TAG, "the Wi-Fi chip does not report signal strength (older co-processor firmware); not asking again");
    }
    vTaskDelete(nullptr);
}
static void askRssi() {
    if (!s_rssiBroken) xTaskCreate(rssiTask, "rssi", 3072, nullptr, 2, nullptr);
}

// The signal strength now, asked from the calling task (it may block while the Wi-Fi chip answers). 0 = not known
// (not connected, or a Wi-Fi chip that does not report it).
int net_sta_rssi() {
    if (s_rssiBroken) return 0;
    {
        std::lock_guard<std::mutex> lk(s_stMtx);
        if (s_st.state != "connected") return 0;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return 0;
    { std::lock_guard<std::mutex> lk(s_stMtx); s_st.rssi = ap.rssi; }
    return ap.rssi;
}

static void startSntp() {
    if (s_sntp) return;
    s_sntp = true;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    sntp_set_time_sync_notification_cb([](struct timeval* tv) {
        clk::setUtcMs((int64_t)tv->tv_sec * 1000 + tv->tv_usec / 1000, "ntp");
        s_app->ntpSynced = true;
        ESP_LOGI(TAG, "clock set from NTP");
    });
    esp_sntp_init();
}

// Name the board gives the home router (DHCP host name): the hotspot name, made DNS-safe. A unit
// still on the default hotspot name gets a unique suffix from its MAC address (RigDeck-1A2B3C).
static void setHostname() {
    if (!s_staNetif) return;
    std::string n;
    for (char ch : s_app->cfg.apSsid)
        n += (isalnum((unsigned char)ch) || ch == '-') ? ch : '-';
    while (!n.empty() && n.front() == '-') n.erase(0, 1);
    while (!n.empty() && n.back() == '-') n.pop_back();
    if (n.size() > 32) n.resize(32);
    if (n.empty() || n == "RigDeck") {
        uint8_t mac[6] = {};
        esp_read_mac(mac, ESP_MAC_BASE);
        char sfx[8];
        snprintf(sfx, sizeof sfx, "%02X%02X%02X", mac[3], mac[4], mac[5]);
        n = std::string("RigDeck-") + sfx;
    }
    esp_netif_set_hostname(s_staNetif, n.c_str());
    ESP_LOGI(TAG, "home network host name: %s", n.c_str());
}

// Join (or re-join) the home network with the saved name and password. Creates the station
// interface the first time, so this works without a restart.
// The next network auto connect may use after network i (wrapping round); -1 when every one is set to skip.
static int nextAuto(int i, int n) {
    auto off = s_app->cfg.staNetsOff();
    for (int k = 1; k <= n; k++) {
        int j = (i + k) % n;
        if (j < (int)off.size() && !off[j]) return j;
    }
    return -1;
}
// pick: 0 = auto connect (the first network not set to skip), k > 0 = network k of the list (its Connect button, even
// when it is set to skip); if that one cannot be joined, auto connect goes on from it.
static void staJoin(int pick = 0) {
    auto nets = s_app->cfg.staNets();
    int first = pick > 0 && pick <= (int)nets.size() ? pick - 1 : nets.empty() ? 0 : nextAuto((int)nets.size() - 1, (int)nets.size());
    if (!nets.empty() && first < 0) {                    // every network set to skip auto connect
        s_want = false;
        pingStop();
        esp_timer_stop(s_retryTimer);
        if (s_staNetif) esp_wifi_disconnect();
        setState("disconnected", "every network is set to skip auto connect");
        ESP_LOGI(TAG, "home network: every network is set to skip auto connect");
        return;
    }
    if (nets.empty()) { s_want = false; setState("off"); return; }
    if (!s_staNetif) s_staNetif = esp_netif_create_default_wifi_sta();
    setHostname();
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_timer_stop(s_retryTimer);
    s_applyIdx = -1;
    s_netIdx = first; s_netFails = 0; s_round = 0;      // the first network in the list first, or the one picked
    staConfig(first);
    bool linked;
    { std::lock_guard<std::mutex> lk(s_stMtx); linked = s_st.state == "connected" || s_st.state == "getting address"; }
    s_want = true;
    s_retry = 0;
    if (nets.size() > 1) ESP_LOGI(TAG, "joining \"%s\" (network %d of %d)", nets[first].first.c_str(), first + 1, (int)nets.size());
    else ESP_LOGI(TAG, "joining \"%s\"", nets[0].first.c_str());
    if (linked) {                                        // already joined: no event would come; leave, then join
        pingStop();
        s_rejoin = true;
        setState("connecting");
        if (esp_wifi_disconnect() != ESP_OK) { s_rejoin = false; staConnectNow(); }
    } else staConnectNow();
    startSntp();
}

static void staLeave() {
    s_want = false;
    pingStop();
    esp_timer_stop(s_retryTimer);
    if (s_staNetif) esp_wifi_disconnect();
    setState(s_app->cfg.staNets().empty() ? "off" : "disconnected");
}

static void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_want) staConnectNow();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        // No Wi-Fi power saving: in modem sleep the boards answered in 70-100 ms on average (the router: 4 ms),
        // and the multi page / watcher waited on every reply. The boards run from mains or car power.
        wifi_ps_type_t ps = WIFI_PS_NONE;
        esp_wifi_get_ps(&ps);
        if (ps != WIFI_PS_NONE) {
            esp_err_t pe = esp_wifi_set_ps(WIFI_PS_NONE);
            ESP_LOGI(TAG, "home network: Wi-Fi power saving was %s, now off (%s)",
                     ps == WIFI_PS_MIN_MODEM ? "modem sleep (min)" : "modem sleep (max)", esp_err_to_name(pe));
        }
        setState("getting address");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t* e = (const wifi_event_sta_disconnected_t*)data;
        int r = e ? e->reason : 0;
        pingStop();
        if (s_want && s_rejoin.exchange(false)) { staConnectNow(); return; }   // left on purpose (staJoin)
        if (!s_want) { s_rejoin = false; setState(s_app->cfg.staNets().empty() ? "off" : "disconnected"); return; }
        std::string why = reasonText(r);
        int n = (int)s_app->cfg.staNets().size();
        int delayS;
        int nx = n > 1 ? nextAuto(s_netIdx, n) : -1;
        if (nx >= 0 && nx != s_netIdx && (r == 201 || ++s_netFails >= 3)) {
            // Not found, or failing again and again: on to the next network in the list that auto connect may use.
            // A whole round without a connection waits a little longer each time (2, 4, 8 ... 60 s), as one does.
            s_netFails = 0;
            bool wrapped = nx <= s_netIdx;                   // back round to the start of the list
            if (wrapped) s_round++;
            s_netIdx = nx;
            delayS = !wrapped ? 1 : s_round < 5 ? (2 << s_round) : 60;
            s_applyIdx = s_netIdx;
            ESP_LOGW(TAG, "home network: %s; next network in %d s", why.c_str(), delayS);
        } else {
            // Keep trying, a little slower each time (2, 4, 8 ... 60 s); the hotspot stays up meanwhile.
            delayS = s_retry < 5 ? (2 << s_retry) : 60;
            s_retry++;
            ESP_LOGW(TAG, "home network: %s; retry in %d s", why.c_str(), delayS);
        }
        setState("retrying", why);
        esp_timer_stop(s_retryTimer);
        esp_timer_start_once(s_retryTimer, (uint64_t)delayS * 1000000ULL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* e = (ip_event_got_ip_t*)data;
        char ip[20];
        snprintf(ip, sizeof ip, IPSTR, IP2STR(&e->ip_info.ip));
        s_retry = 0;
        s_netFails = 0; s_round = 0;
        std::string ssid;
        {
            std::lock_guard<std::mutex> lk(s_stMtx);
            ssid = s_st.ssid;
            s_st.state = "connected";
            s_st.reason.clear();
            s_st.ip = ip;
        }
        ESP_LOGI(TAG, "home network connected (\"%s\"), address %s", ssid.c_str(), ip);
        publish();
        askRssi();
        pingStart(e->ip_info.gw.addr);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        ESP_LOGW(TAG, "home network: address lost");
        pingStop();
        if (s_want) setState("getting address");
    }
}

// netCanReach (netlog.h): the logger's address on the home network's subnet or the board's own hotspot's; any other
// private address only through a router the board cannot know about, so no (out on a phone's hotspot the home
// network's 192.168.x.x went out to the phone and on to nowhere); an internet address while the home network has one.
static bool onSubnet(esp_netif_t* n, uint32_t a, bool* up) {
    esp_netif_ip_info_t ip;
    if (!n || esp_netif_get_ip_info(n, &ip) != ESP_OK || ip.ip.addr == 0) return false;
    if (up) *up = true;
    return ((a ^ ip.ip.addr) & ip.netmask.addr) == 0;
}
static bool canReach(const std::string& host) {
    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    struct addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    uint32_t a = ((struct sockaddr_in*)res->ai_addr)->sin_addr.s_addr;   // network order, as esp_netif's
    freeaddrinfo(res);
    bool staUp = false;
    if (onSubnet(s_staNetif, a, &staUp)) return true;
    if (onSubnet(esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"), a, nullptr)) return true;
    uint32_t h = ntohl(a);
    bool priv = (h >> 24) == 10 || (h >> 20) == 0xAC1 || (h >> 16) == 0xC0A8 || (h >> 16) == 0xA9FE;
    return !priv && staUp;
}

void net_start(App& app) {
    s_app = &app;
    netCanReach = canReach;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_ap();
    s_want = !app.cfg.staNets().empty();
    if (s_want) { s_staNetif = esp_netif_create_default_wifi_sta(); setHostname(); }
    esp_timer_create_args_t ta = {};
    ta.callback = onRetryTimer;
    ta.name = "sta-retry";
    esp_timer_create(&ta, &s_retryTimer);
    esp_timer_create_args_t td = {};
    td.callback = [](void*) { esp_wifi_disconnect(); };
    td.name = "sta-drop";
    esp_timer_create(&td, &s_dropTimer);
    // Settings / the Connect button call this with the app's lock held, and joining publishes its
    // state through the app (which takes that lock): so the work is done by a short-lived task
    // (its stack is internal RAM, needed by the USB host and the display: not kept).
    app.wifiControl = [](int net) {
        s_ctlReq = net < 0 ? -1 : net + 1;
        if (s_ctlBusy.exchange(true)) return;          // the running one picks up the latest request
        if (xTaskCreate([](void*) {
                int r;
                while ((r = s_ctlReq.exchange(0)) != 0) { if (r > 0) staJoin(r - 1); else staLeave(); }
                s_ctlBusy = false;
                vTaskDelete(nullptr);
            }, "sta-ctl", 4096, nullptr, 5, nullptr) != pdPASS) s_ctlBusy = false;
    };

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, onEvent, nullptr, nullptr);

    if (app.freshSettings && app.cfg.apSsid == "RigDeck") {     // a new unit: its own hotspot name from the MAC address
        uint8_t mac[6] = {};
        esp_read_mac(mac, ESP_MAC_BASE);
        char n[24];
        snprintf(n, sizeof n, "RigDeck-%02X%02X%02X", mac[3], mac[4], mac[5]);
        app.cfg.apSsid = n;
        app.saveSettings();
        ESP_LOGI(TAG, "new unit: hotspot name %s", n);
    }
    wifi_config_t ap = {};
    strlcpy((char*)ap.ap.ssid, app.cfg.apSsid.c_str(), sizeof ap.ap.ssid);
    ap.ap.ssid_len = (uint8_t)strlen((char*)ap.ap.ssid);
    strlcpy((char*)ap.ap.password, app.cfg.apPass.c_str(), sizeof ap.ap.password);
    ap.ap.channel = 6;
    ap.ap.max_connection = 4;
    ap.ap.authmode = app.cfg.apPass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    { std::lock_guard<std::mutex> lk(s_stMtx); s_st.state = "off"; }
    publish();
    if (s_want) staJoin();                          // internet time and the logging PC when we have a route
}
