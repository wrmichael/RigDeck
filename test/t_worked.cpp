// Shared worked-before list: the index, the list file, master <-> copy sync, claims, the per-call question.
#include <cstdio>
#include <cstring>
#include <ctime>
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

    // ---- a big import: 300,000 entries in pieces of 2000, as the web page sends them
    {
        const char* db = "test/out/wl_big";
        mkdir("test/out", 0755); mkdir(db, 0755); cleanDir(db);
        WorkedList wl;
        wl.open(db, "AC9HP", 7);
        const char* bands[] = {"160m", "80m", "40m", "30m", "20m", "17m", "15m", "12m", "10m", "6m"};
        const char* modes[] = {"FT8", "FT4", "SSB", "CW"};
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        int added = 0;
        for (int chunk = 0; chunk < 150; chunk++) {
            std::string lines;
            for (int i = 0; i < 2000; i++) {
                int k = chunk * 2000 + i;
                char l[64];
                snprintf(l, sizeof l, "K%dX%c,%s,%s,2020%02d01\n", k / 40, 'A' + k % 26, bands[k % 10], modes[(k / 10) % 4], 1 + k % 12);
                lines += l;
            }
            added += wl.add(lines);
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
        CHECK(added > 250000 && wl.size() == (size_t)added);
        CHECK(wl.date("K0XA|160m|FT8") == 20200101);
        CHECK(s < 30);                                                 // a slow-down guard; the test folder is on the Windows disk under WSL (10 s was hit)
        printf("    import of 300,000 lines in 150 pieces: %d entries, %.2f s on this PC\n", added, s);
        WorkedList again;                                              // and loading the file at start-up
        again.open(db, "AC9HP", 9);
        CHECK(again.size() == wl.size() && again.lastSeq() == (uint32_t)added && again.epoch() == 7);
        // a copy asking for the entries after any number gets exactly those, from the right place in the file
        for (uint32_t from : {0u, 999u, 1000u, 1500u, 299999u, 300000u}) {
            std::string a = wl.since(from, 3), b2 = again.since(from, 3);
            uint32_t first = a.empty() ? 0 : (uint32_t)strtoul(a.c_str(), nullptr, 10);
            CHECK(a == b2);
            CHECK(from >= 300000u ? a.empty() : first == from + 1);
        }
        // a whole copy, in pages of 3000, as a copy fetches it
        const char* dcp = "test/out/wl_bigcopy";
        mkdir(dcp, 0755); cleanDir(dcp);
        WorkedList cp;
        cp.open(dcp, "AC9HP", 7);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        int pages = 0;
        while (cp.lastSeq() < wl.lastSeq() && pages < 200) { CHECK(cp.applyNumbered(wl.since(cp.lastSeq(), 3000))); pages++; }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        CHECK(pages == 100 && cp.size() == wl.size());
        printf("    a copy fetched it in %d pages: %.2f s on this PC\n", pages, (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
    }

    // ---- two units: master (home) and copy (mobile), both AC9HP
    const char* dm = "test/out/wl_master";
    const char* dc = "test/out/wl_copy";
    const char* dmc = "test/out/wl_master_card";               // the list lives on the card (the log folder)
    const char* dcc = "test/out/wl_copy_card";
    mkdir("test/out", 0755); mkdir(dm, 0755); mkdir(dc, 0755); cleanDir(dm); cleanDir(dc);
    mkdir(dmc, 0755); mkdir(dcc, 0755); cleanDir(dmc); cleanDir(dcc);
    {
        // no card: the list is not kept in the board's memory, and a copy left there is removed (the car unit,
        // 2027-01-02: 62,718 entries filled it, settings could not be saved)
        const char* dn = "test/out/wl_nocard";
        mkdir(dn, 0755); cleanDir(dn);
        { FILE* f = fopen("test/out/wl_nocard/worked_AC9HP.txt", "w"); fputs("K1ABC,20m,FT8,20250101\n", f); fclose(f); }
        App n; n.begin(dn);
        struct stat st;
        CHECK(stat("test/out/wl_nocard/worked_AC9HP.txt", &st) != 0);
        CHECK(okr(n.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"wlRole", "2"}, {"wlMaster", "192.168.68.50"}, {"wlCalls", "AC9HP"}})));
        std::string js = n.stateJson(0, 0, false, 0);
        CHECK(js.find("\"on\":false") != std::string::npos && js.find("needs a microSD card") != std::string::npos);
        CHECK(stat("test/out/wl_nocard/worked_AC9HP.txt", &st) != 0);
    }
    {
        App m; m.begin(dm, dmc);
        CHECK(okr(m.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"wlRole", "1"}})));
        CHECK(m.wlAdd("AC9HP", "K1ABC,20m,FT8,20250101\n").compare(0, 3, "ERR") == 0);    // AC9HP not listed yet
        CHECK(okr(m.command("set", {{"wlCalls", "ac9hp, AC9HP/M"}})));
        CHECK(m.stateJson(0, 0, false, 0).find("\"on\":true") != std::string::npos);

        // the import (the browser sends compact lines)
        std::string r = m.wlAdd("ac9hp", "K1ABC,20m,FT8,20250101\nK1ABC,20m,FT8,20240101\nDL1XX,20m,FT4,20260101\nJA1ZZ,15m,FT8,20100101\nbad line\n");
        CHECK(r.compare(0, 6, "OK 3 3") == 0);
        CHECK(m.wlAdd("AC9HP", "K1ABC,20m,FT8,20250101\n").compare(0, 6, "OK 0 3") == 0);   // again: nothing new
        CHECK(m.wlAdd("W9AIM", "K1ABC,20m,FT8,20250101\n").compare(0, 3, "ERR") == 0);

        App c; c.begin(dc, dcc);
        CHECK(okr(c.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"wlRole", "2"}, {"wlMaster", "192.168.68.50"}, {"wlCalls", "AC9HP"}})));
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
        cleanDir(dmc);                                                // the list file is on the card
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

        // only the listed calls use it: a club call or a 1x1 call does not, and nothing is asked
        CHECK(okr(c.command("set", {{"call", "W9AIM"}})));
        CHECK(!c.wlSyncPlan(s));
        CHECK(c.stateJson(0, 0, false, 0).find("\"ask\"") == std::string::npos);
        CHECK(okr(c.command("set", {{"call", "K9A"}})));
        CHECK(!c.wlSyncPlan(s));
        CHECK(okr(c.command("set", {{"call", "AC9HP"}})));
        CHECK(c.wlSyncPlan(s));
        CHECK(okr(c.command("set", {{"wlCalls", "AC9HP=0,W9AIM=1"}})));   // the earlier beta's form: =0 is off
        CHECK(!c.wlSyncPlan(s));
        CHECK(okr(c.command("set", {{"wlCalls", "AC9HP=1,W9AIM=0"}})));
        CHECK(c.wlSyncPlan(s));
        printf("    worked list: master %zu entries after the reset, copy rounds %d\n", (size_t)1, rounds);
    }

    printf("t_worked: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
