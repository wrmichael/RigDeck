// Shared worked-before list over the home network (components/core/worked.h, App::wl*).
// Master: GET /api/wl?op=since|csv|adif, POST /api/wl?op=add|claim (body: lines).
// Also shared between the units: the do-not-work list and the repeater list (App::shared*): GET op=sharedt (change
// times), GET op=shared&k=dnw|rpt ("<time>" line, then the contents), POST op=shared&k=..&t=<time> (body: contents).
// Copy: a task that, every 5 s while the home network is up, sends its queued contacts and its contact in progress
// to the master and fetches the entries it does not have yet (plain HTTP on the home network). While the signal is
// weak (a mobile unit leaving) it pauses, and after a failure it waits longer before the next try.
// The master's web server answers one request at a time: a copy that stops answering mid-request (out of range)
// must not hold it, so these requests get short socket time-outs (2026-12-16: a unit driving away stalled the
// master for every other unit).
#include "https_srv.h"
#include "mapfile.h"
#include "platform.h"
#include "lwip/sockets.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "app.h"
#include "worked.h"

static const char* TAG = "worklist";
static App* s_app = nullptr;

static std::string qv(httpd_req_t* req, const char* k) {
    char q[256] = "", v[64] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof q) != ESP_OK) return "";
    if (httpd_query_key_value(q, k, v, sizeof v) != ESP_OK) return "";
    return v;
}

static esp_err_t sendText(httpd_req_t* req, const std::string& t) {
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, t.data(), t.size());
}

// The list file as CSV or ADIF, streamed (it can hold 300,000 entries).
static esp_err_t sendList(httpd_req_t* req, bool adif) {
    std::string path = s_app->wlPath(), call = s_app->wlCall();
    FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "r");
    if (!f) return sendText(req, "ERR no worked-before list in use\n");
    std::string name = "attachment; filename=\"" + call + "-worked." + (adif ? "adi" : "csv") + "\"";
    for (char& c : name) if (c == '/') c = '_';
    httpd_resp_set_type(req, adif ? "application/octet-stream" : "text/csv");
    httpd_resp_set_hdr(req, "Content-Disposition", name.c_str());
    std::string out = adif ? "RigDeck worked-before list of " + call + "\n<ADIF_VER:5>3.1.4 <PROGRAMID:7>RigDeck <EOH>\n"
                           : "call,band,mode,date\n";
    char line[160];
    std::string c, b, m;
    uint32_t d;
    esp_err_t r = ESP_OK;
    while (r == ESP_OK && fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        const char* comma = strchr(line, ',');
        if (!comma || !workedParse(comma + 1, c, b, m, d)) continue;
        if (adif) {
            std::string ds = std::to_string(d);
            out += "<CALL:" + std::to_string(c.size()) + ">" + c + " <BAND:" + std::to_string(b.size()) + ">" + b +
                   " <MODE:" + std::to_string(m.size()) + ">" + m + " <QSO_DATE:8>" + ds + " <EOR>\n";
        } else out += c + "," + b + "," + m + "," + std::to_string(d) + "\n";
        if (out.size() > 8000) { r = httpd_resp_send_chunk(req, out.data(), out.size()); out.clear(); }
    }
    fclose(f);
    if (r == ESP_OK && !out.empty()) r = httpd_resp_send_chunk(req, out.data(), out.size());
    if (r == ESP_OK) r = httpd_resp_send_chunk(req, nullptr, 0);
    return r;
}

// Sync requests from copies: give up on a peer that sends or takes nothing for kSockS seconds (the server default
// waits 30 s per receive, which a firmware upload needs).
static const int kSockS = 4;
static void shortTimeouts(httpd_req_t* req) {
    int fd = httpd_req_to_sockfd(req);
    if (fd < 0) return;
    struct timeval tv = {kSockS, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static esp_err_t hGet(httpd_req_t* req) {
    std::string op = qv(req, "op");
    if (op == "csv" || op == "adif") return sendList(req, op == "adif");
    if (op == "sharedt") {
        shortTimeouts(req);
        return sendText(req, "dnw " + std::to_string(s_app->sharedTime("dnw")) + "\nrpt " + std::to_string(s_app->sharedTime("rpt")) + "\n");
    }
    if (op == "shared") {
        shortTimeouts(req);
        uint64_t t = 0;
        std::string body = s_app->sharedGet(qv(req, "k"), t);
        return sendText(req, std::to_string(t) + "\n" + body);
    }
    if (op == "since") {
        shortTimeouts(req);
        return sendText(req, s_app->wlSince(qv(req, "call"), (uint32_t)strtoul(qv(req, "epoch").c_str(), nullptr, 10),
                                            (uint32_t)strtoul(qv(req, "seq").c_str(), nullptr, 10), atoi(qv(req, "max").c_str())));
    }
    return sendText(req, "ERR unknown op\n");
}

static esp_err_t hPost(httpd_req_t* req) {
    std::string op = qv(req, "op");
    if (req->content_len > 512 * 1024) return sendText(req, "ERR too much at once (send it in pieces)\n");
    shortTimeouts(req);
    std::string body(req->content_len, '\0');
    size_t got = 0;
    while (got < body.size()) {
        int n = httpd_req_recv(req, &body[got], body.size() - got);
        if (n <= 0) return ESP_FAIL;               // includes a time-out: the sender stopped (it used to wait forever)
        got += (size_t)n;
    }
    if (op == "add") return sendText(req, s_app->wlAdd(qv(req, "call"), body));
    if (op == "shared") {
        s_app->sharedPut(qv(req, "k"), body, strtoull(qv(req, "t").c_str(), nullptr, 10));
        return sendText(req, "OK\n");
    }
    if (op == "claim") {
        while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) body.pop_back();
        return sendText(req, s_app->wlClaim(qv(req, "unit"), body.size() < 60 ? body : std::string()));
    }
    return sendText(req, "ERR unknown op\n");
}

// One request to the master; the answer's body in out. "" = fine, else what went wrong.
static std::string ask(const std::string& url, const std::string* post, std::string& out) {
    esp_http_client_config_t c = {};
    c.url = url.c_str();
    c.timeout_ms = 8000;
    c.buffer_size = 2048;
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return "not enough memory";
    std::string err;
    if (post) {
        esp_http_client_set_method(h, HTTP_METHOD_POST);
        esp_http_client_set_header(h, "Content-Type", "text/plain");
    }
    if (esp_http_client_open(h, post ? (int)post->size() : 0) != ESP_OK) err = "the master cannot be reached";
    else {
        if (post && !post->empty() && esp_http_client_write(h, post->data(), (int)post->size()) != (int)post->size()) err = "sending to the master failed";
        if (err.empty()) {
            esp_http_client_fetch_headers(h);
            int st = esp_http_client_get_status_code(h);
            if (st == 404) err = "the master's RigDeck is too old for the shared list (update it)";
            else if (st <= 0) err = "the master did not answer in time";
            else if (st != 200) err = "the master answered " + std::to_string(st);
            char buf[1024];
            while (err.empty()) {
                int n = esp_http_client_read(h, buf, sizeof buf);
                if (n < 0) { err = "the answer was cut off"; break; }
                if (n == 0) break;
                if (out.size() < 400 * 1024) out.append(buf, (size_t)n);
            }
        }
    }
    esp_http_client_close(h);
    esp_http_client_cleanup(h);
    return err;
}

static std::string urlPart(const std::string& s) {
    std::string o;
    char b[4];
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
        else { snprintf(b, sizeof b, "%%%02X", c); o += b; }
    }
    return o;
}

// The do-not-work list and the repeater list: the newer side's goes to the other; equal times with different
// contents (lists from before sharing, both time 1) are merged here and the merge sent to the master.
static void sharedSync(const std::string& base) {
    std::string times;
    if (!ask(base + "&op=sharedt", nullptr, times).empty()) return;
    for (const char* k : {"dnw", "rpt"}) {
        size_t p = times.find(std::string(k) + " ");
        if (p == std::string::npos) continue;               // an older master
        uint64_t mt = strtoull(times.c_str() + p + 4, nullptr, 10), lt = s_app->sharedTime(k);
        std::string key = k;
        if (mt > lt || (mt == lt && mt == 1)) {
            std::string ans;
            if (!ask(base + "&op=shared&k=" + key, nullptr, ans).empty()) continue;
            size_t nl = ans.find('\n');
            if (nl == std::string::npos) continue;
            uint64_t t = strtoull(ans.c_str(), nullptr, 10);
            std::string merged;
            if (s_app->sharedPut(key, ans.substr(nl + 1), t, &merged) && t == lt) lt = mt = 0;   // merged: send it back
            else continue;
        }
        if (lt > mt || (lt == 0 && mt == 0)) {
            uint64_t t = 0;
            std::string mine = s_app->sharedGet(key, t), ans;
            if (t > mt) ask(base + "&op=shared&k=" + key + "&t=" + std::to_string(t), &mine, ans);
        }
    }
}

static const int kWeakDbm = -80;                       // below this the copy does not sync (it is leaving / far off)
static const int kGoodDbm = -75;                       // ... and starts again only above this (no on / off at the edge)

static void syncTask(void*) {
    std::string lastErr;
    int fails = 0;                                     // failed syncs in a row: the next try waits 5, 10, 20 ... 60 s
    bool weakNoted = false;
    for (;;) {
        App::WlSync s;
        bool more = false;
        if (https_running()) {                         // the secure page is open (Share, a login): its browsers
            vTaskDelay(pdMS_TO_TICKS(2000));           // need the internal RAM; the sync waits until it stops
            continue;
        }
        if (s_app->wlSyncPlan(s) && s_app->staStatus().state == "connected") {
            int rssi = net_sta_rssi();
            if (rssi != 0 && (rssi < kWeakDbm || (weakNoted && rssi <= kGoodDbm))) {
                if (!weakNoted) ESP_LOGI(TAG, "worked list: home network signal weak (%d dBm): sync paused", rssi);
                weakNoted = true;
                vTaskDelay(pdMS_TO_TICKS(5000));
                continue;
            }
            if (weakNoted) ESP_LOGI(TAG, "worked list: home network signal good again (%d dBm)", rssi);
            weakNoted = false;
            std::string base = "http://" + s.master + "/api/wl?call=" + urlPart(s.call);
            std::string unit = s_app->cfg.rigName.empty() ? std::string("unit") : s_app->cfg.rigName;
            App::WlResult r;
            std::string ans, e;
            if (!s.queued.empty()) {
                e = ask(base + "&op=add", &s.queued, ans);
                r.queuedSent = e.empty() && ans.compare(0, 3, "OK ") == 0;
                if (e.empty() && !r.queuedSent) e = ans.compare(0, 4, "ERR ") == 0 ? ans.substr(4, ans.find('\n') - 4) : "the master did not take the new contacts";
            }
            if (e.empty()) e = ask(base + "&op=since&epoch=" + std::to_string(s.epoch) + "&seq=" + std::to_string(s.seq) + "&max=3000", nullptr, r.since);
            if (e.empty()) {
                std::string claimBody = s.claim;
                ask(base + "&op=claim&unit=" + urlPart(unit), &claimBody, r.claims);   // claims are a help, not required
                static uint32_t lastShared = 0;
                uint32_t nowS = (uint32_t)(esp_timer_get_time() / 1000000);
                if (!lastShared || nowS - lastShared >= 30) { lastShared = nowS; sharedSync(base); }
            }
            r.ok = e.empty();
            r.err = e;
            fails = e.empty() ? 0 : std::min(fails + 1, 5);
            more = s_app->wlSyncDone(s, r);
            if (e != lastErr) {
                if (!e.empty()) ESP_LOGW(TAG, "worked list: %s", e.c_str());
                else if (!lastErr.empty()) ESP_LOGI(TAG, "worked list: in touch with the master again");
                lastErr = e;
            }
        }
        int waitMs = more ? 200 : (fails ? std::min(5000 << fails, 60000) : 5000);
        vTaskDelay(pdMS_TO_TICKS(waitMs));
    }
}

void worklist_register(httpd_handle_t srv, App& app) {
    s_app = &app;
    static const httpd_uri_t g = {"/api/wl", HTTP_GET, hGet, nullptr};
    static const httpd_uri_t p = {"/api/wl", HTTP_POST, hPost, nullptr};
    httpd_register_uri_handler(srv, &g);
    httpd_register_uri_handler(srv, &p);
    static bool started = false;                     // called for the HTTP and the HTTPS server: one sync task
    if (!started) { started = true; xTaskCreate(syncTask, "worklist", 6144, nullptr, 3, nullptr); }
}
