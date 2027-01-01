// Decode APRS from a WAV file (16-bit PCM, mono, 48 kHz): t_aprs_wav file.wav [gain]
#include "aprs.h"
#include "dsp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
using namespace aprs;
int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: t_aprs_wav file.wav [gain]\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    std::vector<uint8_t> d; uint8_t b[65536]; size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) d.insert(d.end(), b, b + n);
    fclose(f);
    size_t p = 12, data = 0, len = 0;
    while (p + 8 <= d.size()) { uint32_t sz; memcpy(&sz, &d[p + 4], 4); if (!memcmp(&d[p], "data", 4)) { data = p + 8; len = sz; break; } p += 8 + sz; }
    if (!data) { printf("no data chunk\n"); return 2; }
    std::vector<int16_t> pcm((std::min(len, d.size() - data)) / 2);
    memcpy(pcm.data(), &d[data], pcm.size() * 2);
    double pk = 0, rms = 0; for (auto v : pcm) { pk = std::max(pk, fabs((double)v)); rms += (double)v * v; }
    rms = sqrt(rms / pcm.size());
    float gain = argc > 2 ? atof(argv[2]) : 1;
    printf("%zu samples (%.1f s), peak %.0f, rms %.0f\n", pcm.size(), pcm.size() / 48000.0, pk, rms);
    Decimator4 dec; AfskDemod dm; float buf[512]; int frames = 0;
    for (size_t q = 0; q < pcm.size(); q += 960) {
        size_t k = dec.process(pcm.data() + q, std::min<size_t>(960, pcm.size() - q), buf);
        for (size_t j = 0; j < k; j++) buf[j] *= gain / (8000.0f / 32768.0f * 4) / 32768.0f * 8000.0f;
        std::vector<std::vector<uint8_t>> out; dm.feed(buf, k, out);
        for (auto& fr : out) { Frame F; frames++; if (decodeFrame(fr.data(), fr.size(), F)) printf("%6.2f s  %s>%s: %s\n", q / 48000.0, F.src.c_str(), F.dst.c_str(), F.info.c_str()); else printf("%6.2f s  (frame, %zu bytes, not AX.25)\n", q / 48000.0, fr.size()); }
    }
    printf("%d frame(s)\n", frames);
    return 0;
}
