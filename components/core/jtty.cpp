// JTTY encoder and decoder (see jtty.h). Bit conventions and the source grammar follow RigDeck-Surface's JTTY
// (app/rigdeck_web.py), whose golden vectors the host test t_jtty checks.
#include "jtty.h"
#include <cmath>
#include <cstdio>
#include <cstring>

static const char kAlpha[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ +-./?!\"#$%,&*()_'=[]{}<>|:;";   // 64
static const uint8_t kSync[13] = {0, 2, 2, 3, 0, 0, 3, 2, 1, 3, 1, 2, 0};
static const uint32_t G1 = 01167, G2 = 01545;
static const char* const kControl[] = {"AGN?", "CALL?", "AGN CALL", "NR?", "AGN NR", "EXCH?", "STATE?", "SECTION?",
                                       "ZONE?", "GRID?", "RPRT?", "QSL TU", "TU", "QRZ?", "QSO B4", "WAIT", "NIL?", "OK?"};
static const int kNControl = sizeof kControl / sizeof kControl[0];
static const char* const kSections[] = {
    "AB", "AK", "AL", "AR", "AZ", "BC", "CO", "CT", "DE", "EB", "EMA", "ENY", "EPA", "EWA", "GA", "GH", "IA", "ID",
    "IL", "IN", "KS", "KY", "LA", "LAX", "MB", "MDC", "ME", "MI", "MN", "MO", "MS", "MT", "NB", "NC", "ND", "NE", "NFL",
    "NH", "NL", "NLI", "NM", "NNJ", "NNY", "NS", "NTX", "NV", "OH", "OK", "ONE", "ONN", "ONS", "OR", "ORG", "PAC", "PE",
    "PR", "QC", "RI", "SB", "SC", "SCV", "SD", "SDG", "SF", "SFL", "SJV", "SK", "SNJ", "STX", "SV", "TER", "TN", "UT",
    "VA", "VI", "VT", "WCF", "WI", "WMA", "WNY", "WPA", "WTX", "WV", "WWA", "WY", "DX"};
static const int kNSections = sizeof kSections / sizeof kSections[0];

static int alphaIndex(char c) { const char* p = strchr(kAlpha, c); return (c && p) ? (int)(p - kAlpha) : -1; }
static int parity(uint32_t x) { x ^= x >> 16; x ^= x >> 8; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1; return (int)(x & 1); }
static bool isDigits(const std::string& s) { if (s.empty()) return false; for (char c : s) if (c < '0' || c > '9') return false; return true; }
static bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
static bool isAlnum(char c) { return isUpper(c) || (c >= '0' && c <= '9'); }

std::string jttyNormalize(const std::string& in) {
    std::string out;
    bool space = false;
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') { space = true; continue; }
        if (c >= 0x80 && c < 0xC0) continue;                     // a UTF-8 character counts once
        if (space && !out.empty()) out += ' ';
        space = false;
        char u = (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
        out += (c < 0x80 && alphaIndex(u) >= 0) ? u : '#';
    }
    if (out.size() > (size_t)JTTY_MAX_CHARS) out.resize(JTTY_MAX_CHARS);
    return out;
}

uint16_t jttyCrc12(uint64_t payload) {
    uint32_t crc = 0;
    for (int i = 33; i >= 0; i--) {
        uint32_t fb = ((crc >> 11) & 1) ^ (uint32_t)((payload >> i) & 1);
        crc = ((crc << 1) & 0xFFF) ^ (fb ? 0x80F : 0);
    }
    return (uint16_t)crc;
}

// ---- calls (WSJT-X pack28 for a standard call) ----
static const char kC1[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ", kC2[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ",
                  kC4[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static bool callShape(const std::string& c) {                    // [A-Z0-9]{1,2}[0-9][A-Z]{1,3}
    for (int p = 1; p <= 2; p++) {
        if ((int)c.size() < p + 2 || (int)c.size() > p + 4) continue;
        bool ok = true;
        for (int i = 0; i < p; i++) ok = ok && isAlnum(c[i]);
        ok = ok && c[p] >= '0' && c[p] <= '9';
        for (size_t i = p + 1; i < c.size(); i++) ok = ok && isUpper(c[i]);
        if (ok) return true;
    }
    return false;
}
static std::string unpack28(int64_t n) {
    n -= 6257896;
    if (n < 0) return "";
    char s[7];
    s[5] = kC4[n % 27]; n /= 27;
    s[4] = kC4[n % 27]; n /= 27;
    s[3] = kC4[n % 27]; n /= 27;
    s[2] = (char)('0' + n % 10); n /= 10;
    s[1] = kC2[n % 36]; n /= 36;
    if (n >= 37) return "";
    s[0] = kC1[n];
    s[6] = 0;
    std::string r(s);
    size_t a = r.find_first_not_of(' '), b = r.find_last_not_of(' ');
    return a == std::string::npos ? "" : r.substr(a, b - a + 1);
}
static int64_t pack28(const std::string& call) {
    if (!callShape(call)) return -1;
    std::string v = call;
    if (call.size() <= 5 && call[1] >= '0' && call[1] <= '9') v = std::string(6 - call.size(), ' ') + call;
    else v += std::string(6 - call.size(), ' ');
    if (v.size() != 6 || v[2] < '0' || v[2] > '9') return -1;
    const char* p0 = strchr(kC1, v[0]); const char* p1 = strchr(kC2, v[1]);
    const char* p3 = strchr(kC4, v[3]); const char* p4 = strchr(kC4, v[4]); const char* p5 = strchr(kC4, v[5]);
    if (!p0 || !p1 || !p3 || !p4 || !p5 || !v[1]) return -1;
    int64_t n = (((((int64_t)(p0 - kC1) * 36 + (p1 - kC2)) * 10 + (v[2] - '0')) * 27 + (p3 - kC4)) * 27 + (p4 - kC4)) * 27
                + (p5 - kC4) + 6257896;
    return unpack28(n) == call ? n : -1;
}

// ---- source words ----
static uint32_t srcStruct(uint32_t body27, int family) { return (body27 << 5) | ((uint32_t)family << 2) | 2; }
static uint32_t srcText5(const std::string& chunk) {
    uint32_t w = 0;
    for (int i = 0; i < 5; i++) { char c = i < (int)chunk.size() ? chunk[i] : ' '; int k = alphaIndex(c); w = (w << 6) | (uint32_t)(k < 0 ? 0 : k); }
    return (w << 2) | 3;
}

struct Cand { int span; uint32_t w; };

// Structured words that fit at this point of the text, in RigDeck-Surface's order (the first of equally short
// encodings is taken).
static void candidates(const std::string& text, size_t pos, std::vector<Cand>& out) {
    out.clear();
    std::string rest = text.substr(pos);
    std::vector<std::string> tok;
    std::vector<int> end;                                        // span of tokens 0..i
    for (size_t a = 0; tok.size() < 3;) {
        size_t b = rest.find(' ', a);
        if (b == std::string::npos) b = rest.size();
        tok.push_back(rest.substr(a, b - a));
        end.push_back((int)b);
        if (b >= rest.size()) break;
        a = b + 1;
    }
    auto T = [&](size_t i) -> const std::string& { static const std::string none; return i < tok.size() ? tok[i] : none; };
    auto call = [&](const std::string& c, int i2, int n2, int span) {
        int64_t n = pack28(c);
        if (n >= 0) out.push_back({span, (uint32_t)((n << 4) | (n2 << 2) | i2)});
    };
    if (tok.size() >= 3 && T(0) == "CQ" && callShape(T(1)) && T(2) == "CQ") call(T(1), 0, 0, end[2]);
    if (tok.size() >= 3 && T(0) == "TU" && T(1) == "NOW" && callShape(T(2))) call(T(2), 1, 1, end[2]);
    if (tok.size() >= 3 && T(0) == "TU" && callShape(T(1)) && T(2) == "CQ") call(T(1), 0, 2, end[2]);
    if (tok.size() >= 2 && callShape(T(0)) && T(1) == "AGN?") call(T(0), 1, 0, end[1]);
    if (tok.size() >= 2 && callShape(T(0)) && T(1) == "TU") call(T(0), 0, 3, end[1]);
    if (callShape(T(0))) call(T(0), 0, 1, end[0]);
    for (int i = 0; i < kNControl; i++) {
        size_t L = strlen(kControl[i]);
        if (rest.compare(0, L, kControl[i]) == 0 && (rest.size() == L || rest[L] == ' '))
            out.push_back({(int)L, srcStruct((uint32_t)i << 16, 4)});
    }
    auto grid4 = [](const std::string& g) {
        return g.size() == 4 && g[0] >= 'A' && g[0] <= 'R' && g[1] >= 'A' && g[1] <= 'R' && g[2] >= '0' && g[2] <= '9' && g[3] >= '0' && g[3] <= '9';
    };
    {
        int role = -1, span = 0;
        std::string g;
        if (T(0) == "599" && tok.size() >= 2 && grid4(T(1))) { role = 1; g = T(1); span = end[1]; }
        else if (grid4(T(0))) { role = 0; g = T(0); span = end[0]; }
        if (role >= 0) {
            uint32_t code = ((uint32_t)((g[0] - 'A') * 18 + (g[1] - 'A')) * 10 + (g[2] - '0')) * 10 + (g[3] - '0');
            out.push_back({span, srcStruct((1u << 23) | ((uint32_t)role << 22) | (code << 7), 4)});
        }
    }
    if (T(0) == "599" && tok.size() >= 2 && T(1).size() <= 6 && isDigits(T(1))) {
        long v = atol(T(1).c_str());
        if (v <= 131071) {
            char b3[24];
            snprintf(b3, sizeof b3, "%03ld", v);
            std::string plain = std::to_string(v);
            if (T(1) == b3 || (T(1).size() > 3 && T(1) == plain)) out.push_back({end[1], srcStruct((1u << 26) | ((uint32_t)v << 5), 0)});
            if (T(1) == plain) out.push_back({end[1], srcStruct((1u << 26) | (7u << 22) | ((uint32_t)v << 5), 0)});
        }
    }
    if (T(0) == "599" && tok.size() >= 2 && (T(1).size() == 2 || T(1).size() == 3)) {
        const std::string& s = T(1);
        bool ok = true, letter = false;
        uint32_t v = 0;
        for (char c : s) { ok = ok && isAlnum(c); letter = letter || isUpper(c); v = v * 36 + (uint32_t)(isUpper(c) ? c - 'A' + 10 : c - '0'); }
        if (ok && letter) {
            int ln = s.size() == 3 ? 1 : 0;
            if ((ln && v >= 1296) || (!ln && v < 1296)) out.push_back({end[1], srcStruct((1u << 26) | ((uint32_t)ln << 21) | (v << 5), 1)});
        }
    }
    if (tok.size() >= 2 && (T(0).size() == 2 || T(0).size() == 3) && T(0).back() >= 'A' && T(0).back() <= 'F' &&
        isDigits(T(0).substr(0, T(0).size() - 1)) && (T(1).size() == 2 || T(1).size() == 3)) {
        int count = atoi(T(0).substr(0, T(0).size() - 1).c_str()), sec = -1;
        for (int i = 0; i < kNSections; i++) if (T(1) == kSections[i]) sec = i;
        if (count >= 1 && count <= 32 && sec >= 0) {
            uint32_t data = ((uint32_t)count << 17) | ((uint32_t)(T(0).back() - 'A') << 14) | ((uint32_t)(sec + 1) << 7);
            out.push_back({end[1], srcStruct((1u << 24) | (data << 1), 2)});
        }
    }
    if (T(0).size() <= 6 && isDigits(T(0))) {
        long v = atol(T(0).c_str());
        if (v <= 131071 && T(0) == std::to_string(v)) out.push_back({end[0], srcStruct((7u << 22) | ((uint32_t)v << 5), 0)});
    }
}

bool jttyPack(const std::string& in, std::vector<uint32_t>& words) {
    words.clear();
    std::string text = jttyNormalize(in);
    if (text.empty()) return false;
    const int n = (int)text.size();
    std::vector<int> cost(n + 1, 0), nextPos(n + 1, n);
    std::vector<uint32_t> word(n + 1, 0);
    std::vector<Cand> cands;
    for (int pos = n - 1; pos >= 0; pos--) {                     // fewest frames from here to the end
        int best = 1 << 30;
        candidates(text, (size_t)pos, cands);
        for (const auto& c : cands) {
            int nx = pos + c.span + (pos + c.span < n ? 1 : 0);  // the space after a word
            if (1 + cost[nx] < best) { best = 1 + cost[nx]; nextPos[pos] = nx; word[pos] = c.w; }
        }
        int span = n - pos < 5 ? n - pos : 5;
        if (1 + cost[pos + span] < best) { best = 1 + cost[pos + span]; nextPos[pos] = pos + span; word[pos] = srcText5(text.substr(pos, span)); }
        cost[pos] = best;
    }
    for (int pos = 0; pos < n && words.size() < 16; pos = nextPos[pos]) words.push_back(word[pos]);
    return !words.empty();
}

// ---- rendering ----
static std::string tokText(uint32_t tok, int ln) {
    std::string out;
    for (int i = 0; i < (ln ? 3 : 2); i++) { out.insert(out.begin(), kC2[tok % 36]); tok /= 36; }
    return out;
}
static std::string fmt(const char* f, long v) { char b[24]; snprintf(b, sizeof b, f, v); return b; }

bool jttyRender(uint64_t payload, std::string& text, bool& eom) {
    text.clear();
    if ((payload >> 1) & 1) return false;                        // the reserved bit
    uint32_t src = (uint32_t)(payload >> 2);
    int i2 = src & 3;
    eom = payload & 1;
    if (src == 0) return false;
    if (i2 == 3) {
        uint32_t w = src >> 2;
        for (int i = 0; i < 5; i++) text += kAlpha[(w >> (24 - 6 * i)) & 63];
        return true;
    }
    if (i2 <= 1) {
        int n2 = (src >> 2) & 3;
        std::string call = unpack28(src >> 4);
        if (call.empty() || pack28(call) != (int64_t)(src >> 4)) return false;
        if (i2 == 0 && n2 == 0) text = "CQ " + call + " CQ";
        else if (i2 == 0 && n2 == 1) text = call;
        else if (i2 == 0 && n2 == 2) text = "TU " + call + " CQ";
        else if (i2 == 0 && n2 == 3) text = call + " TU";
        else if (i2 == 1 && n2 == 0) text = call + " AGN?";
        else if (i2 == 1 && n2 == 1) text = "TU NOW " + call;
        else return false;
        text += ' ';
        return true;
    }
    uint32_t body = src >> 5;
    int family = (src >> 2) & 7;
    std::string pre;
    if (family == 0) {                                           // a number: serial, zone, ...
        uint32_t role = body >> 26, kind = (body >> 22) & 15, val = (body >> 5) & 131071, zero = body & 31;
        if (zero || kind > 7) return false;
        if (kind == 1 && !(val >= 1 && val <= 40)) return false;
        if (kind == 2 && !(val >= 1 && val <= 90)) return false;
        if (kind == 6 && val > 9999) return false;
        std::string v = kind == 0 ? fmt("%03ld", val) : (kind == 1 || kind == 2 || kind == 5) ? fmt("%02ld", val)
                      : kind == 6 ? fmt("%04ld", val) : std::to_string(val);
        text = (role ? "599 " : "") + v + " ";
        return true;
    }
    if (family == 1) {                                           // a state / province / short token
        uint32_t role = body >> 26, kind = (body >> 22) & 15, ln = (body >> 21) & 1, tok = (body >> 5) & 65535, zero = body & 31;
        if (zero || kind > 4) return false;
        if ((ln && !(tok >= 1296 && tok < 46656)) || (!ln && tok >= 1296)) return false;
        text = (role ? "599 " : "") + tokText(tok, (int)ln) + " ";
        return true;
    }
    if (family == 2) {
        uint32_t schema = body >> 24, data = (body >> 1) & 8388607, zero = body & 1;
        if (zero) return false;
        if (schema == 0) {                                       // zone + token
            uint32_t zone = (data >> 17) & 63, ln = (data >> 16) & 1, tok = data & 65535;
            if (!(zone >= 1 && zone <= 40)) return false;
            if ((ln && !(tok >= 1296 && tok < 46656)) || (!ln && tok >= 1296)) return false;
            text = "599 " + fmt("%02ld", zone) + " " + tokText(tok, (int)ln) + " ";
            return true;
        }
        if (schema == 1) {                                       // Field Day: count + class, section
            uint32_t count = (data >> 17) & 63, cls = (data >> 14) & 7, sec = (data >> 7) & 127;
            if ((data & 127) || !(count >= 1 && count <= 32) || cls > 5 || !(sec >= 1 && sec <= (uint32_t)kNSections)) return false;
            text = std::to_string(count) + (char)('A' + cls) + " " + kSections[sec - 1] + " ";
            return true;
        }
        return false;
    }
    if (family == 3) {                                           // serial + time
        uint32_t role = body >> 26, serial = (body >> 12) & 16383, minute = (body >> 1) & 2047, zero = body & 1;
        if (zero || minute > 1439) return false;
        text = (role ? "599 " : "") + fmt("%03ld", serial) + " " + fmt("%02ld", minute / 60) + fmt("%02ld", minute % 60) + " ";
        return true;
    }
    if (family == 4) {
        uint32_t sub = body >> 23, data = body & 8388607;
        if (sub == 0) {                                          // a set phrase
            uint32_t phrase = (data >> 16) & 127, zero = data & 65535;
            if (zero || phrase >= (uint32_t)kNControl) return false;
            text = std::string(kControl[phrase]) + " ";
            return true;
        }
        if (sub == 1) {                                          // a grid square
            uint32_t role = (data >> 22) & 1, code = (data >> 7) & 32767, zero = data & 127;
            if (zero || code > 32399) return false;
            int d2 = code % 10; code /= 10;
            int d1 = code % 10; code /= 10;
            int f2 = code % 18, f1 = code / 18;
            text = (role ? "599 " : "");
            text += (char)('A' + f1); text += (char)('A' + f2); text += (char)('0' + d1); text += (char)('0' + d2);
            text += ' ';
            return true;
        }
        return false;
    }
    (void)pre;
    return false;
}

// ---- tones ----
static int toneFor(uint32_t w10) {                               // input bit 0 = newest
    int o1 = parity(G1 & w10), o2 = parity(G2 & w10);
    return 2 * o1 + (o1 ^ o2);                                   // Gray: 00 01 11 10 -> tones 0 1 2 3
}

bool jttyTones(const std::string& text, std::vector<uint8_t>& tones, int* frames) {
    tones.clear();
    std::vector<uint32_t> words;
    if (!jttyPack(text, words)) return false;
    for (size_t ci = 0; ci < words.size(); ci++) {
        uint64_t payload = ((uint64_t)words[ci] << 2) | (ci + 1 == words.size() ? 1 : 0);
        uint64_t info = (payload << 12) | jttyCrc12(payload);
        auto bit = [&](int i) { return (uint32_t)((info >> (45 - i)) & 1); };
        uint32_t st = 0;                                         // tail-biting: starts as the last 9 bits
        for (int k = 0; k < 9; k++) st |= bit(45 - k) << k;
        for (int i = 0; i < 13; i++) tones.push_back(kSync[i]);
        for (int i = 0; i < 46; i++) {
            uint32_t b = bit(i);
            tones.push_back((uint8_t)toneFor(b | (st << 1)));
            st = ((st << 1) | b) & 0x1FF;
        }
    }
    if (frames) *frames = (int)words.size();
    return true;
}

// Soft tail-biting Viterbi over the 512 states (the last 9 bits): two passes, the second starting from the first's
// end metrics.
uint64_t jttyViterbi(const float (*sc)[4]) {
    static uint8_t tone[1024];
    static bool ready = false;
    if (!ready) { for (int w = 0; w < 1024; w++) tone[w] = (uint8_t)toneFor((uint32_t)w); ready = true; }
    float m[512], nm[512];
    uint64_t dec[46][8];
    for (int i = 0; i < 512; i++) m[i] = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < 46; k++) {
            memset(dec[k], 0, sizeof dec[k]);
            float top = -1e30f;
            for (int ns = 0; ns < 512; ns++) {
                int b = ns & 1, p0 = ns >> 1, p1 = p0 | 0x100;
                float v0 = m[p0] + sc[k][tone[(p0 << 1) | b]];
                float v1 = m[p1] + sc[k][tone[((p1 << 1) | b) & 1023]];
                if (v1 > v0) { nm[ns] = v1; dec[k][ns >> 6] |= 1ull << (ns & 63); } else nm[ns] = v0;
                if (nm[ns] > top) top = nm[ns];
            }
            for (int i = 0; i < 512; i++) m[i] = nm[i] - top;
        }
    }
    int st = 0;
    for (int i = 1; i < 512; i++) if (m[i] > m[st]) st = i;
    uint64_t info = 0;
    for (int k = 45; k >= 0; k--) {
        info |= (uint64_t)(st & 1) << (45 - k);
        int d = (int)((dec[k][st >> 6] >> (st & 63)) & 1);
        st = (st >> 1) | (d << 8);
    }
    return info;
}

// ---- receiver ----
// Every 1/4 symbol: the energy at 40 frequencies 7.8 Hz apart over the last symbol's length. A frame can start at
// any of those times and at 28 of those frequencies; its 13 sync symbols are scored as log(the sync tone's energy /
// the mean of the 4 tones), and a peak in time above the threshold is decoded (Viterbi, CRC-12, the grammar).
static const float kStep = 31.25f / 4;
static const float kThr = 5.0f;                                  // sync score to try a decode (natural log units)
static const int kHits = 6;                                      // of 13 sync symbols, the sync tone the strongest
static const float kFit = 40.0f;                                 // fit (below) + 2 x sync score, to accept a frame

JttyRx::JttyRx() : hist_(SPS, 0), L_(RING * NB, -46), M_(RING * NBASE, -46), score_(RING, -1e9f), scoreB_(RING, 0), hits_(RING, 0) {
    setFreq(1500);
}

void JttyRx::setFreq(float f) {
    f0_ = f;
    fLow_ = f - 100;
    if (fLow_ < 50) fLow_ = 50;
    for (int j = 0; j < NB; j++) coef_[j] = 2 * cosf(2 * (float)M_PI * (fLow_ + j * kStep) / 12000.0f);
    reset();
}

void JttyRx::reset() {
    std::fill(hist_.begin(), hist_.end(), 0.0f);
    std::fill(score_.begin(), score_.end(), -1e9f);
    histPos_ = 0;
    fill_ = 0;
    h_ = -1;
    blockUntil_ = 0;
}

void JttyRx::process(const float* s, size_t n, std::string& out) {
    for (size_t i = 0; i < n; i++) {
        hist_[histPos_] = s[i];
        if (++histPos_ == SPS) histPos_ = 0;
        if (++fill_ == HOP) {
            fill_ = 0;
            hop();
            int64_t st = h_ - (FRAME_H - HPS);                   // a frame starting here has just ended
            if (st >= 0) {
                int r0 = (int)(st & (RING - 1));
                float best = -1e9f;
                int bestB = 0, bestHits = 0;
                for (int b = 0; b < NBASE; b++) {
                    float sc = 0;
                    int hits = 0;
                    for (int k = 0; k < 13; k++) {
                        int r = (int)((st + k * HPS) & (RING - 1));
                        const float* l = &L_[r * NB + b];
                        float ts = l[4 * kSync[k]];
                        sc += ts - M_[r * NBASE + b];
                        hits += ts >= l[0] && ts >= l[4] && ts >= l[8] && ts >= l[12];
                    }
                    if (sc > best) { best = sc; bestB = b; bestHits = hits; }
                }
                score_[r0] = best;
                scoreB_[r0] = (int8_t)bestB;
                hits_[r0] = (int8_t)bestHits;
                int64_t c = st - HPS / 2;                        // judged once the half symbol after it is in
                if (c >= 0 && c >= blockUntil_) {
                    int rc = (int)(c & (RING - 1));
                    float S = score_[rc];
                    bool peak = S >= kThr && hits_[rc] >= kHits;
                    for (int d = 1; peak && d <= HPS / 2; d++) {
                        if (c - d >= 0 && !(S > score_[(c - d) & (RING - 1)])) peak = false;
                        if (!(S >= score_[(c + d) & (RING - 1)])) peak = false;
                    }
                    if (peak && tryDecode(c, scoreB_[rc], out)) { lastScore_ = (int)lroundf(S); blockUntil_ = c + FRAME_H - 2 * HPS; }
                }
            }
        }
    }
}

void JttyRx::hop() {
    h_++;
    const int row = (int)(h_ & (RING - 1));
    float s1[NB], s2[NB];
    for (int j = 0; j < NB; j++) s1[j] = s2[j] = 0;
    for (int i = 0, p = histPos_; i < SPS; i++) {                 // oldest sample first
        float x = hist_[p];
        if (++p == SPS) p = 0;
        for (int j = 0; j < NB; j++) { float s0 = x + coef_[j] * s1[j] - s2[j]; s2[j] = s1[j]; s1[j] = s0; }
    }
    float pw[NB];
    for (int j = 0; j < NB; j++) {
        pw[j] = s1[j] * s1[j] + s2[j] * s2[j] - coef_[j] * s1[j] * s2[j];
        if (pw[j] < 1e-20f) pw[j] = 1e-20f;
        L_[row * NB + j] = logf(pw[j]);
    }
    for (int b = 0; b < NBASE; b++) M_[row * NBASE + b] = logf((pw[b] + pw[b + 4] + pw[b + 8] + pw[b + 12]) * 0.25f);
}

// How well the 46 data symbols fit the tones the decoded bits give: the sum of log(the tone's energy / the mean).
static float fit(const float (*sc)[4], uint64_t info) {
    uint32_t st = 0;
    for (int k = 0; k < 9; k++) st |= (uint32_t)((info >> k) & 1) << k;
    float q = 0;
    for (int k = 0; k < 46; k++) {
        uint32_t bt = (uint32_t)((info >> (45 - k)) & 1);
        int tn = toneFor(bt | (st << 1));
        st = ((st << 1) | bt) & 0x1FF;
        float mx = sc[k][0];
        for (int j = 1; j < 4; j++) if (sc[k][j] > mx) mx = sc[k][j];
        float mean = (expf(sc[k][0] - mx) + expf(sc[k][1] - mx) + expf(sc[k][2] - mx) + expf(sc[k][3] - mx)) / 4;
        q += sc[k][tn] - mx - logf(mean);
    }
    return q;
}

bool JttyRx::tryDecode(int64_t c, int b, std::string& out) {
    static const int tries[5][2] = {{0, 0}, {0, -1}, {0, 1}, {-1, 0}, {1, 0}};
    float sc[46][4];
    for (const auto& t : tries) {
        int64_t cc = c + t[0];
        int bb = b + t[1];
        if (cc < 0 || bb < 0 || bb >= NBASE || cc + FRAME_H - HPS > h_ || h_ - cc >= RING) continue;
        for (int k = 0; k < 46; k++) {
            int r = (int)((cc + (13 + k) * HPS) & (RING - 1));
            for (int j = 0; j < 4; j++) sc[k][j] = L_[r * NB + bb + 4 * j];
        }
        uint64_t info = jttyViterbi(sc);
        uint64_t payload = info >> 12;
        if (jttyCrc12(payload) != (info & 0xFFF)) continue;
        std::string text;
        bool eom = false;
        if (!jttyRender(payload, text, eom)) continue;
        // The code is short and CRC-12 lets 1 in 4096 through: on noise alone that is a false frame every few
        // minutes. Real frames fit their own re-encoded tones far better and have a stronger sync: t_jtty (at 1/8
        // symbol steps) gave fit + 2 x sync 45 and up for real frames down to -14 dB, 35 at most for false ones in
        // 30 minutes of noise; it checks 30 minutes of noise at the step used here.
        if (fit(sc, info) + 2 * score_[c & (RING - 1)] < kFit) continue;
        if (eom) { while (!text.empty() && text.back() == ' ') text.pop_back(); text += '\n'; }
        out += text;
        lastFreq_ = fLow_ + bb * kStep;
        frames_++;
        return true;
    }
    return false;
}
