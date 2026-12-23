#include "dxhours.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

// ---- cty.dat ---------------------------------------------------------------------------------------------------------
// A record: "Name: CQ zone: ITU zone: continent: lat: lon: UTC offset: main prefix:" then the prefixes and calls of
// the entity, separated by commas, up to ';'. "=CALL" is that call only; "(n)", "[n]", "<lat/lon>", "{cont}", "~tz~"
// after an entry change zones / position (not used here). A main prefix starting with '*' is an entity of the WAE
// list only (not DXCC): skipped, so its calls fall back to their DXCC entity.

static std::string_view trim(std::string_view s) {
    while (!s.empty() && isspace((unsigned char)s.front())) s.remove_prefix(1);
    while (!s.empty() && isspace((unsigned char)s.back())) s.remove_suffix(1);
    return s;
}

void CtyDat::clear() {
    text_.clear();
    text_.shrink_to_fit();
    ents_.clear();
    ents_.shrink_to_fit();
    pre_.clear();
    pre_.shrink_to_fit();
    exact_.clear();
    exact_.shrink_to_fit();
    maxPre_ = 0;
}

bool CtyDat::load(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { clear(); return false; }
    std::vector<char, PsAlloc<char>> buf;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = n > 0 && n < (8L << 20);
    if (ok) {
        buf.resize((size_t)n);
        ok = fread(buf.data(), 1, (size_t)n, f) == (size_t)n;
    }
    fclose(f);
    if (!ok) { clear(); return false; }
    return loadText(std::string_view(buf.data(), buf.size()));
}

bool CtyDat::loadText(std::string_view t) {
    clear();
    auto keep = [this](std::string_view s) {
        uint32_t off = (uint32_t)text_.size();
        for (char c : s) text_.push_back((char)toupper((unsigned char)c));
        return off;
    };
    size_t p = 0;
    while (p < t.size()) {
        std::string_view f[8];
        bool whole = true;
        for (int i = 0; i < 8; i++) {
            size_t q = t.find(':', p);
            if (q == std::string_view::npos) { whole = false; break; }
            f[i] = trim(t.substr(p, q - p));
            p = q + 1;
        }
        if (!whole) break;
        size_t q = t.find(';', p);
        if (q == std::string_view::npos) break;
        std::string_view list = t.substr(p, q - p);
        p = q + 1;
        if (f[7].empty() || f[7][0] == '*' || f[0].empty() || ents_.size() >= 65535) continue;
        Ent e{};
        e.name = (uint32_t)text_.size();
        text_.insert(text_.end(), f[0].begin(), f[0].begin() + std::min<size_t>(f[0].size(), 255));
        e.nameLen = (uint8_t)std::min<size_t>(f[0].size(), 255);
        e.pre = (uint32_t)text_.size();
        text_.insert(text_.end(), f[7].begin(), f[7].begin() + std::min<size_t>(f[7].size(), 255));   // "3Y/b" kept as written
        e.preLen = (uint8_t)std::min<size_t>(f[7].size(), 255);
        for (int i = 0; i < 2 && i < (int)f[3].size(); i++) e.cont[i] = f[3][i];
        uint16_t ent = (uint16_t)ents_.size();
        ents_.push_back(e);
        size_t a = 0;
        while (a < list.size()) {
            size_t b = list.find(',', a);
            if (b == std::string_view::npos) b = list.size();
            std::string_view w = trim(list.substr(a, b - a));
            a = b + 1;
            size_t cut = w.find_first_of("([<{~");
            if (cut != std::string_view::npos) w = w.substr(0, cut);
            bool exact = !w.empty() && w[0] == '=';
            if (exact) w.remove_prefix(1);
            w = trim(w);
            if (w.empty() || w.size() > 20) continue;
            Key k{keep(w), (uint16_t)w.size(), ent};
            (exact ? exact_ : pre_).push_back(k);
            if (!exact) maxPre_ = std::max(maxPre_, w.size());
        }
    }
    auto less = [this](const Key& x, const Key& y) { return str(x.off, x.len) < str(y.off, y.len); };
    auto same = [this](const Key& x, const Key& y) { return str(x.off, x.len) == str(y.off, y.len); };
    for (auto* v : {&pre_, &exact_}) {
        std::stable_sort(v->begin(), v->end(), less);                // the first entity that lists it wins
        v->erase(std::unique(v->begin(), v->end(), same), v->end());
    }
    if (pre_.empty()) clear();
    return ok();
}

int CtyDat::find(const std::vector<Key, PsAlloc<Key>>& v, std::string_view s) const {
    auto it = std::lower_bound(v.begin(), v.end(), s, [this](const Key& k, std::string_view x) { return str(k.off, k.len) < x; });
    return it != v.end() && str(it->off, it->len) == s ? (int)(it - v.begin()) : -1;
}

int CtyDat::longest(std::string_view call, size_t maxLen) const {
    for (size_t n = std::min({call.size(), maxLen, maxPre_}); n >= 1; n--) {
        int i = find(pre_, call.substr(0, n));
        if (i >= 0) return pre_[i].ent;
    }
    return -1;
}

int CtyDat::bare(std::string_view c) const {
    int i = find(exact_, c);
    if (i >= 0) return exact_[i].ent;
    // KG4 + two letters is Guantanamo Bay; other KG4 calls (KG4ABC, KG4A) are ordinary US calls.
    if (c.size() != 5 && c.compare(0, 3, "KG4") == 0) return longest(c, 2);
    return longest(c, std::string_view::npos);
}

int CtyDat::lookup(std::string_view call) const {
    if (!ok()) return -1;
    std::string c;
    for (char ch : call)
        if (isalnum((unsigned char)ch) || ch == '/') c += (char)toupper((unsigned char)ch);
    if (c.empty()) return -1;
    int i = find(exact_, c);
    if (i >= 0) return exact_[i].ent;
    if (c.find('/') == std::string::npos) return bare(c);
    std::vector<std::string> parts;
    size_t a = 0;
    while (a <= c.size()) {
        size_t b = c.find('/', a);
        if (b == std::string::npos) b = c.size();
        if (b > a) parts.push_back(c.substr(a, b - a));
        a = b + 1;
    }
    if (parts.empty()) return -1;
    static const char* const kMods[] = {"P", "M", "QRP", "QRPP", "A", "B", "LH", "J"};
    while (parts.size() > 1) {
        const std::string& last = parts.back();
        if (last == "MM" || last == "AM") return -1;                // maritime / aeronautical mobile: no entity
        bool mod = last.size() == 1 && isdigit((unsigned char)last[0]);   // W1ABC/4: a new call area, same country
        for (const char* m : kMods) mod = mod || last == m;
        if (!mod) break;
        parts.pop_back();
    }
    if (parts.size() == 1) return bare(parts[0]);
    // W1AW/4KY, W1AW/4GA (special-event / state suffixes): a digit and two or more letters after a whole call is a
    // call area and a tag, not a prefix (read as one, "4K" would be Azerbaijan and "4G" the Philippines).
    if (parts.size() == 2 && parts[1].size() >= 3 && parts[1].size() <= 4 && isdigit((unsigned char)parts[1][0]) &&
        parts[0].size() >= 4) {
        bool tag = true;
        for (size_t k = 1; k < parts[1].size(); k++) tag = tag && isalpha((unsigned char)parts[1][k]);
        if (tag) return bare(parts[0]);
    }
    // KH6/W1ABC, W1ABC/KH6: the shorter part is the prefix of where the station is.
    const std::string& pre = parts[1].size() < parts[0].size() ? parts[1] : parts[0];
    const std::string& home = &pre == &parts[0] ? parts[1] : parts[0];
    i = find(exact_, pre);
    if (i >= 0) return exact_[i].ent;
    int e = longest(pre, std::string_view::npos);
    return e >= 0 ? e : bare(home);
}

std::string CtyDat::name(int e) const { return e >= 0 && e < (int)ents_.size() ? std::string(str(ents_[e].name, ents_[e].nameLen)) : ""; }
std::string CtyDat::prefix(int e) const { return e >= 0 && e < (int)ents_.size() ? std::string(str(ents_[e].pre, ents_[e].preLen)) : ""; }
std::string CtyDat::cont(int e) const { return e >= 0 && e < (int)ents_.size() ? std::string(ents_[e].cont) : ""; }

// ---- windows ---------------------------------------------------------------------------------------------------------

static int dayOf(std::string_view w) {                       // "mon" .. "sunday" -> 0..6
    static const char* const kDays[] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
    if (w.size() < 3) return -1;
    std::string u;
    for (char c : w) u += (char)toupper((unsigned char)c);
    for (int d = 0; d < 7; d++) if (u.compare(0, 3, kDays[d]) == 0) return d;
    return -1;
}

static int minutesOf(std::string_view s) {                   // "22:00", "2200", "7:30", "24:00" -> minutes, -1 bad
    int h = 0, m = 0, digits = 0;
    size_t colon = s.find(':');
    std::string_view hs = colon == std::string_view::npos ? s.substr(0, s.size() >= 3 ? s.size() - 2 : s.size()) : s.substr(0, colon);
    std::string_view ms = colon == std::string_view::npos ? (s.size() >= 3 ? s.substr(s.size() - 2) : std::string_view()) : s.substr(colon + 1);
    if (hs.empty() || hs.size() > 2 || (colon != std::string_view::npos && ms.size() != 2)) return -1;
    for (char c : hs) { if (!isdigit((unsigned char)c)) return -1; h = h * 10 + (c - '0'); digits++; }
    for (char c : ms) { if (!isdigit((unsigned char)c)) return -1; m = m * 10 + (c - '0'); }
    if (h > 24 || m > 59 || (h == 24 && m)) return -1;
    return h * 60 + m;
}

bool parseDxWindows(const std::string& text, std::vector<DxWindow>& out, std::string& err) {
    out.clear();
    err.clear();
    uint8_t carry = 0;                                       // "Mon, Wed 22:00-02:00": days with no time go to the next item
    size_t a = 0;
    while (a <= text.size()) {
        size_t b = text.find_first_of(",;\n", a);
        if (b == std::string::npos) b = text.size();
        std::string_view item = trim(std::string_view(text).substr(a, b - a));
        a = b + 1;
        if (item.empty()) continue;
        std::vector<std::string_view> tok;
        size_t p = 0;
        while (p < item.size()) {
            while (p < item.size() && isspace((unsigned char)item[p])) p++;
            size_t q = p;
            while (q < item.size() && !isspace((unsigned char)item[q])) q++;
            if (q > p) tok.push_back(item.substr(p, q - p));
            p = q;
        }
        uint8_t days = carry;
        bool timeSeen = false;
        DxWindow w;
        std::string bad;
        for (auto t : tok) {
            size_t dash = t.find('-');
            if (dash != std::string_view::npos && t.size() > dash + 1 && isdigit((unsigned char)t[0])) {   // 22:00-02:00
                int s = minutesOf(t.substr(0, dash)), e = minutesOf(t.substr(dash + 1));
                if (s < 0 || e < 0 || s == 24 * 60) { bad = "a time is not hh:mm"; break; }
                if (s == e) { bad = "it starts and ends at the same time"; break; }
                if (timeSeen) { bad = "two time ranges"; break; }
                w.start = (int16_t)s;
                w.end = (int16_t)e;
                timeSeen = true;
            } else if (dash != std::string_view::npos) {                                                   // Mon-Fri
                int d1 = dayOf(t.substr(0, dash)), d2 = dayOf(t.substr(dash + 1));
                if (d1 < 0 || d2 < 0) { bad = "not a day of the week"; break; }
                for (int d = d1;; d = (d + 1) % 7) { days |= (uint8_t)(1 << d); if (d == d2) break; }
            } else {
                std::string u;
                for (char c : t) u += (char)tolower((unsigned char)c);
                if (u == "daily" || u == "every" || u == "day") days |= 0x7f;
                else if (dayOf(t) >= 0) days |= (uint8_t)(1 << dayOf(t));
                else { bad = "not understood"; break; }
            }
        }
        if (bad.empty() && !timeSeen) { carry = days; continue; }
        if (!bad.empty()) {
            if (err.empty()) err = "\"" + std::string(item) + "\": " + bad;
            carry = 0;
            continue;
        }
        w.days = days ? days : 0x7f;
        carry = 0;
        out.push_back(w);
    }
    if (carry && err.empty()) err = "days with no time after them";
    return err.empty();
}

// ---- grey line -------------------------------------------------------------------------------------------------------
// Sunrise / sunset as in the Almanac for Computers (zenith 90.833: the upper limb, with refraction); good to a
// minute or two, plenty for a window of half an hour either side.
void sunTimes(int64_t dayMs, double lat, double lon, int64_t& riseMs, bool& rise, int64_t& setMs, bool& set) {
    const double R = 3.14159265358979 / 180;
    time_t tt = (time_t)(dayMs / 1000);
    struct tm tm;
    gmtime_r(&tt, &tm);
    double N = tm.tm_yday + 1, lngHour = lon / 15;
    auto calc = [&](bool rising, int64_t& outMs) {
        double t = N + ((rising ? 6 : 18) - lngHour) / 24;
        double M = 0.9856 * t - 3.289;
        double L = fmod(M + 1.916 * sin(M * R) + 0.020 * sin(2 * M * R) + 282.634 + 720, 360);
        double RA = fmod(atan(0.91764 * tan(L * R)) / R + 720, 360);
        RA += floor(L / 90) * 90 - floor(RA / 90) * 90;
        RA /= 15;
        double sinDec = 0.39782 * sin(L * R), cosDec = cos(asin(sinDec));
        double cosH = (cos(90.833 * R) - sinDec * sin(lat * R)) / (cosDec * cos(lat * R));
        if (cosH > 1 || cosH < -1) return false;
        double H = (rising ? 360 - acos(cosH) / R : acos(cosH) / R) / 15;
        double T = H + RA - 0.06571 * t - 6.622;
        double UT = fmod(T - lngHour + 48, 24);
        outMs = dayMs + (int64_t)llround(UT * 3600000.0);
        return true;
    };
    rise = calc(true, riseMs);
    set = calc(false, setMs);
}

std::vector<std::pair<int64_t, int64_t>> dxSpans(const DxPlan& p, int64_t from, int64_t to) {
    const int64_t D = 86400000LL;
    std::vector<std::pair<int64_t, int64_t>> v;
    int64_t first = (from >= 0 ? from / D : (from - D + 1) / D) - 1;
    for (int64_t day = first; day * D <= to; day++) {
        int64_t d0 = day * D;
        int wd = (int)(((day % 7) + 7 + 3) % 7);             // 1970-01-01 was a Thursday; 0 = Monday
        for (const auto& w : p.win) {
            if (!(w.days & (1 << wd))) continue;
            int64_t s = d0 + w.start * 60000LL, e = d0 + w.end * 60000LL;
            if (w.end <= w.start) e += D;                        // across midnight
            v.push_back({s, e});
        }
        if (p.grey && p.havePos) {
            int64_t r, s;
            bool hr, hs;
            sunTimes(d0, p.lat, p.lon, r, hr, s, hs);
            int64_t g = (int64_t)std::max(1, p.greyMin) * 60000;
            if (hr) v.push_back({r - g, r + g});
            if (hs) v.push_back({s - g, s + g});
        }
    }
    std::sort(v.begin(), v.end());
    std::vector<std::pair<int64_t, int64_t>> out;
    for (auto& s : v) {
        if (s.second <= from || s.first >= to) continue;
        if (!out.empty() && s.first <= out.back().second) out.back().second = std::max(out.back().second, s.second);
        else out.push_back(s);
    }
    return out;
}

DxNow dxNow(const DxPlan& p, int64_t now) {
    DxNow r;
    const int64_t D = 86400000LL;
    for (auto& s : dxSpans(p, now - 2 * D, now + 9 * D)) {
        if (s.first <= now && now < s.second) { r.active = true; r.until = s.second; }
        else if (s.first > now && !r.next) r.next = s.first;
    }
    return r;
}
