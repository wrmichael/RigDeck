#include "parks.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "aprs.h"

namespace parks {

static std::vector<std::string> csvFields(const std::string& s) {
    std::vector<std::string> f(1);
    bool q = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (q) {
            if (c == '"') { if (i + 1 < s.size() && s[i + 1] == '"') { f.back() += '"'; i++; } else q = false; }
            else f.back() += c;
        } else if (c == '"') q = true;
        else if (c == ',') f.emplace_back();
        else f.back() += c;
    }
    return f;
}

static std::string clean(std::string s, size_t max) {        // no tabs or line ends in a parks.txt field
    for (char& c : s) if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    if (s.size() > max) s.resize(max);
    return s;
}

bool fromCsv(const std::string& line, Park& p) {
    std::vector<std::string> f = csvFields(line);
    if (f.size() < 7 || f[0] == "reference" || f[2] != "1" || f[0].empty() || f[5].empty() || f[6].empty()) return false;
    char* e1 = nullptr; char* e2 = nullptr;
    double la = strtod(f[5].c_str(), &e1), lo = strtod(f[6].c_str(), &e2);
    if (*e1 || *e2 || la < -90 || la > 90 || lo < -180 || lo > 180 || (la == 0 && lo == 0)) return false;
    p.ref = clean(f[0], 16); p.name = clean(f[1], 80); p.loc = clean(f[4], 40); p.lat = la; p.lon = lo;
    return true;
}

std::string toLine(const Park& p) {
    char ll[48];
    snprintf(ll, sizeof ll, "%.4f\t%.4f", p.lat, p.lon);
    return p.ref + "\t" + p.name + "\t" + p.loc + "\t" + ll + "\n";
}

bool fromLine(const char* s, Park& p) {
    const char* t[4];
    const char* c = s;
    for (int i = 0; i < 4; i++) { c = strchr(c, '\t'); if (!c) return false; t[i] = c++; }
    p.ref.assign(s, t[0] - s);
    p.name.assign(t[0] + 1, t[1] - t[0] - 1);
    p.loc.assign(t[1] + 1, t[2] - t[1] - 1);
    p.lat = atof(t[2] + 1);
    p.lon = atof(t[3] + 1);
    return !p.ref.empty();
}

bool CsvConv::line() {
    if (first_) {
        first_ = false;
        headerOk = cur_.compare(0, 11, "\"reference\"") == 0 || cur_.compare(0, 9, "reference") == 0;
        cur_.clear();
        return headerOk;                             // not POTA's file: stop
    }
    Park p;
    bool ok = true;
    if (fromCsv(cur_, p)) { ok = out_(toLine(p)); parks++; }
    cur_.clear();
    return ok;
}

bool CsvConv::feed(const char* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = p[i];
        if (c == '"') inQuote_ = !inQuote_;          // "" inside a field flips twice: still right for line ends
        if ((c == '\n' || c == '\r') && !inQuote_) {
            if (!cur_.empty() && !line()) return false;
            continue;
        }
        if (cur_.size() < 1024) cur_ += c;
    }
    return true;
}

bool CsvConv::finish() { return cur_.empty() || line(); }

std::vector<Hit> nearest(const std::string& path, double lat, double lon, int n, int* total) {
    std::vector<Hit> best;
    if (total) *total = 0;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return best;
    char buf[256];
    double coslat = cos(lat * M_PI / 180);
    double worst = 1e18;                              // rough square distance of the n-th best so far
    std::vector<std::pair<double, Park>> cand;
    const int keep = n + 4;                           // a few spare: the rough distance can order near ones wrongly
    while (fgets(buf, sizeof buf, f)) {
        if (total) (*total)++;
        // quick reject on the rough distance before building the Park
        const char* c = buf;
        int tabs = 0;
        while (*c && tabs < 3) if (*c++ == '\t') tabs++;
        if (tabs < 3) continue;
        double la = atof(c);
        const char* t = strchr(c, '\t');
        if (!t) continue;
        double lo = atof(t + 1), dl = la - lat, dn = lo - lon;
        if (dn > 180) dn -= 360; else if (dn < -180) dn += 360;
        dn *= coslat;
        double d2 = dl * dl + dn * dn;
        if ((int)cand.size() >= keep && d2 >= worst) continue;
        Park p;
        size_t len = strlen(buf);
        while (len && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = 0;
        if (!fromLine(buf, p)) continue;
        cand.emplace_back(d2, std::move(p));
        std::sort(cand.begin(), cand.end(), [](const std::pair<double, Park>& a, const std::pair<double, Park>& b) { return a.first < b.first; });
        if ((int)cand.size() > keep) cand.pop_back();
        if ((int)cand.size() >= keep) worst = cand.back().first;
    }
    fclose(f);
    for (auto& c2 : cand) {
        Hit h;
        h.p = c2.second;
        h.km = aprs::distanceKm(lat, lon, h.p.lat, h.p.lon);
        h.brg = aprs::bearingDeg(lat, lon, h.p.lat, h.p.lon);
        best.push_back(h);
    }
    std::sort(best.begin(), best.end(), [](const Hit& a, const Hit& b) { return a.km < b.km; });
    if ((int)best.size() > n) best.resize(n);
    return best;
}

}  // namespace parks
