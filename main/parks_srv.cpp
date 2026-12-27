// POTA parks near here (Wayne, 2026-12-26). POTA's park list (pota.app/all_parks_ext.csv, ~10.7 MB) is downloaded on
// request over a home network, or uploaded from the web page (Settings, Station), and kept on the microSD card as
// RigDeck/parks.txt (components/core/parks.h). A task keeps the closest parks to our position (GPS, the fixed APRS
// position, or the grid's centre: App::aprsMyPos) ready for the touch screen and GET /api/parks; it reads the
// file again when asked, when the position has moved 300 m, or when the file changed.
#include <atomic>
#include <map>
#include <cstdio>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "adif.h"
#include "aprs.h"
#include "parks.h"
#include "parks_srv.h"
#include "mapfile.h"
#include "sdkconfig.h"
#if CONFIG_IC7100_DISPLAY
#include "ui.h"
#endif

static const char* TAG = "parks";
static const char* kUrl = "https://pota.app/all_parks_ext.csv";
static const size_t kMaxFile = 40u << 20;
static App* s_app = nullptr;
static std::mutex s_mtx;
static ParksView s_view;                              // under s_mtx
static std::atomic<bool> s_wantGet{false}, s_wantFind{true}, s_busy{false};

static std::string path() { return s_app && !s_app->ctyPath().empty() ? s_app->logDirPath() + "/parks.txt" : ""; }
static void status(const std::string& s) {
    { std::lock_guard<std::mutex> lk(s_mtx); s_view.status = s; }
    ESP_LOGI(TAG, "%s", s.c_str());
}

// Writes the CSV's parks into dst.tmp as they arrive; renames it to dst when it held a sensible number of parks.
struct Writer {
    std::string dst, tmp;
    FILE* f = nullptr;
    size_t bytes = 0;
    parks::CsvConv cv;
    explicit Writer(const std::string& d) : dst(d), tmp(d + ".tmp"),
        cv([this](const std::string& l) { return f && fileWrite(f, l.data(), l.size()); }) { f = fopen(tmp.c_str(), "wb"); }
    bool feed(const char* p, size_t n) { bytes += n; return bytes <= kMaxFile && cv.feed(p, n); }
    std::string done(bool ok) {                       // "" or why not
        if (ok) ok = cv.finish();
        if (f) fclose(f);
        f = nullptr;
        std::string err;
        if (!cv.headerOk) err = "that is not POTA's park list (all_parks_ext.csv)";
        else if (!ok) err = "it stopped part way (" + std::to_string(bytes / 1024) + " kB)";
        else if (cv.parks < 1000) err = "it held only " + std::to_string(cv.parks) + " parks";
        if (!err.empty()) { remove(tmp.c_str()); return err; }
        remove(dst.c_str());
        if (rename(tmp.c_str(), dst.c_str()) != 0) return "it could not be saved on the card";
        return "";
    }
};

static void download() {
    std::string p = path();
    if (p.empty()) { status("Park list: needs a microSD card"); return; }
    if (s_app->staStatus().state != "connected") { status("Park list: needs a home network with internet (Settings, Wi-Fi)"); return; }
    status("Park list: downloading from pota.app ...");
    web_wait_rx(*s_app);
    Writer w(p);
    if (!w.f) { status("Park list: cannot write the microSD card"); return; }
    std::string err = web_get(kUrl, [&](const char* d, int n, int64_t) { return w.feed(d, (size_t)n); });
    std::string why = w.done(err.empty());
    if (!err.empty() && why.empty()) why = err;
    else if (!err.empty()) why = err + "; " + why;
    if (!why.empty()) { status("Park list not downloaded: " + why); return; }
    status("Park list: " + std::to_string(w.cv.parks) + " parks downloaded from pota.app");
    s_app->logLine("parks: " + std::to_string(w.cv.parks) + " parks downloaded from pota.app (" + std::to_string(w.bytes / 1024) + " kB)");
    s_wantFind = true;
}

static void find() {
    double lat, lon;
    std::string src;
    std::string p = path();
    struct stat st;
    bool have = !p.empty() && stat(p.c_str(), &st) == 0;
    ParksView v;
    { std::lock_guard<std::mutex> lk(s_mtx); v.status = s_view.status; }
    v.haveFile = have;
    v.fileTime = have ? (int64_t)st.st_mtime : 0;
    v.havePos = s_app->myPos(lat, lon, src);
    v.posSrc = src;
    v.lat = lat; v.lon = lon;
    if (have && v.havePos) v.near = parks::nearest(p, lat, lon, 8, &v.total);
    v.seq = s_view.seq + 1;
    std::lock_guard<std::mutex> lk(s_mtx);
    s_view = std::move(v);
}

static void task(void*) {
    vTaskDelay(pdMS_TO_TICKS(15000));                 // after start-up
    double lastLat = 999, lastLon = 999;
    int64_t lastMtime = -1;
    for (;;) {
        if (s_wantGet.exchange(false)) { s_busy = true; download(); s_busy = false; }
        double lat, lon;
        std::string src;
        bool pos = s_app->myPos(lat, lon, src);
        std::string p = path();
        struct stat st;
        int64_t mt = !p.empty() && stat(p.c_str(), &st) == 0 ? (int64_t)st.st_mtime : 0;
        bool moved = pos && (lastLat > 900 || aprs::distanceKm(lat, lon, lastLat, lastLon) > 0.3);
        if (s_wantFind.exchange(false) || moved || mt != lastMtime) {
            s_busy = true;
            find();
            s_busy = false;
            lastMtime = mt;
            if (pos) { lastLat = lat; lastLon = lon; }
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

ParksView parks_view() { std::lock_guard<std::mutex> lk(s_mtx); ParksView v = s_view; v.busy = s_busy; return v; }
void parks_download() { s_wantGet = true; status("Park list: download asked for ..."); }
void parks_refresh() { s_wantFind = true; }
std::string parks_use(const std::string& ref) {
    std::map<std::string, std::string> a{{"mySigInfo", ref}, {"mySig", "POTA"}};
    s_app->command("set", a);
    s_app->logLine("parks: reference set to " + ref + " (POTA)");
    return ref;
}

static std::string jesc(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

static std::string json(const ParksView& v) {
    char b[160];
    std::string o = "{\"have\":" + std::string(v.haveFile ? "true" : "false") + ",\"total\":" + std::to_string(v.total) +
                    ",\"ftime\":" + std::to_string(v.fileTime) + ",\"busy\":" + (v.busy ? "true" : "false") +
                    ",\"pos\":" + (v.havePos ? "true" : "false") + ",\"src\":\"" + jesc(v.posSrc) + "\",\"status\":\"" + jesc(v.status) +
                    "\",\"ref\":\"" + jesc(s_app->cfg.mySigInfo) + "\",\"near\":[";
    for (size_t i = 0; i < v.near.size(); i++) {
        const parks::Hit& h = v.near[i];
        snprintf(b, sizeof b, "\",\"km\":%.2f,\"brg\":%d,\"lat\":%.4f,\"lon\":%.4f}", h.km, h.brg, h.p.lat, h.p.lon);
        o += std::string(i ? "," : "") + "{\"ref\":\"" + jesc(h.p.ref) + "\",\"name\":\"" + jesc(h.p.name) + "\",\"loc\":\"" + jesc(h.p.loc) + b;
    }
    return o + "]}";
}

// GET /api/parks: the closest parks and the list's state. POST /api/parks: a=get (download), a=find (read again),
// a=use&ref=US-1234 (Reference + Programme POTA); with ?up=1 the body is POTA's CSV, uploaded from the page.
static esp_err_t hGet(httpd_req_t* req) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    std::string js = json(parks_view());
    return httpd_resp_send(req, js.data(), js.size());
}

static esp_err_t hPost(httpd_req_t* req) {
    char q[64] = "", v[24] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    httpd_resp_set_type(req, "application/json");
    if (httpd_query_key_value(q, "up", v, sizeof v) == ESP_OK) {       // the CSV, straight onto the card
        std::string p = path();
        if (p.empty()) return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"needs a microSD card\"}");
        if (s_busy.exchange(true)) return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"busy, try again in a moment\"}");
        status("Park list: receiving the file ...");
        Writer w(p);
        bool ok = w.f != nullptr;
        const size_t bufLen = 4096;                                    // only while uploading, from PSRAM
        char* buf = (char*)heap_caps_malloc(bufLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) ok = false;
        size_t left = req->content_len;
        while (ok && left > 0) {
            int r = httpd_req_recv(req, buf, left < bufLen ? left : bufLen);
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (r <= 0) { ok = false; break; }
            left -= (size_t)r;
            ok = w.feed(buf, (size_t)r);
        }
        heap_caps_free(buf);
        std::string why = w.done(ok);
        s_busy = false;
        if (!why.empty()) { status("Park list not saved: " + why); return httpd_resp_sendstr(req, ("{\"ok\":false,\"err\":\"" + jesc(why) + "\"}").c_str()); }
        status("Park list: " + std::to_string(w.cv.parks) + " parks from the uploaded file");
        s_app->logLine("parks: " + std::to_string(w.cv.parks) + " parks from an uploaded file");
        s_wantFind = true;
        return httpd_resp_sendstr(req, ("{\"ok\":true,\"parks\":" + std::to_string(w.cv.parks) + "}").c_str());
    }
    char body[96] = "";
    int n = req->content_len < sizeof body - 1 ? httpd_req_recv(req, body, req->content_len) : 0;
    body[n > 0 ? n : 0] = 0;
    char a[12] = "", ref[24] = "";
    httpd_query_key_value(body, "a", a, sizeof a);
    httpd_query_key_value(body, "ref", ref, sizeof ref);
    std::string act = a;
    if (act == "get") parks_download();
    else if (act == "find") parks_refresh();
    else if (act == "use" && ref[0]) parks_use(ref);
    else return httpd_resp_sendstr(req, "{\"ok\":false}");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

void parks_register(httpd_handle_t srv) {
    static const httpd_uri_t u[] = {{"/api/parks", HTTP_GET, hGet, nullptr}, {"/api/parks", HTTP_POST, hPost, nullptr}};
    for (const auto& x : u)
        if (httpd_register_uri_handler(srv, &x) != ESP_OK) ESP_LOGW(TAG, "could not register %s", x.uri);
}

void parks_start(App& app) {
    s_app = &app;
#if CONFIG_IC7100_DISPLAY
    ui_parks_view_fn = parks_view;
    ui_parks_get_fn = parks_download;
    ui_parks_use_fn = [](const std::string& r) { parks_use(r); };
#endif
    // stack in PSRAM (internal memory is short on the 7B boards): it downloads and reads the list on the microSD
    // card only, no flash writes (parks_use, which saves settings, runs on the caller's task)
    if (xTaskCreatePinnedToCoreWithCaps(task, "parks", 6144, nullptr, 2, nullptr, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        ESP_LOGE(TAG, "could not start the parks task");
}
