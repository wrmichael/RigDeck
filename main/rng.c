// Random numbers for everything on the board (TLS and its keys, the secure page's certificate, the secure login,
// lwIP), in place of ESP-IDF's esp_random() / esp_fill_random() (-Wl,--wrap, main/CMakeLists.txt).
//
// Why (found 2026-12-19, 1.1.75-beta): on these boards (ESP32-P4 v3.2, ESP-IDF 6.1) the RNG data register reads
// the same value (ae2bb9b6) at every read and after every restart, even with bootloader_random_enable(); ESP-IDF's
// esp_random() mixes it with a slow RTC timer, so what came out was mostly timer bytes. The TRNG's noise
// oscillator does run: its sample counter (LP_TRNG.cfg.sample_cnt) changes unpredictably from read to read.
//
// So: at start, 4096 readings of that counter together with the CPU cycle counter (jitter) are hashed with SHA-256
// into a 256-bit key (rng_seed(), with a test of how much they vary: rng_report()). Each request is answered with
// SHA-256(key, counter, a fresh reading), and the key is replaced after every request (what was given out cannot
// be worked back from a later state). Every request also mixes in a fresh reading.
#include <stdint.h>
#include <string.h>
#include <stdbool.h>
#include <math.h>
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "soc/trng_struct.h"

// ---- SHA-256 (small, in IRAM: esp_random() may be called with the flash cache off) ----------------------------
typedef struct { uint32_t h[8]; uint8_t buf[64]; uint32_t n; uint64_t len; } sha_t;
static const DRAM_ATTR uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static IRAM_ATTR void shaBlock(sha_t* s, const uint8_t* p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static IRAM_ATTR void shaInit(sha_t* s) {
    static const DRAM_ATTR uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
    s->n = 0;
    s->len = 0;
}
static IRAM_ATTR void shaAdd(sha_t* s, const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    s->len += len;
    while (len--) {
        s->buf[s->n++] = *p++;
        if (s->n == 64) { shaBlock(s, s->buf); s->n = 0; }
    }
}
static IRAM_ATTR void shaEnd(sha_t* s, uint8_t out[32]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, z = 0;
    shaAdd(s, &pad, 1);
    while (s->n != 56) shaAdd(s, &z, 1);
    uint8_t L[8];
    for (int i = 0; i < 8; i++) L[i] = (uint8_t)(bits >> (56 - 8 * i));
    shaAdd(s, L, 8);
    for (int i = 0; i < 8; i++) { out[4 * i] = s->h[i] >> 24; out[4 * i + 1] = s->h[i] >> 16; out[4 * i + 2] = s->h[i] >> 8; out[4 * i + 3] = s->h[i]; }
}

// ---- the generator ----------------------------------------------------------------------------------------------
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR uint8_t s_key[32];
static DRAM_ATTR uint64_t s_ctr;
static DRAM_ATTR bool s_seeded;
static float s_bits = -1;                                 // test result: min-entropy per reading (bits)
static int s_distinct = 0;

static IRAM_ATTR inline uint32_t reading(void) {          // the noise counter and the cycle counter
    return (uint32_t)LP_TRNG.cfg.sample_cnt << 24 ^ esp_cpu_get_cycle_count();
}

// 4096 readings into the key. Also measures how far the counter steps between readings vary.
static void seedFrom(int n, bool test) {
    sha_t s;
    shaInit(&s);
    shaAdd(&s, s_key, sizeof s_key);                      // whatever was there (a second seeding adds to it)
    uint16_t* hist = NULL;
    static uint16_t h[256];
    if (test) { memset(h, 0, sizeof h); hist = h; }
    uint8_t prev = LP_TRNG.cfg.sample_cnt;
    for (int i = 0; i < n; i++) {
        esp_rom_delay_us(3);
        uint32_t r = reading();
        shaAdd(&s, &r, sizeof r);
        uint8_t c = r >> 24;
        if (hist) hist[(uint8_t)(c - prev)]++;
        prev = c;
    }
    uint8_t k[32];
    shaEnd(&s, k);
    portENTER_CRITICAL(&s_mux);
    memcpy(s_key, k, 32);
    s_seeded = true;
    portEXIT_CRITICAL(&s_mux);
    if (hist) {
        int mx = 0, d = 0;
        for (int i = 0; i < 256; i++) { if (h[i] > mx) mx = h[i]; if (h[i]) d++; }
        s_bits = mx ? -log2f((float)mx / n) : 0;
        s_distinct = d;
    }
}

void rng_seed(void) { seedFrom(4096, true); }

void rng_report(void) {
    // Min-entropy of the counter steps (the most frequent step's share): 1 bit or more per reading gives the
    // 4096 readings well over the 256 bits the key needs.
    if (s_bits >= 1.0f)
        ESP_LOGI("rng", "random numbers: TRNG noise counter, %.1f bits per reading (%d different steps), 4096 readings", s_bits, s_distinct);
    else
        ESP_LOGE("rng", "random numbers: the TRNG noise counter hardly varies (%.2f bits per reading, %d different steps)", s_bits, s_distinct);
}

static IRAM_ATTR void fill(uint8_t* out, size_t len) {
    if (!s_seeded) seedFrom(256, false);                  // asked before app_main (a quick, smaller seeding)
    portENTER_CRITICAL_SAFE(&s_mux);
    while (len) {
        sha_t s;
        uint8_t blk[32];
        uint32_t r = reading();
        shaInit(&s);
        shaAdd(&s, s_key, 32);
        shaAdd(&s, &s_ctr, sizeof s_ctr);
        shaAdd(&s, &r, sizeof r);
        shaEnd(&s, blk);
        s_ctr++;
        size_t n = len < 32 ? len : 32;
        memcpy(out, blk, n);
        out += n;
        len -= n;
    }
    sha_t s;                                              // a new key: earlier output cannot be worked out from it
    uint32_t r = reading();
    shaInit(&s);
    shaAdd(&s, s_key, 32);
    shaAdd(&s, "next", 4);
    shaAdd(&s, &s_ctr, sizeof s_ctr);
    shaAdd(&s, &r, sizeof r);
    shaEnd(&s, s_key);
    s_ctr++;
    portEXIT_CRITICAL_SAFE(&s_mux);
}

IRAM_ATTR void __wrap_esp_fill_random(void* buf, size_t len) { fill((uint8_t*)buf, len); }
IRAM_ATTR uint32_t __wrap_esp_random(void) {
    uint32_t v;
    fill((uint8_t*)&v, sizeof v);
    return v;
}
