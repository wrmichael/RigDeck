#include "settings.h"
#include <strings.h>
#include <vector>
#include "qso.h"
#include "aprs.h"
#include "dxhours.h"
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cctype>

std::string upperTrim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    std::string r = s.substr(a, b - a);
    for (auto& ch : r) ch = (char)toupper((unsigned char)ch);
    return r;
}

bool validCall(const std::string& c) {
    if (c.size() < 3 || c.size() > 11) return false;
    bool digit = false, alpha = false;
    for (char ch : c) {
        if (isdigit((unsigned char)ch)) digit = true;
        else if (ch >= 'A' && ch <= 'Z') alpha = true;
        else if (ch != '/') return false;
    }
    return digit && alpha;
}

bool validGrid(const std::string& g) {
    if (g.size() != 4 && g.size() != 6) return false;
    if (g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R') return false;
    if (!isdigit((unsigned char)g[2]) || !isdigit((unsigned char)g[3])) return false;
    if (g.size() == 6 && (g[4] < 'A' || g[4] > 'X' || g[5] < 'A' || g[5] > 'X')) return false;
    return true;
}

static bool toInt(const std::string& v, int lo, int hi, int& out) {
    if (v.empty()) return false;
    char* end = nullptr;
    long n = strtol(v.c_str(), &end, 0);
    if (*end != 0 || n < lo || n > hi) return false;
    out = (int)n;
    return true;
}

bool Settings::set(const std::string& k, const std::string& v) {
    if (k == "call") { std::string c = upperTrim(v); if (!c.empty() && !validCall(c)) return false; call = c; return true; }
    if (k == "grid") { std::string g = upperTrim(v); if (!g.empty() && !validGrid(g)) return false; grid = g; return true; }
    if (k == "op") { std::string c = upperTrim(v); if (!c.empty() && !validCall(c)) return false; op = c; return true; }
    if (k == "mySig" || k == "mySigInfo") {
        std::string t = upperTrim(v);
        if (t.size() > (k == "mySig" ? 12u : 40u)) return false;
        for (char ch : t) if (!isalnum((unsigned char)ch) && ch != '-' && ch != ',' && ch != '/' && ch != ' ') return false;
        (k == "mySig" ? mySig : mySigInfo) = t;
        return true;
    }
    if (k == "cqTag") {                                   // what FT8 can carry after CQ: 1-4 letters or 3 digits
        std::string t = upperTrim(v);
        if (t.size() > 3 && t.compare(0, 3, "CQ ") == 0) t = upperTrim(t.substr(3));
        bool letters = !t.empty() && t.size() <= 4 && t.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos;
        bool digits = t.size() == 3 && t.find_first_not_of("0123456789") == std::string::npos;
        if (!t.empty() && !letters && !digits) return false;
        cqTag = t;
        return true;
    }
    if (k == "rigName") {                               // printable, no quotes or slashes, at most 24 characters
        std::string t = v;
        while (!t.empty() && t.front() == ' ') t.erase(0, 1);
        while (!t.empty() && t.back() == ' ') t.pop_back();
        if (t.size() > 24) return false;
        for (unsigned char ch : t) if (ch < 32 || ch == '"' || ch == '/' || ch == '\\' || ch == '<' || ch == '>') return false;
        rigName = t;
        return true;
    }
    if (k == "apSsid") { if (v.empty() || v.size() > 32) return false; apSsid = v; return true; }
    if (k == "apPass") { if (!v.empty() && (v.size() < 8 || v.size() > 63)) return false; apPass = v; return true; }
    if (k == "staSsid") { if (v.size() > 32) return false; staSsid = v; return true; }
    if (k == "staPass") { if (v.size() > 63) return false; staPass = v; return true; }
    if (k == "staSsid2") { if (v.size() > 32) return false; staSsid2 = v; return true; }
    if (k == "staPass2") { if (v.size() > 63) return false; staPass2 = v; return true; }
    if (k == "staSsid3") { if (v.size() > 32) return false; staSsid3 = v; return true; }
    if (k == "staPass3") { if (v.size() > 63) return false; staPass3 = v; return true; }
    if (k == "staSsid4") { if (v.size() > 32) return false; staSsid4 = v; return true; }
    if (k == "staPass4") { if (v.size() > 63) return false; staPass4 = v; return true; }
    if (k == "qrzUser") { if (v.size() > 40 || v.find(' ') != std::string::npos) return false; qrzUser = v; return true; }
    if (k == "qrzPass") { if (v.size() > 64) return false; qrzPass = v; return true; }
    if (k == "mailHost" || k == "mailUser" || k == "mailPass" || k == "mailTo") {
        // No line breaks or control characters: these go into SMTP commands
        if (v.size() > (k == "mailTo" ? 200u : 80u)) return false;
        for (unsigned char ch : v) if (ch < 32) return false;
        if (k != "mailPass" && v.find(' ') != std::string::npos && k != "mailTo") return false;
        (k == "mailHost" ? mailHost : k == "mailUser" ? mailUser : k == "mailPass" ? mailPass : mailTo) = v;
        return true;
    }
    if (k == "wlRole") return toInt(v, 0, 2, wlRole);
    if (k == "wlWithinN") return toInt(v, 0, 9999, wlWithinN);
    if (k == "wlWithinU") { if (v != "d" && v != "m" && v != "y") return false; wlWithinU = v; return true; }
    if (k == "wlMaster" || k == "wlCalls") {
        if (v.size() > (k == "wlCalls" ? 400u : 63u)) return false;
        for (unsigned char ch : v) if (ch < 32 || (ch == ' ' && k == "wlMaster") || ch == '"' || ch == '\\') return false;
        (k == "wlMaster" ? wlMaster : wlCalls) = v;
        return true;
    }
    if (k == "logHost") { if (v.size() > 63) return false; logHost = v; return true; }
    if (k == "civAddr") return toInt(v, 1, 0xDF, civAddr);
    if (k == "civBaud") return toInt(v, 4800, 115200, civBaud);
    if (k == "radioType") return toInt(v, 0, 8, radioType);
    if (k == "pttMethod") return toInt(v, 0, 3, pttMethod);
    if (k == "catRts") return toInt(v, 0, 1, catRts);
    if (k == "gridGps") return toInt(v, 0, 1, gridGps);
    if (k == "spkRadio") return toInt(v, 0, 1, spkRadio);
    if (k == "spkVol") return toInt(v, 0, 100, spkVol);
    if (k == "logMapN") return toInt(v, 10, 2000, logMapN);
    if (k == "parkNear") return toInt(v, 100, 50000, parkNear);
    if (k == "parkUpd") return toInt(v, 0, 365, parkUpd);
    if (k.size() == 7 && k.compare(0, 6, "staOff") == 0 && k[6] >= '1' && k[6] <= '4') return toInt(v, 0, 1, staOff[k[6] - '1']);
    if (k == "ctWpm") return toInt(v, 5, 50, ctWpm);
    if (k == "ctEff") return toInt(v, 3, 50, ctEff);
    if (k == "ctTone") return toInt(v, 300, 1000, ctTone);
    if (k == "ctVol") return toInt(v, 0, 100, ctVol);
    if (k == "ctOrder") return toInt(v, 0, 1, ctOrder);
    if (k == "ctN") return toInt(v, 2, 41, ctN);
    if (k == "ctAuto") return toInt(v, 0, 1, ctAuto);
    if (k == "ctKey") return toInt(v, 0, 1, ctKey);
    if (k == "ctGroups") return toInt(v, 1, 50, ctGroups);
    if (k == "ctGlen") return toInt(v, 1, 10, ctGlen);
    if (k == "ctList") return toInt(v, 0, 1, ctList);
    if (k == "ctOnce") return toInt(v, 0, 1, ctOnce);
    if (k == "ctQstyle") return toInt(v, 0, 2, ctQstyle);
    if (k == "ctStats") {
        if (v.size() > 2000 || v.find('\n') != std::string::npos || v.find('\r') != std::string::npos) return false;
        ctStats = v;
        return true;
    }
    if (k == "dialMode") return toInt(v, 0, 0x17, dialMode);
    if (k == "dialData") return toInt(v, 0, 1, dialData);
    if (k == "dialHz") { long long x = atoll(v.c_str()); if (x < 100000 || x > 470000000LL) return false; dialHz = x; return true; }
    if (k == "catBaud") return toInt(v, 4800, 115200, catBaud);
    if (k == "catFound") {
        if (v.size() > 40 || v.find_first_not_of("0123456789,") != std::string::npos) return false;
        catFound = v;
        return true;
    }
    if (k == "keyWpm") { if (v == "0") { keyWpm = 0; return true; } return toInt(v, 6, 48, keyWpm); }
    if (k == "bootAskCq") return toInt(v, 0, 1, bootAskCq);
    if (k == "bootAskLog") return toInt(v, 0, 1, bootAskLog);
    if (k == "macroRptSec") return toInt(v, 0, 600, macroRptSec);
    if (k == "macroRptN") return toInt(v, 1, 999, macroRptN);
    if (k.size() == 6 && k.compare(0, 5, "macro") == 0 && k[5] >= '1' && k[5] <= '6') {
        if (v.size() > 90 || v.find('|') == std::string::npos) return false;
        for (unsigned char ch : v) if (ch < 0x20 || ch > 0x7E) return false;
        if (v.find('~') != std::string::npos) return false;
        macro[k[5] - '1'] = v;
        std::string n = msetName(msetOn);                            // the chosen set follows
        if (!n.empty()) {
            std::string m = n;
            for (int i = 0; i < 6; i++) m += "~" + macro[i];
            mset[msetOn - 1] = m;
        }
        return true;
    }
    if (k.size() == 5 && k.compare(0, 4, "mset") == 0 && k[4] >= '1' && k[4] < '1' + kMsets) {
        // "Name~Label|text~..." (up to 6 macros), or "" to delete the set
        int i = k[4] - '1';
        if (v.empty()) { if (i + 1 == msetOn) return false; mset[i].clear(); return true; }   // not the one in use
        if (v.size() > 600) return false;
        std::vector<std::string> f;
        size_t p = 0;
        for (;;) { size_t e = v.find('~', p); f.push_back(v.substr(p, e - p)); if (e == std::string::npos) break; p = e + 1; }
        if (f[0].empty() || f[0].size() > 16 || f.size() > 7) return false;
        for (size_t j = 0; j < f.size(); j++) {
            for (unsigned char ch : f[j]) if (ch < 0x20 || ch > 0x7E) return false;
            if (j && !f[j].empty() && (f[j].size() > 90 || f[j].find('|') == std::string::npos)) return false;
        }
        for (int j = 0; j < kMsets; j++)                             // names are unique (any case)
            if (j != i && strcasecmp(msetName(j + 1).c_str(), f[0].c_str()) == 0) return false;
        std::string m = f[0];
        for (int j = 1; j <= 6; j++) m += "~" + (j < (int)f.size() && !f[j].empty() ? f[j] : std::string("-|"));
        mset[i] = m;
        if (i + 1 == msetOn) selectMacroSet(msetOn);
        return true;
    }
    if (k.size() == 5 && k.compare(0, 4, "aset") == 0 && k[4] >= '1' && k[4] < '1' + kAsets) {
        int i = k[4] - '1';
        if (v.empty()) { aset[i].clear(); return true; }
        if (v.size() > 800) return false;
        std::vector<std::string> f;
        size_t p = 0;
        for (;;) { size_t e = v.find('~', p); f.push_back(v.substr(p, e - p)); if (e == std::string::npos) break; p = e + 1; }
        if (f[0].empty() || f[0].size() > 16 || f.size() > 11) return false;
        std::string m = f[0];
        for (size_t j = 0; j < f.size(); j++) {
            for (unsigned char ch : f[j]) if (ch < 0x20 || ch > 0x7E || ch == '|') return false;
            if (j && f[j].size() > 67) return false;
            if (j && !f[j].empty()) m += "~" + f[j];
        }
        for (int j = 0; j < kAsets; j++)                             // names are unique (any case)
            if (j != i && strcasecmp(asetName(j + 1).c_str(), f[0].c_str()) == 0) return false;
        aset[i] = m;
        return true;
    }
    if (k == "asetOn") return toInt(v, 1, kAsets, asetOn);
    if (k == "ftMulti") return toInt(v, 0, 1, ftMulti);
    if (k == "ftMultiN") return toInt(v, 2, 4, ftMultiN);
    if (k == "txKeep") return toInt(v, 0, 1, txKeep);
    if (k == "pwrMem") return toInt(v, 0, 1, pwrMem);
    if (k == "pwrBy") {
        if (v.size() > 1500 || v.find_first_of("\r\n=") != std::string::npos) return false;
        pwrBy = v;
        return true;
    }
    if (k == "msetOn") { int n = atoi(v.c_str()); return selectMacroSet(n); }
    if (k == "txFreq") return toInt(v, 200, 2900, txFreq);
    if (k == "autoAlc") return toInt(v, 0, 1, autoAlc);
    if (k == "txLevel") return toInt(v, 1, 100, txLevel);
    if (k == "micLevel") return toInt(v, 1, 100, micLevel);
    if (k == "talkOn") return toInt(v, 0, 1, talkOn);
    if (k == "loginOn") return toInt(v, 0, 1, loginOn);
    if (k == "opMode") return toInt(v, 0, 2, opMode);
    if (k == "cqParity") return toInt(v, 0, 1, cqParity);
    if (k == "useRR73") return toInt(v, 0, 1, useRR73);
    if (k == "maxRetries") return toInt(v, 1, 20, maxRetries);
    if (k == "watchdogMin") return toInt(v, 0, 120, watchdogMin);
    if (k == "rfPower") return toInt(v, -1, 100, rfPower);
    if (k == "logProto") return toInt(v, 0, 3, logProto);
    if (k == "logPort") return toInt(v, 1, 65535, logPort);
    if (k == "mailPort") return toInt(v, 1, 65535, mailPort);
    if (k == "cwWpm") return toInt(v, 20, 50, cwWpm);
    if (k == "cwDecFreq") return toInt(v, 200, 2900, cwDecFreq);
    if (k == "tuneRadio") return toInt(v, 0, 1, tuneRadio);
    if (k == "usbFullSpeed") return toInt(v, 0, 1, usbFullSpeed);
    if (k == "gpsClock") return toInt(v, 0, 1, gpsClock);
    if (k == "gpsBaud") return toInt(v, 4800, 115200, gpsBaud);
    if (k == "gpsDelayMs") return toInt(v, -500, 2000, gpsDelayMs);
    if (k == "gpsModule") return toInt(v, 0, 2, gpsModule);
    if (k == "gpsModBaud") return toInt(v, 4800, 115200, gpsModBaud);
    if (k == "gpsRxPin") return toInt(v, 0, 54, gpsRxPin);
    if (k == "gpsPpsPin") return toInt(v, -1, 54, gpsPpsPin);
    if (k == "bright") return toInt(v, 5, 100, bright);
    if (k == "contrast") return toInt(v, 50, 150, contrast);
    if (k == "uiTheme") return toInt(v, 0, 9, uiTheme);
    if (k == "uiMeter") return toInt(v, 0, 6, uiMeter);
    if (k == "uiRotate") { if (v != "0" && v != "90" && v != "180" && v != "270") return false; uiRotate = atoi(v.c_str()); return true; }
    if (k == "uiCtl") return toInt(v, 0, 3, uiCtl);
    if (k == "consoleLog") return toInt(v, -1, 1, consoleLog);
    if (k == "betaNotice") return toInt(v, -1, 1, betaNotice);
    if (k == "updSeen") { if (v.size() > 20) return false; for (char c : v) if (!isalnum((unsigned char)c) && c != '.' && c != '-') return false; updSeen = v; return true; }
    if (k == "confirmQso") return toInt(v, 0, 1, confirmQso);
    if (k == "deadman") return toInt(v, 0, 1, deadman);
    if (k == "dnw") {                                   // calls, or prefixes ending in *, at most 100 and 600 characters
        std::string out;
        auto list = parseCallList(v);
        if (list.size() > 100) return false;
        for (const auto& c : list) {
            if (c.size() > 13 || c == "*" || c.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/*") != std::string::npos) return false;
            if (c.find('*') != std::string::npos && c.find('*') != c.size() - 1) return false;
            if (!out.empty()) out += ',';
            out += c;
        }
        if (out.size() > 600) return false;
        dnw = out;
        return true;
    }
    if (k == "prioOn") return toInt(v, 0, 1, prioOn);
    if (k == "pktCall") { std::string c = upperTrim(v); if (!c.empty() && !aprs::validCallSsid(c)) return false; pktCall = c; return true; }
    if (k == "pktFreq") { long long hz = atoll(v.c_str()); if (hz < 1800000 || hz > 450000000) return false; pktFreq = hz; return true; }
    if (k == "pktAccept") return toInt(v, 0, 1, pktAccept);
    if (k == "pktTxDelay") return toInt(v, 100, 2000, pktTxDelay);
    if (k == "kissPort") return toInt(v, 0, 65535, kissPort);
    if (k == "bbsOn") return toInt(v, 0, 1, bbsOn);
    if (k == "bbsTelnet") return toInt(v, 0, 65535, bbsTelnet);
    if (k == "bbsUsers") {
        if (v.size() > 2000 || v.find_first_of("\n\r=") != std::string::npos) return false;
        bbsUsers = v;
        return true;
    }
    if (k == "bbsCall") { std::string c = upperTrim(v); if (!c.empty() && !aprs::validCallSsid(c)) return false; bbsCall = c; return true; }
    if (k == "aprsCall") { std::string c = upperTrim(v); if (!c.empty() && !aprs::validCallSsid(c)) return false; aprsCall = c; return true; }
    if (k == "aprsFreq") { long long hz = atoll(v.c_str()); if (hz < 28000000 || hz > 450000000) return false; aprsFreq = hz; return true; }
    if (k == "aprsBeaconMin") return toInt(v, 0, 120, aprsBeaconMin);
    if (k == "aprsSmart") return toInt(v, 0, 1, aprsSmart);
    if (k == "aprsSbFast") return toInt(v, 20, 600, aprsSbFast);
    if (k == "aprsSbSlow") return toInt(v, 1, 120, aprsSbSlow);
    if (k == "aprsSbLow") return toInt(v, 1, 50, aprsSbLow);
    if (k == "aprsSbHigh") return toInt(v, 10, 200, aprsSbHigh);
    if (k == "aprsSbTurn") return toInt(v, 5, 90, aprsSbTurn);
    if (k == "aprsSbMinTurn") return toInt(v, 5, 120, aprsSbMinTurn);
    if (k == "aprsTrail") return toInt(v, 0, 1, aprsTrail);
    if (k == "aprsTrack") return toInt(v, 0, 2, aprsTrack);
    if (k == "aprsTrackKeep") return toInt(v, 0, 1, aprsTrackKeep);
    if (k == "aprsSub") return toInt(v, 0, 2, aprsSub);
    if (k == "aprsSym") { if (v.size() != 2 || v[0] < 33 || v[0] > 126 || v[1] < 33 || v[1] > 126) return false; aprsSym = v; return true; }
    if (k == "aprsComment") { if (v.size() > 40) return false; for (unsigned char ch : v) if (ch < 32 || ch > 126 || ch == '|' || ch == '~') return false; aprsComment = v; return true; }
    if (k == "aprsPath") {                              // e.g. WIDE1-1,WIDE2-1 (empty = direct only)
        std::string t = upperTrim(v);
        if (!t.empty()) {
            int n = 0;
            size_t p = 0;
            while (true) {
                size_t c = t.find(',', p);
                std::string d = t.substr(p, c == std::string::npos ? std::string::npos : c - p);
                if (!aprs::validCallSsid(d) || ++n > 8) return false;
                if (c == std::string::npos) break;
                p = c + 1;
            }
        }
        aprsPath = t;
        return true;
    }
    if (k == "aprsLat" || k == "aprsLon") {
        std::string t = upperTrim(v);
        if (!t.empty()) { char* e = nullptr; double d = strtod(t.c_str(), &e); if (*e || d < (k == "aprsLat" ? -90 : -180) || d > (k == "aprsLat" ? 90 : 180)) return false; }
        (k == "aprsLat" ? aprsLat : aprsLon) = t;
        return true;
    }
    if (k == "aprsLevel") return toInt(v, 1, 100, aprsLevel);
    if (k == "prio") { prio = prioText(parsePrio(v)); return true; }
    if (k == "dxKm") return toInt(v, 100, 20000, dxKm);
    if (k == "dxOn") return toInt(v, 0, 1, dxOn);
    if (k == "dxGrey") return toInt(v, 0, 1, dxGrey);
    if (k == "dxGreyMin") return toInt(v, 5, 120, dxGreyMin);
    if (k == "dxWin") {                                       // UTC windows; new lines become commas (one line in the file)
        std::string t = v;
        for (char& c : t) if (c == '\n' || c == '\r') c = ',';
        std::vector<DxWindow> w;
        std::string err;
        if (t.size() > 300 || t.find('=') != std::string::npos || !parseDxWindows(t, w, err)) return false;
        dxWin = t;
        return true;
    }
    if (k == "txLevels") {
        if (v.size() > 400 || v.find_first_of("\r\n=") != std::string::npos) return false;
        txLevels = v;
        return true;
    }
    if (k == "deadmanHost") {
        std::string h = v;
        while (!h.empty() && h.back() == ' ') h.pop_back();
        while (!h.empty() && h.front() == ' ') h.erase(0, 1);
        if (h.empty() || h.size() > 60 || h.find_first_of(" /\\") != std::string::npos) return false;
        deadmanHost = h;
        return true;
    }
    return false;
}

std::string Settings::serialize(bool secrets) const {
    char b[64];
    std::string s;
    auto S = [&](const char* k, const std::string& v) { s += k; s += '='; s += v; s += '\n'; };
    auto I = [&](const char* k, int v) { snprintf(b, sizeof b, "%d", v); S(k, b); };
    S("rigName", rigName); S("call", call); S("grid", grid); S("op", op); S("mySig", mySig); S("mySigInfo", mySigInfo); S("cqTag", cqTag); S("apSsid", apSsid); S("staSsid", staSsid); S("staSsid2", staSsid2); S("staSsid3", staSsid3); S("staSsid4", staSsid4); S("logHost", logHost);
    S("qrzUser", qrzUser); S("mailHost", mailHost); S("mailUser", mailUser); S("mailTo", mailTo); I("mailPort", mailPort);
    if (secrets) { S("apPass", apPass); S("staPass", staPass); S("staPass2", staPass2); S("staPass3", staPass3); S("staPass4", staPass4); S("mailPass", mailPass); S("qrzPass", qrzPass); }
    I("gridGps", gridGps); I("radioType", radioType); I("pttMethod", pttMethod); I("catRts", catRts); I("spkRadio", spkRadio); I("spkVol", spkVol); I("logMapN", logMapN); I("parkNear", parkNear); I("parkUpd", parkUpd);
    I("staOff1", staOff[0]); I("staOff2", staOff[1]); I("staOff3", staOff[2]); I("staOff4", staOff[3]);
    I("ctWpm", ctWpm); I("ctEff", ctEff); I("ctTone", ctTone); I("ctVol", ctVol); I("ctOrder", ctOrder); I("ctN", ctN); I("ctAuto", ctAuto); I("ctKey", ctKey);
    I("ctGroups", ctGroups); I("ctGlen", ctGlen); I("ctList", ctList); I("ctOnce", ctOnce); I("ctQstyle", ctQstyle); S("ctStats", ctStats); I("dialMode", dialMode); I("dialData", dialData); s += "dialHz=" + std::to_string(dialHz) + "\n"; I("catBaud", catBaud); S("catFound", catFound); I("keyWpm", keyWpm); I("macroRptSec", macroRptSec); I("bootAskCq", bootAskCq); I("bootAskLog", bootAskLog); I("macroRptN", macroRptN);
    I("wlRole", wlRole); S("wlMaster", wlMaster); I("wlWithinN", wlWithinN); S("wlWithinU", wlWithinU); S("wlCalls", wlCalls);
    for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, "macro%d", i + 1); S(b, macro[i]); }
    for (int i = 0; i < kMsets; i++) { snprintf(b, sizeof b, "mset%d", i + 1); S(b, mset[i]); }   // after the macros
    I("msetOn", msetOn);
    for (int i = 0; i < kAsets; i++) { snprintf(b, sizeof b, "aset%d", i + 1); S(b, aset[i]); }
    I("asetOn", asetOn); I("ftMulti", ftMulti); I("ftMultiN", ftMultiN); I("txKeep", txKeep); I("pwrMem", pwrMem); S("pwrBy", pwrBy);
    I("civAddr", civAddr); I("civBaud", civBaud); I("txFreq", txFreq); I("autoAlc", autoAlc); I("txLevel", txLevel); I("micLevel", micLevel); I("talkOn", talkOn); I("loginOn", loginOn);
    I("opMode", opMode); I("cqParity", cqParity); I("useRR73", useRR73); I("maxRetries", maxRetries);
    I("watchdogMin", watchdogMin); I("rfPower", rfPower); I("logProto", logProto); I("logPort", logPort);
    I("cwWpm", cwWpm); I("cwDecFreq", cwDecFreq); I("usbFullSpeed", usbFullSpeed); I("tuneRadio", tuneRadio); I("gpsClock", gpsClock); I("gpsBaud", gpsBaud); I("gpsDelayMs", gpsDelayMs);
    I("gpsModule", gpsModule); I("gpsModBaud", gpsModBaud); I("gpsRxPin", gpsRxPin); I("gpsPpsPin", gpsPpsPin);
    I("bright", bright); I("contrast", contrast); I("uiTheme", uiTheme); I("uiMeter", uiMeter); I("uiRotate", uiRotate); I("uiCtl", uiCtl); I("consoleLog", consoleLog); I("betaNotice", betaNotice); S("updSeen", updSeen); I("confirmQso", confirmQso); I("deadman", deadman); S("dnw", dnw); I("prioOn", prioOn); S("prio", prio); I("dxKm", dxKm);
    I("dxOn", dxOn); S("dxWin", dxWin); I("dxGrey", dxGrey); I("dxGreyMin", dxGreyMin);
    S("pktCall", pktCall); s += "pktFreq=" + std::to_string(pktFreq) + "\n"; I("pktAccept", pktAccept); I("pktTxDelay", pktTxDelay); I("kissPort", kissPort); I("bbsOn", bbsOn); S("bbsCall", bbsCall); I("bbsTelnet", bbsTelnet); if (secrets) S("bbsUsers", bbsUsers);
    S("aprsCall", aprsCall); s += "aprsFreq=" + std::to_string(aprsFreq) + "\n"; I("aprsBeaconMin", aprsBeaconMin); I("aprsSmart", aprsSmart); I("aprsSbFast", aprsSbFast); I("aprsSbSlow", aprsSbSlow);
    I("aprsSbLow", aprsSbLow); I("aprsSbHigh", aprsSbHigh); I("aprsSbTurn", aprsSbTurn); I("aprsSbMinTurn", aprsSbMinTurn); I("aprsTrail", aprsTrail); I("aprsTrack", aprsTrack); I("aprsTrackKeep", aprsTrackKeep);
    I("aprsSub", aprsSub); S("aprsSym", aprsSym); S("aprsComment", aprsComment);
    S("aprsPath", aprsPath); S("aprsLat", aprsLat); S("aprsLon", aprsLon); I("aprsLevel", aprsLevel); S("deadmanHost", deadmanHost); S("txLevels", txLevels);
    return s;
}

static std::string jesc(const std::string& in) {
    std::string o;
    for (unsigned char c : in) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o;
}

std::string Settings::json() const {
    std::string text = serialize(false), o = "{";
    size_t pos = 0;
    bool first = true;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos), eq = text.find('=', pos);
        if (nl == std::string::npos) break;
        if (eq != std::string::npos && eq < nl) {
            if (!first) o += ',';
            first = false;
            o += '"' + text.substr(pos, eq - pos) + "\":\"" + jesc(text.substr(eq + 1, nl - eq - 1)) + '"';
        }
        pos = nl + 1;
    }
    o += std::string(",\"apPassSet\":") + (apPass.empty() ? "false" : "true");
    o += std::string(",\"staPassSet\":") + (staPass.empty() ? "false" : "true");
    o += std::string(",\"staPass2Set\":") + (staPass2.empty() ? "false" : "true");
    o += std::string(",\"staPass3Set\":") + (staPass3.empty() ? "false" : "true");
    o += std::string(",\"staPass4Set\":") + (staPass4.empty() ? "false" : "true");
    o += std::string(",\"mailPassSet\":") + (mailPass.empty() ? "false" : "true");
    o += std::string(",\"qrzPassSet\":") + (qrzPass.empty() ? "false" : "true");
    return o + "}";
}

std::string Settings::msetName(int n) const {
    if (n < 1 || n > kMsets) return "";
    const std::string& m = mset[n - 1];
    return m.substr(0, m.find('~'));
}

bool Settings::selectMacroSet(int n) {
    if (msetName(n).empty()) return false;
    std::string m = mset[n - 1];
    size_t p = m.find('~');
    for (int i = 0; i < 6; i++) {
        if (p == std::string::npos) { macro[i] = "-|"; continue; }
        size_t e = m.find('~', p + 1);
        macro[i] = m.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1);
        p = e;
    }
    msetOn = n;
    return true;
}

bool Settings::load(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return false;
    char chunk[256];
    std::string l;
    while (fgets(chunk, sizeof chunk, f)) {                 // lines of any length (ctStats can be ~1 kB)
        l += chunk;
        if (l.empty() || (l.back() != '\n' && !feof(f))) continue;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        size_t eq = l.find('=');
        if (eq != std::string::npos) set(l.substr(0, eq), l.substr(eq + 1));
        l.clear();
    }
    if (!l.empty()) { size_t eq = l.find('='); if (eq != std::string::npos) set(l.substr(0, eq), l.substr(eq + 1)); }
    fclose(f);
    return true;
}

std::string Settings::saveErr;

bool Settings::save(const std::string& path) const {
    auto fail = [&](const char* step) { saveErr = std::string(step) + ": " + strerror(errno); return false; };
    saveErr.clear();
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return fail(("open " + tmp).c_str());
    std::string s = serialize(true);
    bool ok = fwrite(s.data(), 1, s.size(), f) == s.size();
    if (!ok) { int e = errno; fclose(f); remove(tmp.c_str()); errno = e; return fail(("write " + tmp).c_str()); }
    if (fclose(f) != 0) { int e = errno; remove(tmp.c_str()); errno = e; return fail(("close " + tmp).c_str()); }
    if (remove(path.c_str()) != 0 && errno != ENOENT) return fail(("remove " + path).c_str());   // SPIFFS rename does not overwrite
    if (rename(tmp.c_str(), path.c_str()) != 0) return fail(("rename to " + path).c_str());
    return true;
}

std::string Settings::asetName(int n) const {
    if (n < 1 || n > kAsets) return "";
    return aset[n - 1].substr(0, aset[n - 1].find('~'));
}

std::vector<std::string> Settings::asetMsgs(int n) const {
    std::vector<std::string> out;
    if (asetName(n).empty()) return out;
    const std::string& m = aset[n - 1];
    size_t p = m.find('~');
    while (p != std::string::npos) {
        size_t e = m.find('~', p + 1);
        std::string t = m.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1);
        if (!t.empty()) out.push_back(t);
        p = e;
    }
    return out;
}

// "key:value;key:value" lists (txLevels, pwrBy)
static int kvGet(const std::string& list, const std::string& key) {
    size_t p = 0;
    while (p < list.size()) {
        size_t e = list.find(';', p);
        if (e == std::string::npos) e = list.size();
        std::string item = list.substr(p, e - p);
        size_t c = item.rfind(':');
        if (c != std::string::npos && item.substr(0, c) == key) return atoi(item.c_str() + c + 1);
        p = e + 1;
    }
    return -1;
}
static bool kvPut(std::string& list, const std::string& key, int v, size_t maxLen) {
    if (key.empty() || key.find_first_of(";:=\r\n") != std::string::npos) return false;
    std::string out;
    size_t p = 0;
    while (p < list.size()) {
        size_t e = list.find(';', p);
        if (e == std::string::npos) e = list.size();
        std::string item = list.substr(p, e - p);
        size_t c = item.rfind(':');
        if (c != std::string::npos && item.substr(0, c) != key && !item.empty()) out += (out.empty() ? "" : ";") + item;
        p = e + 1;
    }
    out += (out.empty() ? "" : ";") + key + ":" + std::to_string(v);
    if (out.size() > maxLen) return false;
    list = out;
    return true;
}

int Settings::pwrFor(const std::string& key) const {
    int v = kvGet(pwrBy, key);
    return v >= 0 && v <= 100 ? v : -1;
}
void Settings::rememberPwr(const std::string& key, int pct) {
    if (pct >= 0 && pct <= 100) kvPut(pwrBy, key, pct, 1500);
}

int Settings::levelFor(const std::string& radio) const {
    size_t p = 0;
    while (p < txLevels.size()) {
        size_t e = txLevels.find(';', p);
        if (e == std::string::npos) e = txLevels.size();
        std::string item = txLevels.substr(p, e - p);
        size_t c = item.rfind(':');
        if (c != std::string::npos && item.substr(0, c) == radio) {
            int l = atoi(item.c_str() + c + 1);
            return l >= 1 && l <= 100 ? l : -1;
        }
        p = e + 1;
    }
    return -1;
}

void Settings::rememberLevel(const std::string& radio, int lvl) {
    if (radio.empty() || radio.find_first_of(";:=\r\n") != std::string::npos) return;
    std::string out;
    size_t p = 0;
    while (p < txLevels.size()) {                      // every other radio's entry stays as it was
        size_t e = txLevels.find(';', p);
        if (e == std::string::npos) e = txLevels.size();
        std::string item = txLevels.substr(p, e - p);
        size_t c = item.rfind(':');
        if (c != std::string::npos && item.substr(0, c) != radio && !item.empty()) out += (out.empty() ? "" : ";") + item;
        p = e + 1;
    }
    out += (out.empty() ? "" : ";") + radio + ":" + std::to_string(lvl);
    if (out.size() <= 400) txLevels = out;
}
