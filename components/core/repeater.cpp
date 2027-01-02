#include "repeater.h"
#include "qso.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

uint32_t rptBand(uint64_t hz) {
    if (hz >= 28000000 && hz <= 29700000) return RB_10M;
    if (hz >= 50000000 && hz <= 54000000) return RB_6M;
    if (hz >= 144000000 && hz <= 148000000) return RB_2M;
    if (hz >= 219000000 && hz <= 225000000) return RB_125;
    if (hz >= 420000000 && hz <= 450000000) return RB_70CM;
    if (hz >= 902000000 && hz <= 928000000) return RB_33CM;
    if (hz >= 1240000000ULL && hz <= 1300000000ULL) return RB_23CM;
    if (hz >= 151000000 && hz <= 155000000) return RB_MURS;
    if (hz >= 462000000 && hz <= 468000000) return RB_FRS;
    return 0;
}
const char* rptBandName(uint64_t hz) {
    switch (rptBand(hz)) {
    case RB_10M: return "10 m"; case RB_6M: return "6 m"; case RB_2M: return "2 m"; case RB_125: return "1.25 m";
    case RB_70CM: return "70 cm"; case RB_33CM: return "33 cm"; case RB_23CM: return "23 cm";
    case RB_MURS: return "MURS"; case RB_FRS: return "FRS/GMRS";
    }
    return "";
}

// FM bands by model, from the makers' published specifications (amateur bands the radio transmits on; receive
// listed where it covers a repeater band the radio cannot transmit on). Models not listed: known = false.
RadioFm radioFm(const std::string& m) {
    RadioFm r;
    auto set = [&](uint32_t rx, uint32_t tx) { r.known = true; r.rx = rx; r.tx = tx; };
    const uint32_t hf6 = RB_10M | RB_6M, vu = RB_2M | RB_70CM, all4 = hf6 | vu;
    if (m == "IC-705" || m == "IC-7100") set(all4 | RB_MURS | RB_FRS, all4);   // receive 0.03-199.999 and 400-470 MHz
    else if (m == "IC-9700" || m == "IC-905") set(vu | RB_23CM, vu | RB_23CM);
    else if (m == "IC-7300" || m == "IC-7610") set(hf6, hf6);
    else if (m == "FTX-1" || m == "FTX-1 optima" || m == "FT-991A") set(all4, all4);
    else if (m == "FTDX10" || m == "FTDX101D" || m == "FTDX101MP" || m == "FT-891") set(hf6, hf6);
    else if (m == "TS-2000") set(all4, all4);
    else if (m == "TS-480" || m == "TS-590S" || m == "TS-590SG" || m == "TS-990S") set(hf6, hf6);
    else if (m == "K3" || m == "KX3") set(hf6, hf6);
    else if (m == "KX2") set(RB_10M, RB_10M);
    else if (m == "QMX" || m == "Elecraft K2") set(0, 0);           // no FM
    return r;
}

// ---- CSV -------------------------------------------------------------------------------------------------------
static std::vector<std::string> csvRow(const std::string& line) {
    std::vector<std::string> f;
    std::string cur;
    bool q = false;
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (q) {
            if (c == '"') { if (i + 1 < line.size() && line[i + 1] == '"') { cur += '"'; i++; } else q = false; }
            else cur += c;
        } else if (c == '"') q = true;
        else if (c == ',') { f.push_back(cur); cur.clear(); }
        else cur += c;
    }
    f.push_back(cur);
    for (auto& s : f) {                                             // trim
        size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        s = a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    }
    return f;
}
static std::string csvField(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; if (c != '\n' && c != '\r') o += c; }
    return o + "\"";
}
static std::string lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

static bool mhzToHz(const std::string& s, uint64_t& hz) {
    if (s.empty()) return false;
    char* end = nullptr;
    double v = strtod(s.c_str(), &end);
    if (end == s.c_str() || v < 0 || v > 2000) return false;
    hz = (uint64_t)llround(v * 1e6);
    return true;
}
static int toneDhz(const std::string& s, int dflt) {
    if (s.empty()) return dflt;
    double v = atof(s.c_str());
    return v >= 60 && v <= 260 ? (int)lround(v * 10) : dflt;
}

bool rptSetPos(Repeater& r, const std::string& s0, std::string& why) {
    std::string s = s0;
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty()) { r.hasPos = false; r.grid.clear(); return true; }
    double lat, lon;
    size_t comma = s.find(',');
    if (comma != std::string::npos) {
        char* e1 = nullptr; char* e2 = nullptr;
        std::string a = s.substr(0, comma), b = s.substr(comma + 1);
        lat = strtod(a.c_str(), &e1); lon = strtod(b.c_str(), &e2);
        if (e1 == a.c_str() || e2 == b.c_str() || fabs(lat) > 90 || fabs(lon) > 180) { why = "latitude, longitude not understood"; return false; }
        r.hasPos = true; r.lat = lat; r.lon = lon; r.grid.clear();
        return true;
    }
    std::string g = s;
    for (size_t i = 0; i < g.size(); i++) g[i] = (char)(i < 2 || i >= 4 ? toupper((unsigned char)g[i]) : g[i]);
    if (!gridLL(g, lat, lon)) { why = "grid square not understood"; return false; }
    r.hasPos = true; r.lat = lat; r.lon = lon; r.grid = g;
    return true;
}

bool rptFromFields(Repeater& r, const std::string& rx, const std::string& dup, const std::string& off,
                   const std::string& tone, const std::string& rt, const std::string& ct, std::string& why) {
    uint64_t hz;
    if (!mhzToHz(rx, hz) || hz < 1000000) { why = "frequency not understood"; return false; }
    r.rxHz = hz;
    std::string d = lower(dup);
    r.dup = d == "+" ? '+' : d == "-" ? '-' : d == "split" ? 's' : d == "off" ? 'o' : 0;
    r.offHz = 0;
    if (r.dup == '+' || r.dup == '-' || r.dup == 's') {
        if (!mhzToHz(off, r.offHz)) { why = r.dup == 's' ? "transmit frequency not understood" : "offset not understood"; return false; }
        if (r.dup == 's' && r.offHz < 1000000) { why = "transmit frequency not understood"; return false; }
    }
    std::string t = lower(tone);
    r.toneMode = t == "tone" ? 1 : t == "tsql" ? 2 : t.empty() || t == "none" ? 0 : 3;
    r.rTone = toneDhz(rt, 885);
    r.cTone = toneDhz(ct, r.rTone);
    return true;
}

bool rptParseChirp(const std::string& text, std::vector<Repeater>& out, int& skipped, std::string& why) {
    out.clear(); skipped = 0;
    std::vector<std::string> lines;
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        lines.push_back(text.substr(p, e - p));
        p = e + 1;
    }
    size_t h = 0;
    while (h < lines.size() && lines[h].find_first_not_of(" \t\r\xEF\xBB\xBF") == std::string::npos) h++;
    if (h >= lines.size()) { why = "the file is empty"; return false; }
    std::string head = lines[h];
    if (head.compare(0, 3, "\xEF\xBB\xBF") == 0) head = head.substr(3);   // UTF-8 byte order mark
    std::vector<std::string> cols = csvRow(head);
    auto col = [&](const char* name) {
        for (size_t i = 0; i < cols.size(); i++) if (lower(cols[i]) == lower(name)) return (int)i;
        return -1;
    };
    int cFreq = col("Frequency"), cName = col("Name"), cDup = col("Duplex"), cOff = col("Offset"), cTone = col("Tone"),
        cRt = col("rToneFreq"), cCt = col("cToneFreq"), cMode = col("Mode"), cCom = col("Comment"),
        cGrid = col("Grid"), cLat = col("Lat"), cLon = col("Lon"), cHid = col("Hidden"), cHome = col("Home");
    if (cFreq < 0) { why = "not a CHIRP CSV file (no Frequency column)"; return false; }
    for (size_t i = h + 1; i < lines.size(); i++) {
        if (lines[i].find_first_not_of(" \t\r") == std::string::npos) continue;
        std::vector<std::string> f = csvRow(lines[i]);
        auto get = [&](int c) { return c >= 0 && c < (int)f.size() ? f[c] : std::string(); };
        Repeater r;
        std::string w;
        std::string mode = get(cMode);
        std::string ml = lower(mode);
        if (!(ml.empty() || ml == "fm" || ml == "nfm" || ml == "am")) { skipped++; continue; }   // DV, DMR, digital ...
        if (!rptFromFields(r, get(cFreq), get(cDup), get(cOff), get(cTone), get(cRt), get(cCt), w)) { skipped++; continue; }
        r.mode = mode.empty() ? "FM" : mode;
        r.name = get(cName);
        r.comment = get(cCom);
        std::string g = get(cGrid), la = get(cLat), lo = get(cLon);
        if (!la.empty() && !lo.empty()) rptSetPos(r, la + "," + lo, w);
        else if (!g.empty()) rptSetPos(r, g, w);
        r.hidden = get(cHid) == "1" || lower(get(cHid)) == "yes";
        r.home = get(cHome) == "1" || lower(get(cHome)) == "yes";
        out.push_back(r);
    }
    if (out.empty()) { why = skipped ? "no FM repeaters in the file" : "no rows in the file"; return false; }
    return true;
}

std::string rptToChirp(const std::vector<Repeater>& list) {
    std::string o = "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,"
                    "CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE,Grid,Lat,Lon,Hidden,Home\n";
    char b[96];
    int n = 0;
    for (const auto& r : list) {
        const char* dup = r.dup == '+' ? "+" : r.dup == '-' ? "-" : r.dup == 's' ? "split" : r.dup == 'o' ? "off" : "";
        snprintf(b, sizeof b, "%d,", n++);
        o += b + csvField(r.name);
        snprintf(b, sizeof b, ",%.6f,%s,%.6f,", r.rxHz / 1e6, dup, r.offHz / 1e6);
        o += b;
        o += r.toneMode == 1 ? "Tone" : r.toneMode == 2 ? "TSQL" : "";
        snprintf(b, sizeof b, ",%.1f,%.1f,023,NN,023,Tone->Tone,", r.rTone / 10.0, r.cTone / 10.0);
        o += b + csvField(r.mode) + ",5.00,,50W," + csvField(r.comment) + ",,,,,";
        o += csvField(r.grid) + ",";
        if (r.hasPos && r.grid.empty()) { snprintf(b, sizeof b, "%.5f,%.5f", r.lat, r.lon); o += b; }
        else o += ",";
        o += r.hidden ? ",1" : ",";
        o += r.home ? ",1\n" : ",\n";
    }
    return o;
}

double rptKm(double lat1, double lon1, double lat2, double lon2) {
    const double k = M_PI / 180;
    double dl = (lat2 - lat1) * k, dn = (lon2 - lon1) * k;
    double a = sin(dl / 2) * sin(dl / 2) + cos(lat1 * k) * cos(lat2 * k) * sin(dn / 2) * sin(dn / 2);
    return 6371.0 * 2 * atan2(sqrt(a), sqrt(1 - a));
}

std::vector<RptView> rptView(const std::vector<Repeater>& list, const RadioFm& fm, bool haveMe, double myLat, double myLon, bool showHidden) {
    std::vector<RptView> v;
    for (int i = 0; i < (int)list.size(); i++) {
        const Repeater& r = list[i];
        if (r.hidden && !showHidden) continue;
        bool rxOnly = false;
        if (fm.known) {
            uint32_t rb = rptBand(r.rxHz);
            if (!(rb & fm.rx)) continue;                         // the radio cannot receive it: not shown (Wayne)
            uint64_t tx = r.txHz();
            rxOnly = !tx || !(rptBand(tx) & fm.tx);
        } else rxOnly = r.dup == 'o';
        double km = haveMe && r.hasPos ? rptKm(myLat, myLon, r.lat, r.lon) : -1;
        v.push_back({i, km, rxOnly});
    }
    std::stable_sort(v.begin(), v.end(), [](const RptView& a, const RptView& b) {
        if ((a.km >= 0) != (b.km >= 0)) return a.km >= 0;        // with a distance first
        return a.km >= 0 && a.km < b.km;
    });
    return v;
}
