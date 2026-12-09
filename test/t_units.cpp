// Unit tests: CI-V framing, ADIF, WSJT-X datagram, settings, message parsing, sequencer logic.
#include "version.h"
#include "peers.h"
#include "civ.h"
#include "adif.h"
#include "settings.h"
#include "qso.h"
#include "clock.h"
#include "nmea.h"
#include "app.h"
#include "ftx.h"
#include <cstdio>
#include <cstring>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static int64_t fakeMono = 1000;
static int64_t mono() { return fakeMono; }

int main() {
    {   // stations finding each other on the home network
        std::string a = peers::announce("192.168.68.95", "AC9HP", "1.1.6-beta", "Mobile 705");
        CHECK(a == "RIGDECK1 192.168.68.95 AC9HP 1.1.6-beta Mobile 705");
        peers::Peer p;
        CHECK(peers::parse(a, p) && p.ip == "192.168.68.95" && p.call == "AC9HP" && p.ver == "1.1.6-beta" && p.name == "Mobile 705");
        CHECK(peers::parse(peers::announce("10.0.0.7", "", "", ""), p) && p.call.empty() && p.name.empty());
        CHECK(peers::parse(peers::announce("10.0.0.7", "W9AIM", "1.1.6", "<script>x\"y"), p) && p.name == "scriptxy");
        CHECK(!peers::parse("RIGDECK1 ?", p) && peers::isQuery("RIGDECK1 ?") && !peers::parse("RIGDECK1 300.1.1.1 A B C", p));
        CHECK(!peers::parse("hello", p) && !peers::parse("RIGDECK1 10.0.0.1", p));
        std::vector<peers::Peer> L;
        peers::Peer x; x.ip = "10.0.0.9"; peers::heard(L, x, 1000);
        x.ip = "10.0.0.2"; peers::heard(L, x, 2000);
        x.ip = "10.0.0.9"; x.name = "Shack"; peers::heard(L, x, 3000);
        CHECK(L.size() == 2 && L[0].ip == "10.0.0.2" && L[1].name == "Shack" && L[1].seenMono == 3000);
        peers::expire(L, 3000 + 1500, 2000);
        CHECK(L.size() == 1 && L[0].ip == "10.0.0.9");
    }
    {   // release numbers and the update notice
        using ver::parse; using ver::cmp;
        CHECK(parse("1.1.6").ok && !parse("1.1.6").beta && parse("1.1.6-beta").beta && !parse("dev").ok && !parse("1.2-rc1").ok);
        CHECK(cmp(parse("1.1.6"), parse("1.1.6-beta")) > 0 && cmp(parse("1.1.10"), parse("1.1.9")) > 0 && cmp(parse("1.2.0-beta"), parse("1.1.9")) > 0);
        std::string v, ch;
        CHECK(ver::offer("1.0.0", "1.1.0", "1.1.6-beta", false, v, ch) && v == "1.1.0" && ch == "stable");
        CHECK(ver::offer("1.0.0", "1.1.0", "1.1.6-beta", true, v, ch) && v == "1.1.6-beta" && ch == "beta");
        CHECK(!ver::offer("1.1.6-beta", "1.0.0", "1.1.6-beta", true, v, ch));        // up to date
        CHECK(ver::offer("1.1.6-beta", "1.1.6", "1.1.6-beta", false, v, ch) && v == "1.1.6");  // Stable of the same number
        CHECK(!ver::offer("1.1.6-beta", "1.0.0", "1.1.7-beta", false, v, ch));       // beta notice off
        CHECK(ver::offer("1.1.6-beta", "", "1.1.7-beta", true, v, ch) && v == "1.1.7-beta");    // Stable not reachable
        CHECK(!ver::offer("dev", "9.9.9", "9.9.9-beta", true, v, ch));
        CHECK(ver::offer("1.1.7", "1.2.0", "1.1.9-beta", true, v, ch) && v == "1.2.0");        // the newer Stable wins
    }

    clk::init(mono);
    // --- CI-V ---
    uint8_t b[5];
    civFreqToBcd(14074000, b);
    {                                                            // manual TX level remembered per radio
        Settings st;
        CHECK(st.levelFor("IC-7100") == -1);
        st.rememberLevel("IC-7100", 8);
        st.rememberLevel("No CAT", 45);
        st.rememberLevel("IC-7100", 9);
        CHECK(st.levelFor("IC-7100") == 9 && st.levelFor("No CAT") == 45 && st.levelFor("IC-705") == -1);
        CHECK(st.txLevels == "No CAT:45;IC-7100:9");
        Settings t;
        CHECK(t.set("txLevels", st.txLevels) && t.levelFor("No CAT") == 45);
        CHECK(!t.set("txLevels", "a=b"));
    }
    CHECK(b[0] == 0x00 && b[1] == 0x40 && b[2] == 0x07 && b[3] == 0x14 && b[4] == 0x00);
    CHECK(civBcdToFreq(b, 5) == 14074000);
    civFreqToBcd(432174550, b);
    CHECK(civBcdToFreq(b, 5) == 432174550);
    uint8_t lv[2] = {0x01, 0x20};
    CHECK(civBcdToInt(lv, 2) == 120);
    auto f = civBuild(0x88, 0xE0, 0x1C, {0x00, 0x01});
    const uint8_t pttOn[] = {0xFE, 0xFE, 0x88, 0xE0, 0x1C, 0x00, 0x01, 0xFD};
    CHECK(f.size() == sizeof pttOn && !memcmp(f.data(), pttOn, sizeof pttOn));

    Radio r;
    std::vector<std::vector<uint8_t>> sent;
    r.write = [&](const uint8_t* d, size_t n) { sent.emplace_back(d, d + n); return true; };
    // echo of our own command + garbage + a frequency reply split across two reads + a transceive broadcast
    const uint8_t rx1[] = {0xFE, 0xFE, 0x88, 0xE0, 0x03, 0xFD, 0x55, 0xFE, 0xFE, 0xE0, 0x88, 0x03, 0x00, 0x40};
    const uint8_t rx2[] = {0x07, 0x14, 0x00, 0xFD, 0xFE, 0xFE, 0x00, 0x88, 0x01, 0x01, 0x01, 0xFD,
                           0xFE, 0xFE, 0xE0, 0x88, 0x15, 0x02, 0x01, 0x20, 0xFD, 0xFE, 0xFE, 0xE0, 0x88, 0x1A, 0x06, 0x01, 0x01, 0xFD};
    CHECK(!r.connected());
    r.onRx(rx1, sizeof rx1);
    CHECK(r.freq == 0);
    r.onRx(rx2, sizeof rx2);
    CHECK(r.freq == 14074000 && r.mode == 1 && r.smeter == 120 && r.dataMode == 1 && r.connected());
    r.setFreq(7074000);
    r.ptt(true);                                   // must jump the queue
    fakeMono += 100; r.poll();
    CHECK(sent.size() == 1 && sent[0].size() == 8 && sent[0][4] == 0x1C && sent[0][6] == 0x01);
    fakeMono += 10; r.poll();
    CHECK(sent.size() == 1);                       // paced: nothing within 40 ms
    fakeMono += 50; r.poll();
    CHECK(sent.size() == 2 && sent[1][4] == 0x05 && sent[1][5] == 0x00 && sent[1][6] == 0x40 && sent[1][7] == 0x07 && sent[1][8] == 0x07);
    r.setRfPower(100);
    for (int i = 0; i < 5; i++) { fakeMono += 50; r.poll(); }
    bool pw = false;
    for (auto& s : sent) if (s[4] == 0x14 && s[5] == 0x0A) pw = (s[6] == 0x02 && s[7] == 0x55);
    CHECK(pw);

    // --- NMEA time ---
    {
        NmeaTime n;
        auto feed = [&](const char* s, int64_t t) { return n.feed((const uint8_t*)s, strlen(s), t); };
        auto withSum = [](std::string body) { unsigned char c = 0; for (char ch : body) c ^= (unsigned char)ch; char b[8]; snprintf(b, sizeof b, "*%02X\r\n", c); return "$" + body + b; };
        CHECK(NmeaTime::daysFromCivil(1970, 1, 1) == 0 && NmeaTime::daysFromCivil(2026, 11, 10) == 20767);
        std::string rmc = withSum("GPRMC,163900.00,A,3946.10,N,08609.50,W,0.0,0.0,101126,,,A");
        CHECK(!feed(rmc.substr(0, 20).c_str(), 5000));                      // split across two reads
        CHECK(feed(rmc.substr(20).c_str(), 5030));
        CHECK(n.utcMs() == 1794328740000LL && n.sentenceStartMono() == 5000);
        CHECK(feed(withSum("GNZDA,163901.50,10,11,2026,00,00").c_str(), 6000) && n.utcMs() == 1794328741500LL);
        CHECK(!feed(withSum("GPRMC,163902.00,V,,,,,,,101126,,,N").c_str(), 7000));  // no fix
        CHECK(!feed("$GPRMC,163900.00,A,3946.10,N,08609.50,W,0.0,0.0,101126,,,A*00\r\n", 8000));  // bad checksum
        CHECK(!feed(withSum("GPGGA,163903.00,3946.10,N,08609.50,W,1,08,1.0,250.0,M,,M,,").c_str(), 9000));  // no date in GGA
        {   // status for the GPS view: GGA, GSA, GSV (two systems), RMC speed
            const NmeaInfo& i = n.info();
            CHECK(i.fixQ == 1 && i.satsUsed == 8 && i.hdop > 0.95f && i.hdop < 1.05f && i.alt > 249 && i.alt < 251 && i.dataMono == 9000);
            feed(withSum("GNGSA,A,3,05,07,13,,,,,,,,,,1.9,1.0,1.6").c_str(), 9100);
            feed(withSum("GPGSV,3,1,11,05,60,100,40,07,45,200,38,13,30,300,35,15,10,050,20").c_str(), 9200);
            feed(withSum("GLGSV,2,1,06,65,50,100,30,66,40,200,28,67,20,300,25,68,10,050,15").c_str(), 9300);
            feed(withSum("GPGSV,3,2,11,16,60,100,40,18,45,200,38,20,30,300,35,21,10,050,20").c_str(), 9400);   // same count again
            CHECK(n.info().fixType == 3 && n.info().satsView == 17 && n.info().fixMono == 9100);
            std::string sys = n.info().talkers;
            CHECK(sys.find('P') != std::string::npos && sys.find('L') != std::string::npos && sys.find('N') == std::string::npos);
            feed(withSum("GPRMC,163904.00,A,3946.10,N,08609.50,W,12.5,90.0,101126,,,A").c_str(), 9500);
            CHECK(n.info().speedKn > 12.4f && n.info().fixMono == 9500);
            feed(withSum("GPGGA,163905.00,,,,,0,00,99.9,,M,,M,,").c_str(), 9600);                   // lost the fix
            CHECK(n.info().fixQ == 0 && n.info().satsUsed == 0 && n.info().fixMono == 9500);
        }

        // App: GPS sets the clock, allows for the sentence delay, and then outranks the browser.
        App a;
        a.begin("test/out");
        a.cfg.gpsClock = 1; a.cfg.gpsDelayMs = 150;
        fakeMono = 100000;
        a.command("time", {{"ms", "1794328000000"}});
        CHECK(std::string(clk::source()) == "browser");
        a.gpsRx((const uint8_t*)rmc.data(), rmc.size());
        CHECK(std::string(clk::source()) == "gps" && clk::utcMs() == 1794328740000LL + 150);
        fakeMono += 1000;
        a.command("time", {{"ms", "1794328000000"}});                       // browser may not override GPS
        CHECK(std::string(clk::source()) == "gps" && clk::utcMs() == 1794328741150LL);
        for (int i = 1; i <= 10; i++) {                                     // receiver consistently 60 ms later: clock follows gently
            char body[80];
            snprintf(body, sizeof body, "GPRMC,1639%02d.00,A,3946.10,N,08609.50,W,0.0,0.0,101126,,,A", i + 1);
            std::string s2 = withSum(body);
            fakeMono = 101000 + i * 1000 - 60;
            a.gpsRx((const uint8_t*)s2.data(), s2.size());
        }
        fakeMono = 111000;
        long long off = clk::utcMs() - (1794328740000LL + 150 + 11000);
        CHECK(off > 20 && off < 75);                                      // within the 25 ms dead band of the true 60
        a.cfg.gpsClock = 0;
        fakeMono += 120000;
        a.command("time", {{"ms", "1794329000000"}});                       // GPS off and stale: browser time accepted again
        CHECK(std::string(clk::source()) == "browser");
    }

    // --- ADIF ---
    CHECK(!strcmp(bandName(14074000), "20m") && !strcmp(bandName(50313000), "6m") && !strcmp(bandName(144174000), "2m") && !strcmp(bandName(432174000), "70cm") && !strcmp(bandName(13000000), ""));
    QsoRecord q;
    q.call = "K1ABC"; q.grid = "FN42"; q.mode = "FT8"; q.rstSent = "-12"; q.rstRcvd = "+03";
    q.myCall = "W9XYZ"; q.myGrid = "EN37"; q.freqHz = 14075500;
    q.startMs = 1794328740000LL;                   // 2026-11-10 16:39:00 UTC
    q.endMs = q.startMs + 75000;
    std::string rec = adifRecord(q);
    printf("%s\n", rec.c_str());
    CHECK(adifField(rec, "CALL") == "K1ABC" && adifField(rec, "GRIDSQUARE") == "FN42" && adifField(rec, "BAND") == "20m");
    CHECK(adifField(rec, "QSO_DATE") == "20261110" && adifField(rec, "TIME_ON") == "163900" && adifField(rec, "TIME_OFF") == "164015");
    CHECK(adifField(rec, "FREQ") == "14.075500" && adifField(rec, "RST_SENT") == "-12" && adifField(rec, "RST_RCVD") == "+03");
    CHECK(rec.find("<EOR>") == rec.size() - 5 && rec.find("SUBMODE") == std::string::npos);
    CHECK(rec.find("OPERATOR") == std::string::npos && rec.find("MY_SIG") == std::string::npos);   // not written unless set
    q.op = "K9OP"; q.mySig = "POTA"; q.mySigInfo = "US-1234";
    std::string rec2 = adifRecord(q);
    CHECK(adifField(rec2, "OPERATOR") == "K9OP" && adifField(rec2, "MY_SIG") == "POTA" && adifField(rec2, "MY_SIG_INFO") == "US-1234");
    CHECK(rec2.find("<MY_SIG_INFO:7>US-1234") != std::string::npos && adifField(rec2, "STATION_CALLSIGN") == "W9XYZ");
    {
        Settings st;
        CHECK(st.set("op", "k9op") && st.op == "K9OP" && !st.set("op", "not a call") && st.set("op", "") && st.op.empty());
        CHECK(st.set("mySigInfo", " us-1234 ") && st.mySigInfo == "US-1234" && st.set("mySigInfo", "US-1234,US-5678") && !st.set("mySigInfo", "<EOR>"));
        CHECK(st.mySig.empty() && st.set("mySig", "wwff") && st.mySig == "WWFF" && st.set("mySig", "") && st.mySig.empty());
    }
    auto pkt = wsjtxLoggedAdif("ID", "X<EOR>");
    const uint8_t hdr[] = {0xAD, 0xBC, 0xCB, 0xDA, 0, 0, 0, 3, 0, 0, 0, 12, 0, 0, 0, 2, 'I', 'D'};
    CHECK(pkt.size() > sizeof hdr + 4 && !memcmp(pkt.data(), hdr, sizeof hdr));
    uint32_t alen = (pkt[18] << 24) | (pkt[19] << 16) | (pkt[20] << 8) | pkt[21];
    CHECK(alen == pkt.size() - 22 && !memcmp(pkt.data() + pkt.size() - 6, "X<EOR>", 6));

    // --- settings ---
    Settings s;
    CHECK(s.set("call", " w9xyz ") && s.call == "W9XYZ" && !s.set("call", "NOPE") && !s.set("call", "W9 XYZ"));
    CHECK(s.set("grid", "en37") && s.grid == "EN37" && !s.set("grid", "ZZ99") && s.set("grid", "EN37ab"));
    CHECK(!s.set("apPass", "short") && s.set("apPass", "longenough") && !s.set("txFreq", "5000") && s.set("txFreq", "1234"));
    CHECK(s.set("civAddr", "0x88") && s.civAddr == 0x88 && !s.set("bogus", "1"));
    CHECK(s.set("rigName", "  Mobile 705 ") && s.rigName == "Mobile 705" && !s.set("rigName", "a/b") && !s.set("rigName", std::string(25, 'x')) && s.rigName == "Mobile 705");
    s.logHost = "192.168.4.2";
    CHECK(s.save("test/out/settings.txt"));
    Settings s2;
    CHECK(s2.load("test/out/settings.txt") && s2.call == "W9XYZ" && s2.apPass == "longenough" && s2.txFreq == 1234 && s2.logHost == "192.168.4.2" && s2.rigName == "Mobile 705");
    CHECK(s.json().find("longenough") == std::string::npos && s.json().find("\"call\":\"W9XYZ\"") != std::string::npos);

    // --- message parsing ---
    ParsedMsg p;
    CHECK(parseMsg("CQ K1ABC FN42", p) && p.kind == K_CQ && p.from == "K1ABC" && p.grid == "FN42" && p.cqTag.empty());
    CHECK(parseMsg("CQ DX K1ABC FN42", p) && p.kind == K_CQ && p.from == "K1ABC" && p.cqTag == "DX");
    CHECK(parseMsg("CQ K1ABC", p) && p.kind == K_CQ && p.from == "K1ABC" && p.grid.empty());
    CHECK(parseMsg("CQ POTA K1ABC/P", p) && p.from == "K1ABC/P" && p.cqTag == "POTA");
    CHECK(parseMsg("W9XYZ K1ABC -07", p) && p.kind == K_REPORT && p.report == -7 && p.to == "W9XYZ" && p.from == "K1ABC");
    CHECK(parseMsg("W9XYZ K1ABC R+12", p) && p.kind == K_RREPORT && p.report == 12);
    CHECK(parseMsg("W9XYZ K1ABC RR73", p) && p.kind == K_RR73);
    CHECK(parseMsg("W9XYZ K1ABC RRR", p) && p.kind == K_RRR);
    CHECK(parseMsg("W9XYZ K1ABC 73", p) && p.kind == K_73);
    CHECK(parseMsg("W9XYZ K1ABC FN42", p) && p.kind == K_GRID && p.grid == "FN42");
    CHECK(parseMsg("<W9XYZ> PJ4/K1ABC RR73", p) && p.to == "W9XYZ" && p.from == "PJ4/K1ABC" && p.kind == K_RR73);
    CHECK(parseMsg("W9XYZ K1ABC R FN42", p) && p.kind == K_OTHER);
    CHECK(!parseMsg("TNX", p));

    // --- sequencer: answering a CQ, with a lost message and a repeat ---
    Sequencer q1;
    std::vector<QsoLog> logs;
    q1.myCall = "W9XYZ"; q1.myGrid = "EN37"; q1.opMode = 0; q1.txEnabled = true;
    q1.now = [] { return (int64_t)1794311940000LL + fakeMono; };
    q1.onLog = [&](const QsoLog& l) { logs.push_back(l); };
    auto D = [](const char* t, int snr) { Decode d; d.text = t; d.snr = snr; return std::vector<Decode>{d}; };
    std::string tx;
    q1.callStation("K1ABC", "FN42", -9, 0);
    CHECK(!q1.nextTx(0, tx) && q1.nextTx(1, tx) && tx == "K1ABC W9XYZ EN37");
    q1.txDone();
    q1.onDecodes({}, 0);                                           // no reply: repeat
    CHECK(q1.nextTx(1, tx) && tx == "K1ABC W9XYZ EN37" && q1.retries == 1);
    q1.txDone();
    q1.onDecodes(D("W9XYZ K1ABC -15", -8), 0);
    CHECK(q1.nextTx(1, tx) && tx == "K1ABC W9XYZ R-09" && q1.rptRcvd == -15 && q1.retries == 0);
    q1.txDone();
    q1.onDecodes(D("W9XYZ K1ABC -15", -8), 0);                     // they did not copy: same again
    CHECK(q1.nextTx(1, tx) && tx == "K1ABC W9XYZ R-09");
    q1.txDone();
    q1.onDecodes(D("W9XYZ K1ABC RR73", -8), 0);
    CHECK(logs.size() == 1 && logs[0].call == "K1ABC" && logs[0].grid == "FN42" && logs[0].rptSent == -9 && logs[0].rptRcvd == -15);
    CHECK(q1.nextTx(1, tx) && tx == "K1ABC W9XYZ 73");
    q1.txDone();
    CHECK(!q1.nextTx(1, tx) && !q1.txEnabled && q1.dxCall.empty());   // manual mode stands by after the QSO

    // --- sequencer: running CQ, two callers, the missed-RR73 repeat, and giving up on a no-show ---
    Sequencer q2;
    logs.clear();
    q2.myCall = "W9XYZ"; q2.myGrid = "EN37"; q2.opMode = 1; q2.txEnabled = true; q2.maxRetries = 3;
    q2.now = q1.now;
    q2.onLog = [&](const QsoLog& l) { logs.push_back(l); };
    q2.startCq();
    CHECK(q2.nextTx(0, tx) && tx == "CQ W9XYZ EN37");
    q2.txDone();
    std::vector<Decode> two = D("W9XYZ K1ABC FN42", -12);
    { Decode d; d.text = "W9XYZ N0CALL DM79"; d.snr = -3; two.push_back(d); Decode e; e.text = "CQ VK2DEF QF56"; e.snr = 5; two.push_back(e); }
    q2.onDecodes(two, 1);
    CHECK(q2.dxCall == "N0CALL" && q2.nextTx(0, tx) && tx == "N0CALL W9XYZ -03");   // strongest caller first
    q2.txDone();
    q2.onDecodes(D("W9XYZ N0CALL R-11", -4), 1);
    CHECK(q2.nextTx(0, tx) && tx == "N0CALL W9XYZ RR73");
    q2.txDone();
    CHECK(logs.size() == 1 && logs[0].call == "N0CALL" && logs[0].rptRcvd == -11 && logs[0].grid == "DM79");
    CHECK(q2.nextTx(0, tx) && tx == "CQ W9XYZ EN37");                // straight back to CQ
    q2.onDecodes(D("W9XYZ N0CALL R-11", -4), 1);                   // they missed the RR73
    CHECK(q2.nextTx(0, tx) && tx == "N0CALL W9XYZ RR73");
    q2.txDone();
    CHECK(logs.size() == 1);                                         // not logged twice
    q2.onDecodes(D("W9XYZ K1ABC FN42", -12), 1);
    for (int i = 0; i < 3; i++) { CHECK(q2.nextTx(0, tx) && tx == "K1ABC W9XYZ -12"); q2.txDone(); q2.onDecodes({}, 1); }
    CHECK(q2.nextTx(0, tx) && tx == "CQ W9XYZ EN37" && logs.size() == 1);   // gave up after maxRetries
    q2.onDecodes(D("W9XYZ K1ABC 73", -12), 1);                      // stray 73: no reply
    CHECK(q2.nextTx(0, tx) && tx == "CQ W9XYZ EN37");

    // --- running CQ: a station answers straight away with an R-report (no report from us yet): ours goes first ---
    {
        Sequencer q;
        std::vector<QsoLog> rl;
        q.myCall = "AC9HP"; q.myGrid = "EM69"; q.opMode = 1; q.txEnabled = true;
        q.now = q1.now;
        q.onLog = [&](const QsoLog& l) { rl.push_back(l); };
        q.startCq();
        std::string t;
        CHECK(q.nextTx(0, t) && t == "CQ AC9HP EM69");
        q.txDone();
        q.onDecodes(D("AC9HP AA5HH R-14", -6), 1);
        CHECK(q.nextTx(0, t) && t == "AA5HH AC9HP R-06" && rl.empty());
        q.txDone();
        q.onDecodes(D("AC9HP AA5HH RR73", -6), 1);
        CHECK(rl.size() == 1 && rl[0].call == "AA5HH" && rl[0].rptRcvd == -14 && rl[0].rptSent == -6);
        CHECK(q.nextTx(0, t) && t == "AA5HH AC9HP 73");
    }

    // --- directed CQ: setting and message ---
    {
        Settings s;
        CHECK(s.set("cqTag", "pota") && s.cqTag == "POTA");
        CHECK(s.set("cqTag", "CQ DX") && s.cqTag == "DX");
        CHECK(s.set("cqTag", "291") && s.cqTag == "291");
        CHECK(!s.set("cqTag", "PARKS") && !s.set("cqTag", "P1") && !s.set("cqTag", "12") && s.cqTag == "291");
        CHECK(s.set("cqTag", "") && s.cqTag.empty());
        Sequencer q;
        q.myCall = "AC9HP"; q.myGrid = "EM69TS";
        q.cqTag = "POTA"; q.txEnabled = true;
        q.startCq();
        std::string t;
        CHECK(q.nextTx(0, t) && t == "CQ POTA AC9HP EM69");
        std::vector<uint8_t> tones;
        CHECK(ftxEncode(t, false, tones));
    }

    // --- sequencer: logging by hand when the other station fades out ---
    {
        Sequencer q;
        std::vector<QsoLog> fl;
        q.myCall = "W9XYZ"; q.myGrid = "EN37"; q.opMode = 1; q.txEnabled = true;
        q.now = q1.now;
        q.onLog = [&](const QsoLog& l) { fl.push_back(l); };
        CHECK(q.forceLog() == -1);                                   // nothing in progress
        q.callStation("K2AAA", "FN20", -7, 0);
        q.txDone();                                                  // only our grid went out
        CHECK(q.forceLog() == -2 && fl.empty());                     // no report either way: ignored
        q.onDecodes(D("W9XYZ K2AAA -14", -6), 0);                    // their report arrived, ours not sent yet
        CHECK(q.forceLog() == 0 && fl.size() == 1 && fl[0].partial && fl[0].call == "K2AAA" &&
              fl[0].rptRcvd == -14 && fl[0].rptSent == Sequencer::UNSET);
        CHECK(q.forceLog() == 1 && fl.size() == 1);                  // not twice
        q.startCq();
        q.txDone();
        q.onDecodes(D("W9XYZ N3BBB FM19", -10), 1);
        CHECK(q.nextTx(0, tx) && tx == "N3BBB W9XYZ -10");
        q.txDone();                                                  // our report went out, then they vanished
        q.onDecodes({}, 1);
        CHECK(q.forceLog() == 0 && fl.size() == 2 && fl[1].call == "N3BBB" && fl[1].rptSent == -10 &&
              fl[1].rptRcvd == Sequencer::UNSET && fl[1].grid == "FM19");
    }

    // --- sequencer: auto hunt skips directed CQs, worked stations and our own call ---
    Sequencer q3;
    q3.myCall = "W9XYZ"; q3.myGrid = "EN37"; q3.opMode = 2; q3.txEnabled = true;
    q3.now = q1.now;
    q3.workedBefore = [](const std::string& c) { return c == "K1ABC"; };
    std::vector<Decode> cqs;
    for (auto t : {"CQ K1ABC FN42", "CQ DX VK2DEF QF56", "CQ W9XYZ EN37", "CQ N0CALL DM79", "CQ G4AAA IO91"}) { Decode d; d.text = t; d.snr = (int)cqs.size() * 2 - 20; cqs.push_back(d); }
    cqs[0].snr = 20; cqs[1].snr = 19;
    q3.onDecodes(cqs, 1);
    CHECK(q3.dxCall == "G4AAA" && q3.dxGrid == "IO91" && q3.nextTx(0, tx) && tx == "G4AAA W9XYZ EN37");
    q3.txEnabled = false;
    Sequencer q4 = q3; q4.clearQso();
    q4.onDecodes(cqs, 1);
    CHECK(q4.dxCall.empty());                                        // TX disabled: do not start anything

    // --- auto hunt: parks (POTA, WWFF) once a day per band and mode; other directed CQs never ---
    {
        Sequencer q5;
        q5.myCall = "W9XYZ"; q5.myGrid = "EN37"; q5.opMode = 2; q5.txEnabled = true;
        q5.now = q1.now;
        q5.workedBefore = [](const std::string&) { return true; };        // worked them all before: parks still count
        q5.workedToday = [](const std::string& c) { return c == "K4PRK"; };
        std::vector<Decode> l;
        for (auto txt : {"CQ POTA K4PRK EM73", "CQ DX VK2DEF QF56", "CQ WWFF DL1FF JO62", "CQ SOTA W7SUM DM43"}) { Decode d; d.text = txt; d.snr = 10 - (int)l.size(); l.push_back(d); }
        q5.onDecodes(l, 1);
        CHECK(q5.dxCall == "DL1FF");                                     // K4PRK worked today; DX and SOTA left alone
        Sequencer q6 = q5; q6.clearQso();
        q6.workedToday = [](const std::string&) { return false; };
        q6.onDecodes(l, 1);
        CHECK(q6.dxCall == "K4PRK");
    }

    // --- POTA mode: after a QSO, wait for Next QSO ---
    {
        Sequencer s;
        s.myCall = "W9XYZ"; s.myGrid = "EN37"; s.opMode = 1; s.txEnabled = true; s.confirmEach = true;
        s.now = q1.now;
        int logs = 0;
        s.onLog = [&logs](const QsoLog&) { logs++; };
        s.startCq();
        std::string tx2;
        CHECK(s.nextTx(s.txParity, tx2) && tx2 == "CQ W9XYZ EN37");
        auto one = [&](const char* m, int par) { std::vector<Decode> l(1); l[0].text = m; l[0].snr = -5; s.onDecodes(l, par); };
        one("W9XYZ K1ABC FN42", 1);                                   // an answer to our CQ: worked automatically
        CHECK(s.dxCall == "K1ABC" && s.txMsg == 2);
        s.txDone();
        one("W9XYZ K1ABC R-07", 1);
        CHECK(s.txMsg == 4);
        s.txDone();                                                   // RR73 sent: logged, done
        CHECK(logs == 1 && s.waitNext && !s.nextTx(s.cqParity, tx2));  // no new CQ on its own
        one("W9XYZ N2BBB EN61", 1);                                   // a new caller: not answered while waiting
        CHECK(s.dxCall.empty() && s.waitNext);
        one("W9XYZ K1ABC R-07", 1);                                   // the last station repeating: answered
        CHECK(s.dxCall == "K1ABC" && !s.waitNext);
        s.txDone();
        CHECK(s.waitNext && logs == 1);                               // not logged twice
        s.nextQso();
        CHECK(!s.waitNext && s.nextTx(s.cqParity, tx2) && tx2 == "CQ W9XYZ EN37");
        // Auto hunt: after the QSO it does not call the next CQ until Next QSO
        Sequencer h = s; h.clearQso(); h.opMode = 2; h.waitNext = true;
        std::vector<Decode> cq(1); cq[0].text = "CQ G4AAA IO91"; cq[0].snr = -3;
        h.onDecodes(cq, 0);
        CHECK(h.dxCall.empty());
        h.nextQso();
        h.onDecodes(cq, 0);
        CHECK(h.dxCall == "G4AAA");
        // off (the default): straight back to CQ
        Sequencer o = s; o.confirmEach = false; o.startCq();
        o.onDecodes(std::vector<Decode>{[]{ Decode d; d.text = "W9XYZ K3CCC FM19"; return d; }()}, 1);
        o.txDone(); o.onDecodes(std::vector<Decode>{[]{ Decode d; d.text = "W9XYZ K3CCC R-09"; return d; }()}, 1);
        o.txDone();
        CHECK(!o.waitNext && o.txMsg == 6);
    }

    // --- dead man's switch: no new QSO, the one in progress is finished, then TX off ---
    {
        Sequencer s;
        s.myCall = "W9XYZ"; s.myGrid = "EN37"; s.opMode = 1; s.txEnabled = true;
        s.now = q1.now;
        s.onLog = [](const QsoLog&) {};
        s.startCq();
        auto one = [&](const char* m, int par) { std::vector<Decode> l(1); l[0].text = m; l[0].snr = -5; s.onDecodes(l, par); };
        one("W9XYZ K1ABC FN42", 1);
        CHECK(s.dxCall == "K1ABC");
        s.autoStop = true;                                            // internet lost mid-QSO
        s.txDone();
        one("W9XYZ K1ABC R-07", 1);
        CHECK(s.txMsg == 4 && s.txEnabled);                           // the QSO carries on
        s.txDone();
        CHECK(!s.txEnabled);                                          // ... and then TX is off
        s.txEnabled = true; s.startCq();
        one("W9XYZ N2BBB EN61", 1);                                   // a new caller is not answered
        CHECK(s.dxCall.empty());
    }

    // --- do-not-work list and answer priority ---
    {
        auto L = parseCallList("w1abc, XX9*\nK2XYZ");
        CHECK(L.size() == 3 && callListed(L, "W1ABC") && callListed(L, "W1ABC/P") && callListed(L, "VE3/W1ABC"));
        CHECK(callListed(L, "XX9ZZ") && callListed(L, "k2xyz") && !callListed(L, "W1ABD") && !callListed(L, "K1XX9"));
        CHECK(gridKm("EM69", "EM69") == 0 && gridKm("EM69", "JO01") > 6000 && gridKm("EM69", "bogus") == -1);
        auto P = parsePrio("dx,-weak,pota");
        CHECK(P.size() == PR_COUNT && P[0].rule == PR_DX && P[0].on && P[1].rule == PR_WEAK && !P[1].on && P[2].rule == PR_POTA);
        CHECK(prioText(parsePrio(prioText(P))) == prioText(P));
        Settings st;
        CHECK(st.set("dnw", "w1abc  k2xyz,XX9*") && st.dnw == "W1ABC,K2XYZ,XX9*" && !st.set("dnw", "W1*X") && !st.set("dnw", "W1 <b>"));

        auto mk = [](std::vector<std::pair<const char*, int>> v) {
            std::vector<Decode> out;
            for (auto& x : v) { Decode d; d.text = x.first; d.snr = x.second; out.push_back(d); }
            return out;
        };
        Sequencer h;                                                  // Auto hunt
        h.myCall = "W9XYZ"; h.myGrid = "EN37"; h.opMode = 2; h.txEnabled = true; h.now = [] { return (int64_t)0; };
        h.doNotWork = parseCallList("K1ABC");
        h.onDecodes(mk({{"CQ K1ABC FN42", 10}, {"CQ N0CALL DM79", -15}}), 0);
        CHECK(h.dxCall == "N0CALL");                                  // the listed station is skipped
        Sequencer h2 = h; h2.clearQso(); h2.doNotWork.clear();
        h2.onDecodes(mk({{"CQ K1ABC FN42", -20}, {"CQ POTA N0CALL DM79", -15}, {"CQ G4AAA IO91", 5}, {"CQ W9A EN61", -1}}), 0);
        CHECK(h2.dxCall == "G4AAA");                                  // priority off: the strongest
        Sequencer h3 = h2; h3.clearQso(); h3.prioOn = true; h3.prio = parsePrio("pota,dx,strong");
        h3.workedToday = [](const std::string&) { return false; };
        h3.onDecodes(mk({{"CQ K1ABC FN42", -20}, {"CQ POTA N0CALL DM79", -15}, {"CQ G4AAA IO91", 5}}), 0);
        CHECK(h3.dxCall == "N0CALL");                                 // POTA first
        Sequencer h4 = h3; h4.clearQso(); h4.prio = parsePrio("dx,weak");
        h4.onDecodes(mk({{"CQ K1ABC FN42", -20}, {"CQ JA1ZZZ PM95", 3}, {"CQ G4AAA IO91", 5}}), 0);
        CHECK(h4.dxCall == "JA1ZZZ");                                 // both DX: then the weaker
        Sequencer h5 = h3; h5.clearQso(); h5.prio = parsePrio("ses,strong");
        h5.onDecodes(mk({{"CQ K1ABC FN42", 9}, {"CQ W9A EN61", -12}}), 0);
        CHECK(h5.dxCall == "W9A");                                    // 1x1 special event call first
        Sequencer h6 = h3; h6.clearQso(); h6.prio = parsePrio("sota,pota");
        h6.onDecodes(mk({{"CQ POTA N0CALL DM79", 2}, {"CQ SOTA K7SUM DN31", -18}}), 0);
        CHECK(h6.dxCall == "K7SUM");                                  // CQ SOTA is answered too, and first here

        Sequencer c;                                                  // Auto CQ: two callers
        c.myCall = "W9XYZ"; c.myGrid = "EN37"; c.opMode = 1; c.txEnabled = true; c.now = h.now;
        c.doNotWork = parseCallList("N0CALL");
        c.startCq();
        c.onDecodes(mk({{"W9XYZ N0CALL DM79", 8}, {"W9XYZ K1ABC FN42", -14}}), 1);
        CHECK(c.dxCall == "K1ABC");                                   // the listed caller is ignored
        Sequencer c2 = c; c2.clearQso(); c2.doNotWork = parseCallList("K1ABC,N0CALL"); c2.startCq();
        c2.onDecodes(mk({{"W9XYZ N0CALL DM79", 8}, {"W9XYZ K1ABC FN42", -14}}), 1);
        CHECK(c2.dxCall.empty() && c2.txMsg == 6);                    // nobody to answer: keep calling CQ
    }

    printf(fails ? "t_units: %d of %d FAILED\n" : "t_units: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
