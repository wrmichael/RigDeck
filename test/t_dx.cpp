// DX hours: cty.dat lookups, the time windows, grey line, and Auto hunt taking only new DXCC entities.
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <sys/stat.h>
#include <dirent.h>
#include "app.h"
#include "clock.h"
#include "dxhours.h"

static int checks = 0, fails = 0;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static int64_t simMs = 0;
static int64_t mono() { return simMs; }

static void cleanDir(const char* d) {
    if (DIR* dd = opendir(d)) {
        std::vector<std::string> names;
        while (dirent* e = readdir(dd)) if (e->d_name[0] != '.') names.push_back(e->d_name);
        closedir(dd);
        for (auto& n : names) remove((std::string(d) + "/" + n).c_str());
    }
}
static bool okr(const std::string& r) { return r.find("\"ok\":true") != std::string::npos; }

// A few records in cty.dat's layout (written for this test, not copied from the file).
static const char* kCty =
    "United States:            05:  08:  NA:   37.60:    91.87:     5.0:  K:\n"
    "    AA,AB,AC,K,N,W,=KG4ABC;\n"
    "Guantanamo Bay:           08:  11:  NA:   20.00:    75.00:     5.0:  KG4:\n"
    "    KG4;\n"
    "Hawaii:                   31:  61:  OC:   21.12:   157.48:    10.0:  KH6:\n"
    "    AH6,KH6,NH6,WH6,=W1AW/KH6;\n"
    "Canada:                   05:  09:  NA:   44.35:    78.75:     5.0:  VE:\n"
    "    VA,VE,VO1(5),VY0[4];\n"
    "Japan:                    25:  45:  AS:   36.40:  -138.38:    -9.0:  JA:\n"
    "    JA,JE,JR;\n"
    "Fed. Rep. of Germany:     14:  28:  EU:   51.00:   -10.00:    -1.0:  DL:\n"
    "    DA,DL;\n"
    "Azerbaijan:               21:  29:  AS:   40.45:   -47.37:    -4.0:  4J:\n"
    "    4J,4K;\n"
    "Philippines:              27:  50:  OC:   13.00:  -122.00:    -8.0:  4I:\n"
    "    4D,4E,4F,4G,4H,4I;\n"
    "Bouvet:                   38:  67:  AF:  -54.42:    -3.38:    -1.0:  3Y/b:\n"
    "    =3Y/LB5SH;\n"
    "Not DXCC:                 14:  28:  EU:   51.00:   -10.00:    -1.0:  *DL0X:\n"
    "    DL0X;\n";

static int64_t utc(int y, int mo, int d, int h, int mi) {
    struct tm tm = {};
    tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d; tm.tm_hour = h; tm.tm_min = mi;
    return (int64_t)timegm(&tm) * 1000;
}

int main() {
    clk::init(mono);
    simMs = 1000000;

    // ---- cty.dat
    CtyDat c;
    CHECK(!c.ok() && c.lookup("W1ABC") == -1);
    CHECK(c.loadText(kCty));
    CHECK(c.entities() == 9);                                         // the '*' one is left out
    auto ent = [&](const char* call) { return c.prefix(c.lookup(call)); };
    CHECK(ent("W1ABC") == "K");
    CHECK(ent("ac9hp") == "K");
    CHECK(ent("KH6ABC") == "KH6");
    CHECK(ent("W1ABC/KH6") == "KH6");
    CHECK(ent("KH6/W1ABC") == "KH6");
    CHECK(ent("W1AW/KH6") == "KH6");                                  // exact entry with '/'
    CHECK(ent("VE3/W1ABC/P") == "VE");
    CHECK(ent("W1ABC/P") == "K");
    CHECK(ent("W1ABC/4") == "K");
    CHECK(ent("W1AW/4KY") == "K" && ent("W1AW/4GA") == "K");   // state tags, not 4K / 4G
    CHECK(ent("4K6AB") == "4J" && ent("4G1ABC") == "4I" && ent("W1ABC/4K") == "4J");   // real Azerbaijan / Philippines
    CHECK(c.lookup("W1ABC/MM") == -1);
    CHECK(ent("KG4AB") == "KG4");                                     // 2 letters: Guantanamo
    CHECK(ent("KG4ABD") == "K");                                      // 3 letters: USA
    CHECK(ent("KG4ABC") == "K");
    CHECK(ent("VO1AA") == "VE");                                      // "(5)" after a prefix is cut off
    CHECK(ent("3Y/LB5SH") == "3Y/b" && c.name(c.lookup("3Y/LB5SH")) == "Bouvet");
    CHECK(ent("DL0XYZ") == "DL");                                     // WAE-only entity: back to DL
    CHECK(c.cont(c.lookup("JA1ZZ")) == "AS");
    CHECK(c.lookup("<JR1AAA>") == c.lookup("JA1ZZ"));
    CHECK(c.lookup("Q1ZZZ") == -1);
    {
        const char* real = getenv("CTY_DAT");                         // optional: the real file
        CtyDat r;
        if (real && r.load(real)) {
            printf("    real cty.dat: %zu entities, %zu prefixes\n", r.entities(), r.prefixes());
            CHECK(r.entities() > 300);
            CHECK(r.name(r.lookup("AC9HP")) == "United States");
            CHECK(r.name(r.lookup("JA1ABC")) == "Japan");
            CHECK(r.name(r.lookup("W1ABC/KH6")) == "Hawaii");
            CHECK(r.name(r.lookup("EA8/DL1ABC")) == "Canary Islands");
        }
    }

    // ---- windows
    std::vector<DxWindow> w;
    std::string err;
    CHECK(parseDxWindows("Mon-Fri 22:00-02:00, Sat Sun 12:00-16:00, 0600-0800", w, err) && w.size() == 3);
    CHECK(w[0].days == 0x1f && w[0].start == 22 * 60 && w[0].end == 120);
    CHECK(w[1].days == 0x60 && w[2].days == 0x7f && w[2].start == 360);
    CHECK(parseDxWindows("Mon, Wed 22:00-24:00", w, err) && w.size() == 1 && w[0].days == 0x05 && w[0].end == 1440);
    CHECK(parseDxWindows("Fri-Mon 01:00-02:00", w, err) && w[0].days == 0x71);
    CHECK(parseDxWindows("", w, err) && w.empty());
    CHECK(!parseDxWindows("Mon 25:00-02:00", w, err) && !err.empty());
    CHECK(!parseDxWindows("Funday 10:00-11:00", w, err));
    CHECK(!parseDxWindows("10:00-10:00", w, err));
    CHECK(!parseDxWindows("Mon", w, err));

    DxPlan p;
    parseDxWindows("Mon-Fri 22:00-02:00", p.win, err);
    // 2026-12-14 is a Monday
    DxNow n = dxNow(p, utc(2026, 12, 14, 23, 0));
    CHECK(n.active && n.until == utc(2026, 12, 15, 2, 0));
    n = dxNow(p, utc(2026, 12, 15, 1, 59));                           // Tuesday morning: Monday's window
    CHECK(n.active);
    n = dxNow(p, utc(2026, 12, 15, 2, 0));
    CHECK(!n.active && n.next == utc(2026, 12, 15, 22, 0));
    n = dxNow(p, utc(2026, 12, 19, 12, 0));                           // Saturday: next is Monday 22:00
    CHECK(!n.active && n.next == utc(2026, 12, 21, 22, 0));
    n = dxNow(p, utc(2026, 12, 20, 1, 0));                            // Sunday 01:00: Saturday has no window
    CHECK(!n.active);
    n = dxNow(p, utc(2026, 12, 19, 1, 0));                            // Saturday 01:00: Friday's window
    CHECK(n.active);

    // ---- grey line (EN61, about 41.5 N 87 W)
    int64_t r, s;
    bool hr, hs;
    sunTimes(utc(2026, 6, 21, 0, 0), 41.5, -87.0, r, hr, s, hs);    // sunrise ~10:15 UTC; sunset ~01:30 UTC (of the 21st)
    CHECK(hr && hs);
    CHECK(llabs(r - utc(2026, 6, 21, 10, 15)) < 15 * 60000);
    CHECK(llabs(s - utc(2026, 6, 21, 1, 30)) < 15 * 60000);
    sunTimes(utc(2026, 12, 21, 0, 0), 41.5, -87.0, r, hr, s, hs);    // ~13:15 and ~22:25 UTC
    CHECK(llabs(r - utc(2026, 12, 21, 13, 15)) < 15 * 60000);
    CHECK(llabs(s - utc(2026, 12, 21, 22, 25)) < 15 * 60000);
    sunTimes(utc(2026, 6, 21, 0, 0), 78.0, 15.0, r, hr, s, hs);      // Svalbard in June: no sunset
    CHECK(!hr && !hs);
    DxPlan g;
    g.grey = true; g.greyMin = 30; g.havePos = true; g.lat = 41.5; g.lon = -87.0;
    n = dxNow(g, utc(2026, 12, 21, 13, 10));
    CHECK(n.active && n.until > utc(2026, 12, 21, 13, 30));
    n = dxNow(g, utc(2026, 12, 21, 18, 0));
    CHECK(!n.active && n.next > utc(2026, 12, 21, 21, 40) && n.next < utc(2026, 12, 21, 22, 10));

    // ---- App: settings, the index from the log, Auto hunt
    const char* dd = "test/out/dx_data";
    const char* dl = "test/out/dx_card";
    mkdir("test/out", 0755); mkdir(dd, 0755); mkdir(dl, 0755); cleanDir(dd); cleanDir(dl);
    clk::setUtcMs(utc(2026, 12, 14, 23, 0), "test");                // Monday 23:00 UTC
    {
        App a;
        a.begin(dd, dl);
        CHECK(okr(a.command("set", {{"call", "AC9HP"}, {"grid", "EN61"}})));
        CHECK(!okr(a.command("set", {{"dxWin", "Mon 25:00-01:00"}})));
        CHECK(okr(a.command("set", {{"dxOn", "1"}, {"dxWin", "Mon-Fri 22:00-02:00\nSat 12:00-14:00"}})));
        CHECK(a.cfg.dxWin == "Mon-Fri 22:00-02:00,Sat 12:00-14:00");
        a.radio.freq = 14074000;
        CHECK(okr(a.command("logqso", {{"call", "JA1AAA"}})));   // Japan on 20 m FT8
        a.radio.freq = 7074000;                                         // (logqso without a mode logs the radio's band)
        CHECK(okr(a.command("logqso", {{"call", "DL1AAA"}})));          // Germany on 40 m only
        a.radio.freq = 14074000;
        a.dxWork();                                                     // no cty.dat yet: says so, stays off
        App::UiState u;
        a.uiState(u);
        CHECK(u.dxOn && !u.dxAct && u.dxMsg.find("cty.dat") != std::string::npos);
        CHECK(a.stateJson(0, 0, false, 0).find("\"dxh\":") != std::string::npos);

        CHECK(okr(a.command("set", {{"opMode", "2"}})));                // Auto hunt
        a.seq.txEnabled = true;
        std::vector<Decode> dec(2);
        dec[0].text = "CQ JA1BBB PM95"; dec[0].snr = 5;                 // Japan: worked here
        dec[1].text = "CQ DL2BBB JO62"; dec[1].snr = -10;              // Germany: new on 20 m
        a.seq.onDecodes(dec, 0);
        CHECK(a.seq.dxCall == "JA1BBB");                                // without cty.dat: as usual (strongest)
        a.seq.clearQso();

        if (FILE* f = fopen((std::string(dl) + "/cty.dat").c_str(), "w")) { fputs(kCty, f); fclose(f); }
        a.dxWork();
        a.uiState(u);
        CHECK(u.dxAct && u.dxMsg.empty() && u.dxUntil == utc(2026, 12, 15, 2, 0));
        a.seq.onDecodes(dec, 0);
        CHECK(a.seq.dxCall == "DL2BBB");                                // only the new entity
        a.seq.clearQso();
        std::vector<Decode> only(1, dec[0]);
        a.seq.onDecodes(only, 0);
        CHECK(a.seq.dxCall.empty());                                    // nothing new heard: stay quiet

        // decodes from a new entity are marked
        std::string st = a.stateJson(0, 0, false, 0);
        CHECK(st.find("\"cty\":9") != std::string::npos && st.find("\"act\":true") != std::string::npos);

        // a contact logged now counts at once
        CHECK(okr(a.command("logqso", {{"call", "DL3CCC"}})));
        a.seq.onDecodes(dec, 0);
        CHECK(a.seq.dxCall.empty());

        // outside the window: Auto hunt as usual
        clk::setUtcMs(utc(2026, 12, 15, 12, 0), "test");
        a.dxWork();
        a.uiState(u);
        CHECK(!u.dxAct && u.dxNext == utc(2026, 12, 15, 22, 0));
        a.seq.onDecodes(only, 0);
        CHECK(a.seq.dxCall == "JA1BBB");
        a.seq.clearQso();

        // the log reloaded (edit / switch): built again from the files, same answer
        clk::setUtcMs(utc(2026, 12, 15, 23, 0), "test");
        CHECK(okr(a.command("set", {{"call", "W9AIM"}})));              // another station call: its own (empty) log
        a.dxWork();
        a.seq.onDecodes(only, 0);
        CHECK(a.seq.dxCall == "JA1BBB");                                // Japan not worked by W9AIM
        a.seq.clearQso();
        CHECK(okr(a.command("set", {{"call", "AC9HP"}})));
        a.dxWork();
        a.seq.onDecodes(dec, 0);
        CHECK(a.seq.dxCall.empty());                                    // AC9HP: both worked on 20 m

        // switched off: Auto hunt as usual
        CHECK(okr(a.command("set", {{"dxOn", "0"}})));
        a.dxWork();
        a.seq.onDecodes(only, 0);
        CHECK(a.seq.dxCall == "JA1BBB");
    }

    printf("t_dx: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
