#include <dirent.h>
// End-to-end simulation: two complete stations (two App instances) joined by an audio channel with
// noise, each with a simulated IC-7100 on its CI-V port, running on a simulated clock.
// Station A calls CQ automatically, station B hunts CQs automatically. They must find each other,
// complete a QSO, key their radios only in their own slots, log it, and forward the log over UDP.
#include "app.h"
#include "clock.h"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <random>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int64_t simMs = 0;
static int64_t mono() { return simMs; }
static const int64_t T0 = 1794328740000LL;         // 2026-11-10 16:39:00 UTC, a slot boundary

struct Station {
    App app;
    CivParser parser;
    bool ptt = false;
    uint64_t freq = 14074000;
    int dataMode = 0;
    int alcFixed = -1;                                           // >= 0: the radio's ALC reads this whatever the audio
    struct Ev { int64_t utc; bool on; };
    std::vector<Ev> pttLog;
    int16_t txBuf[960];
    bool txNow = false;
    std::mt19937 rng;
    std::string name;

    void init(const char* dir, const char* call, const char* grid, int op, unsigned seed) {
        name = call;
        rng.seed(seed);
        mkdir(dir, 0755);
        if (DIR* dp = opendir(dir)) {                            // a clean start: no logs, settings or levels
            std::vector<std::string> names;
            while (struct dirent* e = readdir(dp)) if (e->d_name[0] != '.') names.push_back(e->d_name);
            closedir(dp);
            for (auto& n : names) remove((std::string(dir) + "/" + n).c_str());
        }
        app.radio.write = [this](const uint8_t* d, size_t n) { fakeRadio(d, n); return true; };
        app.begin(dir);
        app.usbSerial = true;
        app.usbAudio = true;
        char ops[4];
        snprintf(ops, sizeof ops, "%d", op);
        std::string r = app.command("set", {{"call", call}, {"grid", grid}, {"opMode", ops}, {"txLevel", "30"}});
        CHECK(r.find("\"ok\":true") != std::string::npos);
    }
    void reply(uint8_t cmd, std::vector<uint8_t> data) {
        auto f = civBuild(Radio::CTRL, 0x88, cmd, data);
        app.radio.onRx(f.data(), f.size());
    }
    void fakeRadio(const uint8_t* d, size_t n) {
        app.radio.onRx(d, n);                        // the USB CI-V port echoes what it is sent
        for (size_t i = 0; i < n; i++) {
            CivFrame f;
            if (!parser.feed(d[i], f) || f.to != 0x88) continue;
            if (f.cmd == 0x03) { uint8_t b[5]; civFreqToBcd(freq, b); reply(0x03, std::vector<uint8_t>(b, b + 5)); }
            else if (f.cmd == 0x05 && f.data.size() == 5) { freq = civBcdToFreq(f.data.data(), 5); reply(0xFB, {}); }
            else if (f.cmd == 0x04) reply(0x04, {0x01, 0x01});
            else if (f.cmd == 0x1A && f.data.size() == 1) reply(0x1A, {0x06, (uint8_t)dataMode, 0x01});
            else if (f.cmd == 0x1A && f.data.size() == 3) { dataMode = f.data[1]; reply(0xFB, {}); }
            else if (f.cmd == 0x15 && f.data.size() >= 1 && f.data[0] == 0x13) {
                // ALC: none up to 10 % audio, then rising steeply (top of the zone, 120, at 25 %)
                int a = ptt ? std::max(0, (int)((app.txLevelNow() - 10.0f) * 8.0f)) : 0;
                if (ptt && alcFixed >= 0) a = alcFixed;
                if (a > 255) a = 255;
                reply(0x15, {0x13, (uint8_t)(a / 100), (uint8_t)((((a / 10) % 10) << 4) | (a % 10))});
            }
            else if (f.cmd == 0x15) reply(0x15, {f.data[0], 0x00, 0x50});
            else if (f.cmd == 0x1C && f.data.size() == 1) reply(0x1C, {0x00, (uint8_t)ptt});
            else if (f.cmd == 0x1C && f.data.size() == 2) {
                bool on = f.data[1] != 0;
                if (on != ptt) pttLog.push_back({clk::utcMs(), on});
                ptt = on;
                reply(0xFB, {});
            } else reply(0xFB, {});
        }
    }
};

static void runSim(Station& A, Station& B, int seconds, int64_t slotLen, bool slowDecoderB, float noise = 0.02f) {
    std::normal_distribution<float> nd(0, noise * 32767);
    int16_t rx[960];
    for (int step = 0; step < seconds * 50; step++) {
        simMs += 20;
        int64_t tIn = clk::utcMs() % slotLen;
        Station* st[2] = {&A, &B};
        for (auto s : st) {
            s->app.tick();
            s->txNow = s->app.txActive();
            if (s->txNow) {
                s->app.txAudio48k(s->txBuf, 960);
            } else memset(s->txBuf, 0, sizeof s->txBuf);
        }
        if (A.ptt && B.ptt) CHECK(!"both stations keyed at once");
        for (int k = 0; k < 2; k++) {
            Station* me = st[k];
            Station* peer = st[1 - k];
            if (me->txNow) continue;                 // half duplex
            for (int i = 0; i < 960; i++) {
                float v = (peer->ptt ? peer->txBuf[i] * 0.3f : 0) + nd(me->rng);   // signal only when the peer's radio is keyed
                rx[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            }
            me->app.rxAudio48k(rx, 960);
        }
        A.app.decodeOnce();
        // A slow decoder finishes 0.8 s into the next slot, forcing a late (mid-message) start.
        if (!slowDecoderB || (tIn >= 800 && tIn < slotLen - 2000)) B.app.decodeOnce();
        A.app.netOnce();
        B.app.netOnce();
    }
}

static std::string slurp(const std::string& p) {
    std::string s;
    FILE* f = fopen(p.c_str(), "r");
    if (!f) return s;
    int c;
    while ((c = fgetc(f)) != EOF) s += (char)c;
    fclose(f);
    return s;
}

static void checkPtt(Station& s, int parity, int64_t slotLen, int64_t latestOn) {
    CHECK(!s.pttLog.empty() && s.pttLog.size() % 2 == 0);
    for (size_t i = 0; i + 1 < s.pttLog.size(); i += 2) {
        auto& on = s.pttLog[i];
        auto& off = s.pttLog[i + 1];
        CHECK(on.on && !off.on);
        int64_t slot = on.utc / slotLen;
        CHECK((slot & 1) == parity);                             // keyed only in our own slots
        CHECK(on.utc % slotLen <= latestOn);                     // keyed at the start of the slot
        CHECK(off.utc / slotLen == slot);                        // unkeyed before the slot ends
        CHECK(off.utc - on.utc < slotLen - 300);
    }
}

static void scenario(const char* title, const char* mode, int64_t slotLen, bool slowB, const char* tag) {
    printf("--- %s ---\n", title);
    Station A, B;
    std::string da = std::string("test/out/") + tag + "A", db = std::string("test/out/") + tag + "B";
    A.init(da.c_str(), "W9XYZ", "EN37", OP_AUTO_CQ, 1);
    CHECK(A.app.command("set", {{"op", "k9op"}, {"mySig", "pota"}, {"mySigInfo", "us-1234"}}).find("\"ok\":true") != std::string::npos);
    B.init(db.c_str(), "K1ABC", "FN42", OP_AUTO_HUNT, 2);

    // UDP listener standing in for a logging program (WSJT-X protocol).
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = inet_addr("127.0.0.1");
    sa.sin_port = 0;
    CHECK(bind(sock, (struct sockaddr*)&sa, sizeof sa) == 0);
    socklen_t sl = sizeof sa;
    getsockname(sock, (struct sockaddr*)&sa, &sl);
    fcntl(sock, F_SETFL, O_NONBLOCK);
    char port[8];
    snprintf(port, sizeof port, "%d", ntohs(sa.sin_port));
    CHECK(A.app.command("set", {{"logProto", "3"}, {"logHost", "127.0.0.1"}, {"logPort", port}}).find("true") != std::string::npos);

    if (!clk::valid()) CHECK(A.app.command("txen", {{"v", "1"}}).find("Clock not set") != std::string::npos);   // refuses without a clock
    clk::setUtcMs(T0 + 3000, "test");
    A.app.command("mode", {{"m", mode}});
    B.app.command("mode", {{"m", mode}});
    A.app.command("band", {{"hz", "7074000"}});
    runSim(A, B, 2, slotLen, slowB);
    CHECK(A.freq == 7074000 && A.dataMode == 1);                 // band change reached the radio as USB-D
    CHECK(A.app.command("txen", {{"v", "1"}}).find("true") != std::string::npos);
    CHECK(B.app.command("txen", {{"v", "1"}}).find("true") != std::string::npos);
    CHECK(B.pttLog.empty());

    int secs = (int)(slotLen * 9 / 1000);
    for (int i = 0; i < secs; i += 5) {                          // an operator clicking keeps the watchdog happy
        runSim(A, B, 5, slotLen, slowB);
        A.app.command("ping", {});
        B.app.command("ping", {});
    }
    std::string la = slurp(A.app.logPath()), lb = slurp(B.app.logPath());
    printf("A log: %s", la.c_str() + (la.find("<EOH>") == std::string::npos ? 0 : la.find("<EOH>") + 6));
    printf("B log: %s", lb.c_str() + (lb.find("<EOH>") == std::string::npos ? 0 : lb.find("<EOH>") + 6));
    auto count = [](const std::string& s) { int n = 0; for (size_t p = 0; (p = s.find("<EOR>", p)) != std::string::npos; p++) n++; return n; };
    CHECK(count(la) == 1 && count(lb) == 1);                     // one QSO each, no duplicates, no re-calling
    // automatic level: Settings 30 % puts ALC in the red (170); it settles inside the zone, not at zero
    printf("auto TX level A %.1f %%, B %.1f %% (%s)\n", A.app.txLevelNow(), B.app.txLevelNow(), mode);
    bool steady = !strcmp(mode, "FT8") || !strcmp(mode, "FT4");
    if (!steady) {                                               // FT-CW / PSK31 never move the level
        CHECK(A.app.txLevelNow() == 30.0f && B.app.txLevelNow() == 30.0f);
    } else {
    CHECK(A.app.txLevelNow() >= 18.0f && A.app.txLevelNow() <= 24.4f);
    CHECK(B.app.txLevelNow() >= 18.0f && B.app.txLevelNow() <= 24.4f);
    }
    if (steady && !strcmp(mode, "FT8")) {                        // the TX offset survives a restart
        A.app.command("txfreq", {{"hz", "1234"}});
        runSim(A, B, 10, slotLen, slowB);                          // saved a few seconds later
        App again;
        again.begin(da);
        CHECK(again.cfg.txFreq == 1234);
    }
    if (steady) {   // the learned level survives a restart
        App again;
        again.begin(da);
        std::string saved = slurp(da + "/alc.txt");
        printf("alc.txt: %s", saved.c_str());
        size_t bar = saved.find(" 40m|");
        CHECK(bar != std::string::npos);
        std::string key = saved.substr(0, bar + 4);
        CHECK(fabsf(again.alcLearned(key) - A.app.txLevelNow()) < 0.2f);
    }
    CHECK(adifField(la, "CALL") == "K1ABC" && adifField(la, "GRIDSQUARE") == "FN42" && adifField(la, "BAND") == "40m");
    CHECK(adifField(lb, "CALL") == "W9XYZ" && adifField(lb, "GRIDSQUARE") == "EN37");
    CHECK(adifField(la, "RST_SENT") == adifField(lb, "RST_RCVD") && adifField(lb, "RST_SENT") == adifField(la, "RST_RCVD"));
    CHECK(adifField(la, "QSO_DATE") == "20261110" && adifField(la, "STATION_CALLSIGN") == "W9XYZ");
    CHECK(adifField(la, "OPERATOR") == "K9OP" && adifField(la, "MY_SIG") == "POTA" && adifField(la, "MY_SIG_INFO") == "US-1234");
    CHECK(lb.find("OPERATOR") == std::string::npos && lb.find("MY_SIG") == std::string::npos);
    if (!strcmp(mode, "FT4")) CHECK(adifField(la, "MODE") == "MFSK" && adifField(la, "SUBMODE") == "FT4");
    else if (!strcmp(mode, "CW")) CHECK(adifField(la, "MODE") == "CW" && la.find("SUBMODE") == std::string::npos);
    else CHECK(adifField(la, "MODE") == "FT8");
    checkPtt(A, 0, slotLen, 300);
    checkPtt(B, 1, slotLen, slowB ? 1200 : 300);
    printf("A keyed %zu times, B keyed %zu times\n", A.pttLog.size() / 2, B.pttLog.size() / 2);
    CHECK(!A.ptt && !B.ptt);

    // WSJT-X format: heartbeat, then "QSO Logged" (type 5), then "Logged ADIF" (type 12)
    uint8_t pkt[1500];
    ssize_t n = recv(sock, pkt, sizeof pkt, 0);
    CHECK(n > 20 && pkt[0] == 0xAD && pkt[1] == 0xBC && pkt[7] == 3 && pkt[11] == 0);
    n = recv(sock, pkt, sizeof pkt, 0);
    CHECK(n > 40 && pkt[11] == 5);
    if (n > 40) {                                                // decode it the way a QDataStream reader would
        size_t o = 12;
        auto u32 = [&]() { uint32_t v = 0; for (int i = 0; i < 4 && o < (size_t)n; i++) v = (v << 8) | pkt[o++]; return v; };
        auto u64 = [&]() { uint64_t hi = u32(); return (hi << 32) | u32(); };
        auto str = [&]() { uint32_t l = u32(); std::string s; if (l != 0xFFFFFFFFu && o + l <= (size_t)n) { s.assign((char*)pkt + o, l); o += l; } return s; };
        auto when = [&]() { int64_t jd = (int64_t)u64(); uint32_t ms = u32(); uint8_t spec = pkt[o++]; CHECK(spec == 1);
                            return (jd - 2440588) * 86400000LL + ms; };
        CHECK(str() == "RigDeck");
        int64_t off = when();
        std::string call = str(), grid = str();
        uint64_t hz = u64();
        std::string md = str(), rs = str(), rr = str();
        str(); str(); str();                                     // power, comments, name
        int64_t on = when();
        str();
        std::string me = str(), myGrid = str();
        str(); str(); str();
        printf("type 5: %s %s %llu Hz %s sent %s rcvd %s, on %lld off %lld, me %s %s, %zu of %zd bytes\n", call.c_str(), grid.c_str(),
               (unsigned long long)hz, md.c_str(), rs.c_str(), rr.c_str(), (long long)on, (long long)off, me.c_str(), myGrid.c_str(), o, n);
        CHECK(call == "K1ABC" && grid == "FN42" && hz > 7074000 && hz < 7077000 && me == "W9XYZ" && myGrid == "EN37");
        CHECK(rs == adifField(la, "RST_SENT") && rr == adifField(la, "RST_RCVD") && o == (size_t)n);
        CHECK(on > 1794000000000LL && off >= on && off - on < 600000);
        CHECK(md == (!strcmp(mode, "FT4") ? "FT4" : (!strcmp(mode, "CW") ? "CW" : "FT8")));
    }
    n = recv(sock, pkt, sizeof pkt, 0);
    CHECK(n > 40 && pkt[11] == 12);
    if (n > 0) CHECK(std::string((char*)pkt, n).find("<CALL:5>K1ABC") != std::string::npos);
    // "Send unsent": contacts logged while forwarding was off go later; sent ones never twice
    {
        CHECK(A.app.stateJson(0, 0, false).find("\"unsent\":0") != std::string::npos);
        A.app.command("set", {{"logProto", "0"}});
        A.app.command("logqso", {{"call", "N0FLD"}, {"mode", "SSB"}, {"freq", "14.250"}});
        A.app.command("logqso", {{"call", "N0PRK"}, {"mode", "CW"}, {"freq", "7.030"}});
        CHECK(A.app.stateJson(0, 0, false).find("\"unsent\":2") != std::string::npos);
        A.app.command("set", {{"logProto", "2"}});
        std::string r = A.app.command("logsync", {});
        CHECK(r.find("\"queued\":2") != std::string::npos);
        CHECK(A.app.command("logsync", {}).find("\"queued\":2") == std::string::npos);   // already queued: not twice
        A.app.netOnce(); A.app.netOnce();
        std::string got;
        for (int k = 0; k < 6; k++) { ssize_t m = recv(sock, pkt, sizeof pkt, 0); if (m > 1) got += std::string((char*)pkt, m) + "\n"; }
        CHECK(got.find("N0FLD") != std::string::npos && got.find("N0PRK") != std::string::npos);
        CHECK(A.app.stateJson(0, 0, false).find("\"unsent\":0") != std::string::npos);
        CHECK(A.app.command("logsync", {}).find("\"queued\":0") != std::string::npos);
        App again;                                               // remembered across restarts
        again.begin(da);
        CHECK(again.stateJson(0, 0, false).find("\"unsent\":0") != std::string::npos);
    }
    close(sock);

    std::string js = A.app.stateJson(0, 0, true);
    FILE* f = fopen((std::string("test/out/state_") + tag + ".json").c_str(), "w");
    fputs(js.c_str(), f);
    fclose(f);
    CHECK(js.find("\"CQ W9XYZ EN37\"") != std::string::npos && js.find("apPass\"") == std::string::npos);

    // Log management: the archive got the same record; clearing the current log keeps the archive
    // and worked-before, and survives a restart.
    CHECK(count(slurp(B.app.archivePath())) == 1 && adifField(slurp(B.app.archivePath()), "CALL") == "W9XYZ");
    CHECK(B.app.command("clearlog", {}).find("\"ok\":false") != std::string::npos && count(slurp(B.app.logPath())) == 1);
    CHECK(B.app.command("clearlog", {{"confirm", "yes"}}).find("true") != std::string::npos);
    CHECK(slurp(B.app.logPath()).empty() && count(slurp(B.app.archivePath())) == 1);
    CHECK(B.app.stateJson(0, 0, false).find("\"log\":{\"n\":0,\"all\":1,\"behind\":false") != std::string::npos);
    {
        App again;
        again.begin(db);
        again.radio.freq = 14074000;                 // station B never changed band
        if (strcmp(mode, "FT8")) again.command("mode", {{"m", mode}});     // worked before = same band and mode
        CHECK(again.seq.workedBefore("W9XYZ") && !again.seq.workedBefore("N0CALL"));
        CHECK(again.stateJson(0, 0, false).find("\"log\":{\"n\":0,\"all\":1") != std::string::npos);
        CHECK(again.command("eraselogs", {{"confirm", "yes"}}).find("true") != std::string::npos);
        CHECK(slurp(B.app.archivePath()).empty() && !again.seq.workedBefore("W9XYZ"));
        CHECK(again.stateJson(0, 0, false).find("\"log\":{\"n\":0,\"all\":0") != std::string::npos);
    }

    // Halt must unkey at once, mid-transmission.
    size_t before = A.pttLog.size();
    for (int i = 0; i < 4000 && !A.ptt; i++) runSim(A, B, 0, slotLen, slowB), simMs += 20, A.app.tick(), A.app.stateJson(0, 0, false);
    CHECK(A.ptt);
    runSim(A, B, 2, slotLen, slowB);
    CHECK(A.ptt);
    A.app.command("halt", {});
    simMs += 20; A.app.tick();
    simMs += 60; A.app.tick();
    CHECK(!A.ptt && A.pttLog.size() == before + 2);
    CHECK(!A.app.txActive());
    if (!strcmp(mode, "FT8") && !slowB) {
        // A radio whose ALC stays high whatever the audio (its own settings hold it up): RigDeck
        // lowers a little, sees no effect, then holds instead of running the audio down to nothing.
        float start = A.app.txLevelNow();
        A.alcFixed = 150;
        A.app.command("txen", {{"v", "1"}});
        A.app.command("cq", {});
        size_t keyed0 = A.pttLog.size();
        float mid = 0;
        for (int i = 0; i < 12; i++) {
            runSim(A, B, 15, slotLen, slowB);
            A.app.stateJson(0, 0, false);
            if (i == 5) mid = A.app.txLevelNow();
        }
        CHECK(A.pttLog.size() >= keyed0 + 8);                    // it did call CQ several times
        A.app.command("halt", {});
        runSim(A, B, 15, slotLen, slowB);
        float end = A.app.txLevelNow();
        printf("ALC stuck at 150: audio %.1f %% -> %.1f %%\n", start, end);
        CHECK(end >= start * 0.75f && end >= 30 * 0.12f);
        CHECK(end == mid);                                       // and then holds
        A.alcFixed = -1;
    }

    // Nobody watching for longer than the watchdog time: automatic transmit must switch itself off.
    CHECK(A.app.command("txen", {{"v", "1"}}).find("true") != std::string::npos);
    size_t keyed = A.pttLog.size();
    CHECK(A.app.stateJson(0, 0, false).find("\"wdLeft\":360,") != std::string::npos);
    for (int i = 0; i < 5 * 60; i += 10) {                       // a page that only polls is not an operator
        runSim(A, B, 10, slotLen, slowB);
        A.app.stateJson(0, 0, false);
        A.app.command("time", {{"ms", "1"}});
    }
    CHECK(A.pttLog.size() > keyed);                              // still calling CQ inside the window
    {
        std::string j = A.app.stateJson(0, 0, false);
        size_t p = j.find("\"wdLeft\":");
        int left = p == std::string::npos ? -9 : atoi(j.c_str() + p + 9);
        CHECK(left > 0 && left <= 60);                           // past half: the web light is yellow
    }
    runSim(A, B, 90, slotLen, slowB);
    keyed = A.pttLog.size();
    runSim(A, B, 60, slotLen, slowB);
    CHECK(A.pttLog.size() == keyed && !A.ptt);                   // watchdog (6 min) has stopped it
    CHECK(A.app.stateJson(0, 0, false).find("\"wd\":true") != std::string::npos);
}

// Talk (phone microphone): the first audio keys the radio, playing starts once 0.2 s is buffered, Stop and 0.6 s
// without audio unkey, and a radio not in a voice mode is refused.
static void talk() {
    printf("Talk: phone microphone to the radio\n");
    static Station S;
    S.init("test/out/talk", "AC9HP", "EM69", 0, 7);
    int16_t one[8] = {};
    CHECK(S.app.micData(one, 8) != "");                         // Talk off (the default): refused
    CHECK(S.app.command("set", {{"talkOn", "1"}}).find("\"ok\":true") != std::string::npos);
    for (int i = 0; i < 300; i++) { simMs += 20; S.app.tick(); }
    CHECK(S.app.radio.mode.load() == 1);                         // the fake radio answers USB
    int16_t pcm[800];
    for (int i = 0; i < 800; i++) pcm[i] = (int16_t)(10000 * sin(2 * M_PI * 1000 * i / 8000.0));
    auto peak = [&]() { int p = 0; for (int i = 0; i < 960; i++) p = std::max(p, abs((int)S.txBuf[i])); return p; };
    CHECK(S.app.micData(pcm, 800) == "");
    simMs += 20; S.app.tick();
    CHECK(S.app.micOn());
    for (int i = 0; i < 5; i++) { simMs += 20; S.app.tick(); }
    CHECK(S.ptt);
    S.app.txAudio48k(S.txBuf, 960);
    CHECK(peak() == 0);                                          // 0.1 s buffered: not playing yet
    CHECK(S.app.micData(pcm, 800) == "");
    S.app.txAudio48k(S.txBuf, 960);
    CHECK(peak() > 4000 && peak() <= 5100);                     // 10000 at the default level of 50 %
    S.app.micStop();
    simMs += 20; S.app.tick();
    CHECK(!S.app.micOn());
    for (int i = 0; i < 5; i++) { simMs += 20; S.app.tick(); }
    CHECK(!S.ptt);
    CHECK(S.app.micData(pcm, 800) == "");                       // again, then the page goes quiet
    simMs += 20; S.app.tick();
    CHECK(S.app.micOn());
    S.app.txAudio48k(S.txBuf, 960);
    CHECK(peak() == 0);                                          // nothing left over from the first Talk
    simMs += 700; S.app.tick();
    CHECK(!S.app.micOn());
    S.app.radio.mode = 3;                                        // CW: refused
    CHECK(S.app.micData(pcm, 800) != "");
    simMs += 20; S.app.tick();
    CHECK(!S.app.micOn());
}

int main() {
    clk::init(mono);
    mkdir("test/out", 0755);
    scenario("FT8: auto CQ station meets auto hunt station", "FT8", 15000, false, "ft8");
    scenario("FT8: station B's decoder is slow (late starts)", "FT8", 15000, true, "slow");
    scenario("FT4", "FT4", 7500, false, "ft4");
    scenario("FT-CW: the same contact in 40 wpm Morse", "CW", 15000, false, "cw");
    scenario("FT-CW with a slow decoder (whole message sent late)", "CW", 15000, true, "cwslow");
    talk();
    printf(fails ? "t_qso: %d of %d FAILED\n" : "t_qso: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
