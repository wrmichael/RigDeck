// POTA parks: POTA's CSV in pieces -> parks.txt, nearest parks. With PARKS_CSV=<all_parks_ext.csv> it also converts
// the real file and times a search (not needed for the checks).
#include "parks.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int convert(const std::string& in, const std::string& out, size_t piece, bool* hdr) {
    FILE* o = fopen(out.c_str(), "wb");
    parks::CsvConv cv([&](const std::string& l) { return fwrite(l.data(), 1, l.size(), o) == l.size(); });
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
    printf("t_parks: %s\n", fails ? "FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
