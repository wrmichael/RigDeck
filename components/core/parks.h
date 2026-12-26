// POTA parks near here (Wayne, 2026-12-26): POTA's list of parks (pota.app/all_parks_ext.csv, about 10.7 MB,
// columns reference, name, active, entityId, locationDesc, latitude, longitude, grid) is downloaded over Wi-Fi or
// uploaded from the web page and kept on the microSD card as RigDeck/parks.txt: one active park per line,
// "REF<TAB>name<TAB>location<TAB>lat<TAB>lon". The closest parks to our position are found by reading it through.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace parks {

struct Park { std::string ref, name, loc; double lat = 0, lon = 0; };
struct Hit { Park p; double km = 0; int brg = 0; };

// One line of POTA's CSV (without its line end): false for the header, an inactive park, or a line without a
// position. Quoted fields with "" inside are read as CSV.
bool fromCsv(const std::string& line, Park& p);
// parks.txt lines
std::string toLine(const Park& p);                 // with "\n"
bool fromLine(const char* s, Park& p);

// POTA's CSV in pieces as it arrives (download or upload) -> parks.txt lines through out(); false from out() stops.
class CsvConv {
public:
    explicit CsvConv(std::function<bool(const std::string&)> out) : out_(std::move(out)) {}
    bool feed(const char* p, size_t n);
    bool finish();                                  // the last line, if it had no line end
    int parks = 0;                                  // lines written
    bool headerOk = false;                          // the first line was POTA's header
private:
    bool line();
    std::function<bool(const std::string&)> out_;
    std::string cur_;
    bool first_ = true, inQuote_ = false;
};

// The n parks closest to lat / lon in a parks.txt; total (if given) gets the number of parks in the file.
std::vector<Hit> nearest(const std::string& path, double lat, double lon, int n, int* total = nullptr);

}  // namespace parks

// What the touch screen and the web page show (main/parks_srv.cpp keeps it).
struct ParksView {
    bool haveFile = false, havePos = false, busy = false;
    int total = 0;                       // parks in the file (counted while searching)
    int64_t fileTime = 0;                // the file's time (s since 1970)
    std::string posSrc, status;
    double lat = 0, lon = 0;
    std::vector<parks::Hit> near;        // closest first
    uint32_t seq = 0;                    // +1 at each search
};
