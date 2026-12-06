// The board's speaker (see speaker.h). One task writes 20 ms blocks of 16 kHz mono to the ES8311 through the
// Waveshare BSP and esp_codec_dev; the write blocks until the I2S DMA has room, which paces the task. Each block
// mixes the radio's receive audio (48 kHz from the USB audio task, averaged down to 16 kHz in a small ring) and
// the trainer's tone (a sine keyed with 5 ms ramps). With nothing to play for 3 s the codec is closed, which
// also switches the amplifier off (no hiss).
#include "speaker.h"
#include "sdkconfig.h"
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstring>
#include <cstdlib>

#if CONFIG_IC7100_DISPLAY
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "driver/gpio.h"

static const char* TAG = "speaker";
static const int RATE = 16000, BLOCK = 320;              // 20 ms
static const int RING = 8192;                            // radio audio, about 0.5 s at 16 kHz
static const int RAMP = 80;                              // 5 ms key edges
static const gpio_num_t PA_PIN = GPIO_NUM_53;            // NS4150B enable (PA_Ctrl, active high; Waveshare 7B wiki)

static esp_codec_dev_handle_t s_dev = nullptr;
static bool s_open = false;
static std::atomic<bool> s_radioOn{false}, s_tx{false};
static std::atomic<int> s_vol{60};
static int16_t* s_ring = nullptr;
static std::atomic<uint32_t> s_w{0}, s_r{0};
static int s_acc = 0, s_accN = 0;                        // 48 -> 16 kHz: mean of each 3 samples

static std::mutex s_mx;                                  // the tone
static std::vector<int> s_segs;                          // in samples: > 0 key down, < 0 key up
static size_t s_seg = 0;
static int s_left = 0;                                   // samples left in the current segment
static int s_hz = 600, s_toneVol = 60;
static bool s_live = false;                              // a live key is down
static bool s_morse = false;
static float s_phase = 0, s_env = 0;
static int64_t s_lastSound = 0;

bool spk_present() { return s_dev != nullptr; }

void spk_config(bool radioOn, int volume, bool tx) {
    s_radioOn = radioOn;
    s_vol = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    s_tx = tx;
}

void spk_radio48k(const int16_t* x, int n) {
    if (!s_ring || !s_radioOn.load(std::memory_order_relaxed) || s_tx.load(std::memory_order_relaxed)) return;
    uint32_t w = s_w.load(std::memory_order_relaxed);
    for (int i = 0; i < n; i++) {
        s_acc += x[i];
        if (++s_accN == 3) { s_ring[w % RING] = (int16_t)(s_acc / 3); w++; s_acc = 0; s_accN = 0; }
    }
    s_w.store(w, std::memory_order_release);
}

void spk_morse(const std::vector<int>& segs, int hz, int volume) {
    std::lock_guard<std::mutex> lk(s_mx);
    s_segs.clear();
    for (int ms : segs) s_segs.push_back(ms * (RATE / 1000));
    s_seg = 0;
    s_left = s_segs.empty() ? 0 : std::abs(s_segs[0]);
    s_hz = hz;
    s_toneVol = volume;
    s_morse = !s_segs.empty();
}
void spk_morse_stop() { std::lock_guard<std::mutex> lk(s_mx); s_morse = false; s_segs.clear(); }
bool spk_morse_busy() { std::lock_guard<std::mutex> lk(s_mx); return s_morse; }
void spk_key(bool down, int hz, int volume) {
    std::lock_guard<std::mutex> lk(s_mx);
    s_live = down;
    s_hz = hz;
    s_toneVol = volume;
}

// The tone for one block, added to buf. Returns true if the key was down anywhere in it (or a ramp still sounding).
static bool tone(int16_t* buf) {
    std::lock_guard<std::mutex> lk(s_mx);
    bool any = false;
    const float step = 2.0f * (float)M_PI * s_hz / RATE;
    const float amp = 0.6f * 32767.0f * (float)s_toneVol / 100.0f;
    for (int i = 0; i < BLOCK; i++) {
        bool down = s_live;
        if (s_morse) {
            while (s_left == 0 && s_seg + 1 < s_segs.size()) { s_seg++; s_left = std::abs(s_segs[s_seg]); }
            if (s_left == 0) s_morse = false;
            else { down = down || s_segs[s_seg] > 0; s_left--; }
        }
        float target = down ? 1.0f : 0.0f;
        if (s_env < target) { s_env += 1.0f / RAMP; if (s_env > 1) s_env = 1; }
        else if (s_env > target) { s_env -= 1.0f / RAMP; if (s_env < 0) s_env = 0; }
        if (s_env > 0) {
            float e = 0.5f - 0.5f * cosf((float)M_PI * s_env);         // raised-cosine edge
            int v = buf[i] + (int)(amp * e * sinf(s_phase));
            buf[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            any = true;
        }
        s_phase += step;
        if (s_phase > 2.0f * (float)M_PI) s_phase -= 2.0f * (float)M_PI;
    }
    return any || s_morse || s_live;
}

static void spkTask(void*) {
    int16_t* buf = (int16_t*)heap_caps_malloc(BLOCK * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    int lastVol = -1;
    int64_t openedAt = 0;
    int blocks = 0, fails = 0, peak = 0;
    for (;;) {
        memset(buf, 0, BLOCK * sizeof(int16_t));
        bool sound = false;
        // the radio's audio: keep about 60-250 ms in the ring, start again when it ran dry
        uint32_t w = s_w.load(std::memory_order_acquire), r = s_r.load(std::memory_order_relaxed);
        bool radio = s_radioOn && !s_tx;
        if (!radio) r = w;
        else {
            if (w - r > 4000) r = w - 1000;                   // far behind: skip ahead
            if (w - r >= (uint32_t)BLOCK) {
                for (int i = 0; i < BLOCK; i++) buf[i] = s_ring[(r + i) % RING];
                r += BLOCK;
                sound = true;
            }
        }
        s_r.store(r, std::memory_order_relaxed);
        bool tone0 = tone(buf);
        if (tone0) sound = true;
        int64_t now = esp_timer_get_time() / 1000;
        // the switch on keeps the codec open through a transmission (silence then): closing and opening it at every
        // FT8 transmission clicked and logged an I2S error each time
        if (sound || s_radioOn) s_lastSound = now;
        bool want = now - s_lastSound < 3000;
        if (want && !s_open) {
            esp_codec_dev_sample_info_t fs = {};
            fs.bits_per_sample = 16;
            fs.channel = 1;
            fs.sample_rate = RATE;
            s_open = esp_codec_dev_open(s_dev, &fs) == ESP_CODEC_DEV_OK;
            if (!s_open) { ESP_LOGW(TAG, "could not open the codec"); vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
            esp_codec_dev_set_out_mute(s_dev, false);
            gpio_set_level(PA_PIN, 1);                               // the amplifier on (the BSP should do it too)
            lastVol = -1;
            openedAt = now; blocks = 0; fails = 0; peak = 0;
            ESP_LOGI(TAG, "on (%s), volume %d", radio ? (tone0 ? "radio + tone" : "radio") : "tone", s_vol.load());
        } else if (!want && s_open) {
            gpio_set_level(PA_PIN, 0);
            esp_codec_dev_close(s_dev);
            s_open = false;
            ESP_LOGI(TAG, "off after %d s: %d blocks of 20 ms written, %d refused, loudest sample %d (%d %% of full scale)",
                     (int)((now - openedAt) / 1000), blocks, fails, peak, peak * 100 / 32767);
        }
        if (!s_open) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        int v = s_vol.load();
        if (v != lastVol) { esp_codec_dev_set_out_vol(s_dev, v); lastVol = v; }
        for (int i = 0; i < BLOCK; i++) { int a = abs(buf[i]); if (a > peak) peak = a; }
        if (esp_codec_dev_write(s_dev, buf, BLOCK * sizeof(int16_t)) == ESP_CODEC_DEV_OK) blocks++;   // blocks until the DMA has room
        else if (++fails <= 3) ESP_LOGW(TAG, "write refused");
    }
}

void spk_start() {
    s_ring = (int16_t*)heap_caps_calloc(RING, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dev = bsp_audio_codec_speaker_init();
    if (!s_dev || !s_ring) { ESP_LOGW(TAG, "no speaker codec (ES8311) found"); s_dev = nullptr; return; }
    gpio_config_t pa = {};
    pa.pin_bit_mask = 1ULL << PA_PIN;
    pa.mode = GPIO_MODE_OUTPUT;
    gpio_config(&pa);
    gpio_set_level(PA_PIN, 0);
    ESP_LOGI(TAG, "speaker ready (ES8311, 16 kHz, amplifier on GPIO %d)", (int)PA_PIN);
    xTaskCreatePinnedToCore(spkTask, "speaker", 4096, nullptr, 4, nullptr, 0);
}

#else   // no display build (NANO): no speaker
void spk_start() {}
bool spk_present() { return false; }
void spk_config(bool, int, bool) {}
void spk_radio48k(const int16_t*, int) {}
void spk_morse(const std::vector<int>&, int, int) {}
void spk_morse_stop() {}
bool spk_morse_busy() { return false; }
void spk_key(bool, int, int) {}
#endif
