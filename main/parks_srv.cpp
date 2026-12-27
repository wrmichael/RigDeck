// Parks near here (Wayne, 2026-12-26; WWFF and the park we are in, 2026-12-27). Two lists on the microSD card, both
// in the line format of components/core/parks.h:
//   RigDeck/parks.txt  POTA's park list (pota.app/all_parks_ext.csv, ~11 MB)
//   RigDeck/wwff.txt   WWFF's directory (wwff.co/wwff-data/wwff_directory.csv, ~25 MB)
// Each is downloaded on request over a home network, or uploaded from the web page (Settings, Station), and again
// by itself after Settings "parkUpd" days (0 = by hand only) while a home network with internet is joined; the
// time of each download is kept next to it (<list>.date). A task keeps the closest parks to our position (GPS, the
// fixed APRS position, or the grid's centre: App::aprsMyPos) ready for the touch screen and GET /api/parks, from the
// list of the programme in use (WWFF while CQ WWFF, else POTA). When CQ POTA / WWFF is set or the log is cleared, App
// asks (parkLookup) which park we are in: the 10 closest go back to App::parkFound.
#include <atomic>
#include <map>
#include <cstdio>
#include <cstring>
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
#include "clock.h"
#include "parks.h"
#include "parks_srv.h"
#include "mapfile.h"
#include "sdkconfig.h"
#if CONFIG_IC7100_DISPLAY
#include "ui.h"
#endif

static const char* TAG = "parks";
static const char* kUrl[2] = {"https://pota.app/all_parks_ext.csv", "https://wwff.co/wwff-data/wwff_directory.csv"};
static const char* kFile[2] = {"parks.txt", "wwff.txt"};
static const char* kFrom[2] = {"pota.app", "wwff.co"};
static const size_t kMaxFile = 40u << 20;
static App* s_app = nullptr;
static std::mutex s_mtx;
static ParksView s_view;                              // under s_mtx
static std::atomic<int> s_wantGet{0};                 // bit 0 POTA, bit 1 WWFF
static std::atomic<int> s_lookup{-1};                 // App asked: which park are we in? (programme)
static std::atomic<bool> s_wantFind{true}, s_busy{false};

static std::string path(int prog) { return s_app && !s_app->ctyPath().empty() ? s_app->logDirPath() + "/" + kFile[prog] : ""; }
static int viewProg() { return s_app && s_app->cqTagNow() == "WWFF" ? parks::WWFF : parks::POTA; }
static void status(const std::string& s) {
    { std::lock_guard<std::mutex> lk(s_mtx); s_view.status = s; }
    ESP_LOGI(TAG, "%s", s.c_str());
}

// when the list was downloaded (UTC seconds, 0 = not known): kept in <list>.date
static int64_t gotAt(int prog) {
    FILE* f = fopen((path(prog) + ".date").c_str(), "r");
    long long t = 0;
    if (f) { if (fscanf(f, "%lld", &t) != 1) t = 0; fclose(f); }
    return t;
}
static void setGotAt(int prog) {
    if (!clk::valid()) return;
    char b[24];
    int n = snprintf(b, sizeof b, "%lld\n", (long long)(clk::utcMs() / 1000));
    FILE* f = fopen((path(prog) + ".date").c_str(), "w");
    if (f) { fileWrite(f, b, (size_t)n); fclose(f); }
}

// Writes the CSV's parks into dst.tmp as they arrive; renames it to dst when it held a sensible number of parks.
struct Writer {
    int prog;
    std::string dst, tmp;
    FILE* f = nullptr;
    size_t bytes = 0;
    parks::CsvConv cv;
    Writer(const std::string& d, int pg) : prog(pg), dst(d), tmp(d + ".tmp"),
        cv([this](const std::string& l) { return f && fileWrite(f, l.data(), l.size()); }, pg) { f = fopen(tmp.c_str(), "wb"); }
    bool feed(const char* p, size_t n) { bytes += n; return bytes <= kMaxFile && cv.feed(p, n); }
    std::string done(bool ok) {                       // "" or why not
        if (ok) ok = cv.finish();
        if (f) fclose(f);
        f = nullptr;
        std::string err;
        if (!cv.headerOk) err = prog == parks::WWFF ? "that is not WWFF's directory (wwff_directory.csv)" : "that is not POTA's park list (all_parks_ext.csv)";
        else if (!ok) err = "it stopped part way (" + std::to_string(bytes / 1024) + " kB)";
        else if (cv.parks < 1000) err = "it held only " + std::to_string(cv.parks) + " parks";
        if (!err.empty()) { remove(tmp.c_str()); return err; }
        remove(dst.c_str());
        if (rename(tmp.c_str(), dst.c_str()) != 0) return "it could not be saved on the card";
        setGotAt(prog);
        return "";
    }
};

static bool download(int prog) {
    const char* pn = parks::progName(prog);
    std::string p = path(prog);
    if (p.empty()) { status(std::string(pn) + " list: needs a microSD card"); return false; }
    if (s_app->staStatus().state != "connected") { status(std::string(pn) + " list: needs a home network with internet (Settings, Wi-Fi)"); return false; }
    status(std::string(pn) + " list: downloading from " + kFrom[prog] + " ...");
    web_wait_rx(*s_app);
    Writer w(p, prog);
    if (!w.f) { status(std::string(pn) + " list: cannot write the microSD card"); return false; }
    std::string err = web_get(kUrl[prog], [&](const char* d, int n, int64_t) { return w.feed(d, (size_t)n); });
    std::string why = w.done(err.empty());
    if (!err.empty() && why.empty()) why = err;
    else if (!err.empty()) why = err + "; " + why;
    if (!why.empty()) { status(std::string(pn) + " list not downloaded: " + why); return false; }
    status(std::string(pn) + " list: " + std::to_string(w.cv.parks) + " parks downloaded from " + kFrom[prog]);
    s_app->logLine(std::string("parks: ") + std::to_string(w.cv.parks) + " " + pn + " parks downloaded from " + kFrom[prog] + " (" + std::to_string(w.bytes / 1024) + " kB)");
    s_wantFind = true;
    return true;
}

static void find() {
    double lat, lon;
    std::string src;
    int prog = viewProg();
    std::string p = path(prog);
    struct stat st;
    bool have = !p.empty() && stat(p.c_str(), &st) == 0;
    ParksView v;
    { std::lock_guard<std::mutex> lk(s_mtx); v.status = s_view.status; }
    v.prog = prog;
    v.haveFile = have;
    v.fileTime = have ? (gotAt(prog) ? gotAt(prog) : (int64_t)st.st_mtime) : 0;
    v.havePos = s_app->parkPos(lat, lon, src) > 0;
    v.posSrc = src;
    v.lat = lat; v.lon = lon;
    if (have && v.havePos) v.near = parks::nearest(p, lat, lon, 8, &v.total);
    v.seq = s_view.seq + 1;
    std::lock_guard<std::mutex> lk(s_mtx);
    s_view = std::move(v);
}

// App's question (CQ POTA / WWFF set, a new log): the 10 closest parks of that programme. The answer is handed to App
// from a short task on an internal stack: setting the reference saves the settings to flash, which a PSRAM stack
// (this task's) must not do.
struct LookAnswer { int prog; std::vector<App::ParkCand> hits; std::string why; bool exact = true; std::string where; };
static void answerTask(void* arg) {
    LookAnswer* a = (LookAnswer*)arg;
    s_app->parkFound(a->prog, a->hits, a->why, a->exact, a->where);
    delete a;
    vTaskDelete(nullptr);
}
static void lookup(int prog) {
    LookAnswer* a = new LookAnswer{prog, {}, ""};
    const char* pn = parks::progName(prog);
    double lat, lon;
    std::string src, p = path(prog);
    struct stat st;
    if (p.empty()) a->why = "needs a microSD card";
    else if (stat(p.c_str(), &st) != 0) a->why = std::string("no ") + pn + " list on the card yet: download it (Settings, Station, Parks near here)";
    else if (int q = s_app->parkPos(lat, lon, src); q == 0) a->why = "no position (GPS, fixed position or grid)";
    else {
        a->exact = q == 2;
        a->where = src;
        for (const auto& h : parks::nearest(p, lat, lon, 10))
            a->hits.push_back({h.p.ref, h.p.name, h.p.loc, h.km, false});
    }
    if (xTaskCreate(answerTask, "parkans", 4096, a, 3, nullptr) != pdPASS) {
        ESP_LOGW(TAG, "could not answer the park question (short of memory)");
        delete a;
    }
}

static void task(void*) {
    vTaskDelay(pdMS_TO_TICKS(15000));                 // after start-up
    double lastLat = 999, lastLon = 999;
    int64_t lastMtime = -1;
    int lastProg = -1;
    int64_t lastAge = 0;                              // last look at the lists' age (ms, monotonic)
    for (;;) {
        int64_t mono = esp_log_timestamp();
        // a list older than Settings "parkUpd" days: downloaded again while a home network is joined (lists on
        // the card only: one never downloaded is not fetched by itself, except when CQ asks for it below)
        if (s_app->cfg.parkUpd > 0 && (lastAge == 0 || mono - lastAge > 10 * 60 * 1000) && clk::valid() &&
            s_app->staStatus().state == "connected") {
            lastAge = mono;
            for (int pg = 0; pg < 2; pg++) {
                struct stat st;
                std::string p = path(pg);
                if (p.empty() || stat(p.c_str(), &st) != 0) continue;
                int64_t got = gotAt(pg), now = clk::utcMs() / 1000;
                if (got == 0 && st.st_mtime > 1700000000) got = st.st_mtime;   // a list from before 1.1.108: the file's date
                if (got > 0 && now - got < (int64_t)s_app->cfg.parkUpd * 86400) continue;
                ESP_LOGI(TAG, "%s list is %s: downloading it again", parks::progName(pg),
                         got > 0 ? (std::to_string((now - got) / 86400) + " days old").c_str() : "of unknown age");
                s_wantGet |= 1 << pg;
            }
        }
        for (int pg = 0; pg < 2; pg++)
            if (s_wantGet.load() & (1 << pg)) { s_wantGet &= ~(1 << pg); s_busy = true; download(pg); s_busy = false; }
        int look = s_lookup.exchange(-1);
        if (look >= 0) {
            struct stat st;
            std::string p = path(look);
            // no list yet but a home network: fetch it first (CQ asked for it)
            if (!p.empty() && stat(p.c_str(), &st) != 0 && s_app->staStatus().state == "connected") { s_busy = true; download(look); s_busy = false; }
            s_busy = true; lookup(look); s_busy = false;
        }
        double lat, lon;
        std::string src;
        bool pos = s_app->parkPos(lat, lon, src) > 0;
        int prog = viewProg();
        std::string p = path(prog);
        struct stat st;
        int64_t mt = !p.empty() && stat(p.c_str(), &st) == 0 ? (int64_t)st.st_mtime : 0;
        bool moved = pos && (lastLat > 900 || aprs::distanceKm(lat, lon, lastLat, lastLon) > 0.3);
        if (s_wantFind.exchange(false) || moved || mt != lastMtime || prog != lastProg) {
            s_busy = true;
            find();
            s_busy = false;
            lastMtime = mt;
            lastProg = prog;
            if (pos) { lastLat = lat; lastLon = lon; }
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

ParksView parks_view() { std::lock_guard<std::mutex> lk(s_mtx); ParksView v = s_view; v.busy = s_busy; return v; }
void parks_download() { parks_download_prog(viewProg()); }
void parks_download_prog(int prog) {
    s_wantGet |= 1 << (prog == parks::WWFF ? 1 : 0);
    status(std::string(parks::progName(prog)) + " list: download asked for ...");
}
void parks_refresh() { s_wantFind = true; }
std::string parks_use(const std::string& ref) {
    std::map<std::string, std::string> a{{"mySigInfo", ref}, {"mySig", parks::progName(viewProg())}};
    s_app->command("set", a);
    s_app->logLine("parks: reference set to " + ref + " (" + parks::progName(viewProg()) + ")");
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
    std::string o = "{\"prog\":\"" + std::string(parks::progName(v.prog)) + "\",\"have\":" + std::string(v.haveFile ? "true" : "false") +
                    ",\"total\":" + std::to_string(v.total) +
                    ",\"ftime\":" + std::to_string(v.fileTime) + ",\"busy\":" + (v.busy ? "true" : "false") +
                    ",\"pos\":" + (v.havePos ? "true" : "false") + ",\"src\":\"" + jesc(v.posSrc) + "\",\"status\":\"" + jesc(v.status) +
                    "\",\"ref\":\"" + jesc(s_app->mySigInfoNow()) + "\",\"upd\":" + std::to_string(s_app->cfg.parkUpd) + ",\"near\":[";
    for (size_t i = 0; i < v.near.size(); i++) {
        const parks::Hit& h = v.near[i];
        snprintf(b, sizeof b, "\",\"km\":%.2f,\"brg\":%d,\"lat\":%.4f,\"lon\":%.4f}", h.km, h.brg, h.p.lat, h.p.lon);
        o += std::string(i ? "," : "") + "{\"ref\":\"" + jesc(h.p.ref) + "\",\"name\":\"" + jesc(h.p.name) + "\",\"loc\":\"" + jesc(h.p.loc) + b;
    }
    return o + "]}";
}

// GET /api/parks: the closest parks and the list's state. POST /api/parks: a=get (download; prog=wwff for WWFF's,
// else the list in use), a=find (read again), a=use&ref=US-1234 (Reference + Programme); with ?up=1 the body is the
// CSV, uploaded from the page (&prog=wwff for WWFF's directory).
static esp_err_t hGet(httpd_req_t* req) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    std::string js = json(parks_view());
    return httpd_resp_send(req, js.data(), js.size());
}

static esp_err_t hPost(httpd_req_t* req) {
    char q[64] = "", v[24] = "", pg[8] = "";
    httpd_req_get_url_query_str(req, q, sizeof q);
    httpd_resp_set_type(req, "application/json");
    if (httpd_query_key_value(q, "up", v, sizeof v) == ESP_OK) {       // the CSV, straight onto the card
        httpd_query_key_value(q, "prog", pg, sizeof pg);
        int prog = !strcmp(pg, "wwff") ? parks::WWFF : parks::POTA;
        std::string p = path(prog);
        if (p.empty()) return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"needs a microSD card\"}");
        if (s_busy.exchange(true)) return httpd_resp_sendstr(req, "{\"ok\":false,\"err\":\"busy, try again in a moment\"}");
        const char* pn = parks::progName(prog);
        status(std::string(pn) + " list: receiving the file ...");
        Writer w(p, prog);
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
        if (!why.empty()) { status(std::string(pn) + " list not saved: " + why); return httpd_resp_sendstr(req, ("{\"ok\":false,\"err\":\"" + jesc(why) + "\"}").c_str()); }
        status(std::string(pn) + " list: " + std::to_string(w.cv.parks) + " parks from the uploaded file");
        s_app->logLine(std::string("parks: ") + std::to_string(w.cv.parks) + " " + pn + " parks from an uploaded file");
        s_wantFind = true;
        return httpd_resp_sendstr(req, ("{\"ok\":true,\"parks\":" + std::to_string(w.cv.parks) + "}").c_str());
    }
    char body[96] = "";
    int n = req->content_len < sizeof body - 1 ? httpd_req_recv(req, body, req->content_len) : 0;
    body[n > 0 ? n : 0] = 0;
    char a[12] = "", ref[24] = "";
    httpd_query_key_value(body, "a", a, sizeof a);
    httpd_query_key_value(body, "ref", ref, sizeof ref);
    httpd_query_key_value(body, "prog", pg, sizeof pg);
    std::string act = a;
    if (act == "get") { if (pg[0]) parks_download_prog(!strcmp(pg, "wwff") ? parks::WWFF : parks::POTA); else parks_download(); }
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
    app.parkLookup = [](int prog) { s_lookup = prog == parks::WWFF ? parks::WWFF : parks::POTA; s_wantFind = true; };
#if CONFIG_IC7100_DISPLAY
    ui_parks_view_fn = parks_view;
    ui_parks_get_fn = parks_download;
    ui_parks_use_fn = [](const std::string& r) { parks_use(r); };
#endif
    // stack in PSRAM (internal memory is short on the 7B boards): it downloads and reads the lists on the microSD
    // card only, no flash writes (parks_use and App::parkFound, which save settings, run on internal stacks)
    if (xTaskCreatePinnedToCoreWithCaps(task, "parks", 6144, nullptr, 2, nullptr, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS)
        ESP_LOGE(TAG, "could not start the parks task");
}
