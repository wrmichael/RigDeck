// Radio control. Three protocols share one Radio object so the rest of the firmware does not care
// which radio is plugged in:
//   RP_CIV    Icom CI-V (IC-7100, IC-705): binary frames
//   RP_YAESU  Yaesu "new CAT" as spoken by the FTX-1: ASCII commands ending in ';'
//   RP_QMX    QRP Labs QMX / QMX+: Kenwood TS-480 style ASCII commands ending in ';'
//   RP_NONE   no CAT at all (a SignaLink or other plain USB sound card): the frequency is what the
//             band buttons set, and PTT is the sound card's VOX or a serial port's RTS / DTR line
//   RP_KENWOOD Kenwood / Elecraft text CAT (TS-2000, TS-480, TS-590, K2, K3): like the QMX's, with
//             TX; / RX; for PTT and Kenwood's mode numbers
//   Yaesu radios other than the FTX-1 (FTDX10, FT-991A, FT-710, FTDX101, FT-891) speak RP_YAESU too.
// Whatever the radio, the public state uses Icom's numbering (mode codes, command-14 level and
// command-16 function sub-codes); the text protocols are translated in cat.cpp.
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <deque>
#include <functional>
#include <mutex>
#include <atomic>
#include <string>

struct CivFrame {
    uint8_t to = 0, from = 0, cmd = 0;
    std::vector<uint8_t> data;           // everything between the command byte and 0xFD
};

std::vector<uint8_t> civBuild(uint8_t to, uint8_t from, uint8_t cmd, const std::vector<uint8_t>& data = {});
void civFreqToBcd(uint64_t hz, uint8_t out[5]);
uint64_t civBcdToFreq(const uint8_t* b, size_t n);
int civBcdToInt(const uint8_t* b, size_t n);
// Icom "my position" (command 23 00, IC-705 / IC-9700 / IC-905 with GPS): the 27 data bytes after the sub-command.
// Latitude DD MM mm m0 0H (H 1 = north), longitude 0D DD MM mm m0 0H (H 1 = east), all BCD; then altitude,
// course, speed and UTC date/time. Returns false when the radio has no fix (all 0xFF) or the bytes are not valid.
bool civParseGpsPos(const uint8_t* p, size_t n, double& lat, double& lon);
const char* civModelName(uint8_t civAddr);            // radio model from its factory CI-V address          // big-endian BCD as used by level/meter values

class CivParser {
public:
    bool feed(uint8_t byte, CivFrame& out);            // true when a complete frame was assembled
private:
    std::vector<uint8_t> buf_;
    int pre_ = 0;
    bool in_ = false;
};

enum RadioProto { RP_CIV = 0, RP_YAESU = 1, RP_QMX = 2, RP_NONE = 3, RP_KENWOOD = 4 };
enum PttMethod { PTT_CAT = 0, PTT_RTS = 1, PTT_DTR = 2, PTT_VOX = 3 };

int civWidthHz(int idx, int mode);                   // Icom filter width index <-> Hz (see civ.cpp)
int civWidthIdx(int hz, int mode);

class Radio {
public:
    std::atomic<int> proto{RP_CIV};
    std::atomic<uint32_t> usbPort{0};   // VID << 16 | PID of the USB serial chip the CAT port is on (0: not known)
    void setProto(int p);                              // also forgets everything learned from the previous radio
    const char* modelName() const;
    bool isX6200() const { return addr == 0xA4 && usbPort.load() == 0x1A8655D2u; }   // see modelName
    std::string firmware() { std::lock_guard<std::mutex> lk(mtx_); return fw_; }
    bool isText() const { int p = proto.load(); return p != RP_CIV && p != RP_NONE; }
    bool kenwoodish() const { int p = proto.load(); return p == RP_QMX || p == RP_KENWOOD; }
    // PTT by a serial port's RTS or DTR line (Digirig and similar interfaces) or by the sound card's
    // VOX instead of a CAT command. pttLine is set by the USB code: it drives the line.
    std::atomic<int> pttMethod{PTT_CAT};
    std::function<void(bool)> pttLine;
    std::function<void(bool)> pttTrace;                // diagnostics: told at every PTT change (before it is sent)

    // The radio's own CW keyer sends text (the radio must be in CW mode). Used by the logger macros.
    void sendCw(const std::string& text);
    // CW trainer through the radio's sidetone: break-in off so the keyer only makes sidetone (Icom, Yaesu).
    bool canPracticeCw() const { int p = proto.load(); return p == RP_CIV || p == RP_YAESU; }
    void setBreakIn(int v);                          // 0 off, 1 semi (2 full on Icoms); asks the radio to report it back
    int breakIn() const { return func[0x47].load(); }   // -1 not known yet
    void sendCwPractice(const std::string& text);    // like sendCw, but never turns break-in on
    void stopCw();
    void setKeySpeed(int wpm);
    std::atomic<int> keySpeed{-1};                     // wpm as last reported, -1 = unknown
    static size_t cwMax(int proto);                    // longest text one sendCw() can carry

    static constexpr uint8_t CTRL = 0xE0;              // our (controller) address
    std::function<bool(const uint8_t*, size_t)> write; // transport; returns false when the port is down
    uint8_t addr = 0x88;

    void onRx(const uint8_t* d, size_t n);             // may be called from the USB thread
    void poll();                                       // call every ~20 ms from the control thread
    void setFreq(uint64_t hz);
    void setUsbData();                                 // USB + DATA mode (USB-D), filter 1
    void ptt(bool on);                                 // sent ahead of anything queued
    void setRfPower(int percent);
    // FM repeater (the repeater screen): receive frequency, FM, shift '+' / '-' (offHz) or none, CTCSS tone (tenths of Hz)
    // as encode only (toneMode 1) or tone squelch (2), off (0). Returns what this radio could not be told ("" = all of it).
    // Icom CI-V: 0F 10/11/12 duplex, 0D offset (100 Hz units, 3 BCD bytes, least significant first), 1B 00 / 1B 01
    // tone (3 BCD bytes, most significant first), 16 42 / 16 43 tone / tone squelch on (Hamlib icom.c, IC-705 / IC-9700).
    // Yaesu: OS0 shift, CN00nnn tone number (50 tones from 67.0 Hz), CT0 n (2 encode, 1 encode + decode) (Hamlib
    // newcat.c, ftx1_ctcss.c); the offset stays the radio's own (its menu), as the menu numbers differ per model.
    std::string setRepeater(uint64_t rxHz, char dup, uint64_t offHz, int toneMode, int toneDhz);
    void requestId();

    // Front-panel style control (the "radio" screen). Values are read back by polling while
    // extPoll is set; an entry stays -1 until the radio has reported it (or if it rejects it).
    void setMode(uint8_t mode, uint8_t filter);        // 00 LSB 01 USB 02 AM 03 CW 04 RTTY 05 FM 17 DV; filter 1..3
    void setData(bool on);
    void setLevel(uint8_t sub, int percent);           // command 14: 01 AF 02 RF 03 SQL 06 NR 0A power 0B mic
    void setFunc(uint8_t sub, uint8_t value);          // command 16: 02 preamp 12 AGC 22 NB 40 NR 41 auto notch 44 comp 46 VOX
    void setAtt(uint8_t bcdDb);                        // command 11: 00 off, 12 or 20 = dB
    bool startTuner();                                 // Yaesu: AC002 (the radio's tuner or ATAS tunes); false = not supported
    void vfo(uint8_t sub);                             // command 07: 00 A, 01 B, B0 exchange
    // Filter width and CW pitch in Hz, RIT offset in Hz and on/off: set, then read back; also read while extPoll is set.
    // CI-V radios (command 1A 03, 14 09, 21 00 / 21 01); others report ng.
    void setWidth(int hz);
    void setPitch(int hz);                             // 300..900 Hz
    void setRit(int hz);                               // -9999..9999 Hz
    void setRitOn(bool on);
    std::atomic<int> widthHz{-1}, pitchHz{-1}, ritHz{0}, ritOn{-1};
    std::atomic<bool> extPoll{false};
    std::atomic<int> filter{-1}, att{-1};
    std::atomic<int> level[16];                        // by command-14 sub-code (0..0F), percent
    std::atomic<int> func[0x50];                       // by command-16 sub-code
    Radio();

    bool connected() const;
    std::atomic<uint64_t> freq{0};
    std::atomic<int> mode{-1}, dataMode{-1}, smeter{0}, po{0}, swr{0}, alc{0};
    std::atomic<uint32_t> alcSeq{0};                   // +1 for every ALC reading received
    // Front-panel meters besides S / Po / SWR / ALC, raw on the radio's own 0..241 scale: speech compression, supply
    // voltage and drain current (CI-V 15 14 / 15 15 / 15 16; the text protocols do not read them).
    std::atomic<int> comp{0}, vd{0}, idd{0};
    enum { MT_S = 1, MT_PO = 2, MT_SWR = 4, MT_ALC = 8, MT_COMP = 16, MT_VD = 32, MT_ID = 64 };
    // Meters answered since the radio connected, and meters asked for long enough (about 5 s transmitting, 8 s
    // receiving, while the radio answered other polls) that no answer means the radio does not have them.
    std::atomic<uint32_t> meterSeen{0}, meterTried{0};
    // The meters to show (Radio page): what this protocol reads, less those tried without an answer.
    uint32_t metersShown() const {
        int p = proto.load();
        uint32_t can = p == RP_CIV ? 127u : p == RP_YAESU ? (uint32_t)(MT_S | MT_PO | MT_SWR | MT_ALC) : p == RP_QMX ? (uint32_t)(MT_S | MT_PO | MT_SWR) : 0u;
        return can & ~(meterTried.load() & ~meterSeen.load());
    }
    std::atomic<bool> pttState{false};                 // what the radio last reported
    // While RigDeck transmits: how often the radio's own TX state was read back as transmitting / receiving
    // (CI-V 1C 00, Yaesu / Kenwood TX, IF, QMX TQ). Shows a radio that stays in receive (wrong PTT method).
    std::atomic<int> txSaidOn{0}, txSaidOff{0};
    // The radio's own transmit report (CI-V 1C 00, TX; / TQ; / IF;) is believed (mic PTT, its CW keyer: TX meters)
    // unless it says "transmitting" for over 60 s while RigDeck is not keying it: then it is not used until the
    // radio reconnects (a Xiegu answering as an IC-7100 always said on, 2026-12-26, and the receive poll stopped).
    std::atomic<bool> pttUntrusted{false};
    void radioSaysTx(bool on);
    void txReport(bool on) { if (pttWanted.load()) (on ? txSaidOn : txSaidOff)++; }
    std::atomic<bool> pttWanted{false};
    std::atomic<bool> pwrPoll{false};                  // read the power setting while receiving (TX power per band and mode)
    // FTX-1 SUB side (APRS on the second receiver): its frequency and mode are read while subWanted is set. With
    // txSub set, ptt(true) makes SUB the transmit side (FT1) instead of MAIN (FT0); the next ptt(false) puts it back.
    // FTX-1: ID 800 as read from the manual, or the FTX-1's own four-digit PC answer (head digit: 1 field head,
    // 2 SPA-1). 2026-12-12: the mobile FTX-1 never got FT0 before TX1 although the log named it FTX-1, so the ID it
    // answers is not 800 (or it is not answered); the PC answer identifies it either way.
    bool isFtx1() const { return proto.load() == RP_YAESU && (textId_ == 800 || pcHead_ > 0); }
    int textId() const { return textId_; }
    int pcHead() const { return pcHead_; }
    std::atomic<bool> subWanted{false}, txSub{false};
    std::atomic<uint64_t> subFreq{0};
    std::atomic<int> subMode{-1}, subData{-1};
    std::atomic<int64_t> lastRxMono{-100000};
    std::atomic<int> ng{0};                            // count of FA (rejected) replies
    // Position from the radio's own GPS (Icom command 23 00), asked every 30 s. Stops asking after three
    // requests without an answer (radios without GPS or without the command).
    bool gpsPos(double& lat, double& lon, int64_t& mono) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!gpsMono_) return false;
        lat = gpsLat_; lon = gpsLon_; mono = gpsMono_;
        return true;
    }
    std::atomic<int> gpsState{0};                      // 0 not known yet, 1 answers (fix or not), -1 no GPS command
    // The radio's own clock (Yaesu FTX-1 with "GPS TIME SET AUTO" keeps it on GPS time; its CAT manual: DT gives the
    // LOCAL date and time, the menu item 05-01-01 TIME ZONE the offset). While clockWanted, every 10 minutes:
    // EX050101 (time zone) and DT0 (date), then DT1 every 50 ms until the seconds change; the answer that shows the
    // new second marks its start. radioClock() hands each reading over once.
    std::atomic<bool> clockWanted{false};
    std::atomic<int> clockState{0};                    // 0 not known yet, 1 answers DT, -1 no answer to DT, -2 no time zone
    // FTX-1 position (menu 05-01-08 MY POSITION GPS / MANUAL, 05-01-09 LATITUDE, 05-01-10 LONGITUDE), read once a
    // minute. Used as the radio's GPS position (gpsPos) when MY POSITION is GPS and the value format is understood;
    // the raw answers are kept for the GPS status and the log, since the manual does not give the exact format.
    std::string yaesuPosRaw() { std::lock_guard<std::mutex> lk(mtx_); return posRaw_; }
    // For the log: why a clock reading was not used ("the seconds did not change ...", with the DT1 answer), and the
    // FTX-1 menu items the radio refused to read (answered "?"), e.g. "EX050108 EX050109".
    std::string yaesuClockNote() { std::lock_guard<std::mutex> lk(mtx_); return clkNote_; }
    std::string yaesuMenuDump() { std::lock_guard<std::mutex> lk(mtx_); return menuDump_; }
    std::string yaesuMenuRefused() { std::lock_guard<std::mutex> lk(mtx_); return exRefused_; }
    int yaesuTzMin() { std::lock_guard<std::mutex> lk(mtx_); return clkTzOk_ ? clkTzMin_ : 9999; }
    bool radioClock(int64_t& utc, int64_t& mono) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!clkNew_) return false;
        clkNew_ = false; utc = clkUtc_; mono = clkMono_;
        return true;
    }

private:
    void send(uint8_t cmd, const std::vector<uint8_t>& data, bool front = false);
    void handle(const CivFrame& f);
    // text CAT (cat.cpp)
    void sendText(const std::string& s, bool front = false);
    void textRx(char c);
    void textAnswer(const std::string& a);
    void textPoll();
    void tSetFreq(uint64_t hz);
    void tSetUsbData();
    void tSetRfPower(int percent);
    void tSetMode(uint8_t mode);
    void tSetData(bool on);
    void tSetLevel(uint8_t sub, int percent);
    void tSetFunc(uint8_t sub, uint8_t value);
    void tSetAtt(bool on);
    void tVfo(uint8_t sub);
    void tSendCw(const std::string& text);
    std::string line_;
    int pcHead_ = 0;                                   // Yaesu FTX-1: 1 = field head (10 W), 2 = SPA-1 (100 W)
    int yMode_ = 0;                                    // last raw mode character from a text radio
    bool subKeyed_ = false;                            // SUB made the transmit side by ptt(true): FT0 after it
    int textId_ = 0;                                   // the radio's answer to ID; (model number)
    int ecModel_ = -1;                                 // Elecraft (ID 017) from OM;: 0 K3, 1 KX3, 2 KX2, 3 other; -1 K2 / not asked
    bool omAsked_ = false, vnAsked_ = false;
    std::string fw_;                                  // firmware version the radio reports (QMX: VN;)
    int ecMaxW() const { return ecModel_ == 2 ? 10 : ecModel_ == 1 ? 15 : 100; }
    std::mutex mtx_;
    CivParser parser_;
    std::deque<std::vector<uint8_t>> q_;
    int64_t lastSend_ = 0, lastPoll_ = 0;
    int64_t radioOnSince_ = 0;                         // radioSaysTx: since when it says on, unkeyed
    int pollStep_ = 0, extStep_ = 0, txPolls_ = 0, rxPolls_ = 0;
    void meterPollCount(int64_t now);                 // counts polls toward meterTried
    int64_t gpsAskMono_ = 0, gpsMono_ = 0;
    int gpsUnanswered_ = 0;
    int64_t clkNext_ = 0, clkUntil_ = 0, clkUtc_ = 0, clkMono_ = 0, clkDays_ = -1;
    bool clkMinute_ = false;                           // DT1 shows whole minutes (FTX-1): minutePoll
    int64_t clkCoarseUntil_ = 0, clkCoarseNext_ = 0, clkFineFrom_ = 0, clkEdgeMono_ = 0;
    int clkSec_ = -1, clkTzMin_ = 0, clkTries_ = 0, clkTzFails_ = 0;
    bool clkNew_ = false, clkTzOk_ = false;
    int64_t posNext_ = 0;
    static const char* const kPosItems[3][3];
    int posSet_ = 0;                                   // which of kPosItems the radio answers (cat.cpp)
    int myPosMode_ = -1;                               // FTX-1 MY POSITION: 0 GPS, 1 MANUAL
    std::string latRaw_, lonRaw_, posRaw_;
    std::string clkNote_, exRefused_, lastOut_, clkDt0Raw_, clkDt1Raw_;        // lastOut_: the last text command sent (what a "?" answers)
    int clkStuck_ = 0;
    std::string menuDump_;                             // FTX-1 05-01-01..07 answers, "01=-010 02=..."
    int menuAsked_ = 0;
    int64_t menuNext_ = 0;
    void exAnswer(const std::string& a);
    void clockPoll(int64_t now);
    void minutePoll(int64_t now);                        // mtx_ is held
    void clockAnswer(const std::string& a);
    double gpsLat_ = 0, gpsLon_ = 0;
};
