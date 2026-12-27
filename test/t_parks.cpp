// POTA parks: POTA's CSV in pieces -> parks.txt, nearest parks. With PARKS_CSV=<all_parks_ext.csv> it also converts
// the real file and times a search (not needed for the checks).
#include "parks.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include "app.h"
#include "clock.h"
static int64_t simMs = 1000000;
static int64_t mono() { return simMs; }
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int convert(const std::string& in, const std::string& out, size_t piece, bool* hdr, int prog = parks::POTA) {
    FILE* o = fopen(out.c_str(), "wb");
    parks::CsvConv cv([&](const std::string& l) { return fwrite(l.data(), 1, l.size(), o) == l.size(); }, prog);
    bool ok = true;
    for (size_t i = 0; i < in.size() && ok; i += piece) ok = cv.feed(in.data() + i, std::min(piece, in.size() - i));
    if (ok) cv.finish();
    fclose(o);
    if (hdr) *hdr = cv.headerOk;
    return cv.parks;
}

int main() {
    const std::string csv =
        "\"reference\",\"name\",\"active\",\"entityId\",\"locationDesc\",\"latitude\",\"longitude\",\"grid\"\r\n"
        "\"US-0001\",\"Acadia National Park\",\"1\",\"291\",\"US-ME\",\"44.31\",\"-68.2034\",\"FN54vh\"\r\n"
        "\"US-1234\",\"Fort \"\"Old\"\" Park, North\",\"1\",\"291\",\"US-IN\",\"39.80\",\"-86.10\",\"EM69\"\n"
        "\"US-9999\",\"Closed Park\",\"0\",\"291\",\"US-IN\",\"39.81\",\"-86.11\",\"EM69\"\n"
        "\"US-5555\",\"No Position\",\"1\",\"291\",\"US-IN\",\"\",\"\",\"\"\n"
        "\"US-2000\",\"Eagle Creek Park\",\"1\",\"291\",\"US-IN\",\"39.85\",\"-86.30\",\"EM69\"\n"
        "\"VK-0001\",\"Far Away\",\"1\",\"150\",\"AU-NSW\",\"-33.9\",\"151.2\",\"QF56\"";   // no line end at the end
    const char* tmp = "test/out/parks_t.txt";
    for (size_t piece : {1, 7, 64, 100000}) {        // the same result whatever the chunk size
        bool hdr = false;
        CHECK(convert(csv, tmp, piece, &hdr) == 4 && hdr);
    }
    int total = 0;
    auto h = parks::nearest(tmp, 39.77, -86.16, 3, &total);
    CHECK(total == 4 && h.size() == 3);
    CHECK(h.size() == 3 && h[0].p.ref == "US-1234" && h[0].p.name == "Fort \"Old\" Park, North" && h[0].p.loc == "US-IN");
    CHECK(h.size() == 3 && h[1].p.ref == "US-2000" && h[2].p.ref == "US-0001");
    CHECK(h.size() == 3 && h[0].km > 5 && h[0].km < 7 && h[0].brg > 45 && h[0].brg < 75);   // ~6 km NE
    auto far = parks::nearest(tmp, -33.0, 151.0, 1);
    CHECK(far.size() == 1 && far[0].p.ref == "VK-0001");
    bool hdr = true;
    CHECK(convert("<html>not the file</html>\n\"US-1\",\"x\",\"1\",\"1\",\"US\",\"1\",\"1\",\"\"\n", tmp, 64, &hdr) == 0 && !hdr);

    // WWFF's directory (first lines of the real file, 2026-12-27): active references only, the state or country
    {
        const std::string w =
            "reference,status,name,program,dxcc,state,county,continent,iota,iaruLocator,latitude,longitude,IUCNcat,validFrom,validTo,notes,lastMod,changeLog,reviewFlag,specialFlags,website,country,region,dxccEnum,qsoCount,lastAct\n"
            "3AFF-0001,active,\"Reserve sous-marine du Larvotto\",3AFF,3A,3A,3A,EU,-,JN33RR,43.74560,7.43761,\"Cat IV\",0000-00-00,0000-00-00,-,\"2026-10-27 by ON4BB - Updated\",\"2026-10-27 by ON4BB - Updated: IUCN category<br>2023-08-23 by M0YMA - Updated: Lat/Lon, Locator\",0,,https://www.protectedplanet.net/145542,Monaco,-,260,1404,2025-01-05\n"
            "KFF-0001,deleted,\"Gone\",KFF,K,US-IN,-,NA,-,EN69,39.80,-86.10,,0000-00-00,0000-00-00,-,,,0,,,USA,-,291,,\n"
            "KFF-3774,active,\"Sapelo Island\",KFF,K,US-GA,McIntosh,NA,NA-058,EM91,31.46,-81.25,,0000-00-00,0000-00-00,-,,,0,,,USA,-,291,,\n";
        bool wh = false;
        CHECK(convert(w, tmp, 37, &wh, parks::WWFF) == 2 && wh);
        auto wn = parks::nearest(tmp, 31.4, -81.3, 2);
        CHECK(wn.size() == 2 && wn[0].p.ref == "KFF-3774" && wn[0].p.loc == "US-GA" && wn[1].p.loc == "3A, Monaco");
        CHECK(convert(csv, tmp, 64, &wh, parks::WWFF) == 0 && !wh);        // POTA's file is not WWFF's
    }
    // two-fers: one file per park, each with that park alone; contacts without a park in a file of their own
    {
        auto refs = parks::splitRefs("us-1234, US-5678,US-1234");
        CHECK(refs.size() == 2 && refs[0] == "US-1234" && refs[1] == "US-5678");
        const std::string log = "RigDeck log<EOH>\n"
            "<CALL:5>K1AAA<QSO_DATE:8>20261227<MY_SIG:4>POTA<MY_SIG_INFO:15>US-1234,US-5678<EOR>\n"
            "<CALL:5>K2BBB<QSO_DATE:8>20261228<MY_SIG:4>POTA<MY_SIG_INFO:15>US-1234,US-5678<EOR>\n"
            "<CALL:5>K3CCC<QSO_DATE:8>20261228<EOR>\n";
        auto files = parks::splitLog(log, "AC9HP/P", "AC9HP-current.adi");
        CHECK(files.size() == 3);
        CHECK(files.size() == 3 && files[0].name == "AC9HP_P@US-1234-20261227.adi" && files[0].n == 2);
        CHECK(files.size() == 3 && files[1].name == "AC9HP_P@US-5678-20261227.adi" && files[1].n == 2);
        CHECK(files.size() == 3 && files[2].name == "AC9HP-current.adi" && files[2].n == 1);
        CHECK(files.size() == 3 && files[1].text.find("<MY_SIG_INFO:7>US-5678") != std::string::npos &&
              files[1].text.find("US-1234") == std::string::npos && files[1].text.find("<EOH>") != std::string::npos &&
              files[1].text.find("K3CCC") == std::string::npos);
        auto one = parks::splitLog("x<EOH>\n<CALL:5>K1AAA<QSO_DATE:8>20261227<MY_SIG_INFO:7>US-1234<EOR>\n", "AC9HP", "rest.adi");
        CHECK(one.size() == 1 && one[0].name == "AC9HP@US-1234-20261227.adi");
        CHECK(parks::splitLog("x<EOH>\n<CALL:5>K1AAA<EOR>\n", "AC9HP", "rest.adi").size() == 1);
    }

    // CQ POTA / WWFF: the park we are in (App)
    {
        clk::init(mono);
        clk::setUtcMs(1766000000000LL, "test");
        mkdir("test/out/pk_a", 0755); mkdir("test/out/pk_a_card", 0755);
        remove("test/out/pk_a/settings.txt"); remove("test/out/pk_a_card/settings.txt");
        App a;
        a.begin("test/out/pk_a", "test/out/pk_a_card");
        std::vector<int> asked;
        a.parkLookup = [&](int prog) { asked.push_back(prog); };
        a.command("set", {{"cqTag", "DX"}});
        CHECK(asked.empty());
        a.command("set", {{"cqTag", "POTA"}});
        CHECK(asked.size() == 1 && asked[0] == 0);
        // one park within 2 km: set without a question
        a.parkFound(0, {{"US-1234", "Fort Park", "US-IN", 0.8, false}, {"US-5678", "Far Park", "US-IN", 6.0, false}}, "");
        CHECK(a.cfg.mySigInfo == "US-1234" && a.cfg.mySig == "POTA");
        App::UiState u;
        a.uiState(u);
        CHECK(u.parkAsk == -1);
        // two within reach (two-fer): a question, both ticked
        a.parkFound(0, {{"US-1234", "Fort Park", "US-IN", 0.8, false}, {"US-5678", "Lake", "US-IN", 1.5, false}, {"US-9", "Far", "US-IN", 9, false}}, "");
        a.uiState(u);
        CHECK(u.parkAsk == 0 && u.parkList.size() == 3 && u.parkList[0].on && u.parkList[1].on && !u.parkList[2].on);
        CHECK(a.stateJson(0, 0, false).find("\"parkAsk\":{\"prog\":\"POTA\"") != std::string::npos);
        CHECK(a.command("parkset", {{"refs", "US-1234,US-5678"}}).find("\"ok\":true") != std::string::npos);
        CHECK(a.cfg.mySigInfo == "US-1234,US-5678");
        a.uiState(u);
        CHECK(u.parkAsk == -1);
        // none within reach: the closest to choose from, none ticked; nothing chosen keeps the reference
        a.command("set", {{"parkNear", "500"}});
        a.parkFound(0, {{"US-1234", "Fort Park", "US-IN", 0.8, false}}, "");
        a.uiState(u);
        CHECK(u.parkAsk == 0 && u.parkList.size() == 1 && !u.parkList[0].on);
        a.command("parkset", {{"refs", ""}});
        CHECK(a.cfg.mySigInfo == "US-1234,US-5678");
        // a new log: looked up again; WWFF answers only while CQ WWFF
        a.command("clearlog", {{"confirm", "yes"}});
        CHECK(asked.size() == 2 && asked[1] == 0);
        a.parkFound(1, {{"KFF-1", "x", "", 0.1, false}}, "");
        CHECK(a.cfg.mySigInfo == "US-1234,US-5678");
        a.command("set", {{"cqTag", "WWFF"}});
        CHECK(asked.size() == 3 && asked[2] == 1);
        a.parkFound(1, {{"KFF-2274", "White River", "K-IN", 0.3, false}}, "");
        CHECK(a.cfg.mySigInfo == "KFF-2274" && a.cfg.mySig == "WWFF");
        a.parkFound(1, {}, "no WWFF list on the card");
        CHECK(a.cfg.mySigInfo == "KFF-2274");
        // no GPS fix: never set by itself, asked with nothing ticked, saying where the position came from
        a.parkFound(1, {{"KFF-9999", "Near", "K-IN", 0.2, false}}, "", false, "grid EM79");
        a.uiState(u);
        CHECK(u.parkAsk == 1 && !u.parkExact && u.parkWhere == "grid EM79" && u.parkList.size() == 1 && !u.parkList[0].on);
        CHECK(a.cfg.mySigInfo == "KFF-2274");
        CHECK(a.stateJson(0, 0, false).find("\"exact\":false,\"where\":\"grid EM79\"") != std::string::npos);
        a.command("parkset", {{"refs", "KFF-9999"}});
        CHECK(a.cfg.mySigInfo == "KFF-9999" && a.cfg.mySig == "WWFF");
        // Find my park with plain CQ: POTA's list, the answer taken
        a.command("set", {{"cqTag", ""}});
        size_t n0 = asked.size();
        CHECK(a.command("parklook", {}).find("\"ok\":true") != std::string::npos && asked.size() == n0 + 1 && asked.back() == 0);
        a.parkFound(0, {{"US-1234", "Fort Park", "US-IN", 0.3, false}}, "");
        CHECK(a.cfg.mySigInfo == "US-1234" && a.cfg.mySig == "POTA");
    }

    if (const char* real = getenv("PARKS_CSV")) {
        FILE* f = fopen(real, "rb");
        std::string all;
        char b[65536];
        size_t n;
        while (f && (n = fread(b, 1, sizeof b, f)) > 0) all.append(b, n);
        if (f) fclose(f);
        int np = convert(all, "test/out/parks_real.txt", 4096, nullptr);
        auto t0 = std::chrono::steady_clock::now();
        auto r = parks::nearest("test/out/parks_real.txt", 39.77, -86.16, 5, &total);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("    real file: %d active parks with a position, search %.0f ms on this PC; nearest %s %s %.1f km\n", np, ms,
               r.empty() ? "-" : r[0].p.ref.c_str(), r.empty() ? "" : r[0].p.name.c_str(), r.empty() ? 0.0 : r[0].km);
    }
    if (const char* real = getenv("WWFF_CSV")) {
        FILE* f = fopen(real, "rb");
        std::string all;
        char b[65536];
        size_t n;
        while (f && (n = fread(b, 1, sizeof b, f)) > 0) all.append(b, n);
        if (f) fclose(f);
        bool wh = false;
        int nw = convert(all, "test/out/wwff_real.txt", 4096, &wh, parks::WWFF);
        auto r = parks::nearest("test/out/wwff_real.txt", 39.77, -86.16, 3, &total);
        printf("    real WWFF file: %d active references with a position (header %s); nearest %s %s %s %.1f km\n", nw, wh ? "ok" : "NOT ok",
               r.empty() ? "-" : r[0].p.ref.c_str(), r.empty() ? "" : r[0].p.name.c_str(), r.empty() ? "" : r[0].p.loc.c_str(), r.empty() ? 0.0 : r[0].km);
    }
    printf("t_parks: %s\n", fails ? "FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
