#include <cmath>
// Yaesu FTX-1 and QRP Labs QMX control, CW macros, and manual log entries, against simulated radios.
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <string>
#include <vector>
#include "app.h"
#include "clock.h"

static int fails = 0, checks = 0;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static int64_t simMs = 0;
static int64_t mono() { return simMs; }

// A radio that answers the way the manuals describe.
struct FakeText {
    Radio* r = nullptr;
    bool yaesu = true, kenwood = false;
    int ecProduct = -1;                     // Elecraft: -1 = K2 (no OM), else the OM product number (2 = KX2)
    std::string kid;                        // Kenwood ID answer to use instead (e.g. "ID021", a TS-590S)
    std::string dt = "0";
    std::string yid = "ID0800";
    int ftxForce = -1;                      // FTX-1 answers (4-digit PC, FB, MD1) whatever the ID: 1; -1 = only for ID0800
    bool ftx() const { return ftxForce >= 0 ? ftxForce == 1 : yid == "ID0800"; }
    uint64_t freq = 14074000;
    char mode = '2';
    bool tx = false, bk = false;
    int head = 1, watts = 10, ag = 128, ks = 20, nl = 0, vfo = 0;
    bool hasClock = false;                  // answers DT0 / DT1 (local time) and EX050101 (time zone), as the FTX-1
    int64_t clockUtc0 = 0;                  // radio's UTC at simMs 0
    int tzMin = 0;
    int tzMenu = 9999;                      // what EX050101 says when not the clock's real offset (9999: tzMin)
    bool tzAns = true;
    bool clockStopped = false, menuRefused = false;
    bool minuteOnly = false;                          // DT1 gives hh:mm:00 (FTX-1 MAIN V01-10, 2026-12-06)
    std::string posBase = "0501";                     // the radio's MY POSITION numbering: "0501" 08..10, "0502" 01..03   // as Wayne's FTX-1 on 2026-12-05: DT1 stuck, "?" to EX0501xx
    std::string myPos = "0", lat = "N 39-46-00", lon = "W 086-09-00";   // MY POSITION / LATITUDE / LONGITUDE, as MAIN V01-10 answers
    std::string line, km, keyed;
    uint64_t subFreq = 144390000;                      // FTX-1 SUB side (FB, MD1), and which side transmits (FT0/FT1)
    char subMode = 'A';                               // DATA-FM
    int ftSide = 0;
    struct TxEv { int64_t ms; int side; };
    std::vector<TxEv> txEv;                           // every TX1: when, on which side
    std::vector<std::string> log;
    void say(const std::string& s) { std::string t = s + ";"; r->onRx((const uint8_t*)t.data(), t.size()); }
    void rx(const uint8_t* d, size_t n) {
        for (size_t i = 0; i < n; i++) {
            if (d[i] != ';') { line += (char)d[i]; continue; }
            std::string c; c.swap(line);
            log.push_back(c);
            if (kenwood) kenwoodCmd(c); else if (yaesu) yaesuCmd(c); else qmxCmd(c);
        }
    }
    void yaesuCmd(const std::string& c) {
        char b[48];
        if (c == "ID") { if (!yid.empty()) say(yid); }
        else if (c == "PC" && !ftx()) { snprintf(b, sizeof b, "PC%03d", watts); say(b); }
        else if (c.compare(0, 2, "PC") == 0 && c.size() == 5 && !ftx()) watts = atoi(c.c_str() + 2);
        else if (c == "FA") { snprintf(b, sizeof b, "FA%09llu", (unsigned long long)freq); say(b); }
        else if (c.compare(0, 2, "FA") == 0) { if (c.size() != 11) say("?"); else freq = strtoull(c.c_str() + 2, nullptr, 10); }
        else if (c == "MD0") say(std::string("MD0") + mode);
        else if (c.compare(0, 3, "MD0") == 0 && c.size() == 4) mode = c[3];
        else if (c == "TX") say(tx ? "TX1" : "TX0");
        else if (c == "TX1") { tx = true; txEv.push_back({simMs, ftSide}); }
        else if (c == "TX0") tx = false;
        else if (c == "FT0" || c == "FT1") ftSide = c[2] - '0';
        else if (c == "FB" && ftx()) { snprintf(b, sizeof b, "FB%09llu", (unsigned long long)subFreq); say(b); }
        else if (c == "MD1" && ftx()) say(std::string("MD1") + subMode);
        else if (c == "SM0") say("SM0120");
        else if (c == "RM5") say("RM5150000");
        else if (c == "RM6") say("RM6010000");
        else if (c == "RM4") say("RM4040000");
        else if (c == "PC") { snprintf(b, sizeof b, "PC%d%03d", head, watts); say(b); }
        else if (c.compare(0, 2, "PC") == 0 && c.size() == 6) watts = atoi(c.c_str() + 3);
        else if (c == "AG0") { snprintf(b, sizeof b, "AG0%03d", ag); say(b); }
        else if (c.compare(0, 3, "AG0") == 0) ag = atoi(c.c_str() + 3);
        else if (c == "KS") { snprintf(b, sizeof b, "KS%03d", ks); say(b); }
        else if (c.compare(0, 2, "KS") == 0) ks = atoi(c.c_str() + 2);
        else if (c == "BI") say(bk ? "BI1" : "BI0");
        else if (c == "BI1") bk = true;
        else if (c == "NL0") { snprintf(b, sizeof b, "NL0%03d", nl); say(b); }
        else if (c.compare(0, 3, "NL0") == 0) nl = atoi(c.c_str() + 3);
        else if (c.compare(0, 3, "KM1") == 0) km = c.substr(3);
        else if (c == "KY01") keyed += km;
        else if (c == "KY00") keyed += "<STOP>";
        else if (c == "SV") vfo ^= 1;
        else if (hasClock && (c == "DT0" || c == "DT1")) {
            int64_t loc = clockUtc0 + (clockStopped ? 0 : simMs) + (int64_t)tzMin * 60000;
            time_t t = (time_t)(loc / 1000); struct tm tm; gmtime_r(&t, &tm);
            if (c == "DT0") snprintf(b, sizeof b, "DT0%04d%02d%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
            else snprintf(b, sizeof b, "DT1%02d%02d%02d", tm.tm_hour, tm.tm_min, minuteOnly ? 0 : tm.tm_sec);
            say(b);
        }
        else if (menuRefused && c.compare(0, 6, "EX0501") == 0) say("?");
        else if (yid == "ID0800" && c.size() == 8 && c.compare(0, 7, "EX05010") == 0 && c[7] >= '2' && c[7] <= '7') say(c + "0");
        else if (hasClock && tzAns && c == "EX050101") { snprintf(b, sizeof b, "EX050101%+04d", (tzMenu == 9999 ? tzMin : tzMenu) / 6); say(b); }
        else if (yid == "ID0800" && c.size() == 8 && c.compare(0, 6, "EX" + posBase) == 0) {
            int k = atoi(c.c_str() + 6) - (posBase == "0501" ? 8 : 1);
            if (k == 0) say(c + myPos); else if (k == 1) say(c + lat); else if (k == 2) say(c + lon); else say("?");
        }
        else say("?");
    }
    void kenwoodCmd(const std::string& c) {             // TS-2000 (no TQ, no MD6, TX; / RX;)
        char b[64];
        if (c == "ID") say(kid.size() ? kid : ecProduct == -2 ? "ID019" : "ID017");
        else if (c == "OM") { if (ecProduct < 0) say("?"); else { snprintf(b, sizeof b, "OM AP----------%02d", ecProduct); say(b); } }
        else if (c.compare(0, 2, "DT") == 0 && c.size() == 3) dt = c.substr(2);
        else if (c == "PC") { snprintf(b, sizeof b, "PC%03d", watts); say(b); }
        else if (c.compare(0, 2, "PC") == 0 && c.size() == 5) watts = atoi(c.c_str() + 2);
        else if (c == "IF") {
            snprintf(b, sizeof b, "IF%011llu     +000000000%d%c%d00000 ", (unsigned long long)freq, tx ? 1 : 0, mode, vfo);
            say(b);
        }
        else if (c.compare(0, 2, "FA") == 0 && c.size() > 2) freq = strtoull(c.c_str() + 2, nullptr, 10);
        else if (c == "MD") say(std::string("MD") + mode);
        else if (c.compare(0, 2, "MD") == 0) mode = c[2];
        else if (c == "TX") tx = true;
        else if (c == "TX1" && kid.size()) tx = true;   // TS-590-style "data send"
        else if (c == "RX") tx = false;
        else if (c == "KS") { snprintf(b, sizeof b, "KS%03d", ks); say(b); }
        else if (c.compare(0, 2, "KS") == 0) ks = atoi(c.c_str() + 2);
        else say("?");
    }
    void qmxCmd(const std::string& c) {
        char b[64];
        if (c == "ID") say("ID020");
        else if (c == "IF") {
            snprintf(b, sizeof b, "IF%011llu     +000000000%d%c%d00000 ", (unsigned long long)freq, tx ? 1 : 0, mode, vfo);
            say(b);
        }
        else if (c.compare(0, 2, "FA") == 0 && c.size() > 2) freq = strtoull(c.c_str() + 2, nullptr, 10);
        else if (c == "MD") say(std::string("MD") + mode);
        else if (c.compare(0, 2, "MD") == 0) mode = c[2];
        else if (c == "TQ1") tx = true;
        else if (c == "TQ0") tx = false;
        else if (c == "SM") say("SM054");
        else if (c == "KS") { snprintf(b, sizeof b, "KS%d", ks); say(b); }
        else if (c.compare(0, 2, "KS") == 0) ks = atoi(c.c_str() + 2);
        else if (c == "PC") say("PC45");
        else if (c == "SW") say("SW121");
        else if (c.compare(0, 3, "KY ") == 0) { keyed += c.substr(3); say("KY0"); }
        else if (c == "Q90") {}
        else if (c == "FR") say(vfo ? "FR1" : "FR0");
        else if (c == "FR0" || c == "FR1") vfo = c[2] - '0';
        else if (c == "FT0" || c == "FT1") {}
        else say("?");
    }
};

// An IC-7100 (CI-V 0x88) that, like the real one (2026-12-12), loads a band's last mode a moment after a
// frequency on another band: a mode command sent right after the frequency is then overwritten.
struct FakeIcom {
    Radio* r = nullptr;
    CivParser parser;
    uint64_t freq = 7074000;
    int mode = 1, data = 1, filter = 1;
    int64_t stackAt = 0; int stackMode = 1, stackData = 0;   // band-stack load due at stackAt
    std::vector<std::pair<int, int>> bandStack = {{1, 0}, {1, 1}};   // [0] HF: USB, no DATA; [1] 2 m: USB-D
    void reply(uint8_t cmd, std::vector<uint8_t> d) { auto f = civBuild(Radio::CTRL, 0x88, cmd, d); r->onRx(f.data(), f.size()); }
    void tick(int64_t now) { if (stackAt && now >= stackAt) { mode = stackMode; data = stackData; stackAt = 0; } }
    void rx(const uint8_t* d, size_t n, int64_t now) {
        r->onRx(d, n);
        for (size_t i = 0; i < n; i++) {
            CivFrame f;
            if (!parser.feed(d[i], f) || f.to != 0x88) continue;
            if (f.cmd == 0x03) { uint8_t b[5]; civFreqToBcd(freq, b); reply(0x03, std::vector<uint8_t>(b, b + 5)); }
            else if (f.cmd == 0x05 && f.data.size() == 5) {
                uint64_t nf = civBcdToFreq(f.data.data(), 5);
                bool band = (nf > 100000000) != (freq > 100000000);
                freq = nf;
                if (band) { auto bs = bandStack[nf > 100000000]; stackMode = bs.first; stackData = bs.second; stackAt = now + 300; }
                reply(0xFB, {});
            }
            else if (f.cmd == 0x04) reply(0x04, {(uint8_t)mode, (uint8_t)filter});
            else if (f.cmd == 0x06 && f.data.size() >= 1) { mode = f.data[0]; data = 0; reply(0xFB, {}); }
            else if (f.cmd == 0x1A && f.data.size() == 1) reply(0x1A, {0x06, (uint8_t)data, 0x01});
            else if (f.cmd == 0x1A && f.data.size() == 3) { data = f.data[1]; reply(0xFB, {}); }
            else if (f.cmd == 0x1C && f.data.size() == 1) reply(0x1C, {0x00, 0x00});
            else reply(0xFB, {});
        }
    }
};

static void run(Radio& r, int ms) { for (int i = 0; i < ms; i += 10) { simMs += 10; r.poll(); } }
static bool sent(const FakeText& f, const std::string& c) { for (auto& l : f.log) if (l == c) return true; return false; }
static void cleanDir(const char* d) {                  // remove every file in a test directory
    if (DIR* dp = opendir(d)) {
        std::vector<std::string> names;
        while (struct dirent* e = readdir(dp)) if (e->d_name[0] != '.') names.push_back(e->d_name);
        closedir(dp);
        for (auto& n : names) remove((std::string(d) + "/" + n).c_str());
    }
}
static std::string slurpP(const std::string& p) { std::string s; FILE* f = fopen(p.c_str(), "r"); char b[1024]; while (f && fgets(b, sizeof b, f)) s += b; if (f) fclose(f); return s; }
static int nrec(const std::string& s) { int n = 0; for (size_t p = 0; (p = s.find("<EOR>", p)) != std::string::npos; p++) n++; return n; }
static bool exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }
static std::string trimRight(std::string s) { while (!s.empty() && s.back() == ' ') s.pop_back(); return s; }

int main() {
    clk::init(mono);
    simMs = 1000000;

    {   // ---------------- IC-7100 band change: mode/DATA read back and sent again until the radio has them
        const char* dir = "test/out/cat";
        mkdir("test/out", 0755); mkdir(dir, 0755); cleanDir(dir);
        App app; FakeIcom f; f.r = &app.radio;
        app.radio.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n, simMs); return true; };
        app.begin(dir);
        app.radio.setProto(RP_CIV);
        app.usbSerial = true; app.usbAudio = true;
        auto ticks = [&](int ms) { for (int i = 0; i < ms / 10; i++) { simMs += 10; f.tick(simMs); app.tick(); } };
        ticks(3000);
        CHECK(app.radio.connected());
        app.command("mode", {{"m", "APRS"}}); ticks(12000);
        CHECK(f.freq == 144390000 && f.mode == 5 && f.data == 1);          // FM-D, though the 2 m band stack said USB-D
        app.command("mode", {{"m", "FT8"}}); ticks(12000);
        CHECK(f.freq < 30000000 && f.mode == 1 && f.data == 1);            // USB-D, though the HF band stack said USB
        app.command("mode", {{"m", "FT4"}}); ticks(12000);                // same band: taken at once
        CHECK(f.mode == 1 && f.data == 1);
        printf("    IC-7100 band change: FM-D / USB-D held against the band stack\n");
    }

    {   // ---------------- Icom "my position" (23 00): IC-705 answer with a fix at 37 52.313 N, 112 32.560 E
        const uint8_t pos[27] = {0x37, 0x52, 0x31, 0x30, 0x01, 0x01, 0x12, 0x32, 0x56, 0x00, 0x01, 0x00, 0x78, 0x70, 0x00,
                                 0x01, 0x50, 0x00, 0x00, 0x09, 0x20, 0x26, 0x11, 0x25, 0x18, 0x30, 0x00};
        double la = 0, lo = 0;
        CHECK(civParseGpsPos(pos, sizeof pos, la, lo));
        CHECK(fabs(la - (37 + 52.313 / 60)) < 1e-6 && fabs(lo - (112 + 32.560 / 60)) < 1e-6);
        uint8_t sw[27];
        memcpy(sw, pos, 27);
        sw[4] = 0x00; sw[10] = 0x00;                                   // south, west
        CHECK(civParseGpsPos(sw, 27, la, lo) && la < -37.8 && lo < -112.5);
        uint8_t ff[27];
        memset(ff, 0xFF, 27);
        CHECK(!civParseGpsPos(ff, 27, la, lo));                        // no fix
        uint8_t bad[27];
        memcpy(bad, pos, 27);
        bad[1] = 0x7A;
        CHECK(!civParseGpsPos(bad, 27, la, lo));                       // not BCD
        Radio r;
        std::vector<std::vector<uint8_t>> sent;
        r.write = [&sent](const uint8_t* d, size_t n) { sent.emplace_back(d, d + n); return true; };
        r.setProto(RP_CIV);
        r.addr = 0xA4;
        std::vector<uint8_t> echo = civBuild(Radio::CTRL, 0xA4, 0x03, {0x00, 0x40, 0x07, 0x14, 0x00});  // the radio answers polls
        r.onRx(echo.data(), echo.size());
        for (int i = 0; i < 40; i++) { simMs += 50; r.poll(); }
        bool asked = false;
        for (auto& f : sent) if (f.size() >= 7 && f[4] == 0x23 && f[5] == 0x00) asked = true;
        CHECK(asked);
        std::vector<uint8_t> ans = civBuild(Radio::CTRL, 0xA4, 0x23, std::vector<uint8_t>{0x00});
        ans.insert(ans.end() - 1, pos, pos + 27);
        r.onRx(ans.data(), ans.size());
        int64_t m = 0;
        CHECK(r.gpsPos(la, lo, m) && fabs(la - 37.8718833) < 1e-5 && r.gpsState == 1);
    }

    {   // ---------------- Xiegu X6200 (CI-V A4h on a WCH CH342): named apart from the IC-705, polled gently
        int n705 = 0, n62 = 0, freq62 = 0, extra62 = 0;
        for (int x = 0; x < 2; x++) {
            Radio r;
            std::vector<std::vector<uint8_t>> sent;
            r.write = [&sent](const uint8_t* d, size_t n) { sent.emplace_back(d, d + n); return true; };
            r.setProto(RP_CIV);
            r.addr = 0xA4;
            r.usbPort = x ? 0x1A8655D2u : 0x0C260036u;
            CHECK(std::string(r.modelName()) == (x ? "X6200" : "IC-705"));
            for (int i = 0; i < 1000; i++) { simMs += 10; r.poll(); }          // 10 s receiving
            (x ? n62 : n705) = (int)sent.size();
            if (x) for (auto& f : sent) {
                if (f.size() >= 6 && f[4] == 0x03) freq62++;
                if (f.size() >= 6 && ((f[4] == 0x16 && f[5] == 0x47) || (f[4] == 0x15 && f[5] == 0x15))) extra62++;
            }
        }
        CHECK(n705 >= 45 && n62 <= 24 && n62 >= 16);
        CHECK(freq62 >= 4 && extra62 == 0);
        printf("    CI-V polls in 10 s receiving: IC-705 %d, X6200 %d (frequency %d)\n", n705, n62, freq62);
    }

    {   // ---------------- CI-V filter width, CW pitch, RIT (web radio panel)
        CHECK(civWidthHz(0, 3) == 50 && civWidthHz(9, 3) == 500 && civWidthHz(10, 3) == 600 && civWidthHz(40, 3) == 3600 && civWidthHz(0, 2) == 200);
        CHECK(civWidthIdx(500, 3) == 9 && civWidthIdx(250, 3) == 4 && civWidthIdx(2400, 1) == 28 && civWidthIdx(9000, 1) == 40 && civWidthIdx(20, 3) == 0);
        Radio r;
        std::vector<std::vector<uint8_t>> sent;
        r.write = [&sent](const uint8_t* d, size_t n) { sent.emplace_back(d, d + n); return true; };
        r.setProto(RP_CIV);
        r.addr = 0xA4;
        auto from = [&r](uint8_t cmd, std::vector<uint8_t> d) { auto f = civBuild(Radio::CTRL, 0xA4, cmd, d); r.onRx(f.data(), f.size()); };
        from(0x04, {0x03, 0x01});                                        // CW, FIL1
        r.setWidth(500);
        for (int i = 0; i < 10; i++) { simMs += 50; r.poll(); }
        bool w = false;
        for (auto& f : sent) if (f.size() == 8 && f[4] == 0x1A && f[5] == 0x03 && f[6] == 0x09) w = true;
        CHECK(w);
        from(0x1A, {0x03, 0x09});
        CHECK(r.widthHz == 500);
        from(0x1A, {0x03, 0x24});                                        // index 24 = 2000 Hz
        CHECK(r.widthHz == 2000);
        sent.clear();
        r.setPitch(600);
        for (int i = 0; i < 10; i++) { simMs += 50; r.poll(); }
        bool p = false;
        for (auto& f : sent) if (f.size() == 9 && f[4] == 0x14 && f[5] == 0x09 && f[6] == 0x01 && f[7] == 0x28) p = true;   // 128
        CHECK(p);
        from(0x14, {0x09, 0x01, 0x28});
        CHECK(r.pitchHz == 600);
        sent.clear();
        r.setRit(-1234);
        for (int i = 0; i < 10; i++) { simMs += 50; r.poll(); }
        bool rr = false;
        for (auto& f : sent) if (f.size() == 10 && f[4] == 0x21 && f[5] == 0x00 && f[6] == 0x34 && f[7] == 0x12 && f[8] == 0x01) rr = true;
        CHECK(rr);
        from(0x21, {0x00, 0x34, 0x12, 0x01});
        from(0x21, {0x01, 0x01});
        CHECK(r.ritHz == -1234 && r.ritOn == 1);
        r.pttMethod = PTT_RTS;                                          // keyed by RTS, the radio says it is receiving
        r.ptt(true);
        from(0x1C, {0x00, 0x00});
        from(0x1C, {0x00, 0x00});
        CHECK(r.txSaidOff == 2 && r.txSaidOn == 0);
        r.ptt(false);
        from(0x1C, {0x00, 0x00});                                        // not counted while not transmitting
        CHECK(r.txSaidOff == 2);
        r.ptt(true);                                                     // a new transmission starts the count again
        from(0x1C, {0x00, 0x01});
        CHECK(r.txSaidOff == 0 && r.txSaidOn == 1);
        r.ptt(false);
        Radio y;                                                         // not CI-V: refused, counted as ng
        y.setProto(RP_YAESU);
        int ng0 = y.ng;
        y.setWidth(500);
        CHECK(y.ng == ng0 + 1);
    }

    {   // ---------------- Yaesu FTX-1
        Radio r; FakeText f; f.r = &r; f.yaesu = true;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_YAESU);
        CHECK(!r.connected());
        run(r, 3000);
        CHECK(r.connected() && r.freq == 14074000 && r.mode == 1 && r.dataMode == 0);
        CHECK(r.smeter == 120 && !strcmp(r.modelName(), "FTX-1"));
        r.setFreq(7074000); r.setUsbData(); run(r, 1500);
        CHECK(f.freq == 7074000 && sent(f, "FA007074000") && f.mode == 'C');
        CHECK(r.freq == 7074000 && r.mode == 1 && r.dataMode == 1);
        r.ptt(true); run(r, 1500);
        CHECK(f.tx && r.pttState && r.po == 150 && r.swr == 10 && r.alc == 40);
        r.ptt(false); run(r, 1500);
        CHECK(!f.tx && !r.pttState);
        r.setRfPower(50); run(r, 3000);                 // field head: 50 % of 10 W
        CHECK(f.watts == 5 && r.level[0x0A] == 50);
        f.head = 2; f.watts = 100; run(r, 3000);        // on the SPA-1 amplifier
        r.setRfPower(20); run(r, 3000);
        CHECK(sent(f, "PC2020") && f.watts == 20 && !strcmp(r.modelName(), "FTX-1 optima"));
        r.setMode(0x03, 1); run(r, 1000);
        CHECK(f.mode == '3' && r.mode == 3 && r.dataMode == 0);
        r.setMode(0x00, 1); run(r, 600); r.setData(true); run(r, 1000);
        CHECK(f.mode == '8' && r.mode == 0 && r.dataMode == 1);
        // APRS: FM then DATA at once, before the radio answers (2026-12-19: ended in DATA-U, MD0C after MD04)
        r.setUsbData(); run(r, 1000);
        CHECK(f.mode == 'C' && r.mode == 1 && r.dataMode == 1);
        r.setMode(0x05, 1); r.setData(true); run(r, 1000);
        CHECK(f.mode == 'A' && r.mode == 5 && r.dataMode == 1 && sent(f, "MD0A"));
        r.setLevel(0x01, 50); run(r, 1000);
        CHECK(f.ag == 128 && r.level[0x01] == 50);
        r.setFunc(0x22, 1); run(r, 1000);
        CHECK(f.nl == 5 && r.func[0x22] == 1);
        r.setKeySpeed(28); run(r, 1000);
        CHECK(f.ks == 28 && r.keySpeed == 28);
        r.sendCw("cq de w9xyz k"); run(r, 1500);
        CHECK(f.bk && f.keyed == "CQ DE W9XYZ K}");     // break-in was off: turned on first
        r.stopCw(); run(r, 300);
        CHECK(f.keyed.find("<STOP>") != std::string::npos);
        int ng0 = r.ng; r.setMode(0x55, 1); CHECK(r.ng == ng0 + 1);
    }
    {   // ---------------- QMX
        Radio r; FakeText f; f.r = &r; f.yaesu = false; f.mode = '3'; f.freq = 7030000;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_QMX);
        run(r, 3000);
        CHECK(r.connected() && r.freq == 7030000 && r.mode == 3 && r.keySpeed == 20);
        CHECK(r.smeter == 120 && !strcmp(r.modelName(), "QMX"));
        r.setFreq(14074000); r.setUsbData(); run(r, 2000);
        CHECK(f.freq == 14074000 && f.mode == '6' && r.mode == 1 && r.dataMode == 1 && sent(f, "Q90"));
        r.ptt(true); run(r, 2000);
        CHECK(f.tx && r.pttState && r.po > 180 && r.swr > 15 && r.swr < 25);
        r.ptt(false); run(r, 1000);
        CHECK(!f.tx && !r.pttState);
        r.setMode(0x03, 1); run(r, 1000);
        r.sendCw("AC9HP DE W9XYZ UR 5NN 5NN IN EM69 BK"); run(r, 2000);
        CHECK(trimRight(f.keyed) == "AC9HP DE W9XYZ UR 5NN 5NN IN EM69 BK");
        CHECK(sent(f, "KY AC9HP DE W9XYZ UR 5NN 5N"));  // 24 characters per command
        r.vfo(0xB0); run(r, 1500);
        CHECK(f.vfo == 1);
    }
    {   // ---------------- Kenwood TS-2000
        Radio r; FakeText f; f.r = &r; f.kenwood = true; f.ecProduct = -2; f.mode = '2'; f.freq = 7074000;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_KENWOOD);
        r.requestId();
        run(r, 3000);
        CHECK(r.connected() && r.freq == 7074000 && r.mode == 1 && !strcmp(r.modelName(), "TS-2000"));
        r.setFreq(14074000); r.setUsbData(); run(r, 1500);
        CHECK(f.freq == 14074000 && f.mode == '2' && sent(f, "FA14074000") && !sent(f, "MD6") && !sent(f, "Q90"));
        r.ptt(true); run(r, 1000);
        CHECK(f.tx && r.pttState && sent(f, "TX") && !sent(f, "TQ1") && !sent(f, "TX1") && !sent(f, "DA1"));   // plain TX;, no DA
        r.ptt(false); run(r, 1000);
        CHECK(!f.tx && !r.pttState && sent(f, "RX"));
        r.setMode(0x05, 1); run(r, 1000);
        CHECK(f.mode == '4' && r.mode == 5);
        r.setKeySpeed(25); run(r, 1000);
        CHECK(f.ks == 25 && sent(f, "KS025"));
        // PTT on the serial port's RTS line (Digirig) with CAT for the frequency
        std::vector<bool> line;
        r.pttLine = [&line](bool on) { line.push_back(on); };
        r.pttMethod = PTT_RTS;
        r.ptt(true); run(r, 600);
        CHECK(line.size() == 1 && line[0] && !f.tx && r.pttState);
        r.ptt(false); run(r, 600);
        CHECK(line.size() == 2 && !line[1] && !r.pttState);
        // a Kenwood must not pass for a Yaesu
        r.pttMethod = PTT_CAT;
        r.setProto(RP_YAESU); run(r, 4000);
        CHECK(!r.connected());
    }
    {   // ---------------- FX-4CR (TS-590S CAT): TX1; so the radio transmits the USB audio, not the microphone
        for (const char* id : {"ID021", "ID023", "ID999"}) {
            Radio r; FakeText f; f.r = &r; f.kenwood = true; f.kid = id; f.mode = '2'; f.freq = 18100000;
            r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
            r.setProto(RP_KENWOOD);
            r.requestId();
            run(r, 3000);
            r.ptt(true); run(r, 1000);
            CHECK(f.tx && r.pttState && sent(f, "TX1"));
            r.ptt(false); run(r, 1000);
            CHECK(!f.tx && !r.pttState);
        }
    }
    {   // ---------------- Elecraft KX2 (e.g. through a Digirig): ID017 + OM ...02; FT8 in DATA A
        Radio r; FakeText f; f.r = &r; f.kenwood = true; f.ecProduct = 2; f.mode = '2'; f.freq = 14074000; f.watts = 5;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_KENWOOD);
        r.requestId();
        run(r, 3000);
        CHECK(r.connected() && !strcmp(r.modelName(), "KX2"));
        r.setFreq(7074000); r.setUsbData(); run(r, 2000);
        CHECK(f.freq == 7074000 && f.mode == '6' && f.dt == "0" && r.mode == 1 && r.dataMode == 1);
        r.setRfPower(80); run(r, 2000);
        CHECK(f.watts == 8 && r.level[0x0A] == 80);
        r.ptt(true); run(r, 600);
        CHECK(f.tx); r.ptt(false); run(r, 600); CHECK(!f.tx);
        // a K2: no OM, FT8 in USB
        Radio k; FakeText g; g.r = &k; g.kenwood = true; g.ecProduct = -1; g.mode = '1';
        k.write = [&g](const uint8_t* d, size_t n) { g.rx(d, n); return true; };
        k.setProto(RP_KENWOOD);
        k.requestId();
        run(k, 3000);
        k.setUsbData(); run(k, 1500);
        CHECK(!strcmp(k.modelName(), "Elecraft K2") && g.mode == '2' && k.mode == 1);
    }
    {   // ---------------- FTX-1 clock (DT, kept on GPS time by the radio): the second's edge sets our clock
        for (int tz : {0, -300, 330}) {
            for (int64_t base : {1796400000123LL, 1796428799400LL}) {               // midday; 0.6 s before 00:00 UTC
                Radio r; FakeText f; f.r = &r; f.yid = "ID0800"; f.hasClock = true; f.tzMin = tz;
                f.clockUtc0 = base - simMs;
                r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
                r.setProto(RP_YAESU); r.requestId(); run(r, 1500);
                CHECK(r.connected());
                int64_t utc, at;
                CHECK(!r.radioClock(utc, at));                                     // not wanted: not asked
                r.clockWanted = true; run(r, 3000);
                bool got = r.radioClock(utc, at);
                CHECK(got && r.clockState == 1);
                int64_t truth = f.clockUtc0 + at + (int64_t)tz * 60000;            // the radio's clock (taken as UTC; the app
                                                                                   // works out the offset)
                CHECK(got && llabs(utc - truth) < 80);
                if (got && llabs(utc - truth) >= 80) printf("    tz %d base %lld: off by %lld ms\n", tz, (long long)base, (long long)(utc - truth));
                CHECK(!r.radioClock(utc, at));                                     // handed over once
                run(r, 5000); CHECK(!r.radioClock(utc, at));                       // next reading in 10 minutes
            }
        }
        for (int64_t base : {1796561932000LL, 1796561999990LL, 1796428770000LL}) {   // whole minutes only (FTX-1)
            Radio r; FakeText f; f.r = &r; f.yid = "ID0800"; f.hasClock = true; f.minuteOnly = true; f.tzMin = -300;
            f.clockUtc0 = base - simMs;
            r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
            r.setProto(RP_YAESU); r.requestId(); run(r, 1500);
            r.clockWanted = true;
            int64_t utc = 0, at = 0;
            bool got = false;
            for (int i = 0; i < 1400 && !got; i++) { run(r, 100); got = r.radioClock(utc, at); }
            int64_t truth = f.clockUtc0 + at - 300 * 60000;                       // the radio's clock as it reads (local)
            CHECK(got && llabs(utc - truth) < 80 && r.yaesuClockNote().empty());
            if (got && llabs(utc - truth) >= 80) printf("    minutes, base %lld: off by %lld ms\n", (long long)base, (long long)(utc - truth));
            got = false;                                                           // 10 minutes later: the fine window only
            for (int i = 0; i < 7000 && !got; i++) { run(r, 100); got = r.radioClock(utc, at); }
            truth = f.clockUtc0 + at - 300 * 60000;
            CHECK(got && llabs(utc - truth) < 80);
        }
        Radio r; FakeText f; f.r = &r; f.yid = "ID0840";                           // a Yaesu without DT
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_YAESU); r.requestId(); run(r, 1500);
        r.clockWanted = true; run(r, 240000);
        int64_t utc, at;
        CHECK(r.clockState == -1 && !r.radioClock(utc, at));
        f.log.clear(); run(r, 120000);
        CHECK(!sent(f, "DT1") && !sent(f, "EX050101"));                            // stops asking
        // while transmitting: no clock polls
        Radio q; FakeText g; g.r = &q; g.yid = "ID0800"; g.hasClock = true; g.clockUtc0 = 1796400000000LL;
        q.write = [&g](const uint8_t* d, size_t n) { g.rx(d, n); return true; };
        q.setProto(RP_YAESU); q.requestId(); run(q, 1500);
        g.log.clear();
        q.ptt(true); run(q, 300);
        {                                                                          // FT0 (transmit on MAIN) right before TX1
            int ft = -1, tx = -1;
            for (int i = 0; i < (int)g.log.size(); i++) { if (g.log[i] == "FT0" && ft < 0) ft = i; if (g.log[i] == "TX1" && tx < 0) tx = i; }
            CHECK(ft >= 0 && tx == ft + 1);
        }
        {   // 2026-12-12: the real FTX-1 did not get FT0, so its ID answer is not 800; its 4-digit PC answer still
            // marks it as an FTX-1 (here: ID0900 and no ID answer at all)
            for (const char* id : {"ID0900", ""}) {
                Radio u; FakeText h; h.r = &u; h.yid = id; h.ftxForce = 1;
                u.write = [&h](const uint8_t* d, size_t n) { h.rx(d, n); return true; };
                u.setProto(RP_YAESU); u.requestId(); run(u, 3000);
                CHECK(u.isFtx1() && u.pcHead() == 1);
                h.log.clear(); u.ptt(true); run(u, 300);
                int ft = -1, tx = -1;
                for (int i = 0; i < (int)h.log.size(); i++) { if (h.log[i] == "FT0" && ft < 0) ft = i; if (h.log[i] == "TX1" && tx < 0) tx = i; }
                CHECK(ft >= 0 && tx == ft + 1);
                u.ptt(false); run(u, 300);
            }
            Radio v; FakeText x; x.r = &v; x.yid = "ID0761";                     // FTDX10: not an FTX-1, no FT0
            v.write = [&x](const uint8_t* d, size_t n) { x.rx(d, n); return true; };
            v.setProto(RP_YAESU); v.requestId(); run(v, 3000);
            CHECK(!v.isFtx1());
            x.log.clear(); v.ptt(true); run(v, 300);
            CHECK(!sent(x, "FT0"));
            v.ptt(false); run(v, 300);
        }
        g.log.clear();
        q.clockWanted = true; run(q, 3000);
        CHECK(!sent(g, "DT1") && !sent(g, "EX050101"));
        q.ptt(false); run(q, 4000);
        CHECK(q.radioClock(utc, at));
        // FTX-1 position: not read (its LATITUDE / LONGITUDE menu items are the manual position, 0, 0 with a GPS fix)
        double la, lo; int64_t pm;
        run(q, 61000);
        CHECK(!q.gpsPos(la, lo, pm) && !sent(g, "EX050108") && !sent(g, "EX050201") && !sent(g, "EX050102"));
        // a radio without a time zone answer: no clock reading, marked after 3 tries
        Radio z; FakeText k; k.r = &z; k.yid = "ID0800"; k.hasClock = true; k.tzAns = false; k.clockUtc0 = 1796400000000LL;
        z.write = [&k](const uint8_t* x, size_t n) { k.rx(x, n); return true; };
        z.setProto(RP_YAESU); z.requestId(); run(z, 1500);
        z.clockWanted = true; run(z, 300000);
        CHECK(!z.radioClock(utc, at) && z.clockState == -2);
        // a stopped clock (DT1 the same for 2.6 s) and "?" to the menu reads: nothing used, both said why
        Radio w; FakeText m; m.r = &w; m.yid = "ID0800"; m.hasClock = true; m.clockStopped = true; m.menuRefused = true;
        m.clockUtc0 = 1796442737000LL;                                             // 03:52:17 UTC
        w.write = [&m](const uint8_t* x, size_t n) { m.rx(x, n); return true; };
        w.setProto(RP_YAESU); w.requestId(); run(w, 1500);
        w.clockWanted = true; run(w, 5000);
        CHECK(!w.radioClock(utc, at) && w.yaesuClockNote().find("did not tick") != std::string::npos &&
              w.yaesuClockNote().find("03:52:17") != std::string::npos);
        CHECK(w.yaesuMenuRefused().find("EX050101") != std::string::npos && !w.gpsPos(la, lo, pm) && w.clockState >= 0);
        // a clock not set yet (no GPS): DT0 with a date before 2020; the note shows both answers
        Radio c; FakeText cf; cf.r = &c; cf.yid = "ID0800"; cf.hasClock = true; cf.clockUtc0 = 946684800000LL;   // 2000-01-01
        c.write = [&cf](const uint8_t* x, size_t n) { cf.rx(x, n); return true; };
        c.setProto(RP_YAESU); c.requestId(); run(c, 1500);
        c.clockWanted = true; run(c, 5000);
        CHECK(!c.radioClock(utc, at) && c.yaesuClockNote().find("DT0 'DT020000101'") != std::string::npos);
    }
    {   // ---------------- Yaesu FTDX10: FTX-1 commands, PC in plain watts
        Radio r; FakeText f; f.r = &r; f.yid = "ID0761"; f.watts = 50;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_YAESU);
        r.requestId();
        run(r, 3000);
        CHECK(r.connected() && !strcmp(r.modelName(), "FTDX10") && r.level[0x0A] == 50);
        r.setRfPower(25); run(r, 2000);
        CHECK(f.watts == 25 && sent(f, "PC025") && r.level[0x0A] == 25);
    }
    {   // ---------------- no CAT (SignaLink): the band buttons set the dial, VOX keys the radio
        Radio r;
        int writes = 0;
        r.write = [&writes](const uint8_t*, size_t) { writes++; return true; };
        r.setProto(RP_NONE);
        CHECK(r.connected() && !strcmp(r.modelName(), "No CAT"));
        r.setFreq(10136000); r.setUsbData(); r.setRfPower(50); r.ptt(true); run(r, 2000);
        CHECK(r.freq == 10136000 && r.pttState && writes == 0);
        r.ptt(false);
        CHECK(!r.pttState);
    }
    {   // ---------------- no CAT through the app: the band button's dial is remembered
        const char* dir = "test/out/nocat";
        mkdir(dir, 0755);
        cleanDir(dir);
        {
            App app;
            app.begin(dir);
            app.command("set", {{"radioType", "5"}});
            CHECK(app.radio.pttMethod == PTT_VOX);              // no CAT and PTT "CAT": the sound card's VOX
            app.radio.setProto(RP_NONE);
            app.usbSerial = true;
            app.command("band", {{"hz", "7074000"}});
            for (int i = 0; i < 20; i++) { simMs += 10; app.tick(); }
            CHECK(app.radio.freq == 7074000 && app.cfg.dialHz == 7074000);
            CHECK(app.radio.mode == 1 && app.radio.dataMode == 1);   // the band button: USB-D
            app.command("qsy", {{"hz", "7030000"}});
            app.command("rmode", {{"m", "03"}, {"fil", "1"}});
            for (int i = 0; i < 5; i++) { simMs += 10; app.tick(); }
            CHECK(app.radio.freq == 7030000 && app.cfg.dialHz == 7030000 && app.cfg.dialMode == 3 && app.cfg.dialData == 0);
            app.command("set", {{"pttMethod", "1"}});
            CHECK(app.radio.pttMethod == PTT_RTS);
        }
        App app2;
        app2.begin(dir);
        CHECK(app2.cfg.dialHz == 7030000 && app2.cfg.dialMode == 3 && app2.cfg.radioType == 5 && app2.cfg.pttMethod == 1);
        app2.command("set", {{"radioType", "6"}, {"pttMethod", "0"}});            // FX-4CR: CAT PTT stays CAT
        CHECK(app2.cfg.radioType == 6 && app2.radio.pttMethod == PTT_CAT);
        app2.command("set", {{"radioType", "7"}});                                 // Xiegu
        CHECK(app2.cfg.radioType == 7);
        app2.command("set", {{"radioType", "8"}});                                 // Kenwood TS-2000
        CHECK(app2.cfg.radioType == 8);
        app2.command("set", {{"radioType", "9"}});                                 // no such radio: refused
        CHECK(app2.cfg.radioType == 8);
        app2.command("set", {{"radioType", "7"}});
        CHECK(app2.cfg.radioType == 7);
        app2.command("set", {{"catRts", "1"}, {"catBaud", "57600"}});             // TS-2000: RTS handshake, 57600
        CHECK(app2.cfg.catRts == 1 && app2.cfg.catBaud == 57600);
        {
            App app3;
            app3.begin(dir);                                                       // both kept in settings.txt
            CHECK(app3.cfg.catRts == 1 && app3.cfg.catBaud == 57600);
        }
        {                                                                          // a long settings line (trainer statistics)
            std::string st;
            for (int i = 0; i < 40; i++) st += std::string(i ? ";" : "") + (char)('A' + i % 26) + ":11011:512,640,701,388,999";
            app2.command("set", {{"ctStats", st}, {"spkRadio", "1"}, {"spkVol", "35"}, {"ctWpm", "25"}});
            App app4;
            app4.begin(dir);
            CHECK(st.size() > 1000 && app4.cfg.ctStats == st && app4.cfg.spkRadio == 1 && app4.cfg.spkVol == 35 && app4.cfg.ctWpm == 25);
            CHECK(app4.cfg.catRts == 1 && app4.cfg.catBaud == 57600);                // the lines after it still load
        }
        {                                                                          // CW macro sets
            CHECK(app2.cfg.msetOn == 1 && app2.cfg.msetName(1) == "General" && app2.cfg.msetName(2) == "POTA" && app2.cfg.msetName(3).empty());
            app2.command("set", {{"macro2", "Call|{CALL} {CALL}"}});                // edits the set in use
            CHECK(app2.cfg.mset[0].find("~Call|{CALL} {CALL}~") != std::string::npos);
            app2.command("set", {{"msetOn", "2"}});
            CHECK(app2.cfg.macro[0] == "CQ POTA|CQ POTA CQ POTA DE {MYCALL} {MYCALL} K" && app2.cfg.macro[4] == "QRZ|QRZ POTA DE {MYCALL} K");
            std::string fd = "FD~CQ FD|CQ FD {MYCALL}~Exch|{CALL} 1D IN";              // a new set with 2 macros
            CHECK(app2.command("set", {{"mset3", fd}, {"msetOn", "3"}}).find("\"ok\":true") != std::string::npos);
            CHECK(app2.cfg.msetOn == 3 && app2.cfg.macro[1] == "Exch|{CALL} 1D IN" && app2.cfg.macro[5] == "-|");
            CHECK(app2.command("set", {{"mset4", "fd~X|Y"}}).find("\"ok\":true") == std::string::npos);   // same name
            CHECK(app2.command("set", {{"mset3", ""}}).find("\"ok\":true") == std::string::npos);         // the one in use
            CHECK(app2.command("set", {{"macro1", "A|B~C"}}).find("\"ok\":true") == std::string::npos);   // '~' separates
            App app5;
            app5.begin(dir);                                                       // all kept, the chosen set too
            CHECK(app5.cfg.msetOn == 3 && app5.cfg.macro[0] == "CQ FD|CQ FD {MYCALL}" && app5.cfg.msetName(2) == "POTA" &&
                  app5.cfg.mset[0].find("~Call|{CALL} {CALL}~") != std::string::npos);
            app2.command("set", {{"msetOn", "1"}});
            app2.command("set", {{"mset3", ""}});
            CHECK(app2.cfg.msetName(3).empty() && app2.cfg.macro[1] == "Call|{CALL} {CALL}");
        }
        app2.command("set", {{"catRts", "2"}});                                    // out of range: refused
        CHECK(app2.cfg.catRts == 1);
        app2.command("set", {{"catRts", "0"}});
        app2.fwVersion = "1.1.27-beta";                                          // health: newer release offered
        app2.setReleases("1.0.0", "1.1.28-beta");
        std::string hj = app2.healthJson();
        CHECK(hj.find("\"upd\":\"1.1.28-beta\"") != std::string::npos);
        app2.setReleases("1.0.0", "1.1.27-beta");                                // up to date: no offer
        CHECK(app2.healthJson().find("\"upd\":\"\"") != std::string::npos);
    }
    {   // ---------------- a CI-V port echoes: it must not pass for a text radio
        Radio r;
        r.write = [&r](const uint8_t* d, size_t n) { r.onRx(d, n); return true; };
        r.setProto(RP_YAESU);
        run(r, 4000);
        CHECK(!r.connected());
        r.setProto(RP_QMX);
        run(r, 4000);
        CHECK(!r.connected());
    }
    {   // ---------------- a Yaesu must not pass for a QMX and the other way round
        Radio r; FakeText f; f.r = &r; f.yaesu = true;
        r.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        r.setProto(RP_QMX);
        run(r, 4000);
        CHECK(!r.connected());
        f.yaesu = false; r.setProto(RP_YAESU);
        run(r, 4000);
        CHECK(!r.connected());
    }
    {   // ---------------- FTX-1 clock through the app: whole minutes, its clock on UTC while TIME ZONE over CAT says
        // -1.0 h (Wayne's radio 2026-12-06): with our clock set within a few minutes, the radio's precise time wins
        const char* dir = "test/out/cat";
        mkdir(dir, 0755);
        cleanDir(dir);
        App app; FakeText f; f.r = &app.radio; f.yid = "ID0800"; f.hasClock = true; f.minuteOnly = true; f.tzMin = 0; f.tzMenu = -60;
        int64_t truth0 = 1796562000000LL + 23456;                                  // the radio's UTC at simMs 0 (plus now)
        f.clockUtc0 = truth0 - simMs;
        app.radio.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        app.begin(dir);
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"gpsClock", "1"}});
        app.radio.setProto(RP_YAESU);
        app.radio.requestId();
        clk::setUtcMs(f.clockUtc0 + simMs + 95000, "browser");                    // 95 s off
        bool done = false;
        int64_t start = simMs;
        for (int i = 0; i < 20000 && !done; i++) { simMs += 10; app.tick(); done = !strcmp(clk::source(), "radio-clock"); }
        CHECK(done && llabs(clk::utcMs() - (f.clockUtc0 + simMs)) < 100);
        if (done) printf("    FTX-1 via the app: off by %lld ms after %lld s\n", (long long)(clk::utcMs() - (f.clockUtc0 + simMs)), (long long)((simMs - start) / 1000));
        CHECK(done && simMs - start < 150000);                                     // within two and a half minutes
        // the mode buttons move the radio: FT8 40 m -> FT4 7.0475, -> APRS 144.39 FM-D, -> FT8 back to 7.074 USB-D
        auto ticks = [&](int ms) { for (int i = 0; i < ms / 10; i++) { simMs += 10; app.tick(); } };
        app.command("band", {{"hz", "7074000"}}); ticks(3000);
        CHECK(f.freq == 7074000);
        app.command("mode", {{"m", "FT4"}}); ticks(3000);
        CHECK(f.freq == 7047500 && f.mode == 'C');
        app.command("mode", {{"m", "APRS"}}); ticks(3000);
        // (the APRS tuning itself runs in the audio task's aprsTick, not here; on the radio: "radio to FM-D 144390000")
        f.freq = 144390000; f.mode = 'B'; ticks(3000);                             // as the radio would be
        app.command("mode", {{"m", "FT8"}}); ticks(3000);
        CHECK(f.freq == 7074000 && f.mode == 'C');
        app.command("mode", {{"m", "PSK31"}}); ticks(3000);
        CHECK(f.freq == 7070000);
        app.command("band", {{"hz", "1840000"}}); ticks(3000);
        app.command("mode", {{"m", "FT4"}}); ticks(3000);                           // no FT4 on 160 m: stays
        CHECK(f.freq == 1840000);
        app.command("band", {{"hz", "7047500"}}); ticks(3000);                     // FT4 on 40 m, then FT8 chosen while
        app.command("mode", {{"m", "FT8"}}); ticks(3000);                           // ... (the 2026-12-07 log: FT8 left on 7.0475)
        CHECK(f.freq == 7074000);
        printf("    mode buttons: freq %lld, mode %c\n", (long long)f.freq, f.mode);
    }
    {   // ---------------- APRS on the FTX-1's SUB while FT8 runs on MAIN: beacons only in the quiet end of a slot,
        // SUB made the transmit side for them (FT1) and MAIN again after (FT0); FT8 itself always on MAIN
        const char* dir = "test/out/cat";
        mkdir(dir, 0755);
        cleanDir(dir);
        App app; FakeText f; f.r = &app.radio; f.yid = "ID0800"; f.freq = 7074000; f.mode = 'C';
        f.subFreq = 146520000;                                                     // SUB not on the APRS frequency yet
        app.radio.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        app.begin(dir);
        auto okr = [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; };
        CHECK(okr(app.command("set", {{"call", "AC9HP"}, {"grid", "EM69ow"}, {"aprsCall", "AC9HP-9"}, {"aprsSub", "2"}, {"aprsBeaconMin", "2"}})));
        CHECK(!okr(app.command("set", {{"aprsSub", "3"}})));
        app.radio.setProto(RP_YAESU);
        app.radio.requestId();
        app.usbSerial = true; app.usbAudio = true;
        clk::setUtcMs(1796600000000LL, "test");                                    // on a 15 s slot edge
        const int64_t s0 = simMs;
        int16_t pcm[480];
        std::vector<std::string> txTexts;                                          // the TX text at each transmission's start
        bool wasTx = false;
        auto ticks = [&](int ms) {
            for (int i = 0; i < ms / 10; i++) {
                simMs += 10; app.tick();
                bool on = app.txActive();
                if (on && !wasTx) {
                    std::string js = app.stateJson(0, 0, false, 0);
                    size_t a = js.find("\"text\":\""), b = a == std::string::npos ? a : js.find('"', a + 8);
                    txTexts.push_back(b == std::string::npos ? "" : js.substr(a + 8, b - a - 8));
                }
                wasTx = on;
                if (on) app.txAudio48k(pcm, 480);
            }
        };
        ticks(90000);                                                              // first beacon due after a minute
        CHECK(f.txEv.empty());                                                     // SUB on 146.52: nothing sent
        CHECK(app.stateJson(0, 0, false, 0).find("\"sub\":{\"f\":146520000,\"m\":5,\"tx\":true}") != std::string::npos);
        f.subFreq = 144390000;
        ticks(150000);                                                             // the next beacon (2 min)
        CHECK(f.txEv.size() == 1);
        int64_t inSlot = -1;
        if (f.txEv.size() == 1) {
            inSlot = (1796600000000LL + f.txEv[0].ms - s0) % 15000;
            CHECK(f.txEv[0].side == 1);                                            // SUB transmits
        }
        CHECK(f.ftSide == 0 && !f.tx);                                             // MAIN the transmit side again, receiving
        CHECK(txTexts.size() == 1 && txTexts[0] == "APRS on SUB: beacon");      // what went out, on screen and page
        // FT8 calling CQ on MAIN: TX on MAIN (FT0), and the beacon still only in the gap
        f.txEv.clear();
        CHECK(okr(app.command("cq", {})) && okr(app.command("txen", {{"v", "1"}})));
        ticks(150000);
        int sub = 0, mainTx = 0, badGap = 0;
        for (auto& e : f.txEv) {
            int64_t t = (1796600000000LL + e.ms - s0) % 15000;
            if (e.side == 1) { sub++; if (t < 13000) badGap++; } else mainTx++;
        }
        CHECK(sub == 1 && badGap == 0 && mainTx >= 4);
        // A message on SUB: the TX text names the addressee and the text
        CHECK(okr(app.command("txen", {{"v", "0"}})));
        txTexts.clear();
        CHECK(okr(app.command("aprsmsg", {{"to", "AK9R"}, {"text", "hello"}})));
        ticks(30000);
        bool msgText = false;
        for (auto& t : txTexts) if (t == "APRS on SUB: message to AK9R: hello") msgText = true;
        CHECK(msgText);
        printf("    APRS on SUB: beacon at %lld ms into the slot; with FT8 CQ: %d FT8 on MAIN, %d APRS on SUB; TX text \"%s\"\n",
               (long long)inSlot, mainTx, sub, txTexts.empty() ? "" : txTexts.back().c_str());
    }
    {   // ---------------- the USB link lost during two transmissions in a row (RF in the cable?): Enable TX off
        const char* dir = "test/out/cat";
        cleanDir(dir);
        App app; FakeText f; f.r = &app.radio; f.yid = "ID0800"; f.freq = 28074000; f.mode = 'C';
        app.radio.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        app.begin(dir);
        auto okr = [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; };
        CHECK(okr(app.command("set", {{"call", "AC9HP"}, {"grid", "EM69ow"}, {"watchdogMin", "0"}})));
        app.radio.setProto(RP_YAESU);
        app.radio.requestId();
        app.usbSerial = true; app.usbAudio = true;
        clk::setUtcMs(1796600000000LL, "test");
        int16_t pcm[480];
        int drops = 0;
        auto ticks = [&](int ms, bool dropEach) {               // dropEach: the link dies 0.4 s into each transmission
            int64_t txFor = 0;
            for (int i = 0; i < ms / 10; i++) {
                simMs += 10; app.tick();
                if (app.txActive()) { app.txAudio48k(pcm, 480); txFor += 10; } else txFor = 0;
                if (dropEach && txFor == 400) { app.usbSerial = false; drops++; }
                if (!app.usbSerial && !app.txActive()) app.usbSerial = true;   // back after the TX stopped
            }
        };
        CHECK(okr(app.command("cq", {})) && okr(app.command("txen", {{"v", "1"}})));
        ticks(31000, true);                                     // one drop
        CHECK(drops == 1 && app.seq.txEnabled);
        ticks(30000, false);                                    // a whole transmission: the count starts again
        ticks(31000, true);
        CHECK(drops == 2 && app.seq.txEnabled);                 // 1 in a row again
        ticks(30000, true);
        CHECK(drops == 3 && !app.seq.txEnabled);                // 2 in a row: transmit disabled
        CHECK(app.stateJson(0, 0, false, 0).find("\"rf\":true") != std::string::npos);
        ticks(60000, true);
        CHECK(drops == 3);                                      // no more keying
        CHECK(okr(app.command("txen", {{"v", "1"}})));
        CHECK(app.stateJson(0, 0, false, 0).find("\"rf\":false") != std::string::npos);
        printf("    USB drops while transmitting: TX off after 2 in a row\n");
    }
    {   // ---------------- power-up questions: back from the park still CQ POTA + reference? contacts in the log?
        const char* dir = "test/out/cat";
        cleanDir(dir);
        auto okr = [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; };
        {
            App app; app.begin(dir);
            CHECK(app.stateJson(0, 0, false, 0).find("\"ask\"") == std::string::npos);   // fresh: nothing to ask
            CHECK(okr(app.command("set", {{"call", "AC9HP"}, {"grid", "EM69ow"}, {"cqTag", "POTA"}, {"mySig", "POTA"}, {"mySigInfo", "US-1234"}})));
            std::string r = app.command("logqso", {{"call", "K1ABC"}, {"mode", "CW"}, {"rs", "579"}, {"freq", "7.030"}});
            if (!okr(r)) printf("    logqso: %s\n", r.c_str());
            CHECK(okr(r));
        }
        {
            App app; app.begin(dir);                                // power-up at home
            std::string st = app.stateJson(0, 0, false, 0);
            CHECK(st.find("\"ask\":{\"cq\":true,\"tag\":\"POTA\",\"ref\":\"US-1234\",\"log\":1}") != std::string::npos);
            App::UiState u; app.uiState(u);
            CHECK(u.askCq && u.askLog && u.askTag == "POTA" && u.askRef == "US-1234");
            CHECK(okr(app.command("bootask", {{"item", "cq"}, {"v", "yes"}})));
            CHECK(app.cfg.cqTag.empty() && app.cfg.mySigInfo.empty() && app.cfg.mySig.empty());
            CHECK(app.stateJson(0, 0, false, 0).find("\"ask\":{\"cq\":false,\"tag\":\"\",\"ref\":\"\",\"log\":1}") != std::string::npos);
            CHECK(okr(app.command("bootask", {{"item", "log"}, {"v", "no"}})));       // keep the log
            CHECK(app.stateJson(0, 0, false, 0).find("\"ask\"") == std::string::npos);
        }
        {
            App app; app.begin(dir);                                // next power-up: plain CQ saved; the log asked again
            CHECK(app.cfg.cqTag.empty() && app.cfg.mySigInfo.empty());
            App::UiState u; app.uiState(u);
            CHECK(!u.askCq && u.askLog);
            CHECK(okr(app.command("bootask", {{"item", "log"}, {"v", "yes"}})));      // new log
            app.uiState(u);
            CHECK(!u.askLog && u.logN == 0 && u.logAll == 1);       // the archive kept it
            CHECK(okr(app.command("set", {{"cqTag", "POTA"}, {"bootAskCq", "0"}})));
        }
        {
            App app; app.begin(dir);                                // "do not ask"
            App::UiState u; app.uiState(u);
            CHECK(!u.askCq && !u.askLog && app.cfg.cqTag == "POTA");
        }
        printf("    power-up questions: plain CQ again, new log\n");
    }
    {   // ---------------- logger: macros and manual entries through the app
        const char* dir = "test/out/cat";
        mkdir(dir, 0755);
        cleanDir(dir);
        App app; FakeText f; f.r = &app.radio; f.yaesu = false; f.mode = '2'; f.freq = 14250000;
        app.radio.write = [&f](const uint8_t* d, size_t n) { f.rx(d, n); return true; };
        app.begin(dir);
        app.radio.setProto(RP_QMX);
        app.usbSerial = true;
        auto okr = [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; };
        CHECK(okr(app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"mySigInfo", "US-1234"}, {"keyWpm", "25"}})));
        clk::setUtcMs(1794328740000LL, "test");
        for (int i = 0; i < 300; i++) { simMs += 10; app.tick(); }
        CHECK(app.radio.connected() && f.ks == 25);       // keyer speed applied when the radio appeared
        // SSB contact
        CHECK(!okr(app.command("logqso", {{"call", "??"}, {"mode", "SSB"}})));
        CHECK(okr(app.command("logqso", {{"call", "w9xyz"}, {"mode", "AUTO"}, {"name", "Bob"}, {"comment", "P2P US-0001"}})));
        // CW: macros refuse outside CW mode, then work
        CHECK(!okr(app.command("macro", {{"n", "1"}})));
        app.radio.setMode(0x03, 1);
        for (int i = 0; i < 200; i++) { simMs += 10; app.tick(); }
        CHECK(okr(app.command("macro", {{"n", "1"}})));
        CHECK(!okr(app.command("macro", {{"n", "3"}})));  // needs a callsign
        CHECK(okr(app.command("macro", {{"n", "3"}, {"call", "k1abc"}, {"rs", "599"}})));
        CHECK(okr(app.command("cwsend", {{"text", "tu"}})));
        CHECK(okr(app.command("cwspeed", {{"wpm", "30"}})));
        for (int i = 0; i < 400; i++) { simMs += 10; app.tick(); }
        std::string k;
        for (size_t i = 0; i < f.keyed.size(); i += 24) k += trimRight(f.keyed.substr(i, 24)) + "|";
        CHECK(k == "CQ CQ DE AC9HP AC9HP K|K1ABC UR 5NN 5NN BK|TU|");
        CHECK(f.ks == 30);
        {   // long press: the macro repeats, macroRptSec after it ends, macroRptN times; Stop CW or another message ends it
            CHECK(okr(app.command("set", {{"macroRptSec", "2"}, {"macroRptN", "3"}})));
            CHECK(!okr(app.command("set", {{"macroRptN", "0"}})) && app.cfg.macroRptN == 3);
            size_t k0 = f.keyed.size();
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            int64_t one = app.macroMs("CQ CQ DE AC9HP AC9HP K");
            CHECK(one > 5000 && one < 12000);                          // 30 wpm
            int sent2At = 0, n = 0;
            for (int i = 0; i < 6000; i++) {                           // 60 s
                simMs += 10; app.tick();
                int now = (int)((f.keyed.size() - k0) / 24);
                if (now == 2 && !sent2At) sent2At = i * 10;
                n = now;
            }
            CHECK(n == 3);                                             // three times, then it stops
            CHECK(sent2At >= one + 2000 && sent2At < one + 2600);      // after the first one ended + 2 s
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") == std::string::npos);
            k0 = f.keyed.size();
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\":{\"n\":1,\"of\":3") != std::string::npos);
            for (int i = 0; i < 300; i++) { simMs += 10; app.tick(); }
            CHECK(okr(app.command("cwstop", {})));
            for (int i = 0; i < 3000; i++) { simMs += 10; app.tick(); }
            CHECK((f.keyed.size() - k0) / 24 == 2);                    // Stop CW (24 spaces stop this keyer): no more
            CHECK(trimRight(f.keyed.substr(f.keyed.size() - 24)).empty());
            k0 = f.keyed.size();
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            CHECK(okr(app.command("cwsend", {{"text", "tu"}})));       // another message ends the repeat
            for (int i = 0; i < 3000; i++) { simMs += 10; app.tick(); }
            CHECK((f.keyed.size() - k0) / 24 == 2);
            // a macro pressed that cannot be sent (no callsign) still ends the repeat
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            CHECK(!okr(app.command("macro", {{"n", "3"}})));
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") == std::string::npos);
            // keyed by hand between two: the radio transmits after the message ended and before the next one
            auto runPtt = [&](int ms, bool p) { f.tx = p; for (int i = 0; i < ms / 10; i++) { simMs += 10; app.tick(); } };   // the radio reports it (TQ)
            CHECK(okr(app.command("set", {{"macroRptN", "5"}, {"macroRptSec", "3"}})));
            runPtt(300, false);                                        // the one above goes out first
            k0 = f.keyed.size();
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            runPtt((int)one - 300, true);                              // our CQ (with a break-in gap in it)
            runPtt(200, false);
            runPtt(400, true);
            runPtt(1100, false);                                       // it ended
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") != std::string::npos);
            runPtt(1500, true);                                        // the paddle (the radio's TX state is polled)
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") == std::string::npos);
            runPtt(5000, false);
            CHECK((f.keyed.size() - k0) / 24 == 1);
            // keyed by hand right after it, without a gap: still transmitting long after the message should have ended
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            runPtt((int)one + 4000 + (int)one / 3 + 300, true);
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") == std::string::npos);
            runPtt(5000, false);
            // the dial moved
            CHECK(okr(app.command("macro", {{"n", "1"}, {"repeat", "1"}})));
            runPtt(200, false);
            app.radio.freq = app.radio.freq.load() + 2000;
            runPtt(100, false);
            CHECK(app.stateJson(0, 0, false, 0).find("\"rpt\"") == std::string::npos);
            app.radio.freq = app.radio.freq.load() - 2000;
            runPtt(15000, false);
            printf("    macro repeat: %lld ms per CQ, second one at %d ms\n", (long long)one, sent2At);
        }
        CHECK(okr(app.command("logqso", {{"call", "K1ABC"}, {"mode", "CW"}, {"rs", "579"}})));
        CHECK(okr(app.command("set", {{"macro2", "Park|{CALL} {REF} {GRID}"}})) && !okr(app.command("set", {{"macro2", "no label"}})));
        CHECK(app.expandMacro(app.cfg.macro[1], "N0P", "599") == "N0P US-1234 EM69");
        FILE* fp = fopen(app.logPath().c_str(), "r");
        std::string all; char buf[512];
        while (fp && fgets(buf, sizeof buf, fp)) all += buf;
        if (fp) fclose(fp);
        size_t second = all.find("K1ABC");
        CHECK(adifField(all, "CALL") == "W9XYZ" && adifField(all, "MODE") == "SSB" && adifField(all, "SUBMODE") == "USB");
        CHECK(adifField(all, "RST_SENT") == "59" && adifField(all, "NAME") == "Bob" && adifField(all, "FREQ") == "14.250000");
        CHECK(adifField(all, "MY_SIG_INFO") == "US-1234");
        CHECK(second != std::string::npos);
        if (second != std::string::npos) {
            std::string rec = all.substr(all.rfind('\n', second) + 1);
            CHECK(adifField(rec, "MODE") == "CW" && adifField(rec, "RST_SENT") == "579" && adifField(rec, "RST_RCVD") == "599");
        }
        // typed frequency and chosen mode win over the radio
        CHECK(parseDialFreq("14.250") == 14250000 && parseDialFreq("7074") == 7074000 && parseDialFreq("3.985.500") == 3985500);
        CHECK(parseDialFreq("14250000") == 14250000 && parseDialFreq("1.8") == 1800000 && parseDialFreq("abc") == 0 && parseDialFreq("") == 0);
        CHECK(okr(app.command("logqso", {{"call", "N0SSB"}, {"mode", "SSB"}, {"freq", "3.985"}})));
        CHECK(okr(app.command("logqso", {{"call", "N0USB"}, {"mode", "SSB"}, {"freq", "5.357"}})));
        CHECK(!okr(app.command("logqso", {{"call", "N0BAD"}, {"mode", "SSB"}, {"freq", "fourteen"}})));
        {
            FILE* fq = fopen(app.logPath().c_str(), "r");
            std::string l2; char lb[512];
            while (fq && fgets(lb, sizeof lb, fq)) l2 += lb;
            if (fq) fclose(fq);
            std::string r1 = l2.substr(l2.find("N0SSB")), r2 = l2.substr(l2.find("N0USB"));
            CHECK(adifField(r1, "FREQ") == "3.985000" && adifField(r1, "BAND") == "80m" && adifField(r1, "MODE") == "SSB" && adifField(r1, "SUBMODE") == "LSB");
            CHECK(adifField(r1, "RST_SENT") == "59");
            CHECK(adifField(r2, "SUBMODE") == "USB" && adifField(r2, "BAND") == "60m");
        }
        // FT8 contact cut short: Log QSO logs what we have and goes back to CQ
        CHECK(!okr(app.command("logdx", {})));                          // nothing in progress
        CHECK(okr(app.command("dx", {{"call", "K4FADE"}, {"grid", "EM73"}})));
        CHECK(!okr(app.command("logdx", {})));                          // no report either way
        app.seq.rptRcvd = -17;
        CHECK(okr(app.command("logdx", {})));
        CHECK(app.seq.txMsg == 6 && app.seq.txEnabled && app.seq.dxCall.empty());
        {
            FILE* fq = fopen(app.logPath().c_str(), "r");
            std::string l3; char lb[512];
            while (fq && fgets(lb, sizeof lb, fq)) l3 += lb;
            if (fq) fclose(fq);
            std::string r3 = l3.substr(l3.find("K4FADE"));
            CHECK(adifField(r3, "RST_RCVD") == "-17" && adifField(r3, "GRIDSQUARE") == "EM73" && adifField(r3, "COMMENT").empty());
            CHECK(adifField(r3, "QSO_DATE") != "19700101");
            CHECK(r3.substr(0, r3.find("<EOR>")).find("RST_SENT") == std::string::npos);
        }
        // log management: list, edit (both files), delete
        {
            auto slurpF = [&](const char* n) { std::string s; FILE* fq = fopen((!strcmp(n, "/log.adi") ? app.logPath() : app.archivePath()).c_str(), "r"); char lb[512];
                                               while (fq && fgets(lb, sizeof lb, fq)) s += lb; if (fq) fclose(fq); return s; };
            App::UiState u0; app.uiState(u0);
            std::string js = app.command("logread", {{"n", "2"}});
            CHECK(js.find("\"total\":" + std::to_string(u0.logN)) != std::string::npos && js.find("K4FADE") != std::string::npos);
            size_t ip = js.find("\"i\":");
            int idx = atoi(js.c_str() + ip + 4);                         // newest = K4FADE
            CHECK(!okr(app.command("logedit", {{"i", std::to_string(idx)}, {"call", "W1XYZ"}, {"f.RST_SENT", "-05"}})));   // guard
            CHECK(!okr(app.command("logedit", {{"i", std::to_string(idx)}, {"call", "K4FADE"}, {"f.CALL", "not a call"}})));
            CHECK(okr(app.command("logedit", {{"i", std::to_string(idx)}, {"call", "K4FADE"}, {"f.RST_SENT", "-05"},
                                               {"f.FREQ", "7.074"}, {"f.COMMENT", "faded"}, {"f.GRIDSQUARE", ""}})));
            std::string cur = slurpF("/log.adi"), all = slurpF("/archive.adi");
            std::string rc = cur.substr(cur.find("K4FADE")), ra = all.substr(all.find("K4FADE"));
            CHECK(adifField(rc, "RST_SENT") == "-05" && adifField(rc, "BAND") == "40m" && adifField(rc, "FREQ") == "7.074000" &&
                  adifField(rc, "COMMENT") == "faded" && adifField(rc, "GRIDSQUARE").empty());
            CHECK(rc.substr(0, rc.find('\n')) == ra.substr(0, ra.find('\n')));   // archive changed the same way
            CHECK(cur.find("<EOH>") != std::string::npos && cur.find("N0USB") != std::string::npos);
            App::UiState u1; app.uiState(u1);
            CHECK(u1.logN == u0.logN && u1.logAll == u0.logAll);
            CHECK(okr(app.command("logdel", {{"i", std::to_string(idx)}, {"call", "K4FADE"}})));
            cur = slurpF("/log.adi"); all = slurpF("/archive.adi");
            CHECK(cur.find("K4FADE") == std::string::npos && all.find("K4FADE") == std::string::npos);
            App::UiState u2; app.uiState(u2);
            CHECK(u2.logN == u0.logN - 1 && u2.logAll == u0.logAll - 1);
            CHECK(app.command("logread", {{"file", "all"}, {"q", "usb"}}).find("\"total\":1") != std::string::npos);
            // recently deleted: listed, restored to both files in time order
            std::string tr = app.command("logtrash", {});
            CHECK(tr.find("K4FADE") != std::string::npos && tr.find("\"APP_RIGDECK_FROM\":\"both\"") != std::string::npos);
            CHECK(okr(app.command("logrestore", {{"i", "0"}, {"call", "K4FADE"}})));
            cur = slurpF("/log.adi"); all = slurpF("/archive.adi");
            CHECK(cur.find("K4FADE") != std::string::npos && all.find("K4FADE") != std::string::npos);
            CHECK(cur.find("APP_RIGDECK") == std::string::npos);
            App::UiState u3; app.uiState(u3);
            CHECK(u3.logN == u0.logN && u3.logAll == u0.logAll);
            CHECK(app.command("logtrash", {}).find("K4FADE") == std::string::npos);
            CHECK(!okr(app.command("logrestore", {{"i", "0"}})));
            CHECK(!okr(app.command("logdel", {{"i", "999"}})));
        }
        {   // a logger address off RigDeck's networks is flagged
            App::StaStatus st; st.state = "connected"; st.ip = "192.168.68.94";
            app.setStaStatus(st);
            std::string r1 = app.command("set", {{"logProto", "2"}, {"logHost", "196.168.68.137"}, {"logPort", "2333"}});
            std::string r2 = app.command("set", {{"logHost", "192.168.68.137"}});
            CHECK(okr(r1) && r1.find("\"warn\"") != std::string::npos && okr(r2) && r2.find("\"warn\"") == std::string::npos);
            app.command("set", {{"logProto", "0"}});
        }
        Settings s2; s2.load(std::string(dir) + "/settings.txt");
        CHECK(s2.macro[1] == "Park|{CALL} {REF} {GRID}" && s2.keyWpm == 25);
    }
    {   // ---------------- log storage: per-station files, older files moved in, the card, big logs
        std::string in = "test/out/stor", sd = "test/out/stor/sd";
        mkdir(in.c_str(), 0755);
        cleanDir(sd.c_str()); rmdir(sd.c_str()); cleanDir(in.c_str());
        auto okr = [](const std::string& s) { return s.find("\"ok\":true") != std::string::npos; };
        auto put = [](const std::string& p, const std::string& body) { FILE* f = fopen(p.c_str(), "w"); fputs(body.c_str(), f); fclose(f); };
        std::string rec1 = "<CALL:5>K1OLD <QSO_DATE:8>20260101 <TIME_ON:4>1200 <BAND:3>20m <MODE:3>FT8 <EOR>\n";
        put(in + "/settings.txt", "call=AC9HP\ngrid=EM69\n");
        put(in + "/log.adi", "<ADIF_VER:5>3.1.4 <EOH>\n" + rec1);
        put(in + "/archive.adi", "<EOH>\n" + rec1);
        put(in + "/sent.txt", "K1OLD|20260101|1200|20m|FT8|\n");
        clk::setUtcMs(1794328740000LL, "test");
        {
            App app;
            app.begin(in);
            CHECK(app.logPath() == in + "/AC9HP_log.adi" && app.archivePath() == in + "/AC9HP_archive.adi");
            CHECK(!exists(in + "/log.adi") && !exists(in + "/sent.txt") && nrec(slurpP(app.logPath())) == 1 && nrec(slurpP(app.archivePath())) == 1);
            app.radio.freq = 14074000;
            CHECK(app.seq.workedBefore("K1OLD"));
            CHECK(app.stateJson(0, 0, false).find("\"unsent\":0") != std::string::npos);   // sent.txt came along
            // another callsign has its own log; switching back finds the first one again
            CHECK(okr(app.command("set", {{"call", "W1AW/P"}})));
            CHECK(app.logPath() == in + "/W1AW-P_log.adi" && !app.seq.workedBefore("K1OLD"));
            CHECK(okr(app.command("logqso", {{"call", "N0NEW"}, {"mode", "SSB"}, {"freq", "14.250"}})));
            CHECK(okr(app.command("set", {{"call", "AC9HP"}})));
            CHECK(app.seq.workedBefore("K1OLD") && !app.seq.workedBefore("N0NEW"));
            CHECK(app.stateJson(0, 0, false).find("\"station\":\"AC9HP\"") != std::string::npos);
            // a contact only in the current log (not in the archive) is copied there before clearing
            {
                FILE* fa = fopen(app.logPath().c_str(), "a");
                fputs("<CALL:5>K1ONE <QSO_DATE:8>20260102 <TIME_ON:4>1300 <BAND:3>20m <MODE:3>FT8 <EOR>\n", fa);
                fclose(fa);
                app.command("set", {{"call", "W1AW"}}); app.command("set", {{"call", "AC9HP"}});   // reload the files
            }
            CHECK(app.stateJson(0, 0, false).find("\"behind\":true") != std::string::npos);
            CHECK(okr(app.command("clearlog", {{"confirm", "yes"}})) && slurpP(app.archivePath()).find("K1ONE") != std::string::npos);
            CHECK(app.stateJson(0, 0, false).find("\"behind\":false") != std::string::npos);
            // internal store: a cleared log is gone (the archive keeps the contacts)
            CHECK(okr(app.command("clearlog", {{"confirm", "yes"}})) && !exists(app.logPath()));
        }
        {   // with a card: what was logged internally moves onto it
            App app;
            app.sdInfo = "test card";
            uint64_t fakeT = 4000000000ULL;
            app.fsInfo = [](bool sdc, uint64_t& t, uint64_t& u) { t = sdc ? 4000000000ULL : 2000000; u = sdc ? 1000 : 1990000; return true; };
            (void)fakeT;
            app.begin(in, sd);
            CHECK(app.logPath() == sd + "/AC9HP_log.adi" && !exists(in + "/AC9HP_archive.adi") && nrec(slurpP(app.archivePath())) == 2);
            CHECK(exists(in + "/W1AW-P_archive.adi"));                    // other stations stay where they are until used
            std::string js = app.stateJson(0, 0, false);
            CHECK(js.find("\"stor\":{\"sd\":true") != std::string::npos && js.find("\"sdT\":4000000000") != std::string::npos);
            // a big log: 3000 contacts, streamed rather than read whole
            char call[12];
            for (int i = 0; i < 3000; i++) {
                snprintf(call, sizeof call, "W%d%c%c%c", i % 10, 'A' + (i / 10) % 26, 'A' + (i / 260) % 26, 'A' + i % 7);
                app.command("logqso", {{"call", call}, {"mode", "SSB"}, {"freq", "14.250"}, {"rs", std::to_string(i)}});
            }
            App::UiState u; app.uiState(u);
            CHECK(u.logN == 3000 && u.logAll == 3002 && u.logSd && u.station == "AC9HP");
            std::string pg = app.command("logread", {{"n", "3"}, {"from", "0"}});
            CHECK(pg.find("\"total\":3000") != std::string::npos && pg.find("{\"i\":2999,") != std::string::npos && pg.find("\"RST_SENT\":\"2999\"") != std::string::npos);
            pg = app.command("logread", {{"file", "all"}, {"n", "2"}, {"from", "3000"}});   // the two oldest: K1ONE, K1OLD
            CHECK(pg.find("{\"i\":0,") != std::string::npos && pg.find("K1OLD") != std::string::npos);
            std::vector<App::UiLogEntry> tail;
            app.uiLogTail(2, tail);
            CHECK(tail.size() == 2 && tail[0].idx == 2999 && tail[1].idx == 2998 && tail[0].sent == "2999");
            // delete on the card: kept in AC9HP_deleted.adi for good; restore still works
            CHECK(okr(app.command("logdel", {{"i", "1500"}})));
            CHECK(nrec(slurpP(sd + "/AC9HP_deleted.adi")) == 1 && app.command("logtrash", {}).find("\"keep\":true") != std::string::npos);
            app.uiState(u);
            CHECK(u.logN == 2999 && u.logAll == 3001);
            CHECK(okr(app.command("logrestore", {{"i", "0"}})));
            app.uiState(u);
            CHECK(u.logN == 3000 && u.logAll == 3002 && slurpP(app.logPath()).find("<RST_SENT:4>1500") != std::string::npos);
            // send unsent: the whole archive goes out in batches (K1OLD was sent before, K1ONE was not)
            CHECK(okr(app.command("set", {{"logProto", "2"}, {"logHost", "127.0.0.1"}, {"logPort", "9"}})));
            std::string r = app.command("logsync", {{"file", "all"}});
            CHECK(r.find("\"queued\":3001") != std::string::npos);
            int sentN = 0;
            while (app.netOnce()) sentN++;
            CHECK(sentN == 3001);
            CHECK(app.command("logsync", {{"file", "all"}}).find("\"queued\":0") != std::string::npos);
            app.command("set", {{"logProto", "0"}});
            // a cleared log on the card is renamed and kept
            CHECK(okr(app.command("clearlog", {{"confirm", "yes"}})) && !exists(app.logPath()));
            std::string kept;
            if (DIR* dp = opendir(sd.c_str())) { while (struct dirent* e = readdir(dp)) if (!strncmp(e->d_name, "AC9HP_deleted_", 14)) kept = e->d_name; closedir(dp); }
            CHECK(kept.size() == 33 && !kept.compare(0, 18, "AC9HP_deleted_2026") && !kept.compare(29, 4, ".adi") && nrec(slurpP(sd + "/" + kept)) == 3000);
            // NUKE: every log file of every station, on the card and internally
            r = app.command("eraselogs", {{"confirm", "yes"}});
            CHECK(okr(r) && !exists(sd + "/" + kept) && !exists(app.archivePath()) && !exists(in + "/W1AW-P_archive.adi"));
            CHECK(exists(in + "/settings.txt"));
            app.uiState(u);
            CHECK(u.logN == 0 && u.logAll == 0 && !app.seq.workedBefore("K1OLD"));
        }
        {   // formatting the card keeps this station's log (parked in the board's memory meanwhile)
            App app;
            app.fsInfo = [](bool sdc, uint64_t& t, uint64_t& u) { t = sdc ? 4000000000ULL : 2000000; u = 100000; return true; };
            app.sdFormat = [](std::string& msg) { cleanDir("test/out/stor/sd"); msg = "TEST, card 4.0 GB, files 4.0 GB"; return 0; };
            app.begin(in, sd);
            CHECK(okr(app.command("logqso", {{"call", "K9FMT"}, {"mode", "SSB"}, {"freq", "14.250"}})));
            put(sd + "/OTHER_log.adi", "<EOH>\n");
            std::string r = app.command("sdformat", {{"confirm", "yes"}});
            CHECK(okr(r) && !exists(sd + "/OTHER_log.adi") && !exists(in + "/AC9HP_log.adi"));
            CHECK(slurpP(app.logPath()).find("K9FMT") != std::string::npos && slurpP(app.archivePath()).find("K9FMT") != std::string::npos);
            CHECK(app.stateJson(0, 0, false).find("TEST, card 4.0 GB") != std::string::npos && !app.rebootReq);
            app.sdFormat = [](std::string& msg) { msg = "Formatting the card failed (ESP_FAIL)"; return -1; };
            CHECK(!okr(app.command("sdformat", {{"confirm", "yes"}})));
            CHECK(app.logPath() == in + "/AC9HP_log.adi" && slurpP(app.logPath()).find("K9FMT") != std::string::npos);
            app.command("eraselogs", {{"confirm", "yes"}});
        }
        {   // parks: worked today on this band and mode, from the log
            App app;
            app.begin(in);
            app.radio.freq = 14074000;
            CHECK(app.command("logqso", {{"call", "K4PRK"}, {"freq", "14.074"}}).find("\"ok\":true") != std::string::npos);   // the digital mode in use: FT8
            CHECK(app.seq.workedToday("K4PRK") && !app.seq.workedToday("N4OTH"));
            app.radio.freq = 7074000;
            CHECK(!app.seq.workedToday("K4PRK"));                     // another band
            app.command("eraselogs", {{"confirm", "yes"}});
        }
        {   // almost full internal store: a warning with a rough count of contacts left
            App app;
            app.fsInfo = [](bool, uint64_t& t, uint64_t& u) { t = 2000000; u = 1880000; return true; };
            app.begin(in);
            std::string js = app.stateJson(0, 0, false);
            CHECK(js.find("almost full") != std::string::npos && js.find("\"left\":30") != std::string::npos);
        }
    }
    {   // ---------------- USB GPS (u-blox G-Mouse): first time sentence of each second, ahead of the radio's GPS
        const char* dir = "test/out/usbgps";
        mkdir(dir, 0755);
        remove("test/out/usbgps/settings.txt");
        App app;
        app.begin(dir);
        app.command("set", {{"gpsClock", "1"}, {"gpsDelayMs", "150"}});
        auto nmea = [](const char* body) {
            char s[128];
            unsigned ck = 0;
            for (const char* p = body; *p; p++) ck ^= (unsigned char)*p;
            snprintf(s, sizeof s, "$%s*%02X\r\n", body, ck);
            return std::string(s);
        };
        const int64_t t0 = 1795046400000LL;            // 2026-11-19 00:00:00 UTC
        simMs = 7000000;
        std::string rmc = nmea("GPRMC,183005.00,A,3946.000,N,08609.000,W,0.0,0.0,191126,,,A");
        app.usbGpsRx((const uint8_t*)rmc.data(), rmc.size());
        const int64_t want = t0 + ((18 * 60 + 30) * 60 + 5) * 1000LL + 150;
        CHECK(clk::valid() && !strcmp(clk::source(), "gps-usb"));
        CHECK(llabs(clk::utcMs() - want) <= 1);
        {   // its position is used (no fixed position set)
            App::AprsView v = app.aprsView(false);
            CHECK(v.havePos && v.src == "USB GPS" && fabs(v.lat - 39.7667) < 0.001 && fabs(v.lon + 86.15) < 0.001);
        }
        // GGA for the same second arrives 70 ms later: not used, it would put the clock 70 ms late
        simMs += 70;
        std::string gga = nmea("GPGGA,183005.00,3946.000,N,08609.000,W,1,08,1.0,250.0,M,-33.0,M,,");
        app.usbGpsRx((const uint8_t*)gga.data(), gga.size());
        CHECK(llabs(clk::utcMs() - (want + 70)) <= 1);
        // the radio's GPS is ignored while the USB GPS has the time
        std::string late = nmea("GPRMC,183005.00,A,3946.000,N,08609.000,W,0.0,0.0,191126,,,A");
        simMs += 10;
        app.gpsRx((const uint8_t*)late.data(), late.size());
        CHECK(!strcmp(clk::source(), "gps-usb"));
        CHECK(llabs(clk::utcMs() - (want + 80)) <= 1);
        // grid square from the GPS: off by default; on, set from the fix and kept in the settings file
        app.command("set", {{"grid", "EM69"}});
        for (int i = 0; i < 10; i++) { simMs += 10; app.tick(); }
        CHECK(app.cfg.grid == "EM69");
        app.command("set", {{"gridGps", "1"}});
        // fixes once a second: the first 2 minutes are not used, then the same square twice in a row
        auto fixes = [&](int secs, const char* lat, const char* lon) {
            for (int k = 0; k < secs; k++) {
                static int t = 0;
                int ts = 18 * 3600 + 30 * 60 + 6 + t++;                            // 18:30:06 onwards, one second each
                char body[120];
                snprintf(body, sizeof body, "GPRMC,%02d%02d%02d.00,A,%s,N,%s,W,0.0,0.0,191126,,,A", ts / 3600 % 24, ts / 60 % 60, ts % 60, lat, lon);
                std::string m = nmea(body);
                app.usbGpsRx((const uint8_t*)m.data(), m.size());
                for (int i = 0; i < 100; i++) { simMs += 10; app.tick(); }
            }
        };
        fixes(110, "3955.000", "08648.000");                                       // a first fix 25 km off (EM69OW)
        CHECK(app.cfg.grid == "EM69");
        fixes(130, "3946.000", "08609.000");                                       // then the right one
        CHECK(app.cfg.grid == "EM69WS" && app.seq.myGrid == "EM69WS");
        {   // driving east at about 108 km/h (0.03 minutes of longitude a second): the next square within 30 s
            double lonDeg = 86.15;                                                // west
            std::string seen;
            int lagMax = 0, since = -1;
            for (int k = 0; k < 600; k++) {
                char lon[16];
                int d = (int)lonDeg;
                snprintf(lon, sizeof lon, "%03d%06.3f", d, (lonDeg - d) * 60);
                std::string want = aprs::gridOf(39.7667, -lonDeg);
                fixes(1, "3946.000", lon);
                lonDeg -= 0.0005;
                if (app.cfg.grid != want) { if (since < 0) since = k; if (k - since > lagMax) lagMax = k - since; } else since = -1;
            }
            CHECK(app.cfg.grid == aprs::gridOf(39.7667, -(lonDeg + 0.0005)) && app.cfg.grid != "EM69WS");
            CHECK(lagMax <= 35);
            printf("    grid while driving: at most %d s behind, now %s, lon %.4f W\n", lagMax, app.cfg.grid.c_str(), lonDeg);
        }
        {   // the GPS status: the USB GPS with its fix, position and grid
            App::GpsView v = app.gpsView();
            const App::GpsSrcView* u = nullptr;
            for (auto& s : v.src) if (s.name == "USB GPS") u = &s;
            CHECK(u && u->seen && u->fix && u->hasPos && !u->grid.empty() && u->info.satsUsed == 8);
            CHECK(v.havePos && v.posSrc == "USB GPS" && v.gridGps && app.gpsLive());
            std::string j = app.command("gpsinfo", {});
            CHECK(j.find("\"ok\":true") != std::string::npos && j.find("\"name\":\"USB GPS\"") != std::string::npos &&
                  j.find("\"used\":8") != std::string::npos && j.find("\"alt\":250") != std::string::npos && j.find("\"grid\":\"") != std::string::npos);
        }
        {
            App again;
            again.begin(dir);
            CHECK(again.cfg.grid.substr(0, 4) == app.cfg.grid.substr(0, 4) && again.cfg.gridGps == 1);
        }
    }
    {   // ---------------- GPS module: PPS pins the second, NMEA names it
        const char* dir = "test/out/gps";
        mkdir(dir, 0755);
        remove("test/out/gps/settings.txt");
        App app;
        app.begin(dir);
        app.command("set", {{"gpsModule", "1"}, {"gpsPpsPin", "4"}, {"gpsDelayMs", "150"}});
        auto rmc = [](int hh, int mm, int ss) {
            char body[96], s[110];
            snprintf(body, sizeof body, "GPRMC,%02d%02d%02d.00,A,4000.000,N,08600.000,W,0.0,0.0,191126,,,A", hh, mm, ss);
            unsigned ck = 0;
            for (const char* p = body; *p; p++) ck ^= (unsigned char)*p;
            snprintf(s, sizeof s, "$%s*%02X\r\n", body, ck);
            return std::string(s);
        };
        const int64_t t0 = 1795046400000LL;            // 2026-11-19 00:00:00 UTC
        auto utcOf = [&](int hh, int mm, int ss) { return t0 + ((hh * 60 + mm) * 60 + ss) * 1000LL; };
        // PPS at mono M, sentence starts 380 ms later (this module is slow to talk)
        simMs = 5000000;
        app.ppsMono32 = (uint32_t)simMs; app.ppsCount++;
        simMs += 380;
        std::string s = rmc(18, 30, 5);
        app.gpsModuleRx((const uint8_t*)s.data(), s.size());
        CHECK(clk::valid() && !strcmp(clk::source(), "gps-pps"));
        CHECK(llabs(clk::utcMs() - (utcOf(18, 30, 5) + 380)) <= 1);   // 380 ms after the second, not 150
        // a second sentence without a new pulse is not trusted for PPS timing
        simMs += 1000;
        s = rmc(18, 30, 6);
        app.gpsModuleRx((const uint8_t*)s.data(), s.size());
        CHECK(llabs(clk::utcMs() - (utcOf(18, 30, 6) + 380)) <= 1);
        // no PPS wired: the sentence delay setting is used
        app.command("set", {{"gpsPpsPin", "-1"}});
        simMs += 1000;
        s = rmc(18, 30, 7);
        app.gpsModuleRx((const uint8_t*)s.data(), s.size());
        CHECK(!strcmp(clk::source(), "gps-nmea"));
        CHECK(llabs(clk::utcMs() - (utcOf(18, 30, 7) + 150)) <= 1);
        // GGA (time of day only, the IC-705's default) is accepted once the date is known, nearest date wins
        {
            NmeaTime nt;
            auto gga = [](const char* hms, char fix) {
                char body[96], s2[110];
                snprintf(body, sizeof body, "GPGGA,%s,4000.000,N,08600.000,W,%c,08,1.0,250.0,M,-33.0,M,,", hms, fix);
                unsigned ck = 0;
                for (const char* p = body; *p; p++) ck ^= (unsigned char)*p;
                snprintf(s2, sizeof s2, "$%s*%02X\r\n", body, ck);
                return std::string(s2);
            };
            std::string g = gga("183005.00", '1');
            CHECK(!nt.feed((const uint8_t*)g.data(), g.size(), 0));          // no date known yet
            nt.setDateHint(utcOf(18, 29, 0));
            CHECK(nt.feed((const uint8_t*)g.data(), g.size(), 0) && nt.utcMs() == utcOf(18, 30, 5));
            g = gga("000002.00", '1');                                       // just after midnight, hint just before
            nt.setDateHint(t0 + 86400000LL - 3000);
            CHECK(nt.feed((const uint8_t*)g.data(), g.size(), 0) && nt.utcMs() == t0 + 86400000LL + 2000);
            g = gga("183005.00", '0');                                       // no fix
            nt.setDateHint(utcOf(18, 29, 0));
            CHECK(!nt.feed((const uint8_t*)g.data(), g.size(), 0));
        }
        // the clock sink sees every change (the ESP32 copies it into its own clock)
        static int64_t sunk = 0;
        clk::setSink([](int64_t u) { sunk = u; });
        clk::setUtcMs(utcOf(1, 2, 3), "test");
        CHECK(sunk == utcOf(1, 2, 3));
        clk::trim(40);
        CHECK(llabs(sunk - (utcOf(1, 2, 3) + 40)) <= 1);
        clk::setSink(nullptr);
    }
    {   // ---------------- GPS module on Auto (the default): not used until one is found; the empty grid filled in from it
        const char* dir = "test/out/gpsauto";
        mkdir(dir, 0755);
        remove("test/out/gpsauto/settings.txt");
        App app;
        app.begin(dir);
        CHECK(app.cfg.gpsModule == 0 && !app.gpsModUsed());
        auto nmea = [](const char* body) {
            char s[128];
            unsigned ck = 0;
            for (const char* p = body; *p; p++) ck ^= (unsigned char)*p;
            snprintf(s, sizeof s, "$%s*%02X\r\n", body, ck);
            return std::string(s);
        };
        // what the search counts: sentences with a good checksum, fix or not; not noise, not a wrong checksum
        NmeaTime nt;
        std::string nofix = nmea("GPRMC,,V,,,,,,,,,,N") + nmea("GPGGA,,,,,,0,00,99.99,,,,,,"), bad = "$GPRMC,,V,,,,,,,,,,N*00\r\n\xff\x00$\x80*\r\n";
        nt.feed((const uint8_t*)bad.data(), bad.size(), 1);
        CHECK(nt.info().good == 0);
        nt.feed((const uint8_t*)nofix.data(), nofix.size(), 1);
        CHECK(nt.info().good == 2);
        simMs = 20000000;
        clk::setUtcMs(1795046400000LL, "test");
        int sec = 0;
        auto fixes = [&](int secs, const char* lat, const char* lon) {
            for (int k = 0; k < secs; k++, sec++) {
                char body[120];
                int ts = 18 * 3600 + sec;
                snprintf(body, sizeof body, "GPRMC,%02d%02d%02d.00,A,%s,N,%s,W,0.0,0.0,191126,,,A", ts / 3600 % 24, ts / 60 % 60, ts % 60, lat, lon);
                std::string m = nmea(body);
                app.gpsModuleRx((const uint8_t*)m.data(), m.size());
                for (int i = 0; i < 100; i++) { simMs += 10; app.tick(); }
            }
        };
        fixes(3, "3946.000", "08609.000");
        CHECK(!strcmp(clk::source(), "test"));                             // none found yet: not the clock's source
        app.gpsModLook = 3;                                                // found
        CHECK(app.gpsModUsed() && app.cfg.grid.empty() && app.cfg.gridGps == 0);
        fixes(300, "3946.000", "08609.000");
        CHECK(!strcmp(clk::source(), "gps-nmea"));
        CHECK(app.cfg.grid.substr(0, 4) == "EM69");                        // the empty grid is filled in
        std::string was = app.cfg.grid;
        fixes(300, "4146.000", "08809.000");
        CHECK(app.cfg.grid == was);                                        // set now: left alone with "Grid from GPS" off
        app.command("set", {{"gpsModule", "2"}});
        CHECK(app.cfg.gpsModule == 2 && !app.gpsModUsed());                // Off, although one was found
        App again;
        again.begin(dir);
        CHECK(again.cfg.gpsModule == 2);
    }
    {   // ---------------- a radio that always says "transmitting" (Xiegu as IC-7100, 2026-12-26): not believed after 60 s
        Radio r;
        r.write = [](const uint8_t*, size_t) { return true; };
        r.setProto(RP_CIV);
        r.addr = 0x88;
        auto say = [&](uint8_t on) { auto f = civBuild(Radio::CTRL, 0x88, 0x1C, {0x00, on}); r.onRx(f.data(), f.size()); };
        say(1);
        CHECK(r.pttState);                                          // mic PTT: believed (TX meters)
        for (int i = 0; i < 30; i++) { simMs += 1000; say(1); }
        CHECK(r.pttState && !r.pttUntrusted);                       // 30 s of a real over: still believed
        say(0);
        CHECK(!r.pttState);
        for (int i = 0; i < 65; i++) { simMs += 1000; say(1); }
        CHECK(r.pttUntrusted && !r.pttState);                       // stuck on for over 60 s: not used
        r.ptt(true);
        say(1);
        CHECK(r.pttState);                                          // RigDeck keying: as before
        r.ptt(false);
        say(1);
        CHECK(!r.pttState);
    }
    printf("t_cat: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
