#include "cwtrain.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace cwt {

const char* const kOrderKoch = "KMURESNAPTLWI.JZ=FOY,VG5/Q92H38B?47C1D60X";
const char* const kOrderAbc = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

namespace {
struct M { char c; const char* m; };
const M kMorse[] = {
    {'A', ".-"}, {'B', "-..."}, {'C', "-.-."}, {'D', "-.."}, {'E', "."}, {'F', "..-."}, {'G', "--."}, {'H', "...."},
    {'I', ".."}, {'J', ".---"}, {'K', "-.-"}, {'L', ".-.."}, {'M', "--"}, {'N', "-."}, {'O', "---"}, {'P', ".--."},
    {'Q', "--.-"}, {'R', ".-."}, {'S', "..."}, {'T', "-"}, {'U', "..-"}, {'V', "...-"}, {'W', ".--"}, {'X', "-..-"},
    {'Y', "-.--"}, {'Z', "--.."}, {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"}, {'4', "....-"},
    {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."}, {'9', "----."}, {'.', ".-.-.-"}, {',', "--..--"},
    {'?', "..--.."}, {'/', "-..-."}, {'=', "-...-"}, {'+', ".-.-."}, {'-', "-....-"}, {'@', ".--.-."}, {'\'', ".----."},
    {':', "---..."}, {';', "-.-.-."}, {'(', "-.--."}, {')', "-.--.-"}, {'\x01', "...-.-"}};

const char* kCommon =
    "THE OF AND TO A IN IS YOU THAT IT HE WAS FOR ON ARE AS WITH HIS THEY I AT BE THIS HAVE FROM OR ONE HAD BY WORD "
    "BUT NOT WHAT ALL WERE WE WHEN YOUR CAN SAID THERE USE AN EACH WHICH SHE DO HOW THEIR IF WILL UP OTHER ABOUT OUT "
    "MANY THEN THEM THESE SO SOME HER WOULD MAKE LIKE HIM INTO TIME HAS LOOK TWO MORE WRITE GO SEE NUMBER NO WAY COULD "
    "PEOPLE MY THAN FIRST WATER BEEN CALL WHO OIL ITS NOW FIND LONG DOWN DAY DID GET COME MADE MAY PART";
const char* kHam =
    "CQ DE K KN R TU 73 88 RST UR FB OM YL XYL WX HR ES NAME QTH QRZ QRL QRM QRN QRP QRO QRQ QRS QRT QRV QSB QSL QSO "
    "QSY ANT RIG PWR GM GA GE GN TNX TKS PSE AGN BK CPY DX FER HW OP SRI WID ABT CUL HPE 5NN 599 579 ES TEST POTA SOTA "
    "SIG BAND";

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> v;
    std::string w;
    for (char c : s) {
        if (isspace((unsigned char)c)) { if (!w.empty()) v.push_back(w), w.clear(); }
        else w += c;
    }
    if (!w.empty()) v.push_back(w);
    return v;
}
int rnd(std::mt19937& r, int n) { return n <= 1 ? 0 : (int)(r() % (uint32_t)n); }
template <class T> const T& pick(std::mt19937& r, const std::vector<T>& v) { return v[rnd(r, (int)v.size())]; }
}  // namespace

const char* code(char c) {
    c = (char)toupper((unsigned char)c);
    for (const M& m : kMorse) if (m.c == c) return m.m;
    return nullptr;
}
char decode(const std::string& cd) {
    for (const M& m : kMorse) if (cd == m.m) return m.c;
    return 0;
}
std::string upper(const std::string& s) {
    std::string o = s;
    for (char& c : o) c = (char)toupper((unsigned char)c);
    return o;
}
std::string prosigns(const std::string& s) {
    std::string t = upper(s), o;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] == '<' && i + 3 < t.size() && t[i + 3] == '>') {
            std::string p = t.substr(i + 1, 2);
            char r = p == "SK" ? '\x01' : p == "AR" ? '+' : p == "BT" ? '=' : p == "KN" ? '(' : 0;
            if (r) { o += r; i += 3; continue; }
        }
        o += t[i];
    }
    return o;
}

Timing timing(int w, int e) {
    if (w < 5) w = 5;
    if (w > 60) w = 60;
    if (e < 3) e = 3;
    if (e > w) e = w;
    Timing t;
    t.dot = 1200 / w;
    t.gapC = 3 * t.dot;
    t.gapW = 7 * t.dot;
    if (e < w) {                                   // ARRL: characters at w, the extra time spread over the gaps
        double ta = (60.0 * w - 37.2 * e) / (w * e);
        t.gapC = (int)(3 * ta / 19 * 1000 + 0.5);
        t.gapW = (int)(7 * ta / 19 * 1000 + 0.5);
    }
    return t;
}

std::vector<int> play(const std::string& text, int wpm, int eff, int leadMs) {
    Timing t = timing(wpm, eff);
    std::vector<int> v;
    auto gap = [&](int ms) { if (ms <= 0) return; if (!v.empty() && v.back() < 0) v.back() -= ms; else v.push_back(-ms); };
    gap(leadMs);
    bool any = false;
    for (char ch : prosigns(text)) {
        if (ch == ' ') { if (any) gap(t.gapW - t.gapC); continue; }
        const char* m = code(ch);
        if (!m) continue;
        for (const char* p = m; *p; p++) {
            v.push_back(*p == '.' ? t.dot : 3 * t.dot);
            gap(p[1] ? t.dot : t.gapC);
        }
        any = true;
    }
    return v;
}
int totalMs(const std::vector<int>& s) { int n = 0; for (int x : s) n += x < 0 ? -x : x; return n; }

// ---- ICR
std::string Icr::set() const {
    int k = std::max(2, std::min((int)order.size(), n));
    return order.substr(0, (size_t)k);
}
CharStat& Icr::at(char c) {
    for (auto& e : st_) if (e.c == c) return e.s;
    st_.push_back({c, {}});
    return st_.back().s;
}
const CharStat* Icr::stat(char c) const {
    for (auto& e : st_) if (e.c == c) return &e.s;
    return nullptr;
}
char Icr::pick(std::mt19937& rng, char last) const {
    std::string s = set();
    std::vector<double> w;
    double sum = 0;
    for (char c : s) {
        const CharStat* t = stat(c);
        int miss = 0;
        double ms = 1500;
        if (t) {
            for (bool b : t->h) miss += !b;
            if (!t->ms.empty()) { ms = 0; for (int m : t->ms) ms += m; ms /= t->ms.size(); }
        }
        double x = 1 + miss * 2 + std::min(4.0, ms / 500) + ((!t || t->h.size() < 5) ? 2 : 0);
        w.push_back(x);
        sum += x;
    }
    for (int tries = 0; tries < 8; tries++) {
        double r = (rng() / (double)rng.max()) * sum;
        for (size_t i = 0; i < s.size(); i++) {
            r -= w[i];
            if (r <= 0) {
                if (s[i] == last && s.size() > 2) break;  // not the same one twice in a row
                return s[i];
            }
        }
    }
    for (char c : s) if (c != last) return c;
    return s.back();
}
char Icr::answer(char asked, bool ok, int ms) {
    CharStat& s = at(asked);
    s.h.push_back(ok);
    if (s.h.size() > 5) s.h.erase(s.h.begin());
    s.ms.push_back(ok ? ms : 5000);
    if (s.ms.size() > 5) s.ms.erase(s.ms.begin());
    if (!autoAdd || n >= (int)order.size()) return 0;
    for (char c : set()) {
        const CharStat* t = stat(c);
        if (!t || t->h.size() < 5) return 0;
        int right = 0, sum = 0;
        for (bool b : t->h) right += b;
        for (int m : t->ms) sum += m;
        if (right < 4 || sum / (int)t->ms.size() >= 1500) return 0;
    }
    n++;
    return order[(size_t)n - 1];
}
std::string Icr::save() const {                // ',' is in the Koch order: stored as '~'
    std::string o;
    for (auto& e : st_) {
        if (!o.empty()) o += ';';
        o += e.c == ',' ? '~' : e.c;
        o += ':';
        for (bool b : e.s.h) o += b ? '1' : '0';
        o += ':';
        for (size_t i = 0; i < e.s.ms.size(); i++) { if (i) o += ','; o += std::to_string(e.s.ms[i]); }
    }
    return o;
}
void Icr::load(const std::string& s) {
    st_.clear();
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find(';', p);
        std::string it = s.substr(p, e == std::string::npos ? std::string::npos : e - p);
        p = e == std::string::npos ? s.size() : e + 1;
        if (it.size() < 3 || it[1] != ':') continue;
        char c = it[0] == '~' ? ',' : it[0];
        size_t q = it.find(':', 2);
        if (q == std::string::npos) continue;
        CharStat cs;
        for (size_t i = 2; i < q && cs.h.size() < 5; i++) cs.h.push_back(it[i] == '1');
        std::string ms = it.substr(q + 1);
        size_t r = 0;
        while (r < ms.size() && cs.ms.size() < 5) {
            size_t c2 = ms.find(',', r);
            cs.ms.push_back(atoi(ms.substr(r, c2 == std::string::npos ? std::string::npos : c2 - r).c_str()));
            r = c2 == std::string::npos ? ms.size() : c2 + 1;
        }
        st_.push_back({c, cs});
    }
}

// ---- material
std::string groups(const std::string& set, int count, int len, std::mt19937& rng) {
    std::string o;
    if (set.empty()) return o;
    count = std::max(1, std::min(50, count));
    len = std::max(1, std::min(10, len));
    for (int i = 0; i < count; i++) {
        if (i) o += ' ';
        for (int j = 0; j < len; j++) o += set[(size_t)rnd(rng, (int)set.size())];
    }
    return o;
}
std::vector<std::string> words(int list, bool shuffle, std::mt19937& rng) {
    std::vector<std::string> v = split(list == 1 ? kHam : kCommon);
    if (shuffle) std::shuffle(v.begin(), v.end(), rng);
    else {                                          // 50 random ones, repeats allowed (as the web page)
        std::vector<std::string> o;
        for (int i = 0; i < 50; i++) o.push_back(pick(rng, v));
        v = o;
    }
    return v;
}
std::string callsign(std::mt19937& r) {
    static const char* L = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const std::vector<std::string> pre = {"K", "W", "N", "A?", "VE", "VA", "G", "M", "DL", "F", "EA", "I", "PA", "ON",
                                                 "OH", "SM", "LA", "OK", "SP", "HA", "YO", "JA", "VK", "ZL", "PY", "LU", "ZS", "UA"};
    std::string p = pick(r, pre);
    if (p == "A?") p = std::string("A") + L[rnd(r, 12)];
    std::string c = p + char('0' + rnd(r, 10));
    int n = 1 + rnd(r, 3);
    for (int i = 0; i < n; i++) c += L[rnd(r, 26)];
    double x = r() / (double)r.max();
    if (x < 0.1) c += "/P";
    else if (r() / (double)r.max() < 0.06) {
        static const std::vector<std::string> dx = {"VE3", "DL", "F", "EA8", "KH6"};
        c = pick(r, dx) + "/" + c;
    }
    return c;
}
std::string qso(int style, std::mt19937& r) {
    std::string me = callsign(r), dx = callsign(r);
    auto P = [&](std::vector<std::string> v) { return pick(r, v); };
    std::string rst = P({"599", "579", "559", "449", "589"});
    std::string name = P({"BOB", "JIM", "ANN", "TOM", "SUE", "BILL", "KEN", "MARY", "JOE", "DAVE", "PAT", "RON"});
    std::string qth = P({"OHIO", "TEXAS", "BOSTON", "DENVER", "OTTAWA", "LONDON", "BERLIN", "PARIS", "MADRID", "SEATTLE", "IOWA", "MAINE"});
    std::string rig = P({"IC7300", "K3", "FT991", "QMX", "KX2", "TS590"}), pw = P({"5", "10", "50", "100"});
    std::string ant = P({"DIPOLE", "VERTICAL", "EFHW", "YAGI", "LOOP"});
    if (style == 2)
        return "CQ TEST " + dx + " " + dx + " TEST  " + me + "  " + me + " 5NN " + P({"1", "4", "5", "8", "14", "27"}) +
               "  TU 5NN " + P({"3", "5", "7", "8"}) + "  TU " + dx + " TEST";
    if (style == 1) {
        auto st = [&] { return P({"OH", "IN", "CA", "NY", "TX"}); };
        std::string a = st(), b = st();
        return "CQ POTA DE " + dx + " " + dx + " K  " + me + "  " + me + " GM UR 5NN 5NN " + a + " " + a + "  RR TU UR 5NN " +
               b + " 73  " + me + " TU 73 EE";
    }
    return me + " DE " + dx + " GE OM TNX FER CALL UR RST " + rst + " " + rst + " NAME " + name + " " + name + " QTH " + qth +
           " " + qth + " HW CPY? " + me + " DE " + dx + " KN  " + dx + " DE " + me + " R TNX " + name + " RIG " + rig + " PWR " +
           pw + "W ANT " + ant + " WX FB 73 " + dx + " DE " + me + " <SK>";
}

Cmp compare(const std::string& sent, const std::string& copy) {
    Cmp c;
    std::vector<std::string> a = split(upper(sent)), b = split(upper(copy));
    for (size_t i = 0; i < a.size(); i++) {
        CmpItem it{a[i], i < b.size() ? b[i] : "", i < b.size() && b[i] == a[i]};
        c.ok += it.ok;
        c.items.push_back(it);
    }
    c.total = (int)a.size();
    return c;
}

// ---- key decoding
void KeyDecoder::flush() {
    if (code_.empty()) return;
    char c = decode(code_);
    if (c == '\x01') out_ += "<SK>";
    else out_ += c ? c : '*';
    code_.clear();
    if (out_.size() > 400) out_.erase(0, out_.size() - 400);
}
void KeyDecoder::down(int64_t now) { if (!isDown_) { isDown_ = true; t0_ = now; } }
void KeyDecoder::up(int64_t now) {
    if (!isDown_) return;
    isDown_ = false;
    lastUp_ = now;
    int len = (int)(now - t0_);
    if (len < 10) return;                              // contact bounce
    bool dot = len < 2 * dot_;
    code_ += dot ? '.' : '-';
    dots_.push_back(dot ? len : len / 3);
    if (dots_.size() > 20) dots_.erase(dots_.begin());
}
void KeyDecoder::element(char e, int64_t now) {
    keyer_ = true;
    code_ += e;
    dots_.push_back(dot_);
    if (dots_.size() > 20) dots_.erase(dots_.begin());
    lastUp_ = now;
}
void KeyDecoder::tick(int64_t now) {
    if (isDown_) return;
    int64_t gap = now - lastUp_;
    if (!code_.empty() && gap > 2 * dot_) flush();
    if (!out_.empty() && out_.back() != ' ' && gap > 5 * dot_) out_ += ' ';
}
int KeyDecoder::wpm() const {
    if (dots_.empty()) return 0;
    int s = 0;
    for (int d : dots_) s += d;
    s /= (int)dots_.size();
    return s > 0 ? 1200 / s : 0;
}

bool Iambic::tick(int64_t now, char* sent) {
    int64_t start = now;
    if (state_ == 1) {                                 // tone on
        if (now < until_) return true;
        state_ = 2;
        until_ += dot_;
    }
    if (state_ == 2) {                                 // the space after the element
        if (now < until_) return false;
        state_ = 0;
        start = until_;                                // the next element follows on time
    }
    char e = 0;
    if (dit_ && dah_) e = last_ == '.' ? '-' : '.';
    else if (dit_) e = '.';
    else if (dah_) e = '-';
    if (!e) return false;
    last_ = e;
    state_ = 1;
    until_ = start + (e == '.' ? dot_ : 3 * dot_);
    if (sent) *sent = e;
    return now < until_;
}

}  // namespace cwt
