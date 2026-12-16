// DX hours on the board: keeps AD1C's cty.dat (callsign -> DXCC entity, country-files.com) on the microSD card
// (RigDeck/cty.dat) and runs App::dxWork every few seconds. The file is not part of the firmware: while DX hours is on,
// RigDeck downloads it on a home network when it is missing or more than a week old (it is updated every few weeks).
// It can also be copied onto the card by hand; RigDeck reads it again whenever it changes.
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "adif.h"
#include "mapfile.h"

static const char* TAG = "cty";
static const char* kUrl = "https://www.country-files.com/cty/cty.dat";
static const size_t kMaxFile = 2u << 20;
static App* s_app = nullptr;

static bool download(const std::string& path) {
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) { ESP_LOGW(TAG, "cannot write %s", tmp.c_str()); return false; }
    size_t got = 0;
    web_wait_rx(*s_app);
    std::string err = web_get(kUrl, [&](const char* p, int n, int64_t) {
        if (got + n > kMaxFile || !fileWrite(f, p, (size_t)n)) return false;
        got += (size_t)n;
        return true;
    });
    fclose(f);
    CtyDat check;                                     // only a file that reads well replaces the one there
    if (err.empty() && (!check.load(tmp) || check.entities() < 250)) err = "the file was not a usable cty.dat (" + std::to_string(got) + " bytes)";
    if (!err.empty()) {
        remove(tmp.c_str());
        ESP_LOGW(TAG, "cty.dat download failed: %s", err.c_str());
        return false;
    }
    remove(path.c_str());
    if (rename(tmp.c_str(), path.c_str()) != 0) { ESP_LOGW(TAG, "cty.dat could not be renamed"); return false; }
    s_app->logLine("DX hours: cty.dat downloaded from country-files.com (" + std::to_string(got) + " bytes, " +
                   std::to_string(check.entities()) + " entities)");
    return true;
}

static void task(void*) {
    vTaskDelay(pdMS_TO_TICKS(20000));                 // after start-up and the log
    int64_t lastTry = -1000000000LL;
    for (;;) {
        s_app->dxWork();
        if (s_app->dxWanted()) {
            std::string p = s_app->ctyPath();
            struct stat st;
            bool have = !p.empty() && stat(p.c_str(), &st) == 0;
            bool old = have && clk::valid() && clk::utcMs() / 1000 - (int64_t)st.st_mtime > 7 * 86400LL;
            int64_t mono = clk::monoMs(), gap = have ? 6 * 3600000LL : 30 * 60000LL;   // retry: missing 30 min, old 6 h
            if (!p.empty() && (!have || old) && mono - lastTry > gap && s_app->staStatus().state == "connected") {
                lastTry = mono;
                ESP_LOGI(TAG, "getting cty.dat from country-files.com (%s)", have ? "a week old" : "not on the card");
                if (download(p)) s_app->dxWork();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void ctydat_start(App& app) {
    s_app = &app;
    xTaskCreate(task, "ctydat", 10240, nullptr, 2, nullptr);
}
