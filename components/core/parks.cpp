#include "parks.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "aprs.h"
#include "adif.h"
#include <cctype>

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

bool fromWwffCsv(const std::string& line, Park& p) {
    std::vector<std::string> f = csvFields(line);
    if (f.size() < 12 || f[0] == "reference" || f[1] != "active" || f[0].empty() || f[10].empty() || f[11].empty()) return false;
    char* e1 = nullptr; char* e2 = nullptr;
    double la = strtod(f[10].c_str(), &e1), lo = strtod(f[11].c_str(), &e2);
    if (*e1 || *e2 || la < -90 || la > 90 || lo < -180 || lo > 180 || (la == 0 && lo == 0)) return false;
    std::string loc = f[5] != "-" ? f[5] : "";                       // state, else the country
    if (f.size() > 21 && f[21] != "-" && !f[21].empty() && loc.size() <= 3) loc = loc.empty() ? f[21] : loc + ", " + f[21];
    p.ref = clean(f[0], 16); p.name = clean(f[2], 80); p.loc = clean(loc, 40); p.lat = la; p.lon = lo;
    return true;
}

std::vector<std::string> splitRefs(const std::string& s) {
    std::vector<std::string> v;
    std::string cur;
    for (size_t i = 0; i <= s.size(); i++) {
        char c = i < s.size() ? s[i] : ',';
        if (c == ',' || c == ' ') { if (!cur.empty() && std::find(v.begin(), v.end(), cur) == v.end()) v.push_back(cur); cur.clear(); }
        else cur += (char)toupper((unsigned char)c);
    }
    return v;
}

std::vector<ParkFile> splitLog(const std::string& adif, const std::string& call, const std::string& restName) {
    // the header: everything before the first record's first field after <EOH>
    std::string head, body = adif;
    std::string up = adif;
    for (char& c : up) c = (char)toupper((unsigned char)c);
    size_t eoh = up.find("<EOH>");
    if (eoh != std::string::npos) { head = adif.substr(0, eoh + 5) + "\n"; body = adif.substr(eoh + 5); up = up.substr(eoh + 5); }
    std::vector<std::string> recs;
    for (size_t pos = 0;;) {
        size_t e = up.find("<EOR>", pos);
        if (e == std::string::npos) break;
        std::string r = body.substr(pos, e + 5 - pos);
        size_t s = r.find('<');
        if (s != std::string::npos) recs.push_back(r.substr(s));
        pos = e + 5;
    }
    std::vector<ParkFile> out;
    std::vector<std::string> order;
    std::vector<std::vector<std::string>> per;
    std::vector<std::string> firstDate;
    ParkFile rest; std::string restDate;
    std::string cs = call;
    for (char& c : cs) if (c == '/') c = '_';
    for (const std::string& r : recs) {
        AdifFields f = adifParse(r);
        std::string info, date;
        for (auto& kv : f) { if (kv.first == "MY_SIG_INFO") info = kv.second; else if (kv.first == "QSO_DATE") date = kv.second; }
        std::vector<std::string> refs = splitRefs(info);
        if (refs.empty()) { rest.text += r + "\n"; rest.n++; if (restDate.empty()) restDate = date; continue; }
        for (const std::string& ref : refs) {
            size_t k = std::find(order.begin(), order.end(), ref) - order.begin();
            if (k == order.size()) { order.push_back(ref); per.emplace_back(); firstDate.push_back(date); }
            AdifFields g = f;
            adifSetField(g, "MY_SIG_INFO", ref);
            per[k].push_back(adifBuild(g));
        }
    }
    // one park only (or none) and nothing else to split: the log as it is
    bool simple = order.size() + (rest.n ? 1 : 0) <= 1;
    for (size_t k = 0; k < order.size(); k++) {
        ParkFile pf;
        pf.name = cs + "@" + order[k] + (firstDate[k].empty() ? "" : "-" + firstDate[k]) + ".adi";
        pf.n = (int)per[k].size();
        if (simple) pf.text = adif;
        else { pf.text = head; for (auto& r : per[k]) pf.text += r + "\n"; }
        out.push_back(pf);
    }
    if (rest.n) {
        rest.name = restName;
        rest.text = simple ? adif : head + rest.text;
        out.push_back(rest);
    }
    return out;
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
        headerOk = prog_ == WWFF ? cur_.compare(0, 16, "reference,status") == 0
                                 : cur_.compare(0, 11, "\"reference\"") == 0 || cur_.compare(0, 9, "reference") == 0;
        cur_.clear();
        return headerOk;                             // not POTA's file: stop
    }
    Park p;
    bool ok = true;
    if (prog_ == WWFF ? fromWwffCsv(cur_, p) : fromCsv(cur_, p)) { ok = out_(toLine(p)); parks++; }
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
