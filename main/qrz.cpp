// QRZ.com name lookups for the logger (Wayne, 2026-12-28): when a call is typed in the logger and no name for it is in
// the logs, the call is looked up on QRZ.com's XML data service with the QRZ user's login (Settings, Logging).
// Never in the way of logging: App's "callname" command answers at once; this task asks QRZ in the background,
// one call at a time (the newest typed wins), with a short time limit, and only on a home network.
#include <atomic>
#include <mutex>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "app.h"
#include "mapfile.h"
#include "qrzxml.h"

static const char* TAG = "qrz";
static const char* kUrl = "https://xmldata.qrz.com/xml/current/";
static App* s_app;
static TaskHandle_t s_task;
static std::mutex s_mtx;
static std::string s_want;                 // the call to look up next ("" = none)
static std::string s_key;                  // the session key (task only)
static std::string s_badLogin;             // user + password that QRZ refused: not tried again until they change

static std::string enc(const std::string& v) {
    std::string o;
    for (unsigned char c : v) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
    }
    return o;
}

// One request; the answer's text in out. "" or why it failed.
static std::string ask(const std::string& query, std::string& out) {
    out.clear();
    return web_get(std::string(kUrl) + "?" + query, [&](const char* p, int n, int64_t) {
        out.append(p, n);
        return out.size() < 16384;
    }, 5000);
}

static bool login(const std::string& user, const std::string& pass) {
    std::string x;
    std::string e = ask("username=" + enc(user) + "&password=" + enc(pass) + "&agent=RigDeck", x);
    if (!e.empty()) { ESP_LOGW(TAG, "login: %s", e.c_str()); return false; }
    qrzxml::Answer a = qrzxml::read(x);
    if (a.key.empty()) {
        ESP_LOGW(TAG, "login refused: %s", a.error.empty() ? "no session key in the answer" : a.error.c_str());
        s_badLogin = user + '\n' + pass;
        s_app->note("QRZ.com login refused" + (a.error.empty() ? std::string() : ": " + a.error));
        return false;
    }
    s_key = a.key;
    if (!a.error.empty()) ESP_LOGI(TAG, "logged in (%s)", a.error.c_str());   // e.g. no XML subscription
    else ESP_LOGI(TAG, "logged in");
    return true;
}

static void lookup(const std::string& call, bool test) {
    std::string up = s_app->qrzLoginNow();
    size_t nl = up.find('\n');
    std::string user = up.substr(0, nl), pass = nl == std::string::npos ? "" : up.substr(nl + 1);
    if (test) { s_key.clear(); s_badLogin.clear(); }              // the test logs in afresh
    auto tell = [&](const std::string& t) { if (test) s_app->note("QRZ.com: " + t); };
    if (user.empty() || pass.empty() || up == s_badLogin) { tell("no login set"); s_app->qrzAnswer(call, "", false); return; }
    // The HTTPS connection needs internal memory for Wi-Fi; when it is short, the radio and the screen come first.
    if (heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) < 20 * 1024) {
        ESP_LOGW(TAG, "%s: skipped, short of internal memory", call.c_str());
        tell("not tried: the board is short of memory just now");
        s_app->qrzAnswer(call, "", false);
        return;
    }
    int64_t t0 = esp_timer_get_time();
    for (int tries = 0; tries < 2; tries++) {
        if (s_key.empty() && !login(user, pass)) { if (test && s_badLogin.empty()) tell("could not reach QRZ.com (no internet?)"); s_app->qrzAnswer(call, "", false); return; }
        std::string x;
        std::string e = ask("s=" + enc(s_key) + "&callsign=" + enc(call), x);
        if (!e.empty()) {
            ESP_LOGW(TAG, "%s: %s", call.c_str(), e.c_str());
            tell("logged in, but the lookup failed: " + e);
            s_app->qrzAnswer(call, "", false);
            return;
        }
        qrzxml::Answer a = qrzxml::read(x);
        if (a.needLogin) { s_key.clear(); continue; }                // the session ran out: log in again, once
        int ms = (int)((esp_timer_get_time() - t0) / 1000);
        if (a.notFound) { ESP_LOGI(TAG, "%s: not in QRZ.com (%d ms)", call.c_str(), ms); tell("login OK; " + call + " is not in QRZ.com"); s_app->qrzAnswer(call, "", true); return; }
        if (!a.name.empty()) { ESP_LOGI(TAG, "%s: %s (%d ms)", call.c_str(), a.name.c_str(), ms); tell("login OK: " + call + " is " + a.name + " (" + std::to_string(ms) + " ms)"); s_app->qrzAnswer(call, a.name, true); return; }
        ESP_LOGW(TAG, "%s: no name in the answer%s%s (%d ms)", call.c_str(), a.error.empty() ? "" : ": ", a.error.c_str(), ms);
        tell("login OK, but no name came back" + (a.error.empty() ? std::string() : ": " + a.error));
        s_app->qrzAnswer(call, "", a.error.empty());
        return;
    }
    s_app->qrzAnswer(call, "", false);
}

static void task(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            std::string call;
            { std::lock_guard<std::mutex> lk(s_mtx); call.swap(s_want); }
            if (call.empty()) break;
            bool test = call[0] == '!';
            lookup(test ? call.substr(1) : call, test);
        }
    }
}

void qrz_start(App& app) {
    s_app = &app;
    // stack in PSRAM: HTTPS and parsing only, no flash writes (App::qrzAnswer keeps the answers in memory)
    if (xTaskCreatePinnedToCoreWithCaps(task, "qrz", 8192, nullptr, 2, &s_task, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "could not start the QRZ task");
        return;
    }
    // called by App::command with the app's lock held: only hand the call over
    app.qrzLookup = [](const std::string& call) {
        { std::lock_guard<std::mutex> lk(s_mtx); s_want = call; }
        xTaskNotifyGive(s_task);
    };
}
