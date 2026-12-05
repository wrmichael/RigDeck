// CW trainer logic for the touch screen (the web page has its own copy in JavaScript, index.html "CW trainer"):
// Morse timing with Farnsworth spacing, instant character recognition (ICR) with adaptive weighting and the
// Koch order, random groups, word lists, made-up callsigns and QSOs, comparing a copy with what was sent, and
// decoding what is sent with a straight key or iambic paddles. No audio here: play() returns key-down / key-up
// durations that the board's speaker turns into a tone. Host-testable.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <random>

namespace cwt {

const char* code(char c);                       // ".-" for 'A'; nullptr if none. '\x01' = <SK>
char decode(const std::string& code);           // the character for a code; 0 if none ('\x01' for ...-.-)
std::string upper(const std::string& s);
std::string prosigns(const std::string& s);     // "<SK>" -> '\x01', "<AR>" -> '+', "<BT>" -> '=', "<KN>" -> '('

struct Timing { int dot, gapC, gapW; };          // ms: dot, gap between characters, gap between words
Timing timing(int wpm, int effWpm);              // ARRL Farnsworth when effWpm < wpm
// Key-down (> 0) and key-up (< 0) durations in ms for a text, starting with a short pause.
std::vector<int> play(const std::string& text, int wpm, int effWpm, int leadMs = 80);
int totalMs(const std::vector<int>& segs);

extern const char* const kOrderKoch;             // "KMURESNAPTLWI.JZ=FOY,VG5/Q92H38B?47C1D60X"
extern const char* const kOrderAbc;

// ---- instant character recognition with adaptive weighting
struct CharStat { std::vector<bool> h; std::vector<int> ms; };   // last 5 answers: right?, answer time
class Icr {
public:
    std::string order = kOrderKoch;
    int n = 2;                                   // characters in play (from the start of the order)
    bool autoAdd = true;
    std::string set() const;                     // the characters in play
    char pick(std::mt19937& rng, char last) const;
    // An answer for `asked`: right or not, ms after the character ended. Returns the character just added
    // (auto add: every character in play right 4 of the last 5 times, on average quicker than 1.5 s), or 0.
    char answer(char asked, bool ok, int ms);
    const CharStat* stat(char c) const;
    void reset() { st_.clear(); n = 2; }
    std::string save() const;                    // "K:11101:500,620,..;M:..." for the settings file
    void load(const std::string& s);
private:
    struct Entry { char c; CharStat s; };
    std::vector<Entry> st_;
    CharStat& at(char c);
};

// ---- material
std::string groups(const std::string& set, int count, int len, std::mt19937& rng);
std::vector<std::string> words(int list, bool shuffle, std::mt19937& rng);   // 0 common English, 1 ham abbreviations
std::string callsign(std::mt19937& rng);
std::string qso(int style, std::mt19937& rng);  // 0 ragchew, 1 POTA, 2 contest

struct CmpItem { std::string sent, copy; bool ok; };
struct Cmp { int ok = 0, total = 0; std::vector<CmpItem> items; };
Cmp compare(const std::string& sent, const std::string& copy);     // word by word

// ---- what is sent with a key, decoded by timing
class KeyDecoder {
public:
    void setWpm(int wpm) { dot_ = 1200 / (wpm < 5 ? 5 : wpm); }
    void down(int64_t now);                      // straight key
    void up(int64_t now);
    void element(char e, int64_t now);           // the keyer sends '.' or '-' (iambic)
    void idle(int64_t now) { lastUp_ = now; }    // the keyer has stopped sending
    void tick(int64_t now);                      // gaps end characters and words
    const std::string& text() const { return out_; }
    void clear() { out_.clear(); code_.clear(); }
    int wpm() const;                             // what the operator sends at, from the last 20 elements; 0 if none
private:
    int dot_ = 60;
    bool isDown_ = false, keyer_ = false;
    int64_t t0_ = 0, lastUp_ = 0;
    std::string code_, out_;
    std::vector<int> dots_;
    void flush();
};

// Iambic mode A: while a paddle is held its element repeats; both held: they alternate.
class Iambic {
public:
    void setWpm(int wpm) { dot_ = 1200 / (wpm < 5 ? 5 : wpm); }
    void paddle(bool dah, bool down) { (dah ? dah_ : dit_) = down; }   // then tick() at once
    // Advances the keyer. Returns true while the tone is on. `sent` gets '.' or '-' when an element starts.
    bool tick(int64_t now, char* sent = nullptr);
    bool busy() const { return state_ != 0; }
private:
    int dot_ = 60, state_ = 0;                   // 0 idle, 1 element (tone), 2 the gap after it
    int64_t until_ = 0;
    char last_ = 0;
    bool dit_ = false, dah_ = false;
};

}  // namespace cwt
