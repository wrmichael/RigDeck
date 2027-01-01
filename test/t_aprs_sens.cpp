// APRS receive sensitivity: how many packets the AFSK 1200 demodulator reads back as the noise rises, with the
// tone balance an FM radio gives (de-emphasised: 2200 Hz weaker; flat; pre-emphasised: 2200 Hz stronger).
// Prints a table, and checks a floor so a change that makes the decoder deafer is caught.
#include "aprs.h"
#include "dsp.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <random>
#include <string>
#include <vector>

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace aprs;
static const double kPi = 3.14159265358979323846;

// Tone balance, as FM radios give it: de-emphasis (a one-pole low-pass at 300 Hz: 2200 Hz about 5 dB below
// 1200 Hz; two of them about 10 dB) or pre-emphasis (a zero at 300 Hz: 2200 Hz about 5 dB above). Stages < 0:
// de-emphasis, > 0: pre-emphasis. Each run is scaled so the 1200 Hz tone keeps its level.
struct Tilt {
    int stages = 0;
    double st[2] = {0, 0}, prev = 0;
    double step(double x) {
        const double c = exp(-2 * kPi * 300 / 48000);
        if (stages > 0) { double y = (x - c * prev) / (1 - c); prev = x; return y; }
        for (int i = 0; i < -stages; i++) { st[i] = c * st[i] + (1 - c) * x; x = st[i]; }
        return x;
    }
};
// The radio's audio bandwidth: a two-pole low-pass at 3 kHz (so pre-emphasis does not lift noise to 24 kHz).
struct Lp3k {
    double a = 0, b = 0;
    double step(double x) { const double c = 1 - exp(-2 * kPi * 3000 / 48000); a += c * (x - a); b += c * (a - b); return b; }
};
static double toneGain(int stages, double f) {
    Tilt t; t.stages = stages;
    Lp3k r;
    double pk = 0;
    for (int i = 0; i < 48000; i++) { double y = t.step(r.step(sin(2 * kPi * f * i / 48000))); if (i > 24000) pk = std::max(pk, fabs(y)); }
    return pk;
}

// One packet per try: a 300 ms preamble, the frame, quiet noise before and after. noise: Gaussian sigma relative to
// the tone's peak, added before the tilt (over the 48 kHz band).
static int run(const std::vector<uint8_t>& raw, const Frame& want, int stages, double g12, float noise, int tries, unsigned seed) {
    int ok = 0;
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0, 1);
    for (int t = 0; t < tries; t++) {
        AfskMod m;
        m.start({raw}, 48000, 300);
        std::vector<int16_t> pcm;
        Lp3k lead;
        const float A = 6000;
        for (int i = 0; i < 48000 / 5 + (int)(rng() % 4800); i++) pcm.push_back((int16_t)(A * lead.step(noise * g(rng)) * 2));
        Tilt tl; tl.stages = stages;
        Lp3k rx;
        while (!m.done()) {
            float v = m.next();
            // the receiver's noise goes through its de-emphasis too (FM: the noise is added before it)
            float o = (float)(A * tl.step(rx.step(v + noise * g(rng))) / g12);
            pcm.push_back((int16_t)std::max(-32767.f, std::min(32767.f, o)));
        }
        for (int i = 0; i < 48000 / 5; i++) pcm.push_back((int16_t)std::max(-32767.0, std::min(32767.0, A * tl.step(rx.step(noise * g(rng))) / g12)));
        Decimator4 dec;
        AfskDemod dm;
        float buf[512];
        bool got = false;
        for (size_t p = 0; p < pcm.size(); p += 960) {
            size_t n = std::min<size_t>(960, pcm.size() - p);
            size_t kk = dec.process(pcm.data() + p, n, buf);
            for (size_t j = 0; j < kk; j++) buf[j] /= A / 32768.0f * 4;
            std::vector<std::vector<uint8_t>> out;
            dm.feed(buf, kk, out);
            for (auto& b : out) { Frame f; if (decodeFrame(b.data(), b.size(), f) && f.info == want.info) got = true; }
        }
        if (got) ok++;
    }
    return ok;
}

int main(int argc, char** argv) {
    int tries = argc > 1 ? atoi(argv[1]) : 20;
    Frame f;
    f.src = "W9ABC-9"; f.dst = "APZRDK"; f.path = {"WIDE1-1", "WIDE2-1"};
    f.info = "=3956.25N/08647.50W-RigDeck sensitivity test, a typical beacon length";
    auto raw = encodeFrame(f);
    const int ks[] = {-2, -1, 0, 1};
    const float noises[] = {0.3f, 0.5f, 0.7f, 0.9f, 1.1f, 1.3f, 1.5f};
    printf("t_aprs_sens: packets decoded of %d (columns: noise sigma / tone peak)\n", tries);
    printf("  twist    ");
    for (float n : noises) printf("  %4.1f", n);
    printf("\n");
    int total = 0;
    for (int k : ks) {
        double g12 = toneGain(k, 1200);
        printf("  %+5.1f dB ", 20 * log10(toneGain(k, 2200) / g12));
        int ni = 0;
        for (float n : noises) { int r = run(raw, f, k, g12, n, tries, 1000 + ni++); total += r; printf("  %4d", r); fflush(stdout); }
        printf("\n");
    }
    printf("t_aprs_sens: %d decoded in all\n", total);
    {   // noise alone (open squelch, the radio's filters, de-emphasised): no packet may come out
        std::mt19937 rng(77);
        std::normal_distribution<float> g(0, 1);
        int bad = 0;
        for (int stages : {-1, 0}) for (float nz : {0.3f, 1.0f, 3.0f}) {
            Decimator4 dec; AfskDemod dm; Tilt tl; tl.stages = stages; Lp3k rx;
            double g12 = toneGain(stages, 1200);
            std::vector<int16_t> pcm(960);
            float buf[512];
            for (int blk = 0; blk < 50 * 120; blk++) {            // 2 minutes each
                for (auto& v : pcm) v = (int16_t)std::max(-32767.0, std::min(32767.0, 6000 * tl.step(rx.step(nz * g(rng))) / g12));
                size_t kk = dec.process(pcm.data(), pcm.size(), buf);
                for (size_t j = 0; j < kk; j++) buf[j] /= 6000 / 32768.0f * 4;
                std::vector<std::vector<uint8_t>> out;
                dm.feed(buf, kk, out);
                bad += (int)out.size();
            }
        }
        printf("t_aprs_sens: frames out of 12 minutes of noise: %d\n", bad);
        CHECK(bad == 0);
    }
    // 1.1.116: 276 of 560 at 20 tries each (1.1.115 decoder: 171). A floor a little below.
    CHECK(total >= tries * 28 * 45 / 100);
    printf("t_aprs_sens: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
