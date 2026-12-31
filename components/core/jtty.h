// JTTY: WSJT-X 3.2's keyboard mode. 4-GFSK at 31.25 baud (tones f0 + k * 31.25 Hz, f0 = the lowest tone, BT 2.0),
// frames of 59 symbols (13 sync + 46 data, 1.888 s) sent back to back, with no time slots.
// A frame carries a 32-bit source word (5 characters of text, or a call, an exchange, a grid ... in one word), a
// reserved bit and an end-of-message bit, then a CRC-12 (poly 0x80F), all sent with a tail-biting rate 1/2 K=10
// convolutional code (generators 1167 / 1545 octal), Gray-mapped onto the 4 tones.
// Follows the JTTY of RigDeck-Surface (the Pi version), built from WSJT-X's published source encoding; it has
// not yet been checked against WSJT-X 3.2 itself on the air.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

static const int JTTY_MAX_CHARS = 80;                    // per message (at most 16 frames)
static const float JTTY_BAUD = 31.25f;
static const float JTTY_FRAME_SEC = 59 / 31.25f;          // 1.888 s

std::string jttyNormalize(const std::string& text);      // upper case, single spaces, others '#', 80 at most
// Text -> source words, the fewest frames (structured words where they fit, 5 characters of text otherwise).
bool jttyPack(const std::string& text, std::vector<uint32_t>& words);
// 34-bit payload (source word, reserved bit, end-of-message bit) -> its text. False: not a valid frame.
// Structured words end with one space (as WSJT-X shows them); text words are their 5 characters.
bool jttyRender(uint64_t payload, std::string& text, bool& eom);
uint16_t jttyCrc12(uint64_t payload);
// The whole message's tones (59 per frame). False: nothing to send.
bool jttyTones(const std::string& text, std::vector<uint8_t>& tones, int* frames = nullptr);
// 46 data symbols' tone scores (log energy) -> the 46 information bits (payload then CRC), most likely first.
uint64_t jttyViterbi(const float (*score)[4]);

// Receiver: watches about +-100 Hz around the set frequency (the lowest tone), all the time.
class JttyRx {
public:
    JttyRx();
    void setFreq(float f);                                // the lowest tone's audio frequency
    void reset();
    // 12 kHz samples in; decoded text out (a message's last frame ends with a newline).
    void process(const float* s, size_t n, std::string& out);
    float lastFreq() const { return lastFreq_; }           // where the last frame was found (lowest tone)
    int lastScore() const { return lastScore_; }
    uint32_t frames() const { return frames_; }
private:
    static const int SPS = 384;                           // samples per symbol at 12 kHz
    static const int HOP = 96;                            // 1/4 symbol
    static const int HPS = SPS / HOP;
    static const int FRAME_H = 59 * HPS;                  // a frame in hops
    static const int RING = 256;                          // hops kept (a frame and a bit)
    static const int NB = 40;                             // bins, 7.8125 Hz apart (4 per tone)
    static const int NBASE = NB - 12;                     // frame positions (lowest tone's bin)
    void hop();
    bool tryDecode(int64_t s, int b, std::string& out);
    float f0_ = 1500, fLow_ = 1400;
    float coef_[NB];
    std::vector<float> hist_;                             // the last SPS samples
    int histPos_ = 0, fill_ = 0;
    int64_t h_ = -1;                                      // hops done
    std::vector<float> L_;                                // [RING][NB] log energy
    std::vector<float> M_;                                // [RING][NBASE] log of the mean of the 4 tones' energies
    std::vector<float> score_;                            // [RING] best sync score per start hop
    std::vector<int8_t> scoreB_, hits_;
    int64_t blockUntil_ = 0;
    float lastFreq_ = 0;
    int lastScore_ = 0;
    uint32_t frames_ = 0;
};
