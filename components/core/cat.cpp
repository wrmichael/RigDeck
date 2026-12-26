// Text CAT for the Yaesu FTX-1 and the QRP Labs QMX / QMX+. Both use ASCII commands ending in ';'
// but agree on little else, so every function branches on the protocol. State is translated to
// the Icom numbering the rest of the firmware uses (see civ.h).
//
// FTX-1 (CAT Operation Reference Manual 2507): FA 9 digits, MD0x, TX0/1, SM0, RM meters, PC with a
//   head digit (1 field head, 2 SPA-1), KM/KY for keyer text.
// QMX (CAT manual 1_04): TS-480 subset. IF carries frequency, TX state and mode; TQ keys the
//   transmitter; MD6 is the digital mode; KY sends keyer text.
// Kenwood / Elecraft (TS-2000, TS-480, TS-590, K2, K3, KX2, KX3): the same IF layout and FA, TX; / RX;
//   for PTT, Kenwood's mode digits (1 LSB 2 USB 3 CW 4 FM 5 AM 6 FSK 7 CW-R 9 FSK-R); FT8 runs in USB.
//   Elecraft answers ID017 on all models; the K3 / KX3 / KX2 also answer OM; (product number at the
//   end: 00 K3, 01 KX3, 02 KX2). On those, mode 6 is DATA: FT8 uses DATA (MD6) with DATA A (DT0),
//   and PC is the power in watts (KX2 up to 10 W, KX3 15 W, K3 100 W). The K2 answers OM with ?.
// Other Yaesu radios (FTDX10, FT-991A, FT-710, FTDX101, FT-891): the FTX-1 commands, but PC is
//   three digits of watts without the FTX-1's head digit.
#include "civ.h"
#include "clock.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cctype>

void Radio::sendText(const std::string& s, bool front) {
    if (proto == RP_NONE) return;
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<uint8_t> f(s.begin(), s.end());
    if (front) q_.push_front(f);
    else if (q_.size() < 24) q_.push_back(f);
}

static std::string fmt(const char* f, long long a, long long b = 0) {
    char buf[40];
    snprintf(buf, sizeof buf, f, a, b);
    return buf;
}

static int scale255(int percent) { return (percent * 255 + 50) / 100; }
static int pct255(int v) { return (v * 100 + 127) / 255; }
static int num(const std::string& s, size_t pos, size_t n = std::string::npos) {
    if (pos >= s.size()) return 0;
    return atoi(s.substr(pos, n).c_str());
}

// ---------------------------------------------------------------------------- commands
void Radio::tSetFreq(uint64_t hz) {
    sendText(proto == RP_YAESU ? fmt("FA%09lld;", (long long)hz) : fmt("FA%lld;", (long long)hz));
    sendText(proto == RP_YAESU ? "FA;" : "IF;");
}

void Radio::tSetUsbData() {
    if (proto == RP_YAESU) { sendText("MD0C;"); sendText("MD0;"); }      // DATA-U
    else if (proto == RP_KENWOOD && ecModel_ >= 0) { sendText("MD6;"); sendText("DT0;"); sendText("IF;"); }   // Elecraft DATA A
    else if (proto == RP_KENWOOD) {                                        // USB, data on (DA1)
        // TS-590 / TS-990: DA1 is data mode (USB-D in flrig), with the data input for transmit. Also sent to the
        // FX-4CR (TS-590S CAT). TS-2000 (19) and TS-480 (20) have no DA.
        sendText("MD2;");
        if (textId_ != 19 && textId_ != 20) sendText("DA1;");
        sendText("IF;");
    }
    else { sendText("Q90;"); sendText("MD6;"); sendText("MD;"); }        // IQ mode off, DIGI
}

void Radio::tSetRfPower(int percent) {
    if (proto == RP_KENWOOD && ecModel_ >= 0) {                          // K3 / KX3 / KX2: PC + watts
        int w = (percent * ecMaxW() + 50) / 100;
        if (w < 1) w = 1;
        sendText(fmt("PC%03lld;", w));
        sendText("PC;");
        return;
    }
    if (proto == RP_YAESU && pcHead_ == 0 && textId_ && !isFtx1()) {   // FTDX10 and friends: PC + watts
        int w = (percent * 100 + 50) / 100;
        if (w < 5) w = 5;
        sendText(fmt("PC%03lld;", w));
        sendText("PC;");
        return;
    }
    if (proto != RP_YAESU || pcHead_ < 1) return;                        // QMX / Kenwood: left as the radio has it
    int maxW = pcHead_ == 2 ? 100 : 10;
    int w = (percent * maxW + 50) / 100;
    if (w < (pcHead_ == 2 ? 5 : 1)) w = pcHead_ == 2 ? 5 : 1;
    sendText(fmt("PC%lld%03lld;", pcHead_, w));
    sendText("PC;");
}

// Icom mode code -> the radio's own. 0 = no such mode.
static char yaesuMode(uint8_t m) {
    switch (m) {
    case 0x00: return '1'; case 0x01: return '2'; case 0x02: return '5'; case 0x03: return '3';
    case 0x04: return '6'; case 0x05: return '4'; case 0x07: return '7'; case 0x08: return '9';
    case 0x17: return 'H';
    default: return 0;
    }
}
static char kenwoodMode(uint8_t m) {
    switch (m) {
    case 0x00: return '1'; case 0x01: return '2'; case 0x02: return '5'; case 0x03: return '3';
    case 0x04: return '6'; case 0x05: return '4'; case 0x07: return '7'; case 0x08: return '9';
    default: return 0;
    }
}
static char qmxMode(uint8_t m) {
    switch (m) {
    case 0x00: return '1'; case 0x01: return '2'; case 0x03: return '3'; case 0x07: return '7';
    default: return 0;
    }
}

void Radio::tSetMode(uint8_t m) {
    char c = proto == RP_YAESU ? yaesuMode(m) : proto == RP_KENWOOD ? kenwoodMode(m) : qmxMode(m);
    if (!c) { ng++; return; }
    if (proto == RP_YAESU) { sendText(std::string("MD0") + c + ";"); sendText("MD0;"); }
    else { sendText(std::string("MD") + c + ";"); sendText("MD;"); }
    // Taken as set until the radio's answer comes: a setData() right after builds on this mode, not on the
    // one before (FTX-1, 2026-12-19: APRS sent MD04 then MD0C, DATA-U from the old USB, and the radio stayed in DATA-U).
    mode = m;
    dataMode = 0;
}

void Radio::tSetData(bool on) {
    if (proto == RP_KENWOOD && ecModel_ >= 0) { sendText(on ? "MD6;" : "MD2;"); if (on) sendText("DT0;"); sendText("IF;"); return; }
    if (proto == RP_KENWOOD) { ng++; return; }                          // no data mode: FT8 runs in USB
    int m = mode.load();
    char c;
    if (proto == RP_YAESU) {
        if (on) c = m == 0x00 ? '8' : m == 0x05 ? 'A' : 'C';
        else c = m == 0x00 ? '1' : m == 0x05 ? '4' : '2';
        sendText(std::string("MD0") + c + ";"); sendText("MD0;");
    } else {
        if (on) c = m == 0x00 ? '9' : '6';
        else c = m == 0x00 ? '1' : '2';
        sendText(std::string("MD") + c + ";"); sendText("MD;");
    }
}

void Radio::tSetLevel(uint8_t sub, int percent) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (sub == 0x0C) return setKeySpeed(6 + (percent * 42 + 50) / 100);
    if (proto != RP_YAESU) { ng++; return; }                             // QMX: levels are front-panel only
    switch (sub) {
    case 0x01: sendText(fmt("AG0%03lld;", scale255(percent))); sendText("AG0;"); break;
    case 0x02: sendText(fmt("RG0%03lld;", scale255(percent))); sendText("RG0;"); break;
    case 0x03: sendText(fmt("SQ0%03lld;", scale255(percent))); sendText("SQ0;"); break;
    case 0x06: sendText(fmt("RL0%02lld;", (percent + 5) / 10)); sendText("RL0;"); break;   // DNR level 0 (off) .. 10
    case 0x0A: tSetRfPower(percent); break;
    case 0x0B: sendText(fmt("MG%03lld;", percent)); sendText("MG;"); break;
    default: ng++; break;
    }
}

static int yaesuPaBand(uint64_t hz) { return hz < 76000000ULL ? 0 : hz < 300000000ULL ? 1 : 2; }

void Radio::tSetFunc(uint8_t sub, uint8_t v) {
    if (proto != RP_YAESU) { ng++; return; }
    int pb = yaesuPaBand(freq.load());
    switch (sub) {
    case 0x02: sendText(fmt("PA%lld%lld;", pb, pb ? (v ? 1 : 0) : (v > 2 ? 2 : v))); sendText(fmt("PA%lld;", pb)); break;
    case 0x12: sendText(fmt("GT0%lld;", v >= 1 && v <= 3 ? v : 4)); sendText("GT0;"); break;
    case 0x22: sendText(v ? "NL0005;" : "NL0000;"); sendText("NL0;"); break;      // no on/off command: level 0 is off
    case 0x40: {
        int lvl = level[0x06].load() / 10;
        sendText(fmt("RL0%02lld;", v ? (lvl > 0 ? lvl : 5) : 0)); sendText("RL0;");
        break;
    }
    case 0x41: sendText(fmt("BC0%lld;", v ? 1 : 0)); sendText("BC0;"); break;
    case 0x44: sendText(v ? "PR02;" : "PR01;"); sendText("PR0;"); break;
    case 0x46: sendText(fmt("VX%lld;", v ? 1 : 0)); sendText("VX;"); break;
    case 0x47: sendText(fmt("BI%lld;", v ? 1 : 0)); sendText("BI;"); break;
    default: ng++; break;
    }
}

void Radio::tSetAtt(bool on) {
    if (proto != RP_YAESU) { ng++; return; }
    sendText(on ? "RA01;" : "RA00;");
    sendText("RA0;");
}

void Radio::tVfo(uint8_t) {
    // The frequency shown is always the operating VFO: the FTX-1 swaps MAIN and SUB, the QMX
    // switches A/B and reports the active one in IF.
    if (proto == RP_YAESU) { sendText("SV;"); sendText("FA;"); sendText("MD0;"); }
    else { sendText("FR;"); }                                            // answer handled in textAnswer: toggles
}

void Radio::tSendCw(const std::string& t) {
    if (proto == RP_YAESU) {
        if (func[0x47].load() == 0) sendText("BI1;");
        sendText("KM1" + t + "};");                                      // write text memory 1 ...
        sendText("KY01;");                                               // ... and play it
        return;
    }
    // QMX: 24 characters per command, space padded, is accepted with "KY compatibility" on or off.
    for (size_t i = 0; i < t.size(); i += 24) {
        std::string part = t.substr(i, 24);
        part.resize(24, ' ');
        sendText("KY " + part + ";");
    }
}

// ---------------------------------------------------------------------------- polling
// FTX-1 MY POSITION / LATITUDE / LONGITUDE menu numbers. The CAT manual's table gives 05-01-08..10 but lists them
// under a second sub-group that is also numbered 01, so that may be a misprint; MAIN firmware V01-10 answered "?"
// to 05-01-08 (2026-12-05). When the MY POSITION item is refused, the next numbering is tried; the log names the
// one that answers.
const char* const Radio::kPosItems[3][3] = {{"050108", "050109", "050110"}, {"050201", "050202", "050203"}, {"050208", "050209", "050210"}};
void Radio::textPoll() {                                                 // mtx_ is held
    auto push = [this](const char* s) { q_.emplace_back(s, s + strlen(s)); };
    int step = pollStep_++;
    bool txNow = pttWanted || pttState;                 // keyed by RigDeck, or by the radio (mic PTT, its CW keyer): TX meters
    meterPollCount(clk::monoMs());
    if (proto == RP_YAESU && clockWanted && !txNow && clockState >= 0) {
        int64_t now = clk::monoMs();
        if (clkUntil_ || clkCoarseUntil_ || clkFineFrom_ || now >= clkNext_) { clockPoll(now); if (!q_.empty()) return; }
    } else if (clkUntil_ || clkCoarseUntil_ || clkFineFrom_) { clkUntil_ = clkCoarseUntil_ = clkFineFrom_ = 0; }   // not wanted, or TX
    // (FTX-1 position: not read. Its LATITUDE / LONGITUDE menu items (05-02-02/03 on MAIN V01-10) are the
    // position typed in for MY POSITION: MANUAL; with a GPS fix they still read 0, 0 (Wayne, 2026-12-07), and CAT
    // has no command for the GPS position.)
    if (proto == RP_YAESU) {
        static const char* rx[] = {"FA;", "SM0;", "MD0;", "SM0;", "TX;", "BI;", "PC;", "KS;"};
        static const char* tx[] = {"RM4;", "RM5;", "RM4;", "RM6;", "RM4;", "TX;"};
        push(txNow ? tx[step % 6] : rx[step % 8]);
        if (pwrPoll && !extPoll && !txNow && step % 16 == 9) push(step % 32 == 9 ? "SQ0;" : "RG0;");   // levels per mode
        if (subWanted && !txNow && isFtx1() && step % 8 == 3) push(step % 16 == 3 ? "FB;" : "MD1;");   // the SUB side
        if (extPoll && !txNow && (step & 1)) {
            static const char* ext[] = {"AG0;", "RG0;", "SQ0;", "MG;", "RL0;", "GT0;", "NL0;", "BC0;", "PR0;", "VX;", "RA0;", "PA"};
            const char* e = ext[extStep_++ % 12];
            if (!strcmp(e, "PA")) { std::string s = fmt("PA%lld;", yaesuPaBand(freq.load())); q_.emplace_back(s.begin(), s.end()); }
            else push(e);
        }
    } else if (proto == RP_KENWOOD) {
        static const char* rx[] = {"IF;", "IF;", "IF;", "KS;"};
        if (!txNow && ecModel_ >= 0 && step % 8 == 6) push("PC;");          // Elecraft: power setting
        else push(txNow ? "IF;" : rx[step % 4]);
    } else {
        static const char* rx[] = {"IF;", "SM;", "IF;", "KS;"};
        static const char* tx[] = {"IF;", "PC;", "SW;"};
        push(txNow ? tx[step % 3] : rx[step % 4]);
    }
}

// ---------------------------------------------------------------------------- the radio's clock (Yaesu DT)
static int64_t daysFromCivil(int y, int m, int d) {                     // days since 1970-01-01
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = (int)(y - era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void Radio::clockPoll(int64_t now) {                                    // mtx_ is held
    auto push = [this](const char* s) { q_.emplace_back(s, s + strlen(s)); };
    if (clkMinute_) { minutePoll(now); return; }
    if (!clkUntil_) {                                                    // a new reading
        if (clockState == 0 && ++clkTries_ > 3) { clockState = -1; return; }   // the radio does not answer DT
        clkUntil_ = now + 2600;
        clkSec_ = -1; clkDays_ = -1; clkTzOk_ = false;
        push("EX050101;"); push("DT0;");
        return;
    }
    if (now > clkUntil_) {                                               // the seconds did not change: try later
        clkUntil_ = 0;
        clkNext_ = now + 60000;
        char b[200];
        if (clkSec_ >= 0 && clkSec_ % 60 == 0 && clkDays_ >= 0) {
            // FTX-1 (MAIN V01-10, 2026-12-06): DT1 gives hh:mm:00, the seconds are always 00. The time is then
            // taken from the moment the minute changes (see minutePoll).
            clkMinute_ = true;
            clkNext_ = now;
            snprintf(b, sizeof b, "the radio's clock gives whole minutes only (DT1 %02d:%02d:00): the time is taken from the change of minute",
                     clkSec_ / 3600, clkSec_ / 60 % 60);
        } else if (clkSec_ >= 0)
            snprintf(b, sizeof b, "the radio's clock did not tick in 2.6 s (DT1 stayed %02d:%02d:%02d, %d time(s) so far); not used", clkSec_ / 3600,
                     clkSec_ / 60 % 60, clkSec_ % 60, ++clkStuck_);
        else snprintf(b, sizeof b, "the radio's date / time cannot be used: DT0 '%s', DT1 '%s' (%d time(s) so far)", clkDt0Raw_.c_str(),
                      clkDt1Raw_.c_str(), ++clkStuck_);
        clkNote_ = b;
        return;
    }
    push("DT1;");
}

// A radio whose DT1 shows whole minutes: first DT1 once a second (between the normal polls) until the minute
// changes (within a second), then, a minute later, DT1 every 50 ms from 1.3 s before that change until it comes:
// the time is then known to about 50 ms. After that only the fine window is needed (every 10 minutes).
void Radio::minutePoll(int64_t now) {                                   // mtx_ is held
    auto push = [this](const char* s) { q_.emplace_back(s, s + strlen(s)); };
    if (!clkCoarseUntil_ && !clkFineFrom_ && !clkUntil_) {               // start a reading
        clkSec_ = -1; clkDays_ = -1; clkTzOk_ = false;
        push("EX050101;"); push("DT0;");
        if (clkEdgeMono_ && now - clkEdgeMono_ < 1800000) {              // the minute change is known: the next one
            int64_t at = clkEdgeMono_ + ((now + 2000 - clkEdgeMono_) / 60000 + 1) * 60000;
            clkFineFrom_ = at - 1300;
        } else {
            clkCoarseUntil_ = now + 64000;
            clkCoarseNext_ = now + 300;
        }
        return;
    }
    if (clkCoarseUntil_) {
        if (now > clkCoarseUntil_) {
            clkCoarseUntil_ = 0;
            clkNext_ = now + 60000;
            char b[120];
            snprintf(b, sizeof b, "the radio's minute did not change in 64 s (DT1 '%s', %d time(s) so far); not used", clkDt1Raw_.c_str(), ++clkStuck_);
            clkNote_ = b;
            return;
        }
        if (now >= clkCoarseNext_) { push("DT1;"); clkCoarseNext_ = now + 1000; }
        return;
    }
    if (clkFineFrom_ && !clkUntil_) {
        if (now < clkFineFrom_) return;                                  // normal polls until shortly before
        clkUntil_ = now + 2700;
        clkSec_ = -1;
    }
    if (now > clkUntil_) {                                               // not where expected: find it again
        clkUntil_ = 0; clkFineFrom_ = 0; clkEdgeMono_ = 0;
        clkNext_ = now + 5000;
        char b[120];
        snprintf(b, sizeof b, "the radio's minute did not change when expected (DT1 '%s', %d time(s) so far)", clkDt1Raw_.c_str(), ++clkStuck_);
        clkNote_ = b;
        return;
    }
    push("DT1;");
}

void Radio::clockAnswer(const std::string& a) {                         // "DT0YYYYMMDD", "DT1HHMMSS" (local time)
    auto digits = [&](size_t from, size_t n) {
        if (a.size() < from + n) return -1;
        int v = 0;
        for (size_t i = from; i < from + n; i++) { if (!isdigit((unsigned char)a[i])) return -1; v = v * 10 + (a[i] - '0'); }
        return v;
    };
    if (a.size() < 3) return;
    int64_t now = clk::monoMs();
    std::lock_guard<std::mutex> lk(mtx_);
    if (a[2] == '0') clkDt0Raw_ = a.substr(0, 20);
    else if (a[2] == '1') clkDt1Raw_ = a.substr(0, 20);
    if (a[2] == '0' && a.size() == 11) {
        int y = digits(3, 4), m = digits(7, 2), d = digits(9, 2);
        if (y >= 2020 && m >= 1 && m <= 12 && d >= 1 && d <= 31) { clkDays_ = daysFromCivil(y, m, d); clockState = 1; }
    } else if (a[2] == '1' && a.size() == 9) {
        int h = digits(3, 2), mi = digits(5, 2), s = digits(7, 2);
        if (h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) return;
        clockState = 1;
        int sec = h * 3600 + mi * 60 + s;
        if (clkMinute_ && clkCoarseUntil_) {                             // whole minutes: the change within a second
            if (clkSec_ >= 0 && sec != clkSec_) {
                clkEdgeMono_ = now - 500;
                clkCoarseUntil_ = 0;
                clkFineFrom_ = clkEdgeMono_ + 60000 - 1300;
            }
            clkSec_ = sec;
            return;
        }
        if (!clkUntil_ || clkDays_ < 0) return;
        if (clkSec_ >= 0 && sec != clkSec_) {                            // this answer shows a new second
            if (!clkTzOk_) {                                             // no time zone: the local time cannot be used
                clkUntil_ = 0;
                clkFineFrom_ = 0;
                clkNext_ = now + 60000;
                if (++clkTzFails_ >= 3) clockState = -2;
                return;
            }
            int64_t days = clkDays_ + (sec < clkSec_ ? 1 : 0);           // passed midnight since DT0
            clkUtc_ = (days * 86400 + sec) * 1000LL - (int64_t)clkTzMin_ * 60000;
            clkMono_ = now - (clkMinute_ ? 45 : 20);                     // the radio read its clock about when asked
            if (clkMinute_) clkEdgeMono_ = clkMono_;                     // (whole minutes: half a 50 ms poll earlier)
            clkNew_ = true;
            clkNote_.clear();
            clkUntil_ = 0;
            clkFineFrom_ = 0;
            clkNext_ = now + 600000;                                     // again in 10 minutes
        }
        clkSec_ = sec;
    }
}

// FTX-1 menu answers: "EX050101-050" (TIME ZONE, tenths of an hour), "EX0501080" (MY POSITION 0 GPS / 1 MANUAL),
// "EX050109..." / "EX050110..." (LATITUDE / LONGITUDE; the manual shows "x xx°xx' xx"" only).
static bool parseDms(const std::string& raw, bool lon, double& out) {
    std::string d;
    int sign = 0;
    for (char c : raw) {                                                 // "N 39-46-00" / "W 086-09-00" (MAIN V01-10):
        if (c == 'N' || c == 'E') sign = 1;                              // the letter gives the hemisphere, the dashes
        else if (c == 'S' || c == 'W') sign = -1;                        // only separate; a sign counts only up front
        else if ((c == '+' || c == '-') && d.empty() && !sign) sign = c == '+' ? 1 : -1;
        else if (isdigit((unsigned char)c)) d += c;
    }
    size_t want = lon ? 7 : 6;                                           // dddmmss / ddmmss
    if (!sign || d.size() != want) return false;                         // hemisphere not clear (e.g. a digit code)
    int deg = atoi(d.substr(0, d.size() - 4).c_str()), mi = atoi(d.substr(d.size() - 4, 2).c_str()), se = atoi(d.substr(d.size() - 2).c_str());
    if (mi > 59 || se > 59 || deg > (lon ? 180 : 90)) return false;
    out = sign * (deg + mi / 60.0 + se / 3600.0);
    return true;
}

void Radio::exAnswer(const std::string& a) {
    if (a.size() < 9) return;
    std::string item = a.substr(2, 6), v = a.substr(8);
    std::lock_guard<std::mutex> lk(mtx_);
    size_t at = exRefused_.find("EX" + item);                            // answered now: no longer refused
    if (at != std::string::npos) { exRefused_.erase(at, 8); while (!exRefused_.empty() && exRefused_[0] == ' ') exRefused_.erase(0, 1); }
    if (item.compare(0, 4, "0501") == 0 && item[4] == '0' && item[5] >= '1' && item[5] <= '7') {
        // 05-01-01..07 (DATE & TIME per the manual). The manual's TIME ZONE is 05-01-01, but Wayne's FTX-1
        // (MAIN V01-10, TIME ZONE 0.0 in its menu, clock on UTC) answers "-010" there: which item holds the
        // time zone is not known yet, so the radio's clock is taken as UTC. The answers go to the log (once) so
        // the item can be found by changing TIME ZONE on the radio.
        if (item == "050101") { clkTzMin_ = 0; clkTzOk_ = true; }
        std::string e = item.substr(4) + "=" + v;
        size_t at = menuDump_.find(item.substr(4) + "=");
        if (at == std::string::npos) menuDump_ += (menuDump_.empty() ? "" : " ") + e;
        else menuDump_.replace(at, menuDump_.find(' ', at) == std::string::npos ? std::string::npos : menuDump_.find(' ', at) - at, e);
        return;
    }
    const char* const* n = kPosItems[posSet_];
    if (item == n[0]) { myPosMode_ = v.empty() ? -1 : v[0] - '0'; return; }
    if (item == n[1]) latRaw_ = v;
    else if (item == n[2]) {
        lonRaw_ = v;
        double la, lo;
        bool parsed = parseDms(latRaw_, false, la) && parseDms(lonRaw_, true, lo);
        bool ok = parsed && !(la == 0 && lo == 0);                       // 0, 0: the radio has no fix yet
        char dec[64] = "";
        if (ok) snprintf(dec, sizeof dec, " = %.5f, %.5f", la, lo);
        else if (parsed) snprintf(dec, sizeof dec, " (0, 0: no GPS position yet)");
        posRaw_ = std::string("(menu ") + n[0][0] + n[0][1] + "-" + n[0][2] + n[0][3] + "-" + n[0][4] + n[0][5] + ") MY POSITION " + (myPosMode_ == 0 ? "GPS" : myPosMode_ == 1 ? "MANUAL" : "?") + ", LATITUDE '" + latRaw_ +
                  "', LONGITUDE '" + lonRaw_ + "'" + (parsed ? dec : " (format not understood yet)");
        // these numbers answer: the ones refused before are no longer of interest
        for (int k = 0; k < 3; k++) if (k != posSet_) for (int j = 0; j < 3; j++) {
            size_t at = exRefused_.find(std::string("EX") + kPosItems[k][j]);
            if (at != std::string::npos) exRefused_.erase(at, at + 8 < exRefused_.size() ? 9 : 8);
        }
        while (!exRefused_.empty() && exRefused_.back() == ' ') exRefused_.pop_back();
        if (ok && myPosMode_ == 0) {
            gpsLat_ = la; gpsLon_ = lo; gpsMono_ = clk::monoMs();
            gpsState = 1;
        }
    }
}

// ---------------------------------------------------------------------------- answers
void Radio::textRx(char c) {
    std::string a;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (c != ';') {
            if ((unsigned char)c >= 0x20 && line_.size() < 80) line_ += c;
            return;
        }
        a.swap(line_);
    }
    textAnswer(a);
}

static void fromYaesuMode(char c, std::atomic<int>& mode, std::atomic<int>& data) {
    int m = -1, d = 0;
    switch (c) {
    case '1': m = 0x00; break; case '2': m = 0x01; break; case '3': m = 0x03; break; case '4': case 'B': m = 0x05; break;
    case '5': case 'D': m = 0x02; break; case '6': m = 0x04; break; case '7': m = 0x07; break; case '9': m = 0x08; break;
    case '8': m = 0x00; d = 1; break; case 'C': case 'E': m = 0x01; d = 1; break; case 'A': case 'F': m = 0x05; d = 1; break;
    case 'H': case 'I': m = 0x17; break;
    default: return;
    }
    mode = m; data = d;
}

static void fromKenwoodMode(char c, std::atomic<int>& mode, std::atomic<int>& data) {
    int m = -1;
    switch (c) {
    case '1': m = 0x00; break; case '2': m = 0x01; break; case '3': m = 0x03; break; case '4': m = 0x05; break;
    case '5': m = 0x02; break; case '6': m = 0x04; break; case '7': m = 0x07; break; case '9': m = 0x08; break;
    default: return;
    }
    mode = m; data = 0;
}

static void fromQmxMode(char c, std::atomic<int>& mode, std::atomic<int>& data) {
    int m = -1, d = 0;
    switch (c) {
    case '1': m = 0x00; break; case '2': m = 0x01; break; case '3': m = 0x03; break; case '5': m = 0x02; break;
    case '7': m = 0x07; break; case '6': m = 0x01; d = 1; break; case '9': m = 0x00; d = 1; break;
    default: return;
    }
    mode = m; data = d;
}

void Radio::textAnswer(const std::string& a) {
    if (a == "?") {
        ng++;
        std::lock_guard<std::mutex> lk(mtx_);
        if (proto == RP_YAESU && lastOut_.size() >= 8 && !lastOut_.compare(0, 2, "EX")) {   // a menu read the radio refuses
            std::string item = lastOut_.substr(0, 8);
            if (item.compare(0, 7, "EX05010") == 0 && item[7] >= '2' && item[7] <= '7') {   // the one-time 05-01-0x listing
                if (menuDump_.find(item.substr(6) + "=") == std::string::npos) menuDump_ += (menuDump_.empty() ? "" : " ") + item.substr(6) + "=?";
                return;
            }
            if (exRefused_.find(item) == std::string::npos) exRefused_ += (exRefused_.empty() ? "" : " ") + item;
            if (item.compare(2, 6, kPosItems[posSet_][0]) == 0) {                    // MY POSITION refused: next numbering
                posSet_ = (posSet_ + 1) % 3;
                if (posSet_) posNext_ = clk::monoMs() + 1000;                         // try it soon; back to the first: once a minute
            }
        }
        return;
    }
    if (a.size() < 3 || !isupper((unsigned char)a[0]) || !isupper((unsigned char)a[1])) return;   // not an answer (or an echo of a read)
    std::string c = a.substr(0, 2);
    const bool y = proto == RP_YAESU;
    // Only full-length answers to the regular polls count as "the radio is there": the port probe
    // relies on this to tell the radios apart (ID is 4 digits on Yaesu, 3 on Kenwood-style radios)
    // and a CI-V port, which echoes whatever it is sent, must not look like a text radio.
    bool alive;
    if (y) alive = (c == "ID" && a.size() == 6) || (c == "FA" && a.size() == 11) || (c == "SM" && a.size() == 6) ||
                   (c == "TX" && a.size() == 3) || (c == "RM" && a.size() >= 9);
    else alive = (c == "ID" && a.size() == 5) || (c == "IF" && a.size() >= 30);
    if (alive) lastRxMono = clk::monoMs();
    if (c == "DT" && y) { clockAnswer(a); return; }
    if (c == "EX" && y) { exAnswer(a); return; }
    if (c == "ID") {
        if (alive) textId_ = atoi(a.c_str() + 2);
        if (alive && proto == RP_KENWOOD && textId_ == 17 && !omAsked_) { omAsked_ = true; sendText("OM;"); }   // which Elecraft?
        if (alive && proto == RP_QMX && !vnAsked_) { vnAsked_ = true; sendText("VN;"); }                     // firmware version
        return;
    }
    if (c == "VN" && proto == RP_QMX) {                                  // "VN1_04_003QMX": version, then the model
        std::string v = a.substr(2);
        size_t q = v.find("QMX");
        std::string model = q == std::string::npos ? "" : v.substr(q);
        if (q != std::string::npos) v.resize(q);
        std::lock_guard<std::mutex> lk(mtx_);
        fw_ = v.substr(0, 20) + (model.size() > 3 ? " (" + model.substr(0, 8) + ")" : "");
        return;
    }
    if (c == "OM" && proto == RP_KENWOOD) {                              // K3 / KX3 / KX2: product number at the end
        std::string t = a;
        while (!t.empty() && t.back() == ' ') t.pop_back();
        int pid = t.size() >= 4 && isdigit((unsigned char)t[t.size() - 1]) && isdigit((unsigned char)t[t.size() - 2]) ? atoi(t.c_str() + t.size() - 2) : 3;
        ecModel_ = pid <= 2 ? pid : 3;
        return;
    }
    if (!connected()) return;                                            // nothing is believed until the radio is identified
    if (c == "FA") { freq = strtoull(a.c_str() + 2, nullptr, 10); return; }
    if (c == "KS") { keySpeed = num(a, 2); return; }
    if (y) {
        if (c == "MD" && a.size() >= 4 && a[2] == '0') { yMode_ = a[3]; fromYaesuMode(a[3], mode, dataMode); }
        else if (c == "MD" && a.size() >= 4 && a[2] == '1') fromYaesuMode(a[3], subMode, subData);
        else if (c == "FB" && a.size() >= 5) subFreq = strtoull(a.c_str() + 2, nullptr, 10);
        else if (c == "TX") { radioSaysTx(a[2] != '0'); txReport(a[2] != '0'); }
        else if (c == "SM" && a[2] == '0') { smeter = num(a, 3, 3); meterSeen |= MT_S; }
        else if (c == "RM" && a.size() >= 6) {
            int v = num(a, 3, 3);
            if (a[2] == '1') { smeter = v; meterSeen |= MT_S; } else if (a[2] == '5') { po = v; meterSeen |= MT_PO; }
            else if (a[2] == '6') { swr = v; meterSeen |= MT_SWR; } else if (a[2] == '4') { alc = v; alcSeq++; meterSeen |= MT_ALC; }
        }
        else if (c == "AG" && a[2] == '0') level[0x01] = pct255(num(a, 3, 3));
        else if (c == "RG" && a[2] == '0') level[0x02] = pct255(num(a, 3, 3));
        else if (c == "SQ" && a[2] == '0') level[0x03] = pct255(num(a, 3, 3));
        else if (c == "MG") level[0x0B] = num(a, 2, 3);
        else if (c == "PC" && a.size() == 5) level[0x0A] = num(a, 2, 3);  // FTDX10 and friends: watts of 100
        else if (c == "PC" && a.size() >= 6) {
            pcHead_ = a[2] - '0';
            int w = (int)(atof(a.substr(3, 3).c_str()) + 0.5);            // the field head can report e.g. "7.5"
            level[0x0A] = w * 100 / (pcHead_ == 2 ? 100 : 10);
        }
        else if (c == "RL" && a[2] == '0') { int v = num(a, 3, 2); if (v > 0) level[0x06] = v * 10; func[0x40] = v > 0; }
        else if (c == "NL" && a[2] == '0') func[0x22] = num(a, 3, 3) > 0;
        else if (c == "PA" && a.size() >= 4) func[0x02] = a[3] - '0';
        else if (c == "GT" && a.size() >= 4) { int v = a[3] - '0'; func[0x12] = v > 3 ? v - 3 : v; }
        else if (c == "BC" && a.size() >= 4) func[0x41] = a[3] != '0';
        else if (c == "PR" && a.size() >= 4 && a[2] == '0') func[0x44] = a[3] == '2';
        else if (c == "VX") func[0x46] = a[2] != '0';
        else if (c == "BI") func[0x47] = a[2] != '0';
        else if (c == "RA" && a.size() >= 4) att = a[3] != '0' ? 12 : 0;
        return;
    }
    // QMX and Kenwood / Elecraft: the same IF layout (TS-480)
    const bool ken = proto == RP_KENWOOD;
    // Elecraft K3 / KX: 6 is DATA (USB side), 9 DATA-REV
    auto ecMode = [&](char m) {
        if (m == '6') { mode = 0x01; dataMode = 1; }
        else if (m == '9') { mode = 0x00; dataMode = 1; }
        else fromKenwoodMode(m, mode, dataMode);
    };
    if (c == "IF" && a.size() >= 30) {
        freq = strtoull(a.substr(2, 11).c_str(), nullptr, 10);
        if (pttMethod.load() == PTT_CAT) radioSaysTx(a[28] == '1');
        txReport(a[28] == '1');
        if (ken && ecModel_ >= 0) ecMode(a[29]); else if (ken) fromKenwoodMode(a[29], mode, dataMode); else fromQmxMode(a[29], mode, dataMode);
    }
    else if (c == "MD") { if (ken && ecModel_ >= 0) ecMode(a[2]); else if (ken) fromKenwoodMode(a[2], mode, dataMode); else fromQmxMode(a[2], mode, dataMode); }
    else if (ken && ecModel_ >= 0 && c == "PC" && a.size() >= 5) level[0x0A] = num(a, 2, 3) * 100 / ecMaxW();
    else if (ken) return;                                                // the rest is the QMX's
    else if (c == "TQ") { radioSaysTx(a[2] == '1'); txReport(a[2] == '1'); }
    else if (c == "SM") { int v = num(a, 2) * 120 / 54; smeter = v < 0 ? 0 : v > 255 ? 255 : v; meterSeen |= MT_S; }   // dB -> Icom scale, S9 = 120
    else if (c == "PC") { int v = num(a, 2) * 213 / 50; po = v > 255 ? 255 : v; meterSeen |= MT_PO; }                    // tenths of a watt; 5 W = full scale
    else if (c == "SW") {                                                                           // hundredths -> Icom's SWR scale
        int s = num(a, 2);
        meterSeen |= MT_SWR;
        swr = s <= 100 ? 0 : s < 150 ? (s - 100) * 48 / 50 : s < 200 ? 48 + (s - 150) * 32 / 50 : s < 300 ? 80 + (s - 200) * 40 / 100 : 255 < 120 + (s - 300) / 4 ? 255 : 120 + (s - 300) / 4;
    }
    else if (c == "FR" && a.size() >= 3) {                               // answer to the A/B button's query: switch to the other VFO
        sendText(a[2] == '0' ? "FR1;" : "FR0;");
        sendText(a[2] == '0' ? "FT1;" : "FT0;");
        sendText("IF;");
    }
}
