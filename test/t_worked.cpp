// Shared worked-before list: the index, the list file, master <-> copy sync, claims, the per-call question.
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include "app.h"
#include "clock.h"
#include "worked.h"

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

// One sync round of a copy against a master, the way main/ does it over HTTP.
static bool syncOnce(App& copy, App& master, const std::string& unit) {
    App::WlSync s;
    if (!copy.wlSyncPlan(s)) return false;
    App::WlResult r;
    r.ok = true;
    if (!s.queued.empty()) r.queuedSent = master.wlAdd(s.call, s.queued).compare(0, 3, "OK ") == 0;
    r.since = master.wlSince(s.call, s.epoch, s.seq, 3);               // small pages, to test paging
    r.claims = master.wlClaim(unit, s.claim);
    return copy.wlSyncDone(s, r);
}

int main() {
    clk::init(mono);
    simMs = 1000000;
    clk::setUtcMs(1797300000000LL, "test");                           // 2026-12-15

    // ---- pieces
    CHECK(workedMode("MFSK", "FT4") == "FT4");
    CHECK(workedMode("FT8", "") == "FT8");
    CHECK(workedMode("SSB", "USB") == "SSB");
    CHECK(workedMode("USB", "") == "SSB");
    CHECK(workedMode("PSK", "PSK31") == "PSK31");
    CHECK(workedKey("k1abc ", "20M", "ft8") == "K1ABC|20m|FT8");
    CHECK(isOneByOne("K9A") && isOneByOne("n0p") && !isOneByOne("AC9HP") && !isOneByOne("W9AIM"));
    CHECK(workedCutoff(20261215, 0, 'y') == 0);
    CHECK(workedCutoff(20261215, 1, 'y') == 20251215);
    CHECK(workedCutoff(20261215, 6, 'm') == 20260615);
    CHECK(workedCutoff(20260331, 1, 'm') == 20260228);
    CHECK(workedCutoff(20260105, 30, 'd') == 20251206);
    {
        WorkedIndex ix;
        ix.bulkAdd("A|20m|FT8", 20200101);
        ix.bulkAdd("A|20m|FT8", 20240101);
        ix.bulkAdd("B|40m|CW", 20230505);
        ix.finish();
        CHECK(ix.size() == 2 && ix.date("A|20m|FT8") == 20240101 && ix.date("C|20m|FT8") == 0);
        CHECK(!ix.insert("A|20m|FT8", 20220101) && ix.insert("A|20m|FT8", 20250101) && ix.date("A|20m|FT8") == 20250101);
        CHECK(ix.insert("C|20m|FT8", 20250101) && ix.size() == 3);
    }

    // ---- two units: master (home) and copy (mobile), both AC9HP
    const char* dm = "test/out/wl_master";
    const char* dc = "test/out/wl_copy";
    mkdir("test/out", 0755); mkdir(dm, 0755); mkdir(dc, 0755); cleanDir(dm); cleanDir(dc);
    {
        App m; m.begin(dm);
        CHECK(okr(m.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"wlRole", "1"}})));
        CHECK(m.stateJson(0, 0, false, 0).find("\"wl\":\"AC9HP\"") != std::string::npos);   // asks: use the shared list?
        CHECK(m.wlAdd("AC9HP", "K1ABC,20m,FT8,20250101\n").compare(0, 3, "ERR") == 0);    // not yet
        CHECK(okr(m.command("bootask", {{"item", "wl"}, {"v", "yes"}})));
        CHECK(m.stateJson(0, 0, false, 0).find("\"wl\":\"AC9HP\"") == std::string::npos);

        // the import (the browser sends compact lines)
        std::string r = m.wlAdd("ac9hp", "K1ABC,20m,FT8,20250101\nK1ABC,20m,FT8,20240101\nDL1XX,20m,FT4,20260101\nJA1ZZ,15m,FT8,20100101\nbad line\n");
        CHECK(r.compare(0, 6, "OK 3 3") == 0);
        CHECK(m.wlAdd("AC9HP", "K1ABC,20m,FT8,20250101\n").compare(0, 6, "OK 0 3") == 0);   // again: nothing new
        CHECK(m.wlAdd("W9AIM", "K1ABC,20m,FT8,20250101\n").compare(0, 3, "ERR") == 0);

        App c; c.begin(dc);
        CHECK(okr(c.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"wlRole", "2"}, {"wlMaster", "192.168.68.50"}})));
        CHECK(okr(c.command("bootask", {{"item", "wl"}, {"v", "yes"}})));
        // first join: all of it, in pages
        int rounds = 1;
        while (syncOnce(c, m, "mobile") && rounds < 10) rounds++;
        CHECK(rounds == 1);                                           // 3 entries, pages of 3: all in one
        App::WlSync s;
        CHECK(c.wlSyncPlan(s) && s.seq == 3);
        std::string st = c.stateJson(0, 0, false, 0);
        CHECK(st.find("\"n\":3") != std::string::npos);

        // worked before, with band and mode
        c.radio.freq = 14074000;
        CHECK(c.uiWorked("K1ABC"));
        CHECK(!c.uiWorked("DL1XX"));                                  // FT4 there, FT8 here
        c.radio.freq = 7074000;
        CHECK(!c.uiWorked("K1ABC"));                                  // another band
        c.radio.freq = 14074000;
        // "within 1 year": JA1ZZ in 2010 on 15 m no longer counts, K1ABC 2025-01-01 neither (older than 2025-12-15)
        CHECK(okr(c.command("set", {{"wlWithinN", "1"}, {"wlWithinU", "y"}})));
        CHECK(!c.uiWorked("K1ABC"));
        CHECK(okr(c.command("set", {{"wlWithinN", "2"}})));
        CHECK(c.uiWorked("K1ABC"));
        CHECK(okr(c.command("set", {{"wlWithinN", "0"}})));

        // the copy works someone while away: queued, sent at the next sync, then on the master
        CHECK(okr(c.command("logqso", {{"call", "VK2AAA"}, {"freq", "14.074"}})));
        CHECK(c.wlSyncPlan(s) && s.queued.find("VK2AAA,20m,FT8,") == 0);
        syncOnce(c, m, "mobile");
        m.radio.freq = 14074000;
        CHECK(m.uiWorked("VK2AAA"));
        CHECK(c.wlSyncPlan(s) && s.queued.empty() && s.seq == 4);
        // and the master's own contact reaches the copy
        CHECK(okr(m.command("logqso", {{"call", "ZL1BBB"}, {"freq", "14.074"}})));
        syncOnce(c, m, "mobile");
        CHECK(c.uiWorked("ZL1BBB"));

        // a new list on the master (another epoch): the copy starts again from nothing
        cleanDir(dm);
        CHECK(okr(m.command("set", {{"wlRole", "0"}})));
        CHECK(okr(m.command("set", {{"wlRole", "1"}})));
        CHECK(m.wlAdd("AC9HP", "PY1CCC,20m,FT8,20260101\n").compare(0, 6, "OK 1 1") == 0);
        CHECK(m.wlAdd("AC9HP", "PY1DDD,20m,FT8,20260101\nPY1EEE,20m,FT8,20260101\nPY1FFF,20m,FT8,20260101\n").compare(0, 6, "OK 3 4") == 0);
        int pages = 1;
        while (syncOnce(c, m, "mobile") && pages < 10) pages++;
        CHECK(pages == 2);                                            // 4 entries in pages of 3
        CHECK(c.uiWorked("PY1CCC") && c.uiWorked("PY1FFF"));
        CHECK(c.stateJson(0, 0, false, 0).find("\"n\":4,") != std::string::npos);

        // claims: the master names the copy's contact in progress to other units
        CHECK(m.wlClaim("mobile", "EA1DDD|20m|FT8").compare(0, 3, "OK\n") == 0);
        std::string other = m.wlClaim("portable", "");
        CHECK(other.find("EA1DDD|20m|FT8") != std::string::npos);
        CHECK(m.uiWorked("EA1DDD"));                                  // the master does not answer it either
        simMs += 130000;                                              // expired
        CHECK(!m.uiWorked("EA1DDD"));

        // a 1x1 special event call never uses the list and is not asked about; a club call asked: No
        CHECK(okr(c.command("set", {{"call", "K9A"}})));
        CHECK(c.stateJson(0, 0, false, 0).find("\"wl\":\"K9A\"") == std::string::npos);
        CHECK(!c.wlSyncPlan(s));
        CHECK(okr(c.command("set", {{"call", "W9AIM"}})));
        CHECK(c.stateJson(0, 0, false, 0).find("\"wl\":\"W9AIM\"") != std::string::npos);
        CHECK(okr(c.command("bootask", {{"item", "wl"}, {"v", "no"}})));
        CHECK(!c.wlSyncPlan(s));
        CHECK(okr(c.command("set", {{"call", "AC9HP"}})));             // remembered: no question, list back
        CHECK(c.stateJson(0, 0, false, 0).find("\"ask\"") == std::string::npos || c.stateJson(0, 0, false, 0).find("\"wl\":\"AC9HP\"") == std::string::npos);
        CHECK(c.wlSyncPlan(s));
        printf("    worked list: master %zu entries after the reset, copy rounds %d\n", (size_t)1, rounds);
    }

    printf("t_worked: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
