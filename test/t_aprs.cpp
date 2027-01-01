// APRS: AX.25 framing, AFSK 1200 loopback through the 48 -> 12 kHz decimator with noise and tilt,
// and the position / Mic-E / message formats.
#include "aprs.h"
#include "dsp.h"
#include "app.h"
#include "ax25.h"
#include "clock.h"
#include <sys/stat.h>
#include <cstdio>
#include <cmath>
#include <random>

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
using namespace aprs;

// Modulate frames, optionally tilt (one-pole filter = de-emphasis) and add noise, decimate, demodulate.
static std::vector<Frame> loop(const std::vector<Frame>& in, float noise, float tilt, unsigned seed) {
    std::vector<std::vector<uint8_t>> raw;
    for (const auto& f : in) raw.push_back(encodeFrame(f));
    AfskMod m;
    m.start(raw, 48000, 300);
    std::vector<int16_t> pcm;
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0, 1);
    float lp = 0;
    for (int i = 0; i < 48000 / 4; i++) pcm.push_back((int16_t)(noise * 8000 * g(rng)));   // quiet lead-in
    while (!m.done()) {
        float v = m.next();
        lp += tilt * (v - lp);                                     // tilt < 1: high tones weaker
        float o = tilt < 1 ? lp * 1.6f : v;
        pcm.push_back((int16_t)(o * 8000 + noise * 8000 * g(rng)));
    }
    for (int i = 0; i < 48000 / 4; i++) pcm.push_back((int16_t)(noise * 8000 * g(rng)));
    Decimator4 dec;
    AfskDemod dm;
    std::vector<Frame> out;
    float buf[512];
    for (size_t p = 0; p < pcm.size(); p += 960) {
        size_t n = std::min<size_t>(960, pcm.size() - p);
        size_t k = dec.process(pcm.data() + p, n, buf);
        for (size_t j = 0; j < k; j++) buf[j] /= 8000.0f / 32768.0f * 4;   // around +-1
        std::vector<std::vector<uint8_t>> got;
        dm.feed(buf, k, got);
        for (auto& b : got) { Frame f; if (decodeFrame(b.data(), b.size(), f)) out.push_back(f); }
    }
    return out;
}

int main() {
    {   // open squelch: noise alone must not keep the channel "busy" (it blocked every transmission), a preamble must
        AfskDemod nd;
        std::vector<std::vector<uint8_t>> none;
        uint32_t r = 99;
        int busyN = 0, total = 0;
        float buf[120];
        for (int blk = 0; blk < 1000; blk++) {                                   // 10 s of noise at 12 kHz
            for (float& x : buf) { r = r * 1664525u + 1013904223u; x = ((int)(r >> 9) % 20001 - 10000) / 10000.0f; }
            nd.feed(buf, 120, none);
            total++; if (nd.busy()) busyN++;
        }
        printf("t_aprs: noise reads as busy %d %% of the time\n", busyN * 100 / total);
        CHECK(busyN * 100 < total * 2);                                          // busy under 2 % of the time
        AfskMod pm;
        Frame pf; pf.src = "W9ABC"; pf.dst = "APZRDK"; pf.info = ">x";
        pm.start({encodeFrame(pf)}, 12000, 300);
        bool sawBusy = false;
        while (!pm.done()) { for (float& x : buf) x = 0.5f * (float)pm.next(); nd.feed(buf, 120, none); if (nd.busy()) sawBusy = true; }
        CHECK(sawBusy);
    }
    // --- AX.25 ---
    Frame f;
    f.src = "AC9HP-9"; f.dst = "APZRDK"; f.path = {"WIDE1-1", "WIDE2-1"};
    f.info = encodePosition(39.7686, -86.1581, '/', '>', "RigDeck test", true);
    auto b = encodeFrame(f);
    Frame g;
    CHECK(decodeFrame(b.data(), b.size(), g) && g.src == "AC9HP-9" && g.dst == "APZRDK" && g.path.size() == 2 && g.path[1] == "WIDE2-1" && g.info == f.info);
    CHECK(tnc2(g) == "AC9HP-9>APZRDK,WIDE1-1,WIDE2-1:" + f.info);
    b[20] ^= 1;
    CHECK(!decodeFrame(b.data(), b.size(), g));                    // FCS catches it
    { Frame d = f; d.path = {"W9ABC-1*", "WIDE2-1"}; auto bb = encodeFrame(d); Frame e; CHECK(decodeFrame(bb.data(), bb.size(), e) && e.path[0] == "W9ABC-1*"); }
    CHECK(validCallSsid("AC9HP") && validCallSsid("AC9HP-15") && !validCallSsid("AC9HP-16") && !validCallSsid("ac9hp") && !validCallSsid("TOOLONG1"));
    { const uint8_t t[] = {'1','2','3','4','5','6','7','8','9'}; CHECK(fcs(t, 9) == 0x906E); }   // CRC-16/X-25 check value

    // --- position formats ---
    Position p;
    CHECK(f.info.compare(0, 19, "=3946.12N/08609.49W") == 0);
    CHECK(parsePosition(f, p) && fabs(p.lat - 39.7686) < 0.001 && fabs(p.lon + 86.1581) < 0.001 && p.symbol == '>' && p.table == '/' && p.comment == "RigDeck test");
    Frame t; t.dst = "APRS"; t.info = "@092345z4903.50N/07201.75W>Test";
    CHECK(parsePosition(t, p) && fabs(p.lat - 49.0583) < 0.001 && fabs(p.lon + 72.0292) < 0.001);
    t.info = "!/5L!!<*e7>7P[";                                         // compressed example from the APRS spec: 49.5 N, 72.75 W
    CHECK(parsePosition(t, p) && fabs(p.lat - 49.5) < 0.01 && fabs(p.lon + 72.75) < 0.01 && p.symbol == '>');
    // Mic-E example from the APRS 1.01 spec: destination S32U6T = 33 25.64 N; info gives 112 07.74 W.
    t.dst = "S32U6T"; t.info = std::string("`") + (char)(112 + 28) + (char)(7 + 28) + (char)(74 + 28) + "\x1c\x1c\x1c" + ">/" + "mobile";
    CHECK(parsePosition(t, p) && p.mice && fabs(p.lat - (33 + 25.64 / 60)) < 0.001 && fabs(p.lon + (112 + 7.74 / 60)) < 0.001 && p.symbol == '>' && p.table == '/');
    t.info = ">status text";
    CHECK(!parsePosition(t, p));

    // --- messages ---
    Message m;
    CHECK(encodeMessage("W9ABC", "Hello there", "12") == ":W9ABC    :Hello there{12");
    CHECK(parseMessage(":W9ABC    :Hello there{12", m) && m.to == "W9ABC" && m.text == "Hello there" && m.id == "12" && !m.isAck);
    CHECK(parseMessage(encodeAck("AC9HP-9", "12"), m) && m.isAck && m.id == "12" && m.to == "AC9HP-9");
    CHECK(parseMessage(":AC9HP    :Hi{AB}CD", m) && m.id == "AB" && m.text == "Hi");

    // --- geometry ---
    double la, lo;
    CHECK(gridCentre("EM69", la, lo) && fabs(la - 39.5) < 0.01 && fabs(lo + 87) < 0.01);
    CHECK(gridOf(39.7667, -86.15) == "EM69WS" && gridOf(51.4769, -0.0005) == "IO91XL" && gridOf(-33.86, 151.21) == "QF56OD");
    CHECK(gridOf(0, 0) == "JJ00AA" && gridOf(89.99, 179.99) == "RR99XX" && gridOf(95, 0).empty() && gridOf(0, 180).empty());
    for (const char* g : {"EM69WS", "IO91XL", "FN31PR", "RR99XX", "AA00AA"}) {   // a grid's centre lies in that grid
        CHECK(gridCentre(g, la, lo) && gridOf(la, lo) == g);
    }
    CHECK(fabs(distanceKm(39.77, -86.16, 41.88, -87.63) - 266) < 5 && abs(bearingDeg(39.77, -86.16, 41.88, -87.63) - 333) < 3);

    // --- SmartBeaconing ---
    {
        SmartBeacon c;                                    // 60 s fast, 1800 s slow, 5 / 90 km/h, 28 deg + 410 / km/h
        CHECK(smartBeaconRateS(c, 0) == 1800 && smartBeaconRateS(c, 5) == 1800);          // parked
        CHECK(smartBeaconRateS(c, 90) == 60 && smartBeaconRateS(c, 130) == 60);           // highway
        CHECK(smartBeaconRateS(c, 45) == 120 && smartBeaconRateS(c, 30) == 180);          // in between: fast x high / speed
        CHECK(smartBeaconRateS(c, 6) == 900);
        CHECK(smartBeaconDue(c, 45, 90, 90, 119000) == 0 && smartBeaconDue(c, 45, 90, 90, 120000) == 1);
        CHECK(smartBeaconDue(c, 0, -1, 90, 1799000) == 0 && smartBeaconDue(c, 0, -1, 90, 1800000) == 1);
        // a turn at 45 km/h needs more than 28 + 410/45 = 37.1 degrees, and 15 s since the last beacon
        CHECK(smartBeaconDue(c, 45, 130, 90, 20000) == 2);                                // 40 degrees
        CHECK(smartBeaconDue(c, 45, 125, 90, 20000) == 0);                                // 35 degrees
        CHECK(smartBeaconDue(c, 45, 130, 90, 10000) == 0);                                // too soon
        CHECK(smartBeaconDue(c, 45, 350, 30, 20000) == 2 && smartBeaconDue(c, 45, 10, 340, 20000) == 0);   // across north: 40 / 30
        CHECK(smartBeaconDue(c, 4, 180, 90, 20000) == 0);                                 // parked: turns do not count
        CHECK(smartBeaconDue(c, 45, 130, -1, 20000) == 0);                                // no course at the last beacon
        CHECK(smartBeaconDue(c, 8, 130, 60, 20000) == 0 && smartBeaconDue(c, 8, 170, 60, 20000) == 2);   // slow: 28 + 51 = 79
    }

    // --- modem loopback ---
    std::vector<Frame> two = {f};
    Frame f2 = f; f2.src = "W9ABC-7"; f2.info = encodeMessage("AC9HP-9", "Test message", "1"); two.push_back(f2);
    auto clean = loop(two, 0.0f, 2.0f, 1);
    CHECK(clean.size() == 2 && clean[0].info == f.info && clean[1].src == "W9ABC-7");
    int ok = 0, total = 0;
    for (unsigned s = 1; s <= 20; s++) { auto r = loop({f}, 0.15f, 2.0f, s); total++; if (r.size() == 1 && r[0].info == f.info) ok++; }
    printf("t_aprs: noisy loopback %d of %d decoded\n", ok, total);
    CHECK(ok >= 18);
    int okT = 0;
    for (unsigned s = 1; s <= 10; s++) { auto r = loop({f}, 0.05f, 0.35f, s); if (r.size() == 1 && r[0].info == f.info) okT++; }   // de-emphasised audio
    printf("t_aprs: tilted loopback %d of 10 decoded\n", okT);
    CHECK(okT >= 9);
    auto none = loop({}, 0.3f, 2.0f, 7);
    CHECK(none.empty());                                            // noise alone gives nothing

    // --- Save last minute of audio (1.1.117): the app keeps what it heard; the WAV decodes to the same packets ---
    {
        mkdir("test/out", 0755);
        mkdir("test/out/rec", 0755);
        mkdir("test/out/rec/card", 0755);
        mkdir("test/out/rec/card/logs", 0755);
        remove("test/out/rec/settings.txt");
        App app;
        app.begin("test/out/rec", "test/out/rec/card");
        app.usbAudio = true;
        app.command("mode", {{"m", "APRS"}});
        std::string err;
        CHECK(app.audioSave(err).empty() && err == "no audio yet");
        Frame a; a.src = "W9ABC-7"; a.dst = "APRS"; a.path = {"WIDE1-1"};
        a.info = encodePosition(39.9, -86.0, '/', '>', "recorded", false);
        AfskMod m;
        m.start({encodeFrame(a)}, 48000, 300);
        std::vector<int16_t> pcm(48000, 0);                          // 1 s of quiet first
        while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
        for (int i = 0; i < 4800; i++) pcm.push_back(0);
        for (size_t p = 0; p < pcm.size(); p += 480) app.rxAudio48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
        std::string js = app.command("audsave", {});
        CHECK(js.find("\"ok\":true") != std::string::npos && js.find("rxaudio_") != std::string::npos);
        size_t q = js.find("rxaudio_");
        std::string name = js.substr(q, js.find('"', q) - q);
        FILE* f = fopen(("test/out/rec/card/logs/" + name).c_str(), "rb");
        CHECK(f != nullptr);
        if (f) {
            std::vector<uint8_t> w;
            uint8_t b[4096];
            size_t k;
            while ((k = fread(b, 1, sizeof b, f)) > 0) w.insert(w.end(), b, b + k);
            fclose(f);
            CHECK(w.size() > 44 && !memcmp(w.data(), "RIFF", 4) && !memcmp(w.data() + 36, "data", 4));
            uint32_t rate = w[24] | w[25] << 8 | w[26] << 16 | (uint32_t)w[27] << 24;
            size_t ns = (w.size() - 44) / 2;
            CHECK(rate == 12000 && ns == pcm.size() / 4);              // all of it (under a minute), at 12 kHz
            std::vector<float> x(ns);
            for (size_t i = 0; i < ns; i++) x[i] = (int16_t)(w[44 + 2 * i] | w[45 + 2 * i] << 8) / 32767.0f;
            AfskDemod d;                                               // the decoder reads the saved file again
            std::vector<std::vector<uint8_t>> got;
            for (size_t i = 0; i < ns; i += 240) d.feed(x.data() + i, std::min<size_t>(240, ns - i), got);
            Frame g;
            CHECK(got.size() == 1 && decodeFrame(got[0].data(), got[0].size(), g) && g.info == a.info);
        }
    }

    // --- through the App: receive a position and a message for us, see them in the state JSON ---
    {
        mkdir("test/out", 0755);
        mkdir("test/out/aprs", 0755);
        remove("test/out/aprs/settings.txt");
        App app;
        app.begin("test/out/aprs");
        app.usbSerial = true;
        app.usbAudio = true;
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}});
        app.command("mode", {{"m", "APRS"}});
        Frame a; a.src = "W9ABC-7"; a.dst = "APRS"; a.path = {"WIDE1-1"};
        a.info = encodePosition(39.9, -86.0, '/', '>', "mobile", false);
        Frame b2 = a; b2.info = encodeMessage("AC9HP", "Hello RigDeck", "7");
        AfskMod m;
        m.start({encodeFrame(a), encodeFrame(b2)}, 48000, 300);
        std::vector<int16_t> pcm;
        while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
        for (int i = 0; i < 4800; i++) pcm.push_back(0);
        for (size_t p = 0; p < pcm.size(); p += 480) app.rxAudio48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
        app.tick();
        std::string js = app.stateJson(0, 0, false);
        CHECK(js.find("\"mode\":\"APRS\"") != std::string::npos);
        CHECK(js.find("\"c\":\"W9ABC-7\"") != std::string::npos && js.find("\"km\":") != std::string::npos);
        CHECK(js.find("Hello RigDeck") != std::string::npos);
        CHECK(app.command("aprsmsg", {{"to", "W9ABC-7"}, {"text", "Hi back"}}).find("\"ok\":true") != std::string::npos);
        CHECK(app.command("aprsmsg", {{"to", "bad call!"}, {"text", "x"}}).find("\"ok\":false") != std::string::npos);
        // Nothing can go out (no radio): the message waits once, and two "Beacon now" presses leave one position report.
        app.tick(); app.tick();
        app.command("aprsbeacon", {}); app.command("aprsbeacon", {});
        app.tick();
        js = app.stateJson(0, 0, false);
        CHECK(js.find("\"queued\":3") != std::string::npos);           // the ack, the message once, one beacon
        CHECK(app.command("set", {{"aprsPath", "WIDE1-1,WIDE2-1"}, {"aprsSym", "/>"}, {"aprsLat", "39.77"}, {"aprsLon", "-86.16"}}).find("\"ok\":true") != std::string::npos);
        CHECK(app.command("set", {{"aprsPath", "WIDE1-1,,"}}).find("\"ok\":false") != std::string::npos);
        // relayed by an internet gateway (third-party "}..."): the ack for our message and a message for us
        {
            Frame in;
            CHECK(parseThirdParty("}N9YDO-7>APGRWO,TCPIP,W9RCA-10*::AC9HP-9  :ack1", in));
            CHECK(in.src == "N9YDO-7" && in.dst == "APGRWO" && in.path.size() == 2 && in.path[1] == "W9RCA-10*");
            CHECK(in.info == ":AC9HP-9  :ack1");
            CHECK(!parseThirdParty(":AC9HP    :hi", in) && !parseThirdParty("}>X:y", in) && !parseThirdParty("}AB>:y", in));
            CHECK(js.find("\"ack\":false") != std::string::npos);
            Frame g; g.src = "W9RCA-10"; g.dst = "APDW16"; g.path = {"WIDE1-1"};
            g.info = "}W9ABC-7>APGRWO,TCPIP,W9RCA-10*:" + encodeAck("AC9HP", "1");
            Frame g2 = g; g2.info = "}N9YDO-7>APGRWO,TCPIP,W9RCA-10*:" + encodeMessage("AC9HP", "Via the gateway", "5");
            AfskMod m2;
            m2.start({encodeFrame(g), encodeFrame(g2)}, 48000, 300);
            std::vector<int16_t> pc;
            while (!m2.done()) pc.push_back((int16_t)(8000 * m2.next()));
            for (int i = 0; i < 4800; i++) pc.push_back(0);
            for (size_t p = 0; p < pc.size(); p += 480) app.rxAudio48k(pc.data() + p, std::min<size_t>(480, pc.size() - p));
            app.tick();
            js = app.stateJson(0, 0, false);
            CHECK(js.find("\"ack\":true") != std::string::npos);        // "Hi back" (id 1) acknowledged
            CHECK(js.find("Via the gateway") != std::string::npos);
            CHECK(js.find("\"c\":\"N9YDO-7\"") != std::string::npos);  // the station inside, not the gateway
        }
    }

    {   // map tracking (1.1.78-beta): this unit's GPS track and a station's trail, in FT8 (no APRS mode)
        static int64_t tm = 1000000;
        clk::init([]() { return tm; });
        App app;
        app.begin("test/out/aprs5");
        app.usbSerial = true;
        app.usbAudio = true;
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"aprsSub", "1"}, {"aprsTrack", "2"}});
        auto nmea = [](const char* body) {                         // a sentence with its checksum
            unsigned char x = 0;
            for (const char* p = body; *p; p++) x ^= (unsigned char)*p;
            char b[128];
            snprintf(b, sizeof b, "$%s*%02X\r\n", body, x);
            return std::string(b);
        };
        std::string g1 = nmea("GPRMC,120000,A,3954.000,N,08600.000,W,30.0,90.0,191226,,,A");
        std::string g2 = nmea("GPRMC,120010,A,3954.000,N,08559.000,W,30.0,90.0,191226,,,A");   // ~1.4 km east
        app.gpsModuleRx((const uint8_t*)g1.data(), g1.size());
        app.tick(); app.tick();
        app.gpsModuleRx((const uint8_t*)g2.data(), g2.size());
        app.tick();
        tm += 5100;                                                // a point at most every 5 s
        app.tick();
        auto heard = [&](double lat) {
            Frame a; a.src = "W9TRK-9"; a.dst = "APRS"; a.path = {"WIDE1-1"};
            a.info = encodePosition(lat, -86.1, '/', '>', "moving", false);
            AfskMod m;
            m.start({encodeFrame(a)}, 48000, 300);
            std::vector<int16_t> pcm;
            while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
            for (int i = 0; i < 4800; i++) pcm.push_back(0);
            for (size_t p = 0; p < pcm.size(); p += 480) app.rxAudioRight48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
            app.tick();
        };
        heard(39.80); heard(39.81); heard(39.81);                  // moved once, then stayed
        App::AprsView v = app.aprsView(true);
        CHECK(v.tracking == 2 && v.track.size() == 2);
        bool found = false;
        for (const auto& s : v.st) if (std::string_view(s.call) == "W9TRK-9") { found = true; CHECK(s.trail.size() == 1 && s.lat > 39.805); }
        CHECK(found);
        app.command("set", {{"aprsTrack", "1"}});                  // this unit only: no station trails
        v = app.aprsView(true);
        CHECK(v.track.size() == 2);
        for (const auto& s : v.st) CHECK(s.trail.empty());
        app.command("set", {{"aprsTrack", "0"}});                  // off: no track
        v = app.aprsView(true);
        CHECK(v.track.empty() && v.tracking == 0);
        // Track call: kept whatever the map tracking setting; kept over a restart on the card with aprsTrackKeep
        mkdir("test/out/aprs5log", 0755);
        mkdir("test/out/aprs6", 0755);
        remove("test/out/aprs6/settings.txt");
        remove("test/out/aprs5log/tracked.txt");
        {
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            t.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"aprsSub", "1"}, {"aprsTrack", "0"}, {"aprsTrackKeep", "1"}});
            t.usbSerial = true; t.usbAudio = true;
            auto hear = [&](double lat) {
                Frame a; a.src = "W9TRK-9"; a.dst = "APRS"; a.path = {"WIDE1-1"};
                a.info = encodePosition(lat, -86.1, '/', '>', "moving", false);
                AfskMod m;
                m.start({encodeFrame(a)}, 48000, 300);
                std::vector<int16_t> pcm;
                while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
                for (int i = 0; i < 4800; i++) pcm.push_back(0);
                for (size_t p = 0; p < pcm.size(); p += 480) t.rxAudioRight48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
                tm += 60000;
                t.tick();
            };
            hear(39.80);
            CHECK(t.command("aprstrack", {{"c", "w9trk-9"}, {"on", "1"}}).find("\"ok\":true") != std::string::npos);
            hear(39.81); hear(39.82);
            App::AprsView v = t.aprsView(true);
            CHECK(v.tracking == 0 && v.track.empty());
            for (const auto& s : v.st) if (std::string_view(s.call) == "W9TRK-9") CHECK(s.tracked && s.trail.size() == 2);
        }
        {   // after a restart: tracked again, with its trail
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            App::AprsView v = t.aprsView(true);
            bool found = false;
            for (const auto& s : v.st)
                if (std::string_view(s.call) == "W9TRK-9") { found = true; CHECK(s.tracked && s.trail.size() == 2 && fabs(s.lat - 39.82) < 0.001); }
            CHECK(found);
            t.command("aprstrack", {{"c", "W9TRK-9"}, {"on", "0"}});
            v = t.aprsView(true);
            for (const auto& s : v.st) CHECK(!s.tracked && s.trail.empty());
        }
        {   // stopped: not tracked after the next restart
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            App::AprsView v = t.aprsView(true);
            for (const auto& s : v.st) CHECK(!s.tracked);
        }
        // the mailbox: kept on the card over a restart, delete one, delete a box, email text
        remove("test/out/aprs5log/mailbox.txt");
        {
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            t.command("set", {{"aprsSub", "2"}});
            t.usbSerial = true; t.usbAudio = true;
            Frame a; a.src = "N9DBJ-9"; a.dst = "APRS"; a.path = {"WIDE1-1"};
            a.info = encodeMessage("AC9HP", "Meet at the park", "12");
            AfskMod m;
            m.start({encodeFrame(a)}, 48000, 300);
            std::vector<int16_t> pcm;
            while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
            for (int i = 0; i < 4800; i++) pcm.push_back(0);
            for (size_t p = 0; p < pcm.size(); p += 480) t.rxAudioRight48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
            t.tick();
            App::AprsView v = t.aprsView(true);
            CHECK(v.msgs.size() == 1 && !v.msgs[0].out && v.msgs[0].text == "Meet at the park");
        }
        {
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            App::AprsView v = t.aprsView(true);
            CHECK(v.msgs.size() == 1 && v.msgs[0].from == "N9DBJ-9");
            std::string mail = t.aprsMailText("in");
            CHECK(mail.find("from N9DBJ-9: Meet at the park") != std::string::npos && mail.find("APRS inbox of AC9HP") == 0);
            CHECK(t.aprsMailText("out").empty());
            CHECK(t.command("aprsdel", {{"n", std::to_string(v.msgs[0].n)}}).find("\"ok\":true") != std::string::npos);
            CHECK(t.aprsView(true).msgs.empty());
            CHECK(t.command("aprsdel", {{"box", "in"}}).find("\"ok\":false") != std::string::npos);   // already empty
        }
        {
            App t;
            t.begin("test/out/aprs6", "test/out/aprs5log");
            CHECK(t.aprsView(true).msgs.empty());
        }
        clk::init(nullptr);
    }

    {   // APRS on the second receiver (right channel) while in FT8: heard (the log says so); off: not heard
        static std::string logged;
        App app;
        app.logFn = [](const char* l) { logged += l; logged += "\n"; };
        app.begin("test/out/aprs3");
        app.usbSerial = true;
        app.usbAudio = true;
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"aprsSub", "1"}});
        Frame a; a.src = "W9SUB-9"; a.dst = "APRS"; a.path = {"WIDE1-1"};
        a.info = encodePosition(39.8, -86.1, '/', '>', "heard on SUB", false);
        AfskMod m;
        m.start({encodeFrame(a)}, 48000, 300);
        std::vector<int16_t> pcm;
        while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
        for (int i = 0; i < 4800; i++) pcm.push_back(0);
        for (size_t p = 0; p < pcm.size(); p += 480) app.rxAudioRight48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
        app.tick();
        std::string js = app.stateJson(0, 0, false);
        CHECK(js.find("\"mode\":\"FT8\"") != std::string::npos);
        CHECK(logged.find("APRS heard: W9SUB-9>APRS") != std::string::npos && logged.find("second receiver: first packet") != std::string::npos);
        logged.clear();
        App off;
        off.begin("test/out/aprs4");
        off.logFn = app.logFn;
        off.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"aprsSub", "0"}});
        for (size_t p = 0; p < pcm.size(); p += 480) off.rxAudioRight48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
        off.tick();
        CHECK(logged.find("W9SUB-9") == std::string::npos);
    }

    {   // packet on the same modem: a station connects to us, the monitor and KISS see it, we answer UA
        App app;
        app.begin("test/out/aprs2");
        app.usbSerial = true;
        app.usbAudio = true;
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}});
        app.command("mode", {{"m", "APRS"}});
        clk::setUtcMs(1795600000000LL, "test");
        CHECK(app.command("txen", {{"v", "1"}}).find("\"ok\":true") != std::string::npos);
        app.kissClients = 1;
        ax25::Frame s;
        s.dst = "AC9HP"; s.src = "W9ABC-1"; s.command = true; s.ctl = ax25::ctlU(ax25::K_SABM, true); s.pid = -1;
        AfskMod m;
        m.start({ax25::encodeFcs(s)}, 48000, 300);
        std::vector<int16_t> pcm;
        while (!m.done()) pcm.push_back((int16_t)(8000 * m.next()));
        for (int i = 0; i < 4800; i++) pcm.push_back(0);
        for (size_t p = 0; p < pcm.size(); p += 480) app.rxAudio48k(pcm.data() + p, std::min<size_t>(480, pcm.size() - p));
        app.tick();
        std::string js = app.command("pktview", {});
        CHECK(js.find("W9ABC-1>AC9HP <SABM C P>") != std::string::npos);
        CHECK(js.find("\"state\":\"connected\"") != std::string::npos && js.find("they called you") != std::string::npos);
        CHECK(js.find("TX AC9HP>W9ABC-1 <UA R F>") != std::string::npos);
        std::vector<std::vector<uint8_t>> k;
        app.kissTake(k);
        ax25::Frame g;
        CHECK(k.size() == 1 && ax25::decode(k[0].data(), k[0].size(), g) && g.kind() == ax25::K_SABM);   // without FCS
        // a program sends a UI frame through KISS; and an unproto CQ from the web page
        ax25::Frame ui; ui.dst = "CQ"; ui.src = "AC9HP"; ui.ctl = ax25::ctlU(ax25::K_UI, false); ui.info = "from Winlink";
        app.kissFromHost(ax25::encode(ui));
        CHECK(app.command("pktui", {{"to", "CQ"}, {"text", "RigDeck packet test"}}).find("\"ok\":true") != std::string::npos);
        CHECK(app.command("pktsend", {{"text", "hello"}}).find("\"ok\":true") != std::string::npos);
        app.tick();
        js = app.command("pktview", {});
        CHECK(js.find("(KISS)") != std::string::npos && js.find("RigDeck packet test") != std::string::npos);
        CHECK(app.command("pktconn", {{"call", "W9XYZ"}}).find("disconnect first") != std::string::npos);
        app.command("pktdisc", {});
        app.tick();
        CHECK(app.command("pktview", {}).find("disconnecting") != std::string::npos);
    }

    {   // a program on our own KISS port (QTerm) and our own terminal connect to our own BBS: no radio involved
        if (system("rm -rf test/out/aprs3 && mkdir -p test/out/aprs3/sd") != 0) fails++;
        App app;
        app.begin("test/out/aprs3", "test/out/aprs3/sd");
        app.usbSerial = true;
        app.usbAudio = true;
        app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"pktCall", "AC9HP-5"}, {"bbsOn", "1"}});
        app.command("mode", {{"m", "APRS"}});
        clk::setUtcMs(1795600000000LL, "test");
        app.kissClients = 1;                                                       // TX stays off: not needed
        ax25::Frame s;
        s.dst = "AC9HP-1"; s.src = "AC9HP"; s.command = true; s.ctl = ax25::ctlU(ax25::K_SABM, true); s.pid = -1;
        app.kissFromHost(ax25::encode(s));
        app.tick(); app.tick();
        std::vector<std::vector<uint8_t>> k;
        app.kissTake(k);
        bool ua = false, hello = false;
        for (auto& f : k) {
            ax25::Frame g;
            if (!ax25::decode(f.data(), f.size(), g)) continue;
            if (g.kind() == ax25::K_UA && g.dst == "AC9HP" && g.src == "AC9HP-1") ua = true;
            if (g.kind() == ax25::K_I && g.info.find("RigDeck BBS AC9HP-1") != std::string::npos) hello = true;
        }
        CHECK(ua && hello);
        CHECK(app.command("pktview", {}).find("not on the air") != std::string::npos);
        // the RigDeck's own terminal (AC9HP-5) connects to its BBS too
        CHECK(app.command("pktconn", {{"call", "AC9HP-1"}}).find("\"ok\":true") != std::string::npos);
        for (int i = 0; i < 4; i++) app.tick();
        std::string js = app.command("pktview", {});
        CHECK(js.find("\"state\":\"connected\"") != std::string::npos && js.find("RigDeck BBS AC9HP-1") != std::string::npos);
    }

    printf(fails ? "t_aprs: %d of %d FAILED\n" : "t_aprs: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
