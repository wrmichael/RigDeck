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
// One line of WWFF's directory (wwff.co/wwff-data/wwff_directory.csv: reference, status, name, program, dxcc, state,
// county, continent, iota, iaruLocator, latitude, longitude, ... country ...): active references only.
bool fromWwffCsv(const std::string& line, Park& p);

// The programmes: POTA (parks.txt) and WWFF (wwff.txt), the same line format on the card.
enum Prog { POTA = 0, WWFF = 1 };
inline const char* progName(int prog) { return prog == WWFF ? "WWFF" : "POTA"; }

// Several parks at once (two-fers): MY_SIG_INFO holds them separated by commas ("US-1234,US-5678").
std::vector<std::string> splitRefs(const std::string& s);
// A log (ADIF text) as one file per park, for POTA / WWFF upload: each record with that park alone as MY_SIG_INFO, in
// a file named CALL@REF-YYYYMMDD.adi (the date of the first contact in it). Records without a reference stay in one
// file of their own, named rest (e.g. "AC9HP-20261227.adi"). With one park or none: one file, the log as it is.
struct ParkFile { std::string name, text; int n = 0; };
std::vector<ParkFile> splitLog(const std::string& adif, const std::string& call, const std::string& restName);
// parks.txt lines
std::string toLine(const Park& p);                 // with "\n"
bool fromLine(const char* s, Park& p);

// POTA's CSV in pieces as it arrives (download or upload) -> parks.txt lines through out(); false from out() stops.
class CsvConv {
public:
    explicit CsvConv(std::function<bool(const std::string&)> out, int prog = POTA) : out_(std::move(out)), prog_(prog) {}
    bool feed(const char* p, size_t n);
    bool finish();                                  // the last line, if it had no line end
    int parks = 0;                                  // lines written
    bool headerOk = false;                          // the first line was POTA's header
private:
    bool line();
    std::function<bool(const std::string&)> out_;
    std::string cur_;
    int prog_;
    bool first_ = true, inQuote_ = false;
};

// The n parks closest to lat / lon in a parks.txt; total (if given) gets the number of parks in the file.
std::vector<Hit> nearest(const std::string& path, double lat, double lon, int n, int* total = nullptr);

}  // namespace parks

// What the touch screen and the web page show (main/parks_srv.cpp keeps it).
struct ParksView {
    int prog = 0;                        // parks::POTA or WWFF: the list shown (follows CQ WWFF)
    bool haveFile = false, havePos = false, busy = false;
    int total = 0;                       // parks in the file (counted while searching)
    int64_t fileTime = 0;                // the file's time (s since 1970)
    std::string posSrc, status;
    double lat = 0, lon = 0;
    std::vector<parks::Hit> near;        // closest first
    uint32_t seq = 0;                    // +1 at each search
};
