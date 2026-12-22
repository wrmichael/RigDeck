// Space weather for the touch screen's Propagation screen (ui_prop.inc): the 10.7 cm solar flux and the planetary K
// index from NOAA's Space Weather Prediction Center. Started the first time the screen is opened (nothing runs on a
// board where it is never opened); then fetched every 3 hours (the K index is a 3-hour value) and when Refresh is
// tapped, and only while the board is on a home network.
#include "mapfile.h"
#include "clock.h"
#include <cstdlib>
#include <mutex>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char* TAG = "spacewx";
static App* s_app = nullptr;
static TaskHandle_t s_task = nullptr;
static std::mutex s_mtx;
static SpaceWx s_wx;

// The number after the last "key": in a JSON text (NOAA's files are arrays of objects, oldest first).
static bool lastNumber(const std::string& js, const char* key, double& v) {
    size_t a = js.rfind(key);
    if (a == std::string::npos) return false;
    a = js.find(':', a);
    if (a == std::string::npos) return false;
    const char* p = js.c_str() + a + 1;
    while (*p == ' ' || *p == '"') p++;
    char* e = nullptr;
    v = strtod(p, &e);
    return e != p;
}

static std::string fetch(const char* url, std::string& js) {
    return web_get(url, [&](const char* p, int n, int64_t) { js.append(p, n); return js.size() < 16384; });
}

static void task(void*) {
    for (;;) {
        if (s_app->staStatus().state == "connected") {
            { std::lock_guard<std::mutex> l(s_mtx); s_wx.busy = true; }
            web_wait_rx(*s_app);
            std::string a, b;
            std::string e = fetch("https://services.swpc.noaa.gov/products/summary/10cm-flux.json", a);
            if (e.empty()) e = fetch("https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json", b);
            double sfi = 0, kp = 0;
            if (e.empty() && (!lastNumber(a, "\"flux\"", sfi) || !lastNumber(b, "\"Kp\"", kp))) e = "NOAA's answer was not understood";
            std::lock_guard<std::mutex> l(s_mtx);
            s_wx.busy = false;
            if (e.empty()) {
                s_wx.ok = true;
                s_wx.sfi = (int)(sfi + 0.5);
                s_wx.kp = (float)kp;
                s_wx.gotUtc = clk::valid() ? clk::utcMs() : 0;
                s_wx.err.clear();
                ESP_LOGI(TAG, "NOAA SWPC: solar flux %d, K index %.2f", s_wx.sfi, kp);
            } else {
                s_wx.err = e;
                ESP_LOGW(TAG, "NOAA SWPC not reached: %s", e.c_str());
            }
        } else {
            std::lock_guard<std::mutex> l(s_mtx);
            s_wx.err = "no home network";
        }
        // 3 hours, or until Refresh (in ticks directly: pdMS_TO_TICKS overflows 32 bits for hours)
        ulTaskNotifyTake(pdTRUE, (TickType_t)(3 * 3600) * configTICK_RATE_HZ);
    }
}

void spacewx_refresh(App& app) {
    if (!s_task) {
        s_app = &app;
        xTaskCreate(task, "spacewx", 10240, nullptr, 2, &s_task);
    } else xTaskNotifyGive(s_task);
}

SpaceWx spacewx_get() {
    std::lock_guard<std::mutex> l(s_mtx);
    return s_wx;
}
