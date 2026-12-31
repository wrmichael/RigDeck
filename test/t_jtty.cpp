// JTTY: the source grammar against RigDeck-Surface's golden vectors and tones, then the receiver on synthesised
// audio (one frame and whole messages, through noise, off the set frequency), and on noise alone (no false text).
#include "../components/core/jtty.h"
#include "../components/core/dsp.h"
#include <cstdio>
#include <cmath>
#include <random>
#include <chrono>
#include <string>
#include <vector>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static std::string strip(std::string s) { while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back(); return s; }

// Message audio at 12 kHz, the lowest tone at f0, amplitude for the SNR in 2500 Hz against noise of rms 1.
static void addMsg(std::vector<float>& a, size_t at, const std::string& text, float f0, float snr) {
    std::vector<uint8_t> tones;
    CHECK(jttyTones(text, tones), "tones %s", text.c_str());
    FtxSynth syn;
    syn.startRaw(tones, 0.032f, 2.0f, 0.125f, f0, 12000);
    float n2500 = 2500.0f / 6000.0f;                              // noise power in 2500 Hz of 6 kHz
    float amp = sqrtf(2 * n2500 * powf(10, snr / 10));
    if (a.size() < at + (size_t)syn.totalSamples()) a.resize(at + (size_t)syn.totalSamples(), 0.0f);
    for (int64_t i = 0; i < syn.totalSamples(); i++) a[at + i] += amp * syn.next();
}

static std::string decode(std::vector<float> a, float rxF, float noise, unsigned seed, JttyRx* rxOut = nullptr) {
    std::mt19937 rng(seed);
    std::normal_distribution<float> nd(0, 1);
    a.resize(a.size() + 24000, 0.0f);                             // 2 s after
    if (noise > 0) for (auto& v : a) v += noise * nd(rng);
    JttyRx rx;
    rx.setFreq(rxF);
    std::string out;
    for (size_t i = 0; i < a.size(); i += 480) rx.process(&a[i], std::min<size_t>(480, a.size() - i), out);
    if (rxOut) *rxOut = rx;
    return out;
}

int main() {
    // golden vectors: one word each, payload with the end-of-message bit
    struct G { const char* text; uint64_t want; } golden[] = {
        {"CQ K1ABC CQ", 0x026F78D41ull}, {"599 123", 0x20007B009ull}, {"599 CA", 0x2001BA019ull}, {"1D EMA", 0x082C58029ull},
        {"AGN?", 0x49ull}, {"FN42", 0x04A198049ull}, {"HELLO", 0x11395558Dull}};
    for (const auto& g : golden) {
        std::vector<uint32_t> w;
        CHECK(jttyPack(g.text, w) && w.size() == 1, "pack %s: %zu words", g.text, w.size());
        uint64_t p = w.empty() ? 0 : (((uint64_t)w[0] << 2) | 1);
        CHECK(p == g.want, "%s: %llx, want %llx", g.text, (unsigned long long)p, (unsigned long long)g.want);
        std::string t; bool eom = false;
        CHECK(jttyRender(g.want, t, eom) && strip(t) == g.text && eom, "render %s: '%s'", g.text, t.c_str());
    }
    {
        std::string t; bool eom;
        CHECK(jttyRender(0x00B790D29ull, t, eom) && strip(t) == "599 05 NWT", "render zone: '%s'", t.c_str());
        CHECK(jttyRender(0x204E42D39ull, t, eom) && strip(t) == "599 156 1749", "render serial+time: '%s'", t.c_str());
        CHECK(!jttyRender(0x1ull, t, eom), "all-zero word is not a frame");
        CHECK(jttyNormalize("  hello   wörld\t~ ") == "HELLO W#RLD #", "normalize: '%s'", jttyNormalize("  hello   wörld\t~ ").c_str());
    }
    // the same tones as RigDeck-Surface for the same text
    struct T { const char* text; const char* tones; } same[] = {
        {"CQ AC9HP CQ", "02230032131200210123100120300210032201320200312020331121320"},
        {"HELLO WORLD", "022300321312000102022233312200023103030112010130321310301130223003213120131221321033020323123030002003211211200020010102230032131202002111223312132012012012012012220231022020030"},
        {"K1ABC 599 001", "0223003213120003231222322310012230030033331000020013123233202230032131203023010012000000000002320322010322000010311303"},
        {"TU NOW W9XYZ 73 GL", "0223003213120133100323121103020100131212200030302033001302302230032131201000111033220233023222020031133230213220210121"}};
    for (const auto& s : same) {
        std::vector<uint8_t> tones;
        jttyTones(s.text, tones);
        std::string got;
        for (uint8_t t : tones) got += (char)('0' + t);
        CHECK(got == s.tones, "tones %s:\n got %s\nwant %s", s.text, got.c_str(), s.tones);
    }
    // Viterbi on clean scores gives the bits back (each frame of a message)
    {
        std::vector<uint8_t> tones;
        jttyTones("HELLO WORLD", tones);
        float sc[46][4];
        for (int k = 0; k < 46; k++) for (int j = 0; j < 4; j++) sc[k][j] = tones[13 + k] == j ? 0.0f : -5.0f;
        uint64_t info = jttyViterbi(sc), payload = info >> 12;
        CHECK(jttyCrc12(payload) == (info & 0xFFF), "viterbi crc");
        std::string t; bool eom;
        CHECK(jttyRender(payload, t, eom) && t == "HELLO" && !eom, "viterbi frame 1: '%s'", t.c_str());
    }
    // receiver: messages through noise, on and off the set frequency
    struct R { const char* text; float f0, rxF, snr; } rcv[] = {
        {"CQ AC9HP CQ", 1500, 1500, -5}, {"HELLO WORLD", 1500, 1500, -5}, {"K1ABC 599 001", 1460, 1500, -8},
        {"TU NOW W9XYZ 73 GL", 1570, 1500, -8}, {"CQ CQ DE AC9HP AC9HP K", 1000, 1000, -10}};
    for (const auto& r : rcv) {
        std::vector<float> a(9000, 0.0f);
        addMsg(a, a.size(), r.text, r.f0, r.snr);
        JttyRx rx;
        std::string out = decode(a, r.rxF, 1.0f, 7, &rx);
        printf("JTTY %-24s at %4.0f Hz (RX %4.0f), %+3.0f dB: '%s' (found at %.0f Hz)\n", r.text, r.f0, r.rxF, r.snr, strip(out).c_str(), rx.lastFreq());
        CHECK(strip(out) == r.text, "decode %s: '%s'", r.text, out.c_str());
        CHECK(!out.empty() && out.back() == '\n', "message ends with a newline");
        CHECK(fabsf(rx.lastFreq() - r.f0) < 8, "found at %.1f, sent at %.1f", rx.lastFreq(), r.f0);
    }
    // two messages one after the other
    {
        std::vector<float> a(3000, 0.0f);
        addMsg(a, a.size(), "CQ AC9HP CQ", 1500, 0);
        addMsg(a, a.size() + 6000, "AC9HP TU", 1500, 0);
        std::string out = decode(a, 1500, 1.0f, 3);
        CHECK(out == "CQ AC9HP CQ\nAC9HP TU\n", "two messages: '%s'", out.c_str());
    }
    // how weak: frames found at each SNR (20 tries of one frame)
    for (float snr : {-12.0f, -14.0f, -16.0f}) {
        int ok = 0;
        for (int i = 0; i < 20; i++) {
            std::vector<float> a(5000 + 37 * i, 0.0f);
            addMsg(a, a.size(), "CQ AC9HP CQ", 1500, snr);
            ok += strip(decode(a, 1500, 1.0f, 100 + i)) == "CQ AC9HP CQ";
        }
        printf("JTTY one frame at %+.0f dB: %d of 20 decoded\n", snr, ok);
        if (snr == -12.0f) CHECK(ok >= 16, "-12 dB: %d of 20", ok);
    }
    // noise alone: 30 minutes, nothing decoded
    {
        std::mt19937 rng(11);
        std::normal_distribution<float> nd(0, 1);
        JttyRx rx;
        rx.setFreq(1500);
        std::string out;
        std::vector<float> blk(12000);
        double busy = 0;
        for (int sec = 0; sec < 1800; sec++) {
            for (auto& v : blk) v = nd(rng);
            auto t0 = std::chrono::steady_clock::now();
            rx.process(blk.data(), blk.size(), out);
            busy += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        }
        printf("JTTY noise alone, 30 min: %u frames ('%s'); receiver %.2f%% of real time here\n", rx.frames(), out.c_str(), busy / 1800 * 100);
        CHECK(rx.frames() == 0, "false frames on noise: %u", rx.frames());
    }
    printf(fails ? "t_jtty: %d FAILED\n" : "t_jtty: all passed\n", fails);
    return fails ? 1 : 0;
}
