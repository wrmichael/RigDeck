// HTTPS server on port 443, started only while something needs it, with the same pages and requests as the HTTP
// server on port 80. Browsers allow some things only on a secure (https) page: the share menu with a file
// attached (Share current log: email from a phone) and the microphone (Talk). Its task's stack (10 kB of internal
// RAM, which the 7B boards have little of: on the mobile unit 1.1.70-beta went down to 4 kB with it always on) is
// given back when it stops:
//   - Share: the plain page asks for the server (POST /api/https?start=1) and opens the secure page; it stops when
//     that page says it is done (?stop=1), or 60 s after the last state request from a secure page (page closed),
//     at the latest 5 minutes after the start without one (time to accept the browser's warning).
//   - Talk on (Settings): it runs as long as the setting is on.
//
// Each board makes its own certificate: an ECDSA P-256 key, self-signed, naming the board's addresses (hotspot and
// home network) and host name, valid for 800 days (Apple's browsers refuse longer ones, and ones without the
// server use or the address). Kept in NVS (namespace "https"); a new one when an address changes or it nears its
// end. Browsers do not know who signed it: the first visit to each one shows a warning to accept once.
// The encryption's buffers are in PSRAM (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC).
#include <string>
#include <cstring>
#include <ctime>
#include <mutex>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_https_server.h"
#include "esp_netif.h"
#include "esp_mac.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/oid.h"
#include "clock.h"
#include "https_srv.h"
#include "auth.h"

static const char* TAG = "https";

static void (*s_register)(httpd_handle_t) = nullptr;
static std::mutex s_mtx;
static httpd_handle_t s_srv = nullptr;
static std::string s_crt, s_key, s_ips;               // the server keeps pointers to s_crt / s_key while running
static int64_t s_exp = 0;                             // certificate end, UTC s
static int64_t s_startMono = 0, s_seenMono = 0;       // started / last state request from a secure page
static bool s_stopReq = false;

static int64_t nowMono() { return clk::monoMs(); }

// The board's addresses now: hotspot first, then the home network (when it has one), as "a,b".
static std::string addresses() {
    std::string out;
    for (const char* k : {"WIFI_AP_DEF", "WIFI_STA_DEF"}) {
        esp_netif_t* n = esp_netif_get_handle_from_ifkey(k);
        esp_netif_ip_info_t ip;
        if (!n || esp_netif_get_ip_info(n, &ip) != ESP_OK || ip.ip.addr == 0) continue;
        char b[20];
        snprintf(b, sizeof b, IPSTR, IP2STR(&ip.ip));
        if (!out.empty()) out += ',';
        out += b;
    }
    return out;
}

static bool loadCert() {
    nvs_handle_t h;
    if (nvs_open("https", NVS_READONLY, &h) != ESP_OK) return false;
    auto get = [&](const char* k, std::string& out) {
        size_t n = 0;
        if (nvs_get_str(h, k, nullptr, &n) != ESP_OK || n < 1) return false;
        out.resize(n);
        if (nvs_get_str(h, k, &out[0], &n) != ESP_OK) return false;
        out.resize(n - 1);
        return true;
    };
    bool ok = get("crt4", s_crt) && get("key4", s_key) && get("ips", s_ips) && nvs_get_i64(h, "exp", &s_exp) == ESP_OK;
    nvs_close(h);
    return ok;
}

static void saveCert() {
    nvs_handle_t h;
    if (nvs_open("https", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_key(h, "crt");                          // 1.1.70-beta's certificate (refused by Safari)
    nvs_erase_key(h, "key");
    for (const char* k : {"crt2", "key2", "crt3", "key3"})   // 1.1.71-1.1.75: keys made from weak random numbers
        nvs_erase_key(h, k);                          // (rng.c)
    if (nvs_set_str(h, "crt4", s_crt.c_str()) == ESP_OK && nvs_set_str(h, "key4", s_key.c_str()) == ESP_OK &&
        nvs_set_str(h, "ips", s_ips.c_str()) == ESP_OK && nvs_set_i64(h, "exp", s_exp) == ESP_OK)
        nvs_commit(h);
    nvs_close(h);
}

static void fmtTime(int64_t t, char* out) {           // "YYYYMMDDhhmmss", UTC
    time_t tt = (time_t)t;
    struct tm g;
    gmtime_r(&tt, &g);
    snprintf(out, 15, "%04d%02d%02d%02d%02d%02d", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec);
}

// A new key pair and a self-signed certificate naming these addresses and the host name.
static bool makeCert(const std::string& ips) {
    if (psa_crypto_init() != PSA_SUCCESS) return false;
    psa_key_attributes_t at = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&at, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&at, 256);
    psa_set_key_usage_flags(&at, PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_SIGN_MESSAGE | PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&at, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    mbedtls_svc_key_id_t id;
    if (psa_generate_key(&at, &id) != PSA_SUCCESS) return false;
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int r = mbedtls_pk_copy_from_psa(id, &pk);
    psa_destroy_key(id);
    if (r != 0) { mbedtls_pk_free(&pk); return false; }

    uint8_t mac[6] = {}, serial[16];
    esp_read_mac(mac, ESP_MAC_BASE);
    char name[64];
    snprintf(name, sizeof name, "CN=RigDeck %02X%02X%02X,O=RigDeck", mac[3], mac[4], mac[5]);
    esp_fill_random(serial, sizeof serial);
    serial[0] &= 0x7F;                               // a positive number
    if (!serial[0]) serial[0] = 1;

    // Valid from a day ago for 800 days (Apple: at most 825). Without the time yet: from 2026-12-01.
    int64_t from = clk::valid() ? clk::utcMs() / 1000 - 86400 : 1796083200LL;
    int64_t to = from + 800LL * 86400;
    char nb[16], na[16];
    fmtTime(from, nb);
    fmtTime(to, na);

    // Subject alternative names: each address, the host name and host name.local.
    static mbedtls_x509_san_list san[6];
    static uint8_t ipb[2][4];
    static char host[40], hostLocal[48];
    int ns = 0, ni = 0;
    size_t p = 0;
    while (p < ips.size() && ni < 2) {
        size_t e = ips.find(',', p);
        if (e == std::string::npos) e = ips.size();
        unsigned a, b, c, d;
        if (sscanf(ips.substr(p, e - p).c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {
            ipb[ni][0] = a; ipb[ni][1] = b; ipb[ni][2] = c; ipb[ni][3] = d;
            memset(&san[ns], 0, sizeof san[ns]);
            san[ns].node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
            san[ns].node.san.unstructured_name.p = ipb[ni];
            san[ns].node.san.unstructured_name.len = 4;
            ns++; ni++;
        }
        p = e + 1;
    }
    const char* hn = nullptr;
    esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta && esp_netif_get_hostname(sta, &hn) == ESP_OK && hn && *hn) {
        snprintf(host, sizeof host, "%s", hn);
        snprintf(hostLocal, sizeof hostLocal, "%s.local", hn);
        for (const char* h : {host, hostLocal}) {
            memset(&san[ns], 0, sizeof san[ns]);
            san[ns].node.type = MBEDTLS_X509_SAN_DNS_NAME;
            san[ns].node.san.unstructured_name.p = (unsigned char*)h;
            san[ns].node.san.unstructured_name.len = strlen(h);
            ns++;
        }
    }
    for (int i = 0; i < ns; i++) san[i].next = i + 1 < ns ? &san[i + 1] : nullptr;

    static const char serverAuth[] = MBEDTLS_OID_SERVER_AUTH;
    mbedtls_asn1_sequence eku = {};
    eku.buf.tag = MBEDTLS_ASN1_OID;
    eku.buf.p = (unsigned char*)serverAuth;
    eku.buf.len = sizeof serverAuth - 1;

    mbedtls_x509write_cert c;
    mbedtls_x509write_crt_init(&c);
    mbedtls_x509write_crt_set_version(&c, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&c, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&c, &pk);
    mbedtls_x509write_crt_set_issuer_key(&c, &pk);
    static unsigned char buf[1400];
    bool ok = mbedtls_x509write_crt_set_subject_name(&c, name) == 0 &&
              mbedtls_x509write_crt_set_issuer_name(&c, name) == 0 &&
              mbedtls_x509write_crt_set_serial_raw(&c, serial, sizeof serial) == 0 &&
              mbedtls_x509write_crt_set_validity(&c, nb, na) == 0 &&
              mbedtls_x509write_crt_set_basic_constraints(&c, 0, -1) == 0 &&
              mbedtls_x509write_crt_set_key_usage(&c, MBEDTLS_X509_KU_DIGITAL_SIGNATURE) == 0 &&
              mbedtls_x509write_crt_set_ext_key_usage(&c, &eku) == 0 &&
              (ns == 0 || mbedtls_x509write_crt_set_subject_alternative_name(&c, san) == 0) &&
              mbedtls_x509write_crt_pem(&c, buf, sizeof buf) == 0;
    if (ok) s_crt = (const char*)buf;
    ok = ok && mbedtls_pk_write_key_pem(&pk, buf, sizeof buf) == 0;
    if (ok) s_key = (const char*)buf;
    memset(buf, 0, sizeof buf);
    mbedtls_x509write_crt_free(&c);
    mbedtls_pk_free(&pk);
    if (ok) { s_ips = ips; s_exp = to; }
    return ok;
}

// Every address the board has now is in the certificate, and it is not near its end.
static bool certFits(const std::string& ips) {
    if (s_crt.empty()) return false;
    if (clk::valid() && clk::utcMs() / 1000 > s_exp - 30LL * 86400) return false;
    size_t p = 0;
    while (p < ips.size()) {
        size_t e = ips.find(',', p);
        if (e == std::string::npos) e = ips.size();
        std::string a = ips.substr(p, e - p);
        if (("," + s_ips + ",").find("," + a + ",") == std::string::npos) return false;
        p = e + 1;
    }
    return true;
}

static bool startLocked(const char* why, std::string* err = nullptr) {
    s_stopReq = false;
    s_startMono = s_seenMono = nowMono();
    if (s_srv) return true;
    // Not when internal DMA-capable RAM is already low (7B boards at the edge of the network, or busy): the
    // browsers' connections to it need some, and running out stops the web page.
    size_t dma = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    if (dma < 12 * 1024) {
        ESP_LOGW(TAG, "secure page not started (%s): internal DMA-capable RAM %u kB free, below 12 kB", why, (unsigned)(dma / 1024));
        if (err) *err = "RigDeck is short of memory right now: try again in a minute";
        return false;
    }
    std::string ips = addresses();
    if (s_crt.empty()) loadCert();
    if (!certFits(ips)) {
        int64_t t0 = nowMono();
        if (!makeCert(ips)) { ESP_LOGE(TAG, "could not make a certificate: no https"); return false; }
        saveCert();
        ESP_LOGI(TAG, "new certificate for %s (%u ms)", ips.c_str(), (unsigned)(nowMono() - t0));
    }
    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.httpd.stack_size = 10240;
    cfg.httpd.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;   // its stack in PSRAM: each request borrows an
                                                     // internal one (auth.cpp gate: flash writes need that)
    cfg.httpd.max_uri_handlers = 40;
    cfg.httpd.max_open_sockets = 4;                  // a page at once: state, waterfall, Listen, Talk
    cfg.httpd.recv_wait_timeout = 30;                // as port 80: a firmware upload pauses while flash is erased
    cfg.httpd.lru_purge_enable = true;
    cfg.servercert = (const uint8_t*)s_crt.c_str();
    cfg.servercert_len = s_crt.size() + 1;
    cfg.prvtkey_pem = (const uint8_t*)s_key.c_str();
    cfg.prvtkey_len = s_key.size() + 1;
    if (!auth_https_worker_start()) {
        ESP_LOGW(TAG, "secure page not started (%s): no internal RAM for its request task", why);
        if (err) *err = "RigDeck is short of memory right now: try again in a minute";
        return false;
    }
    if (httpd_ssl_start(&s_srv, &cfg) != ESP_OK) {
        s_srv = nullptr;
        auth_https_worker_stop();
        ESP_LOGE(TAG, "HTTPS server failed to start");
        return false;
    }
    s_register(s_srv);
    ESP_LOGI(TAG, "HTTPS server on port 443 (%s)", why);
    return true;
}

static void stopLocked(const char* why) {
    if (!s_srv) return;
    httpd_ssl_stop(s_srv);
    s_srv = nullptr;
    auth_https_worker_stop();
    ESP_LOGI(TAG, "HTTPS server stopped (%s)", why);
}

void https_init(void (*registerAll)(httpd_handle_t)) { s_register = registerAll; }

bool https_start(const char* why, std::string* err) {
    std::lock_guard<std::mutex> lk(s_mtx);
    return startLocked(why, err);
}

bool https_running() { return s_srv != nullptr; }

void https_stop_soon() { s_stopReq = true; }

void https_seen(httpd_handle_t h) { if (h && h == s_srv) s_seenMono = nowMono(); }

bool https_is(httpd_handle_t h) { return h && h == s_srv; }

void https_poll(bool keepOn) {
    std::lock_guard<std::mutex> lk(s_mtx);
    static int64_t lastTry = -60000;
    int64_t now = nowMono();
    if (keepOn && !s_srv && now - lastTry >= 60000) { lastTry = now; startLocked("Talk is on"); }
    if (!s_srv) return;
    if (keepOn) {
        // An address change while it runs (home network joined): a certificate for the new one.
        std::string ips = addresses();
        if (!certFits(ips)) { stopLocked("new address"); startLocked("Talk is on"); }
        return;
    }
    if (s_stopReq) stopLocked("done");
    else if (s_seenMono > s_startMono ? now - s_seenMono > 60000 : now - s_startMono > 300000) stopLocked("no secure page open");
}
