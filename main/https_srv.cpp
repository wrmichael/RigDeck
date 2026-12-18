// HTTPS server on port 443, next to the HTTP server on port 80 and with the same pages and requests. Browsers allow
// some things only on secure (https) pages: the microphone (Talk on the SSB / CW page) and the share menu with a
// file attached (Share current log). Port 80 stays for everything else (other RigDecks, the multi-station page).
//
// Each board makes its own certificate on the first start with this firmware: an ECDSA P-256 key and a
// self-signed certificate, kept in NVS (namespace "https"). Browsers do not know who signed it, so the first
// visit to https://<board> shows a warning that has to be accepted once ("Advanced", "Proceed").
// The encryption's buffers are in PSRAM (CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC); the server task's stack is in
// internal RAM (handlers may write to flash: settings, firmware updates).
#include <string>
#include <cstring>
#include "esp_log.h"
#include "esp_https_server.h"
#include "esp_mac.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "https_srv.h"

static const char* TAG = "https";

static bool loadCert(std::string& crt, std::string& key) {
    nvs_handle_t h;
    if (nvs_open("https", NVS_READONLY, &h) != ESP_OK) return false;
    auto get = [&](const char* k, std::string& out) {
        size_t n = 0;
        if (nvs_get_str(h, k, nullptr, &n) != ESP_OK || n < 2) return false;
        out.resize(n);
        if (nvs_get_str(h, k, &out[0], &n) != ESP_OK) return false;
        out.resize(n - 1);                           // without the closing NUL (added back for the server)
        return true;
    };
    bool ok = get("crt", crt) && get("key", key);
    nvs_close(h);
    return ok;
}

static void saveCert(const std::string& crt, const std::string& key) {
    nvs_handle_t h;
    if (nvs_open("https", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_str(h, "crt", crt.c_str()) == ESP_OK && nvs_set_str(h, "key", key.c_str()) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

// A new key pair and a self-signed certificate for it, valid until 2049, named after this board.
static bool makeCert(std::string& crt, std::string& key) {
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
    psa_generate_random(serial, sizeof serial);
    serial[0] &= 0x7F;                               // a positive number
    if (!serial[0]) serial[0] = 1;

    mbedtls_x509write_cert c;
    mbedtls_x509write_crt_init(&c);
    mbedtls_x509write_crt_set_version(&c, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&c, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&c, &pk);
    mbedtls_x509write_crt_set_issuer_key(&c, &pk);
    static unsigned char buf[1200];
    bool ok = mbedtls_x509write_crt_set_subject_name(&c, name) == 0 &&
              mbedtls_x509write_crt_set_issuer_name(&c, name) == 0 &&
              mbedtls_x509write_crt_set_serial_raw(&c, serial, sizeof serial) == 0 &&
              mbedtls_x509write_crt_set_validity(&c, "20260101000000", "20491231235959") == 0 &&
              mbedtls_x509write_crt_pem(&c, buf, sizeof buf) == 0;
    if (ok) crt = (const char*)buf;
    ok = ok && mbedtls_pk_write_key_pem(&pk, buf, sizeof buf) == 0;
    if (ok) key = (const char*)buf;
    memset(buf, 0, sizeof buf);
    mbedtls_x509write_crt_free(&c);
    mbedtls_pk_free(&pk);
    return ok;
}

void https_start(void (*registerAll)(httpd_handle_t)) {
    static std::string crt, key;                      // the server keeps pointers to these
    if (!loadCert(crt, key)) {
        int64_t t0 = esp_log_timestamp();
        if (!makeCert(crt, key)) { ESP_LOGE(TAG, "could not make a certificate: no https"); return; }
        saveCert(crt, key);
        ESP_LOGI(TAG, "made this board's certificate (%u ms)", (unsigned)(esp_log_timestamp() - t0));
    }
    httpd_ssl_config_t cfg = HTTPD_SSL_CONFIG_DEFAULT();
    cfg.httpd.stack_size = 10240;
    cfg.httpd.max_uri_handlers = 40;
    cfg.httpd.max_open_sockets = 4;                 // a page at once: state, waterfall, Listen, Talk
    cfg.httpd.recv_wait_timeout = 30;                // as port 80: a firmware upload pauses while flash is erased
    cfg.httpd.lru_purge_enable = true;
    cfg.servercert = (const uint8_t*)crt.c_str();
    cfg.servercert_len = crt.size() + 1;
    cfg.prvtkey_pem = (const uint8_t*)key.c_str();
    cfg.prvtkey_len = key.size() + 1;
    httpd_handle_t srv = nullptr;
    if (httpd_ssl_start(&srv, &cfg) != ESP_OK) { ESP_LOGE(TAG, "HTTPS server failed to start"); return; }
    registerAll(srv);
    ESP_LOGI(TAG, "HTTPS server on port 443");
}
