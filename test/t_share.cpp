// Shared items between units (App::sharedTime / sharedGet / sharedPut): the do-not-work list and the repeater list.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <dirent.h>
#include "app.h"
#include "clock.h"

static int fails = 0, checks = 0;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static int64_t simMs = 1000000;
static int64_t mono() { return simMs; }
static void cleanDir(const char* d) {
    if (DIR* dd = opendir(d)) {
        std::vector<std::string> names;
        while (dirent* e = readdir(dd)) if (e->d_name[0] != '.') names.push_back(e->d_name);
        closedir(dd);
        for (auto& n : names) remove((std::string(d) + "/" + n).c_str());
    }
}
static const char* kCsv =
    "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\n"
    "1,W9AAA,146.940000,-,0.600000,Tone,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\n";
static const char* kCsv2 =
    "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\n"
    "1,K9BBB,444.100000,+,5.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\n";

int main() {
    clk::init(mono);
    const char* d[4] = {"test/out/sh_a", "test/out/sh_a_card", "test/out/sh_b", "test/out/sh_b_card"};
    mkdir("test/out", 0755);
    for (const char* x : d) { mkdir(x, 0755); cleanDir(x); }
    clk::setUtcMs(1766000000000LL, "test");
    {
        App a, b;
        a.begin(d[0], d[1]);
        b.begin(d[2], d[3]);
        a.command("set", {{"dnw", "W1ABC,K2XYZ"}});                       // lists from before sharing: both time 1
        b.command("set", {{"dnw", "N3QQQ,W1ABC"}});
        a.rptImport(kCsv, true);
        b.rptImport(kCsv2, true);
        uint64_t ta = 0, tb = 0;
        std::string da = a.sharedGet("dnw", ta);
        CHECK(ta > 1);                                                     // a change made now: stamped now
        // first contact with equal times: merged
        App c;
        mkdir("test/out/sh_c", 0755); cleanDir("test/out/sh_c");
        mkdir("test/out/sh_c_card", 0755); cleanDir("test/out/sh_c_card");
        // newer wins
        std::string db = b.sharedGet("dnw", tb);
        simMs += 5000;
        clk::setUtcMs(1766000005000LL, "test");
        b.command("set", {{"dnw", "N3QQQ,W1ABC,K4ZZZ"}});
        db = b.sharedGet("dnw", tb);
        CHECK(tb > ta);
        CHECK(a.sharedPut("dnw", db, tb));                                 // a takes b's newer list
        CHECK(a.cfg.dnw == "N3QQQ,W1ABC,K4ZZZ");
        CHECK(a.sharedTime("dnw") == tb);
        CHECK(!b.sharedPut("dnw", "OLD", ta));                             // an older one is not taken
        CHECK(!a.sharedPut("dnw", db, tb));                                // the same again: nothing to do
        // a tie with different contents: merged, a new time, the merge handed back
        std::string merged;
        uint64_t t1 = a.sharedTime("dnw");
        CHECK(a.sharedPut("dnw", "W9NEW", t1, &merged));
        CHECK(merged == "N3QQQ,W1ABC,K4ZZZ,W9NEW" && a.cfg.dnw == merged && a.sharedTime("dnw") > t1);
        // repeaters: newer replaces, home flags travel with it
        uint64_t rb = 0, ra = 0;
        std::string rl = b.sharedGet("rpt", rb);
        a.sharedGet("rpt", ra);
        clk::setUtcMs(1766000010000LL, "test");
        b.command("rpthome", {{"id", "1"}, {"v", "1"}});
        rl = b.sharedGet("rpt", rb);
        CHECK(rb > ra);
        CHECK(a.sharedPut("rpt", rl, rb));
        CHECK(a.rptExport() == rl);
        std::vector<Repeater> h = a.rptHomes();
        CHECK(h.size() == 1 && h[0].name == "K9BBB");
        CHECK(a.sharedTime("rpt") == rb);                                  // taking it did not restamp it
        // a restart keeps the times
        App a2;
        a2.begin(d[0], d[1]);
        CHECK(a2.sharedTime("rpt") == rb && a2.cfg.dnw == merged);
    }
    printf(fails ? "t_share: %d of %d checks FAILED\n" : "t_share: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
