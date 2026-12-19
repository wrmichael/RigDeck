// Secure login (Settings, Device; off by default). With it on, every page request needs a login, except the page
// itself (it shows only the login button), its icons, and what other RigDecks and the multi-station page use:
// /api/health, /api/peers, /api/wl (shared worked-before list), /api/https and /api/auth.
//
// The password is typed only on the secure page (https; the board starts it for that, https_srv.cpp) and kept
// only as a salted hash (SHA-256, 10000 rounds) in NVS. A login gives the browser a token (16 random bytes) that
// is good for 30 days; the page keeps it in its own storage and sends it with every request (header X-RD-Auth,
// or k=... in the address of a link or the audio stream), so it works on the plain page and inside the
// multi-station page's tiles too. Up to 16 tokens are kept (NVS); "Log out everywhere" or a new password drops
// them all. Five wrong passwords in a row: no more tries for 30 s.
//
// Every handler is checked without changing it: httpd_register_uri_handler is wrapped at link time
// (-Wl,--wrap, main/CMakeLists.txt) and puts a gate in front of each one that is not on the open list.
#include <string>
#include <cstring>
#include <mutex>
#include <atomic>
#include <vector>
#include "esp_log.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_http_server.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "clock.h"
#include "app.h"
#include "auth.h"
#include "https_srv.h"

static const char* TAG = "auth";
static App* s_app = nullptr;
static std::mutex s_mtx;

struct Tok { uint8_t k[16]; int64_t exp; };            // exp: UTC s; 0 = issued before the clock was set
static constexpr int NTOK = 16;
static constexpr int64_t TOK_S = 30LL * 86400;
static Tok s_tok[NTOK];
static int s_ntok = 0;
static uint8_t s_pw[48];                                 // salt (16) + hash (32)
static bool s_pwSet = false, s_loaded = false;
static int s_fails = 0;
static int64_t s_lockUntil = 0;

static void load() {
    if (s_loaded) return;
    s_loaded = true;
    nvs_handle_t h;
    if (nvs_open("auth", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_pw;
    s_pwSet = nvs_get_blob(h, "pw", s_pw, &n) == ESP_OK && n == sizeof s_pw;
    n = sizeof s_tok;
    if (nvs_get_blob(h, "tok", s_tok, &n) == ESP_OK) s_ntok = (int)(n / sizeof(Tok));
    nvs_close(h);
}

static void save() {
    nvs_handle_t h;
    if (nvs_open("auth", NVS_READWRITE, &h) != ESP_OK) return;
    if (s_pwSet) nvs_set_blob(h, "pw", s_pw, sizeof s_pw); else nvs_erase_key(h, "pw");
    if (s_ntok) nvs_set_blob(h, "tok", s_tok, s_ntok * sizeof(Tok)); else nvs_erase_key(h, "tok");
    nvs_commit(h);
    nvs_close(h);
}

// false: the hash could not be computed (then nothing is compared or saved).
static bool hashPw(const std::string& pw, const uint8_t* salt, uint8_t* out32) {
    uint8_t buf[48];
    size_t n = 0;
    memcpy(buf, salt, 16);
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_hash_compute(PSA_ALG_SHA_256, (const uint8_t*)pw.data(), pw.size(), buf + 16, 32, &n) != PSA_SUCCESS || n != 32)
        return false;
    for (int i = 0; i < 10000; i++) {
        uint8_t in[48];
        memcpy(in, buf, 48);
        if (psa_hash_compute(PSA_ALG_SHA_256, in, 48, buf + 16, 32, &n) != PSA_SUCCESS) return false;
    }
    memcpy(out32, buf + 16, 32);
    return true;
}

static bool sameBytes(const uint8_t* a, const uint8_t* b, size_t n) {   // constant time
    uint8_t d = 0;
    for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
    return d == 0;
}

static bool hexToken(const char* s, uint8_t* out) {
    if (!s || strlen(s) < 32) return false;
    for (int i = 0; i < 16; i++) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static std::string newToken() {
    Tok t;
    esp_fill_random(t.k, sizeof t.k);                    // the chip's hardware random number generator
    t.exp = clk::valid() ? clk::utcMs() / 1000 + TOK_S : 0;
    if (s_ntok == NTOK) { memmove(s_tok, s_tok + 1, (NTOK - 1) * sizeof(Tok)); s_ntok--; }   // the oldest goes
    s_tok[s_ntok++] = t;
    save();
    char hx[33];
    for (int i = 0; i < 16; i++) snprintf(hx + 2 * i, 3, "%02x", t.k[i]);
    return hx;
}

bool auth_required() {
    std::lock_guard<std::mutex> lk(s_mtx);
    load();
    return s_app && s_app->cfg.loginOn && s_pwSet;
}

bool auth_token_ok(const char* hex) {
    if (!auth_required()) return true;
    uint8_t k[16];
    if (!hexToken(hex, k)) return false;
    std::lock_guard<std::mutex> lk(s_mtx);
    int64_t now = clk::valid() ? clk::utcMs() / 1000 : 0;
    bool ok = false, dirty = false;
    for (int i = 0; i < s_ntok; i++) {
        if (!sameBytes(k, s_tok[i].k, 16)) continue;
        if (now && !s_tok[i].exp) { s_tok[i].exp = now + TOK_S; dirty = true; }   // issued before the clock was set
        ok = !now || s_tok[i].exp > now;
    }
    if (dirty) save();
    return ok;
}

// The token from the X-RD-Auth header, k=... in the address (links, downloads), or the rdk cookie (pages opened
// from a link, such as the K0DOG game, which make requests of their own). *fromQuery: it came in the address.
static std::string reqToken(httpd_req_t* req, bool* fromQuery = nullptr) {
    char v[40] = {};
    if (fromQuery) *fromQuery = false;
    if (httpd_req_get_hdr_value_str(req, "X-RD-Auth", v, sizeof v) == ESP_OK) return v;
    size_t ql = httpd_req_get_url_query_len(req);
    if (ql > 0 && ql < 600) {
        std::string q(ql + 1, 0);
        if (httpd_req_get_url_query_str(req, &q[0], ql + 1) == ESP_OK &&
            httpd_query_key_value(q.c_str(), "k", v, sizeof v) == ESP_OK) { if (fromQuery) *fromQuery = true; return v; }
    }
    size_t n = sizeof v;
    if (httpd_req_get_cookie_val(req, "rdk", v, &n) == ESP_OK) return v;
    return "";
}

bool auth_ok(httpd_req_t* req) {
    if (!auth_required()) return true;
    return auth_token_ok(reqToken(req).c_str());
}

static esp_err_t sendJson(httpd_req_t* req, const std::string& js) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, js.data(), js.size());
}

static esp_err_t deny(httpd_req_t* req) {
    httpd_resp_set_status(req, "401 Unauthorized");
    return sendJson(req, "{\"ok\":false,\"login\":true,\"err\":\"log in first (secure login is on)\"}");
}

// POST /api/auth, form body: act=check | login (pw) | set (pw) | off | logout | logoutall.
// login and set only on the secure page (the password is never sent in the clear).
static esp_err_t hAuth(httpd_req_t* req) {
    std::string body;
    if (req->content_len > 0 && req->content_len < 600) {
        body.resize(req->content_len);
        size_t got = 0;
        while (got < body.size()) {
            int r = httpd_req_recv(req, &body[got], body.size() - got);
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (r <= 0) return ESP_FAIL;
            got += r;
        }
    }
    auto arg = [&](const char* k) {
        std::string out;
        size_t p = 0;
        while (p < body.size()) {
            size_t a = body.find('&', p);
            if (a == std::string::npos) a = body.size();
            size_t e = body.find('=', p);
            if (e != std::string::npos && e < a && body.compare(p, e - p, k) == 0 && strlen(k) == e - p) {
                for (size_t i = e + 1; i < a; i++) {             // URL decoding
                    char c = body[i];
                    if (c == '+') out += ' ';
                    else if (c == '%' && i + 2 < a) { out += (char)strtol(body.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
                    else out += c;
                }
            }
            p = a + 1;
        }
        return out;
    };
    std::string act = arg("act");
    bool secure = https_is(req->handle);
    bool authed = auth_ok(req);
    if (act == "check" || act.empty()) {
        bool req2 = auth_required();
        std::lock_guard<std::mutex> lk(s_mtx);
        return sendJson(req, std::string("{\"ok\":true,\"on\":") + (req2 ? "true" : "false") + ",\"in\":" + (authed ? "true" : "false") +
                             ",\"pwset\":" + (s_pwSet ? "true" : "false") + "}");
    }
    if (act == "login" || act == "set") {
        if (!secure) return sendJson(req, "{\"ok\":false,\"err\":\"only on the secure page\"}");
        std::string pw = arg("pw");
        int64_t mono = clk::monoMs();
        std::lock_guard<std::mutex> lk(s_mtx);
        load();
        if (act == "set") {
            bool open = !(s_app->cfg.loginOn && s_pwSet);
            if (!open && !authed) return deny(req);
            if (pw.size() < 6) return sendJson(req, "{\"ok\":false,\"err\":\"at least 6 characters\"}");
            uint8_t salt[16], h[32];
            esp_fill_random(salt, sizeof salt);
            if (!hashPw(pw, salt, h)) return sendJson(req, "{\"ok\":false,\"err\":\"could not compute the password hash: nothing changed\"}");
            memcpy(s_pw, salt, 16);
            memcpy(s_pw + 16, h, 32);
            s_pwSet = true;
            s_ntok = 0;                                          // a new password: every old login ends
            s_fails = 0;
            std::string k = newToken();
            s_app->command("set", {{"loginOn", "1"}});
            ESP_LOGI(TAG, "secure login: password set, login on");
            return sendJson(req, "{\"ok\":true,\"k\":\"" + k + "\"}");
        }
        if (mono < s_lockUntil) return sendJson(req, "{\"ok\":false,\"err\":\"too many tries: wait 30 s\"}");
        uint8_t h[32];
        bool hashed = s_pwSet && hashPw(pw, s_pw, h);
        if (!hashed || !sameBytes(h, s_pw + 16, 32)) {
            if (++s_fails >= 5) { s_fails = 0; s_lockUntil = mono + 30000; }
            ESP_LOGW(TAG, "secure login: wrong password");
            return sendJson(req, "{\"ok\":false,\"err\":\"wrong password\"}");
        }
        s_fails = 0;
        std::string k = newToken();
        ESP_LOGI(TAG, "secure login: logged in (%d logins kept)", s_ntok);
        return sendJson(req, "{\"ok\":true,\"k\":\"" + k + "\"}");
    }
    if (!authed) return deny(req);
    std::lock_guard<std::mutex> lk(s_mtx);
    if (act == "off") {
        s_pwSet = false;
        s_ntok = 0;
        save();
        s_app->command("set", {{"loginOn", "0"}});
        ESP_LOGI(TAG, "secure login: off");
        return sendJson(req, "{\"ok\":true}");
    }
    if (act == "logoutall" || act == "logout") {
        uint8_t k[16];
        std::string t = reqToken(req);
        if (act == "logoutall") s_ntok = 0;
        else if (hexToken(t.c_str(), k)) {
            int j = 0;
            for (int i = 0; i < s_ntok; i++) if (!sameBytes(k, s_tok[i].k, 16)) s_tok[j++] = s_tok[i];
            s_ntok = j;
        }
        save();
        return sendJson(req, "{\"ok\":true}");
    }
    return sendJson(req, "{\"ok\":false,\"err\":\"unknown act\"}");
}

void auth_init(App& app) {
    s_app = &app;
    psa_crypto_init();                                   // the password hash (before 1.1.75 it was started only
}                                                        // by a new certificate or an update)

// ---- the gate in front of every handler not on the open list --------------------------------------------------
// The same wrapper runs every handler of the secure page (https) in a task of its own with a stack in internal
// RAM, only for that one request: the HTTPS server task's own stack is in PSRAM (https_srv.cpp, 10 kB less internal RAM while
// it runs), and a handler that writes the flash chip (a login saved in NVS, a firmware update, the log in /fs
// when there is no SD card) must not run on a PSRAM stack (the flash code turns the cache off: assert).
struct Gate { esp_err_t (*h)(httpd_req_t*); void* ctx; bool check; bool borrow; };
static std::vector<Gate*> s_gates;                       // one per handler, kept (the HTTPS server registers again)

static esp_err_t gated(httpd_req_t* req, Gate* g) {
    if (g->check && auth_required()) {
        bool q = false;
        std::string t = reqToken(req, &q);
        if (!auth_token_ok(t.c_str())) return deny(req);
        if (q && t.size() == 32) {                       // a link: the page it opens keeps the login in a cookie
            static char hv[4][80];
            static std::atomic<unsigned> at{0};
            char* h = hv[at++ % 4];
            snprintf(h, 80, "rdk=%s; Max-Age=2592000; Path=/; SameSite=Lax; HttpOnly", t.c_str());
            httpd_resp_set_hdr(req, "Set-Cookie", h);
        }
    }
    req->user_ctx = g->ctx;
    return g->h(req);
}

// One request at a time on the HTTPS server task, which hands it to the request task and waits for its answer.
// The request task lives while the HTTPS server runs (auth_https_worker_start / _stop, https_srv.cpp): creating
// and deleting a task per request was tried in 1.1.73-1.1.75 and went wrong (stacks freed late piled up; then
// a heap assert in vTaskDelete).
static constexpr uint32_t WSTACK = 6144;             // most seen: 4.2 kB (/api/state; mail has its own task)
struct Job { httpd_req_t* req; Gate* g; esp_err_t ret; };
static TaskHandle_t s_w = nullptr;
static StaticTask_t* s_wTcb = nullptr;
static StackType_t* s_wStk = nullptr;
static SemaphoreHandle_t s_go = nullptr, s_done = nullptr;
static Job* s_job = nullptr;
static uint32_t s_bMax = 0;                          // most of the request stack used so far (logged)

static void reqTask(void*) {
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        Job* j = s_job;
        j->ret = gated(j->req, j->g);
        uint32_t used = WSTACK - uxTaskGetStackHighWaterMark(nullptr);
        if (used > s_bMax) {
            s_bMax = used;
            ESP_LOGI(TAG, "secure page: %s used %u B of the %u B request stack", j->req->uri, (unsigned)used, (unsigned)WSTACK);
        }
        xSemaphoreGive(s_done);
    }
}

bool auth_https_worker_start() {
    if (s_w) return true;
    if (!s_go) { s_go = xSemaphoreCreateBinary(); s_done = xSemaphoreCreateBinary(); }
    s_wTcb = (StaticTask_t*)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_wStk = (StackType_t*)heap_caps_malloc(WSTACK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (s_go && s_done && s_wTcb && s_wStk)
        s_w = xTaskCreateStatic(reqTask, "httpsreq", WSTACK, nullptr, 5, s_wStk, s_wTcb);
    if (!s_w) { heap_caps_free(s_wTcb); heap_caps_free(s_wStk); s_wTcb = nullptr; s_wStk = nullptr; return false; }
    return true;
}

void auth_https_worker_stop() {                       // after the HTTPS server has stopped: no request is running
    if (!s_w) return;
    vTaskDelete(s_w);                                 // it waits on s_go: deleted at once (static: nothing freed)
    s_w = nullptr;
    vTaskDelay(pdMS_TO_TICKS(20));
    heap_caps_free(s_wStk);
    heap_caps_free(s_wTcb);
    s_wStk = nullptr;
    s_wTcb = nullptr;
}

static esp_err_t gate(httpd_req_t* req) {
    Gate* g = (Gate*)req->user_ctx;
    if (!g->borrow) return gated(req, g);
    if (!s_w) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return sendJson(req, "{\"ok\":false,\"err\":\"RigDeck is short of memory right now: try again in a moment\"}");
    }
    Job j{req, g, ESP_FAIL};
    s_job = &j;
    xSemaphoreGive(s_go);
    xSemaphoreTake(s_done, portMAX_DELAY);
    return j.ret;
}

static bool isOpen(const char* uri) {
    static const char* const list[] = {"/", "/multi", "/favicon.ico", "/icon.png", "/apple-touch-icon.png",
                                       "/apple-touch-icon-precomposed.png", "/api/health", "/api/peers", "/api/wl",
                                       "/api/https", "/api/auth"};
    for (const char* u : list) if (!strcmp(uri, u)) return true;
    return false;
}

extern "C" esp_err_t __real_httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t* uri);
extern "C" esp_err_t __wrap_httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t* uri) {
    if (!uri) return __real_httpd_register_uri_handler(handle, uri);
    bool check = !isOpen(uri->uri), borrow = https_is(handle);
    if (!check && !borrow) return __real_httpd_register_uri_handler(handle, uri);
    Gate* g = nullptr;
    for (Gate* x : s_gates)
        if (x->h == uri->handler && x->ctx == uri->user_ctx && x->check == check && x->borrow == borrow) { g = x; break; }
    if (!g) { g = new Gate{uri->handler, uri->user_ctx, check, borrow}; s_gates.push_back(g); }
    httpd_uri_t w = *uri;
    w.handler = gate;
    w.user_ctx = g;
    return __real_httpd_register_uri_handler(handle, &w);
}

void auth_register(httpd_handle_t srv) {
    static const httpd_uri_t u = {"/api/auth", HTTP_POST, hAuth, nullptr};
    httpd_register_uri_handler(srv, &u);                 // through the wrapper: on the secure page it borrows a stack
}
