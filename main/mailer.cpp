// Emailing the log from the web page (Log tab): the board itself sends the ADIF file as an attachment, over SMTP with
// SSL/TLS from the start (port 465; servers that only offer STARTTLS on 587 are not supported). Settings: mailHost,
// mailPort, mailUser (login and sender), mailPass, mailTo. One POST handler: /api/mail with a=send&f=cur|all starts a
// send, a=stat says how it is going. The addresses are not written to the console log.
#include "mapfile.h"
#include "sdkconfig.h"
#if CONFIG_IC7100_DISPLAY
#include "ui.h"
#endif
#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_tls.h"
#include "esp_crt_bundle.h"
#include "esp_app_desc.h"
#include "mbedtls/base64.h"
#include "google_roots.h"
#include "parks.h"

static const char* TAG = "mail";
static App* s_app = nullptr;
static std::atomic<bool> s_busy{false};
static std::mutex s_mtx;
static std::string s_msg;

struct Job {
    std::string host, user, pass, to, call, rig, path, what;
    int port = 465;
    std::string text;                                 // the APRS mailbox: sent as the message itself, no attachment
};

static void msg(const std::string& m) {
    std::lock_guard<std::mutex> lk(s_mtx);
    s_msg = m;
}

static std::string b64(const std::string& in) {
    size_t olen = 0;
    std::vector<unsigned char> out(4 * ((in.size() + 2) / 3) + 1);
    mbedtls_base64_encode(out.data(), out.size(), &olen, (const unsigned char*)in.data(), in.size());
    return std::string((const char*)out.data(), olen);
}

static std::string safeName(const std::string& t) {
    std::string o;
    for (char c : t) o += (isalnum((unsigned char)c) || c == '.' || c == '_') ? c : '_';
    while (!o.empty() && o.front() == '_') o.erase(0, 1);
    while (!o.empty() && o.back() == '_') o.pop_back();
    return o;
}

class Smtp {
public:
    ~Smtp() { if (tls_) esp_tls_conn_destroy(tls_); }
    std::string err;            // "" or what went wrong (with the server's answer)
    std::string lastCode;       // the server's last reply code, for the console log

    bool open(const std::string& host, int port) {
        // First with ESP-IDF's certificate bundle; when that cannot check the server's certificate, again with the
        // Google roots (smtp.gmail.com, 2026-12-14: its chain ends in a root the bundle does not hold).
        for (int pass = 0; pass < 2; pass++) {
            esp_tls_cfg_t c = {};
            if (pass == 0) c.crt_bundle_attach = esp_crt_bundle_attach;
            else { c.cacert_buf = (const unsigned char*)kGoogleRoots; c.cacert_bytes = sizeof kGoogleRoots; }
            c.timeout_ms = 20000;
            tls_ = esp_tls_init();
            if (!tls_) { err = "not enough memory for the secure connection"; return false; }
            if (esp_tls_conn_new_sync(host.c_str(), host.size(), port, &c, tls_) == 1) return true;
            esp_tls_error_handle_t eh = nullptr;
            bool handshake = esp_tls_get_error_handle(tls_, &eh) == ESP_OK && eh &&
                             eh->last_error == ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED;
            esp_tls_conn_destroy(tls_);
            tls_ = nullptr;
            if (!handshake) {
                err = "could not connect to " + host + ":" + std::to_string(port) + " (internet? server name and port?)";
                return false;
            }
            ESP_LOGI(TAG, "secure connection refused with the certificate bundle%s", pass == 0 ? ", trying the Google roots" : "");
        }
        err = "connected to " + host + ", but its certificate could not be checked (or it does not speak SSL/TLS on this port)";
        return false;
    }
    bool write(const char* p, size_t n) {
        while (n > 0) {
            ssize_t w = esp_tls_conn_write(tls_, p, n);
            if (w == ESP_TLS_ERR_SSL_WANT_READ || w == ESP_TLS_ERR_SSL_WANT_WRITE) continue;
            if (w <= 0) { err = "the connection was closed while sending"; return false; }
            p += w;
            n -= (size_t)w;
        }
        return true;
    }
    bool write(const std::string& s) { return write(s.data(), s.size()); }
    // Reads one reply (all its lines); true when its code starts with want.
    bool reply(char want, const char* step) {
        std::string line, all;
        for (;;) {
            char ch;
            ssize_t r = esp_tls_conn_read(tls_, &ch, 1);
            if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) continue;
            if (r <= 0) { err = std::string("no answer from the mail server (") + step + ")"; return false; }
            if (ch == '\r') continue;
            if (ch != '\n') { if (line.size() < 300) line += ch; continue; }
            all = line;
            if (line.size() < 4 || line[3] != '-') break;                    // "250-..." lines continue
            line.clear();
        }
        lastCode = all.substr(0, 3);
        if (all.empty() || all[0] != want) {
            err = std::string("the mail server refused ") + step + ": " + all;
            return false;
        }
        return true;
    }
    bool cmd(const std::string& c, char want, const char* step) { return write(c + "\r\n") && reply(want, step); }
private:
    esp_tls_t* tls_ = nullptr;
};

static std::vector<std::string> addresses(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : s + ",") {
        if (c == ',' || c == ';' || c == ' ') { if (!cur.empty()) v.push_back(cur); cur.clear(); }
        else cur += c;
    }
    return v;
}

static std::string send(const Job& j) {
    struct stat st = {};
    if (!j.text.empty()) st.st_size = (off_t)j.text.size();
    else if (stat(j.path.c_str(), &st) != 0) return "the " + j.what + " is empty: nothing to send";
    if (st.st_size > 15 * 1024 * 1024) return "the file is too big to email (" + std::to_string(st.st_size / 1048576) + " MB): download it instead";
    auto to = addresses(j.to);
    if (to.empty()) return "no address to send to (Settings, Log, Email)";

    msg("Email: waiting for a receive slot ...");
    web_wait_rx(*s_app);                              // the secure connection's memory is not taken while transmitting
    msg("Email: connecting to " + j.host + " ...");
    Smtp m;
    if (!m.open(j.host, j.port)) return m.err;
    if (!m.reply('2', "the connection")) return m.err;
    if (!m.cmd("EHLO rigdeck", '2', "the greeting")) return m.err;
    if (!m.cmd("AUTH LOGIN", '3', "the login")) return m.err;
    if (!m.cmd(b64(j.user), '3', "the login name")) return m.err;
    if (!m.cmd(b64(j.pass), '2', "the login (name or password)")) return m.err;
    if (!m.cmd("MAIL FROM:<" + j.user + ">", '2', "the sender")) return m.err;
    for (auto& a : to) if (!m.cmd("RCPT TO:<" + a + ">", '2', "an address")) return m.err;
    if (!m.cmd("DATA", '3', "the message")) return m.err;

    time_t now = time(nullptr);
    struct tm t;
    gmtime_r(&now, &t);
    char date[48], stamp[24];
    strftime(date, sizeof date, "%a, %d %b %Y %H:%M:%S +0000", &t);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M", &t);
    std::string call = safeName(j.call), rig = safeName(j.rig);
    std::string file = (rig.empty() ? "" : rig + "-") + (call.empty() ? "RigDeck" : call) + "-" + stamp + "-" + (j.what == "log archive" ? "archive" : j.what == "unsent contacts" ? "unsent" : "current") + ".adi";
    std::string subject = "RigDeck " + (call.empty() ? std::string("log") : j.call) + ": " + j.what + " " + stamp + " UTC";
    std::string toHdr;
    for (auto& a : to) toHdr += (toHdr.empty() ? "" : ", ") + a;
    if (!j.text.empty()) {                            // the APRS mailbox: plain text
        subject = "RigDeck " + (call.empty() ? std::string("APRS") : j.call) + ": " + j.what + " " + stamp + " UTC";
        std::string h = "From: RigDeck <" + j.user + ">\r\nTo: " + toHdr + "\r\nSubject: " + subject + "\r\nDate: " + date +
                        "\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n";
        std::string body;                             // SMTP: a line starting with "." gets one more
        size_t i = 0;
        while (i < j.text.size()) {
            size_t e = j.text.find('\n', i);
            std::string ln = j.text.substr(i, e == std::string::npos ? std::string::npos : e + 1 - i);
            if (!ln.empty() && ln[0] == '.') body += '.';
            body += ln;
            i = e == std::string::npos ? j.text.size() : e + 1;
        }
        body += "\r\n-- \r\nRigDeck " + std::string(esp_app_get_description()->version) + (rig.empty() ? "" : ", " + j.rig) + "\r\n";
        msg("Email: sending the " + j.what + " ...");
        if (!m.write(h + body + ".\r\n")) return m.err;
        if (!m.reply('2', "the message")) return m.err;
        m.cmd("QUIT", '2', "quit");
        return "";
    }
    const char* bnd = "RigDeck-part-boundary-7d3f";
    // The current log from a park activation with several parks (two-fer): one ADIF file per park, each with that
    // park alone as MY_SIG_INFO, named CALL@PARK-YYYYMMDD.adi as POTA's upload wants (Wayne, 2026-12-27). One park:
    // the log as it is, under that name.
    std::vector<parks::ParkFile> parts;
    if (j.what == "current log") {
        std::string all;
        if (FILE* lf = fopen(j.path.c_str(), "rb")) {
            all.resize((size_t)st.st_size);
            all.resize(fread(&all[0], 1, all.size(), lf));
            fclose(lf);
        }
        parts = parks::splitLog(all, j.call, file);
        if (parts.size() == 1) { file = parts[0].name; parts.clear(); }
    }
    if (!parts.empty()) {
        std::string h = "From: RigDeck <" + j.user + ">\r\nTo: " + toHdr + "\r\nSubject: " + subject + "\r\nDate: " + date +
                        "\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"" + bnd + "\"\r\n\r\n" +
                        "--" + bnd + "\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" +
                        "The " + j.what + " from RigDeck " + (rig.empty() ? "" : j.rig + " ") + "(" + esp_app_get_description()->version +
                        "), station " + j.call + ", is attached as " + std::to_string(parts.size()) + " ADIF files, one per park:\r\n";
        for (const auto& pf : parts) h += "  " + pf.name + ": " + std::to_string(pf.n) + " contact(s)\r\n";
        if (!m.write(h + "\r\n")) return m.err;
        msg("Email: sending " + std::to_string(parts.size()) + " files ...");
        for (const auto& pf : parts) {
            std::string ph = std::string("--") + bnd + "\r\nContent-Type: application/octet-stream; name=\"" + pf.name + "\"\r\n" +
                             "Content-Transfer-Encoding: base64\r\nContent-Disposition: attachment; filename=\"" + pf.name + "\"\r\n\r\n";
            std::string enc;
            for (size_t i = 0; i < pf.text.size(); i += 57) {
                unsigned char o76[80];
                size_t w = 0, len = pf.text.size() - i < 57 ? pf.text.size() - i : 57;
                mbedtls_base64_encode(o76, sizeof o76, &w, (const unsigned char*)pf.text.data() + i, len);
                enc.append((const char*)o76, w);
                enc += "\r\n";
            }
            if (!m.write(ph + enc)) return m.err;
        }
        if (!m.write(std::string("--") + bnd + "--\r\n.\r\n")) return m.err;
        if (!m.reply('2', "the message")) return m.err;
        m.cmd("QUIT", '2', "quit");
        return "";
    }
    std::string h = "From: RigDeck <" + j.user + ">\r\nTo: " + toHdr + "\r\nSubject: " + subject + "\r\nDate: " + date +
                    "\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=\"" + bnd + "\"\r\n\r\n" +
                    "--" + bnd + "\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" +
                    "The " + j.what + " from RigDeck " + (rig.empty() ? "" : j.rig + " ") + "(" + esp_app_get_description()->version +
                    "), station " + j.call + ", is attached as an ADIF file.\r\n\r\n" +
                    "--" + bnd + "\r\nContent-Type: application/octet-stream; name=\"" + file + "\"\r\n" +
                    "Content-Transfer-Encoding: base64\r\nContent-Disposition: attachment; filename=\"" + file + "\"\r\n\r\n";
    if (!m.write(h)) return m.err;

    FILE* f = fopen(j.path.c_str(), "rb");
    if (!f) return "could not open the " + j.what;
    msg("Email: sending " + std::to_string((st.st_size + 1023) / 1024) + " kB ...");
    static unsigned char in[57 * 32];                 // 57 bytes = one 76-character base64 line
    static unsigned char out[78 * 32 + 4];
    size_t n;
    bool ok = true;
    while (ok && (n = fread(in, 1, sizeof in, f)) > 0) {
        size_t o = 0;
        for (size_t i = 0; i < n; i += 57) {
            size_t len = n - i < 57 ? n - i : 57, w = 0;
            mbedtls_base64_encode(out + o, sizeof out - o, &w, in + i, len);
            o += w;
            out[o++] = '\r';
            out[o++] = '\n';
        }
        ok = m.write((const char*)out, o);
    }
    fclose(f);
    if (!ok) return m.err;
    if (!m.write(std::string("--") + bnd + "--\r\n.\r\n")) return m.err;
    if (!m.reply('2', "the message")) return m.err;
    m.cmd("QUIT", '2', "quit");
    return "";
}

// The reason for the console log: server replies can quote an address, and addresses stay out of the log, so
// every word with an @ in it becomes "(address)".
static std::string withoutAddresses(const std::string& s) {
    std::string out, word;
    auto flush = [&]() { out += word.find('@') != std::string::npos ? "(address)" : word; word.clear(); };
    for (char c : s) {
        if (c == ' ' || c == '<' || c == '>' || c == '"' || c == '(' || c == ')' || c == ',' || c == ';' || c == ':') { flush(); out += c; }
        else word += c;
    }
    flush();
    return out;
}

static Job* s_job = nullptr;

static void task(void*) {
    // The secure connection to the mail server needs internal DMA-capable RAM, and Share's secure page uses it too:
    // on the mobile unit it went to 0 kB while both ran (2026-12-25). Wait up to 20 s for 14 kB.
    auto dmaFree = [] { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA); };
    if (dmaFree() < 14 * 1024) {
        ESP_LOGW(TAG, "waiting for memory: internal DMA-capable %u kB free", (unsigned)(dmaFree() / 1024));
        msg("Email: waiting for memory ...");
        for (int i = 0; i < 40 && dmaFree() < 14 * 1024; i++) vTaskDelay(pdMS_TO_TICKS(500));
    }
    std::string e = send(*s_job);
    size_t nTo = addresses(s_job->to).size();
    if (e.empty()) {
        msg("Email: " + s_job->what + " sent to " + s_job->to);
        if (s_app->logFn) s_app->logFn(("email: " + s_job->what + " sent to " + std::to_string(nTo) + " address(es)").c_str());
    } else {
        msg("Email not sent: " + e);
        ESP_LOGW(TAG, "%s not sent: %s", s_job->what.c_str(), withoutAddresses(e).c_str());
    }
    delete s_job;
    s_job = nullptr;
    s_busy = false;
    vTaskDelete(nullptr);
}

// f: cur / all (the log, ADIF attached), unsent (the current log's contacts the logger has not had yet: Wayne,
// 2026-12-30, after a trip whose contacts never reached it), aprsin / aprsout / aprs (the APRS mailbox as text). The web page and the
// touch screen; mailer_status says how it is going.
void mailer_start(const std::string& f) {
    if (!s_app) return;
    const Settings& c = s_app->cfg;
    bool aprs = f.compare(0, 4, "aprs") == 0;
    std::string box = f == "aprsin" ? "in" : f == "aprsout" ? "out" : "";
    std::string text = aprs ? s_app->aprsMailText(box) : "";
    if (c.mailUser.empty() || c.mailPass.empty() || c.mailTo.empty() || c.mailHost.empty())
        msg("Email: fill in the email settings first (Settings, Log: mail server, login, password, send to)");
    else if (s_app->staStatus().state != "connected")
        msg("Email: RigDeck needs a home network with internet for this (Settings, Wi-Fi)");
    else if (aprs && text.empty()) msg("Email: no messages in the box");
    else if (s_busy.exchange(true)) msg("Email: one is being sent already");
    else {
        std::string path;
        if (f == "unsent") {
            int n = 0;
            path = s_app->unsentFile(&n);
            if (path.empty() || n == 0) {
                msg(path.empty() ? "Email: could not write the unsent contacts to the card" : "Email: nothing unsent, the logger has every contact");
                s_busy = false;
                return;
            }
        } else if (!aprs) path = s_app->logFile(f == "all");
        s_job = new Job{c.mailHost, c.mailUser, c.mailPass, c.mailTo, c.call, c.rigName, path,
                        aprs ? (box == "in" ? "APRS inbox" : box == "out" ? "APRS outbox" : "APRS messages")
                             : f == "all" ? "log archive" : f == "unsent" ? "unsent contacts" : "current log",
                        c.mailPort, text};
        msg("Email: starting ...");
        if (xTaskCreate(task, "mail", 10240, nullptr, 3, nullptr) != pdPASS) {
            delete s_job;
            s_job = nullptr;
            s_busy = false;
            msg("Email: not enough memory to start");
        }
    }
}
std::string mailer_status(bool* busy) {
    if (busy) *busy = s_busy;
    std::lock_guard<std::mutex> lk(s_mtx);
    return s_msg;
}

static std::string qarg(const std::string& q, const char* k) {
    char v[16] = "";
    httpd_query_key_value(q.c_str(), k, v, sizeof v);
    return v;
}

static esp_err_t hMail(httpd_req_t* req) {
    char body[64] = "";
    int n = req->content_len < sizeof body - 1 ? httpd_req_recv(req, body, req->content_len) : 0;
    body[n > 0 ? n : 0] = 0;
    std::string q = body, a = qarg(q, "a"), r;
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    auto jstr = [](const std::string& s) {
        std::string o = "\"";
        for (unsigned char c : s) { if (c == '"' || c == '\\') o += '\\'; if (c >= 32) o += (char)c; }
        return o + "\"";
    };
    if (a == "send") mailer_start(qarg(q, "f"));
    std::string m;
    { std::lock_guard<std::mutex> lk(s_mtx); m = s_msg; }
    r = std::string("{\"busy\":") + (s_busy ? "true" : "false") + ",\"msg\":" + jstr(m) + "}";
    return httpd_resp_send(req, r.data(), r.size());
}

void mailer_register(httpd_handle_t srv, App& app) {
#if CONFIG_IC7100_DISPLAY
    ui_mail_fn = mailer_start;
    ui_mail_status_fn = mailer_status;
#endif
    s_app = &app;
    static const httpd_uri_t u = {"/api/mail", HTTP_POST, hMail, nullptr};
    httpd_register_uri_handler(srv, &u);
}
