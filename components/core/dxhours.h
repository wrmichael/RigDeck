// DX hours: time windows in which Auto hunt answers only stations from a DXCC entity that is new on the band and
// mode in use (not worked there in that mode). The pieces here are host-testable:
//
// CtyDat: callsign -> DXCC entity, from AD1C's cty.dat (country-files.com). The file is not part of RigDeck: the
//   board downloads it to the microSD card (RigDeck/cty.dat), or the operator copies it there by hand.
// DX windows: "Mon-Fri 22:00-02:00, Sat Sun 12:00-16:00, 06:00-08:00" in UTC (a range may cross midnight; no days =
//   every day), plus, if chosen, the grey line: a number of minutes either side of sunrise and sunset here.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include "psalloc.h"

class CtyDat {
public:
    bool load(const std::string& path);                  // false: no file, or nothing usable in it
    bool loadText(std::string_view text);
    void clear();
    bool ok() const { return !ents_.empty(); }
    size_t entities() const { return ents_.size(); }
    size_t prefixes() const { return pre_.size() + exact_.size(); }
    // The entity of a call, -1 if none (unknown prefix, maritime / aeronautical mobile).
    int lookup(std::string_view call) const;
    std::string name(int e) const;                       // "Japan"
    std::string prefix(int e) const;                     // its main prefix as in the file: "JA", "3Y/b"
    std::string cont(int e) const;                       // "AS"

private:
    struct Ent { uint32_t name, pre; uint8_t nameLen, preLen; char cont[3]; };
    struct Key { uint32_t off; uint16_t len; uint16_t ent; };
    std::string_view str(uint32_t off, size_t len) const { return std::string_view(text_.data() + off, len); }
    int find(const std::vector<Key, PsAlloc<Key>>& v, std::string_view s) const;
    int longest(std::string_view call, size_t maxLen) const;   // longest prefix of call that is listed
    int bare(std::string_view call) const;               // a call without '/'
    std::vector<char, PsAlloc<char>> text_;              // names and prefixes, packed
    std::vector<Ent, PsAlloc<Ent>> ents_;
    std::vector<Key, PsAlloc<Key>> pre_, exact_;         // sorted by text
    size_t maxPre_ = 0;
};

struct DxWindow { uint8_t days = 0x7f; int16_t start = 0, end = 0; };   // days: bit 0 Monday .. bit 6 Sunday; minutes UTC
// Parses the window list; on a mistake, err says which part and false is returned (out has the good ones).
bool parseDxWindows(const std::string& text, std::vector<DxWindow>& out, std::string& err);

// Sunrise and sunset (UTC ms) on the UTC day that starts at dayMs, at lat/lon (degrees, east and north positive).
// rise / set false: the sun does not rise / set that day (polar day or night).
void sunTimes(int64_t dayMs, double lat, double lon, int64_t& riseMs, bool& rise, int64_t& setMs, bool& set);

struct DxPlan {
    std::vector<DxWindow> win;
    bool grey = false;
    int greyMin = 30;
    bool havePos = false;
    double lat = 0, lon = 0;
};
struct DxNow { bool active = false; int64_t until = 0, next = 0; };   // until: end of the window now; next: next start (0 none)
// The windows (and grey line) as UTC time spans between from and to, overlapping ones joined, in order.
std::vector<std::pair<int64_t, int64_t>> dxSpans(const DxPlan& p, int64_t fromMs, int64_t toMs);
DxNow dxNow(const DxPlan& p, int64_t nowMs);
