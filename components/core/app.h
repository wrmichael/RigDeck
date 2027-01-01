// The application core: ties radio control, audio, the FT8/FT4/PSK31 modems, the QSO sequencer,
// logging and the web API together. Everything here is portable C++; the ESP-IDF glue lives in main/.
#pragma once
#include <string>
#include <functional>
#include <map>
#include <deque>
#include <set>
#include <vector>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include "settings.h"
#include "civ.h"
#include "dsp.h"
#include "ftx.h"
#include "qso.h"
#include "psk31.h"
#include "jtty.h"
#include "adif.h"
#include "nmea.h"
#include "clock.h"
#include "cwx.h"
#include "cwdec.h"
#include "aprs.h"
#include "ax25.h"
#include "bbs.h"
#include "worked.h"
#include "dxhours.h"
#include "repeater.h"

// DM_CW = "FT-CW": FT8-style contacts in Morse (cwx.h). DM_FT2: FT4 at twice the speed, 3.75 s slots (ftx.h).
// DM_JTTY: WSJT-X 3.2's keyboard mode (jtty.h), typed like PSK31.
enum DigiMode { DM_FT8 = 0, DM_FT4 = 1, DM_PSK31 = 2, DM_CW = 3, DM_APRS = 4, DM_FT2 = 5, DM_JTTY = 6 };

uint64_t parseDialFreq(const std::string& text);

class App {
public:
    App();
    // Loads settings and the log. Settings live in dataDir; the log files in logDir (the microSD
    // card when one is in) or, if that is empty, in dataDir as well.
    void begin(const std::string& dataDir, const std::string& logDir = "");

    Settings cfg;
    Radio radio;
    Sequencer seq;

    // --- audio thread -------------------------------------------------------------------------
    void rxAudio48k(const int16_t* mono, size_t n);
    // The radio's right channel (FTX-1: its SUB receiver), with Settings, APRS, "APRS on the second receiver": APRS
    // heard there while FT8 / FT4 / FT-CW run on the left (MAIN).
    void rxAudioRight48k(const int16_t* s, size_t n);
    bool txActive() const { return txOn_.load(); }
    float txLevelNow() const;
    float alcLearned(const std::string& key) const { auto it = alcLevel_.find(key); return it == alcLevel_.end() ? 0 : it->second.level; }                       // TX audio level in use, % (automatic when cfg.autoAlc)
    void txAudio48k(int16_t* mono, size_t n);
    // Phone microphone (Talk on the web page's SSB / CW tab; browsers allow the microphone only on the https page):
    // 8 kHz 16-bit samples from a web request. The first block keys the radio, which then sends this audio until
    // micStop(), or 0.6 s without new audio, or 3 minutes. Returns "" when taken, or why not.
    std::string micData(const int16_t* pcm, size_t n);
    void micStop() { micReq_ = false; }
    bool micOn() const { return txOn_.load() && gen_ == GEN_VOICE; }

    // --- worker threads (each call blocks forever) --------------------------------------------
    void decodeLoop();
    void netLoop();
    bool decodeOnce();                              // host tests: run one queued decode, if any
    bool netOnce();                                 // host tests: send one queued log record, if any

    // --- control thread, every 10-20 ms -------------------------------------------------------
    void tick();

    // --- web API ------------------------------------------------------------------------------
    std::string stateJson(uint32_t sinceDecode, uint32_t sincePsk, bool withCfg, uint32_t sinceCwDec = 0, uint32_t sinceJtty = 0);
    // Small status for the all-stations page (/api/health, open to other pages): version, name, the four status
    // lights, TX, watchdog, and "ok" when all is well; "why" names what is not.
    std::string healthJson();
    void activity();
    bool txOnNow() const { return txOn_; }             // for the internal-RAM low-point tracer
    bool decodingNow() const { return decoding_; }                       // operator touched the screen: restarts the TX watchdog
    int wdLeftSec() const;                 // caller holds the lock; -1 = watchdog not counting
    std::string spectrumJson();
    // Listening on the web page: received audio, 12 kHz 8-bit mu-law, kept while someone reads it.
    // Copies what came after byte position `from` (or the last 0.3 s) into out; returns the end position.
    uint32_t audioRead(uint32_t from, std::vector<uint8_t>& out, size_t maxBytes);
    // The last minute of receive audio, always kept (12 kHz, 16-bit, 1.4 MB in PSRAM): Save writes it to the card's
    // log folder as rxaudio_YYYYMMDD_HHMMSS.wav (the decoders' own input: what APRS / FT8 were given). The source is
    // the receiver APRS listens on (SUB while APRS runs there). Returns the file name, or "" with err set. Not on
    // the audio task (it writes the card). Keeps the newest kRecFiles recordings.
    std::string audioSave(std::string& err);
    static const int kRecSec = 60, kRecFiles = 20;
    std::string command(const std::string& c, const std::map<std::string, std::string>& args);
    int64_t macroMs(const std::string& text) const;            // how long the radio's keyer takes to send a CW text
    std::string expandMacro(const std::string& macro, const std::string& call, const std::string& rst, const std::string& name = "") const;
    // Log files are per station callsign ("AC9HP_log.adi"): changing the callsign switches logs.
    std::string logPath() const { return stationFile("log.adi"); }          // current log: cleared by "clearlog"
    std::string archivePath() const { return stationFile("archive.adi"); }  // every QSO ever logged
    std::string trashPath() const { return stationFile("deleted.adi"); }    // deleted contacts (Restore)
    std::string logFile(bool archive);                 // the same, safe from any thread (web download)
    std::string unsentFile(int* n);                    // the current log's contacts not sent to the logger yet, as an
                                                       // ADIF file on the card (email); n = how many; "" if it failed
    std::string station();                             // file-name form of the station callsign

    // --- on-device display --------------------------------------------------------------------
    // Reading state does not count as "an operator is present"; command() does (TX watchdog).
    struct ParkCand { std::string ref, name, loc; double km = 0; bool on = false; };   // a park near us (CQ POTA / WWFF)
    struct UiState {
        std::string rigName;                         // "RigDeck name" (Settings), shown on the screen
        std::string updVer, updCh;                   // a newer release to offer ("" none, or closed for this one)
        std::string otaUpd;                          // firmware update progress / result ("" none yet)
        int64_t utc = 0;
        bool clkOk = false, ser = false, aud = false, civ = false, ptt = false;
        bool txEn = false, txOn = false, tune = false, wd = false, rf = false;   // rf: TX off after USB drops while transmitting
        bool askCq = false, askLog = false;                    // power-up questions: plain CQ again? new log?
        int parkAsk = -1;                                      // which park? -1 none, else 0 POTA / 1 WWFF: pick from parkList
        std::vector<ParkCand> parkList;                        // the closest parks, those within reach ticked
        uint32_t parkSeq = 0;                                  // +1 at each new question
        bool parkExact = true;                                 // position from GPS; else parkWhere says from where
        std::string parkWhere;
        std::string askTag, askRef;
        int rptN = 0, rptOf = 0;                                 // a CW macro repeating: sent so far / in all
        int mode = 0, op = 0, rmode = -1, data = -1, wpm = -1, smeter = 0, po = 0, swr = 0, alc = 0, comp = 0, vd = 0, idd = 0;
        uint32_t meters = 0;                         // Radio::metersShown(): the Radio page's meters
        int alcFull = 120;                           // the ALC reading shown as 100 %: 120 CI-V (top of the ALC zone), 255 Yaesu (whole scale)
        int slotLen = 15000, slotT = 0, txMsg = 0, txPar = 0, txFreq = 1500, tries = 0;
        int rptSent = -99, rptRcvd = -99, lvlDb = -99, decodeMs = 0, logN = 0, logAll = 0, netOk = 0, netFail = 0, unsent = 0;
        uint64_t freq = 0;
        uint32_t decId = 0;
        std::string clkSrc, band, txText, nextText, dx, grid, status, net, call, myGrid, model;
        std::string staState, staIp, staReason, staSsid, wchipVer, radioFw;
        int staIdx = 0, staCount = 0;     // the network being tried / joined: number staIdx of staCount
        // log storage: where the log is, free space on each store, rough contacts left
        bool logSd = false, sdIn = false;
        uint64_t intTotal = 0, intUsed = 0, sdTotal = 0, sdUsed = 0;
        long left = -1;
        std::string station, sdInfo;
        int bright = 100, contrast = 100;
        bool waitNext = false;                         // POTA mode: a QSO ended, Next QSO starts the next
        int staRssi = 0, txLvl = 0;
        std::string cwDecText;                         // CW decoder: last decoded text, speed, pitch, key lamp
        int cwDecWpm = 0, cwDecFreq = 0;
        bool cwDecKey = false;
        bool dxOn = false, dxAct = false;              // DX hours: on in Settings; a window is open now (and cty.dat loaded)
        int64_t dxUntil = 0, dxNext = 0;               // UTC ms: end of the open window / start of the next one (0 none)
        std::string dxMsg;                             // why DX hours cannot work now ("" = it can)
    };
    // newEnt: DX hours is on and the sender is from a DXCC entity not worked on this band and mode.
    struct UiDecode { uint32_t id; int64_t slotMs; int snr; float dt; int freq; std::string text; bool cq, toMe, newEnt; };
    void uiState(UiState& s);
    void uiDecodes(uint32_t since, std::vector<UiDecode>& out);
    void uiSpectrum(uint8_t out[Spectrum::BINS], uint32_t& seq) { spec_.snapshot(out, seq); }

    struct UiLogEntry { std::string when, call, grid, band, mode, sent, rcvd, date, time, freq, name, comment; int idx = -1; };
    void uiLogTail(size_t max, std::vector<UiLogEntry>& out);
    // Contacts map: of the newest max contacts in the log, those with a grid square (GRIDSQUARE), newest first, at
    // the centre of their square. scanned = how many contacts were looked at.
    struct MapContact { std::string call, grid, band, mode, when; double lat = 0, lon = 0; };
    void logMapContacts(size_t max, std::vector<MapContact>& out, int& scanned);
    // newest entry of "recently deleted" (idx -1 if none) and how many there are
    void uiTrashNewest(UiLogEntry& e, int& count);
    bool uiWorked(const std::string& call);                        // worked before on the band and mode in use

    // --- Shared worked-before list (worked.h; settings wlRole, wlMaster, wlWithinN/U, wlCalls) ---------------------
    // Master side (web handlers): the lines after seq ("OK <epoch> <lastSeq>" first; another epoch: from the start),
    // new contacts / an import ("OK <new> <total>"), and claims (a unit's current contact; answer: the others' claims).
    std::string wlSince(const std::string& call, uint32_t epoch, uint32_t seq, int max);
    std::string wlAdd(const std::string& call, const std::string& lines);
    std::string wlClaim(const std::string& unit, const std::string& key);
    // Copy side (the sync task in main/): what to send and ask for, and the answers.
    struct WlSync { std::string master, call, queued, claim; uint32_t epoch = 0, seq = 0; };
    bool wlSyncPlan(WlSync& s);                        // false: not a copy, or no master address / list
    struct WlResult { bool ok = false; std::string err; bool queuedSent = false; std::string since, claims; };
    bool wlSyncDone(const WlSync& s, const WlResult& r);   // true: more lines to fetch now
    std::string wlPath();                              // the list file of the station call in use ("" none)
    std::string wlCall();

    // --- DX hours (dxhours.h; settings dxOn, dxWin, dxGrey, dxGreyMin) --------------------------------------------
    // Every few seconds from a board task (main/ctydat.cpp; host tests call it directly): reads RigDeck/cty.dat when it
    // is new or changed, builds the index of entities worked per band and mode from the own log and the shared list
    // (without holding the lock: the files can be big), and works out whether a window is open now.
    void dxWork();
    bool dxWanted() { std::lock_guard<std::mutex> lk(mtx_); return cfg.dxOn != 0; }
    std::string cqTagNow() { std::lock_guard<std::mutex> lk(mtx_); return cfg.cqTag; }   // from other tasks
    std::string mySigInfoNow() { std::lock_guard<std::mutex> lk(mtx_); return cfg.mySigInfo; }
    std::string qrzLoginNow() { std::lock_guard<std::mutex> lk(mtx_); return cfg.qrzUser + '\n' + cfg.qrzPass; }   // user, password
    std::string logDirPath() const { return logDir_; }
    bool myPos(double& lat, double& lon, std::string& src) const { return aprsMyPos(lat, lon, src); }   // parks near here
    std::string ctyPath() const { return logOnSd_ ? logDir_ + "/cty.dat" : ""; }   // "" without a microSD card

    // --- GPS time ------------------------------------------------------------------------------
    // Bytes from the radio's second USB serial port (NMEA passed through from a GPS on DATA1).
    void gpsRx(const uint8_t* data, size_t n);
    std::atomic<int64_t> gpsLastMono{-1000000};      // when the clock was last set from GPS
    // A GPS module on the board's header: NMEA bytes, and the PPS edge (low 32 bits of monoMs, written
    // from an interrupt, so 32-bit to stay lock-free on the ESP32).
    void gpsModuleRx(const uint8_t* data, size_t n);
    std::atomic<uint32_t> ppsMono32{0};
    std::atomic<uint32_t> ppsCount{0};
    // The header's GPS module on Auto (cfg.gpsModule 0), set by main/gps_module.cpp: 0 not looked for, 1 looking, 2 none, 3 found
    std::atomic<int> gpsModLook{0};
    bool gpsModUsed() const { return cfg.gpsModule == 1 || (cfg.gpsModule == 0 && gpsModLook.load() == 3); }
    // A USB GPS receiver (u-blox "G-Mouse" VK172 / VK-162 and similar CDC-ACM receivers) on the USB port.
    void usbGpsRx(const uint8_t* data, size_t n);

    // --- platform status / requests -----------------------------------------------------------
    std::atomic<bool> usbSerial{false}, usbAudio{false};
    std::atomic<bool> rebootReq{false};
    std::atomic<bool> ntpSynced{false};
    std::string fwVersion = "dev";                  // set by the platform (version.txt on the ESP32)
    std::string siteDir;                            // this board's folder on the RigDeck site ("" 7B, "nano/")
    // Beta builds carry "-beta" in their version (version.txt); Stable builds a plain number.
    std::atomic<bool> k0dogReady{false};
    // KISS TNC over TCP (kiss_net.cpp): frames from PC programs, frames heard for them, clients connected.
    void kissFromHost(const std::vector<uint8_t>& frame);
    void kissTake(std::vector<std::vector<uint8_t>>& out);
    // the BBS over telnet (bbs_telnet.cpp's task): sessions by id; text as plain lines
    int bbsNetOpen();                                            // 0: BBS off, no logins set, or full
    void bbsNetIn(int id, const std::string& text);
    std::string bbsNetTake(int id, bool& closed, bool& hideInput);
    void bbsNetDrop(int id);
    bool bbsLoginOk(const std::string& call, const std::string& pw) const;
    std::atomic<int> kissClients{0};          // the K0DOG game is on the microSD card (k0dog.cpp)
    bool freshSettings = false;                    // no settings file at start-up: a new unit
    bool saveSettings() { std::lock_guard<std::mutex> lk(mtx_); return cfg.save(dir_ + "/settings.txt"); }
    // The radio's CAT port as last found (Settings::catFound), read and kept under the lock (usb_radio.cpp).
    std::string catFound() { std::lock_guard<std::mutex> lk(mtx_); return cfg.catFound; }
    void setCatFound(const std::string& v) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (cfg.catFound == v) return;
        cfg.catFound = v;
        cfg.save(dir_ + "/settings.txt");
    }
    bool betaBuild() const { return fwVersion.find("beta") != std::string::npos || fwVersion == "dev"; }
    bool betaNoticeOn() const { return cfg.betaNotice < 0 ? betaBuild() : cfg.betaNotice != 0; }
    // Releases on the RigDeck site, as the board last saw them (updcheck.cpp); "" = not known.
    void setReleases(const std::string& stable, const std::string& beta);
    bool consoleLogOn() const { return cfg.consoleLog < 0 ? betaBuild() : cfg.consoleLog != 0; }
    std::string otaUpd_;
    void (*logFn)(const char* line) = nullptr;      // platform log (serial monitor on the ESP32)
    // The saved passwords (hotspot, home network, e-mail), given at start-up and after each settings change: the
    // platform blanks them out of the console log.
    void (*secretsFn)(const std::vector<std::string>& secrets) = nullptr;
    void logLine(const std::string& s);
    // APRS for the touch screen: stations (newest first), messages, own position and channel state.
    struct TrackPt { int64_t utc = 0; double lat = 0, lon = 0; };   // map tracking: one place a station was
    using TrackVec = std::vector<TrackPt, PsAlloc<TrackPt>>;
    struct AprsStaView { PStr call, comment, path;      // PSRAM: up to 300 stations, copied for the touch screen
                         double lat = 0, lon = 0, km = -1; bool pos = false; char table = '/', sym = ' '; int64_t utc = 0; int heard = 0, brg = 0;
                         TrackVec trail;                        // earlier positions, oldest first (map tracking 2, tracked)
                         bool tracked = false; };               // "Track call"
    // One of our own position beacons: where it was sent from, and the digipeater that repeated it back to us
    // ("" = not heard repeated). For the map's trail: where a digipeater picked us up and where none did.
    struct AprsTrailPt { int64_t utc = 0; double lat = 0, lon = 0; char why = 'T'; char digi[10] = {0}; };
    struct AprsMsgView { int64_t utc = 0; std::string from, to, text; bool out = false, acked = false; int tries = 0; uint32_t n = 0; };
    // The mailbox as text for an email: box "in", "out" or "" (both), oldest first. Empty: nothing in it.
    std::string aprsMailText(const std::string& box);
    // FM repeaters (1.1.90-beta): a CHIRP CSV file (web page upload, or RigDeck/repeaters_import.csv on the card at
    // start) added to the list, or replacing it. Returns the command reply (JSON).
    std::string rptImport(const std::string& csv, bool replace);
    std::string rptExport();                                      // the list as a CHIRP CSV file
    struct RptRow { Repeater r; RptView v; };
    // The touch screen's list: as rptView orders it, with a line about the radio and where distances are from.
    std::vector<RptRow> rptRows(bool showHidden, std::string& head, int& hidden);
    // The repeater the radio was last set to (false: none since the start), and what could not be set.
    bool rptCurrent(Repeater& r, std::string& note);
    std::vector<Repeater> rptHomes();                             // the home repeaters (up to four), in list order
    // --- Shared between the units of a worked-before group (the copy syncs with the master, worklist.cpp) ----------
    // Items: "dnw" (the do-not-work list) and "rpt" (the repeater list). Each has a change time (UTC ms); the newer
    // one wins; on a tie with different contents (two lists before the first sync) the two are merged.
    uint64_t sharedTime(const std::string& key);                  // 0: unknown item
    std::string sharedGet(const std::string& key, uint64_t& t);
    // An item from the other side with its change time; true when it was taken (newer, or merged: then t is the
    // new time and out has the merged contents to send back).
    bool sharedPut(const std::string& key, const std::string& text, uint64_t t, std::string* merged = nullptr);
    struct AprsView {
        std::string me, src; bool havePos = false; double lat = 0, lon = 0;
        bool dcd = false, txEn = false; int queued = 0, nextS = -1; uint32_t freq = 0, seq = 0;
        std::vector<AprsStaView, PsAlloc<AprsStaView>> st; std::vector<AprsMsgView> msgs;
        std::vector<AprsTrailPt, PsAlloc<AprsTrailPt>> trail;     // own beacons, oldest first (when aprsTrail is on)
        TrackVec track;                                             // this unit's GPS track (map tracking 1 or 2)
        int tracking = 0;                                           // cfg.aprsTrack
    };
    AprsView aprsView(bool withLists);
    // GPS status (touch screen: tap the clock; web page: Settings, GPS / Clock): every source RigDeck can take a
    // position or the time from, what each one reports, and which one the clock and APRS use now. Asking keeps
    // the radio's GPS port open for 30 s (gpsLive), so its details stay current while someone looks.
    struct GpsSrcView {
        std::string name;
        bool seen = false;             // has sent anything since start-up
        int64_t ageMs = -1;            // since its last data (-1: never)
        bool fix = false, hasPos = false;
        double lat = 0, lon = 0;
        std::string grid;
        int64_t utc = 0;               // the time it stated last
        NmeaInfo info;
        bool nmea = false;             // a full NMEA receiver (satellites etc.); else position or time only
        std::string note;
    };
    struct GpsView {
        std::vector<GpsSrcView> src;
        std::string clockSrc, posSrc, grid;
        bool clockOk = false, gridGps = false;
        int64_t clockAgeMs = 0;
        double lat = 0, lon = 0; bool havePos = false;
    };
    GpsView gpsView();
    std::string gpsJson();
    bool gpsLive() const { return clk::monoMs() < gpsLiveUntil_.load(); }
    bool gpsPosSince(int64_t mono) const { return gpsPosMono_ != 0 && gpsPosMono_ >= mono; }
    // A device on the USB port that does not start: shown on the screen and the web page until a radio connects.
    void usbProblem(const std::string& s) { std::lock_guard<std::mutex> lk(usbProbMtx_); usbProb_ = s; }
    std::string usbProblemText() { std::lock_guard<std::mutex> lk(usbProbMtx_); if (usbSerial) usbProb_.clear(); return usbProb_; }
    bool (*haveRam)(size_t bytes) = nullptr;         // platform check before the big decoder allocations
    std::atomic<bool> memFail{false};
    // Storage: the platform reports size and use of the internal store (sd=false) or the card.
    bool (*fsInfo)(bool sd, uint64_t& total, uint64_t& used) = nullptr;
    std::string sdInfo;                                // set before begin(): "", or what the card is / why it is not used
    int (*sdFormat)(std::string& msg) = nullptr;       // format the card (0 ok; msg = what it is now / why not)
    void setNetInfo(const std::string& s);
    // Home-network (station) link, reported by the platform and controlled from Settings.
    struct StaStatus { std::string state = "off", ssid, ip, reason; int rssi = 0, idx = 0, count = 0; };   // idx: 1.. of count
    void setStaStatus(const StaStatus& s);
    // Wi-Fi chip (co-processor): firmware version ("" = unknown) and the result of the last update
    void setWifiChip(const std::string& ver, const std::string& upd);
    void setWifiChipUpd(const std::string& upd);
    void setOtaStatus(const std::string& msg);         // RigDeck firmware update progress / result
    // Install latest Stable / Beta from the RigDeck site, downloaded by the board itself (touch screen; command
    // "otanet", ch=stable|beta). Set by the platform; false with err when it cannot start.
    bool (*otaNetFn)(bool beta, std::string& err) = nullptr;
    std::string otaInfo;                               // set before begin(): which flash slot is running
    void note(const std::string& msg);                 // status line message from platform code
    StaStatus staStatus();
    std::function<void(int net)> wifiControl;         // set by the platform: -1 leave; 0 (re)join from the first
                                                       // network; n > 0 join network n of staNets() first
    // CQ POTA / WWFF (Wayne, 2026-12-27): which park are we in? The platform looks up the parks closest to us
    // (prog: 0 POTA, 1 WWFF) and answers through parkFound, from its own task.
    std::function<void(int prog)> parkLookup;
    // Name lookup on QRZ.com (Settings, Logging: QRZ user / password): the platform queues the call and answers through
    // qrzAnswer from its own task. Never waited for: the "callname" command answers at once from the logs or what has
    // come back so far.
    std::function<void(const std::string& call)> qrzLookup;
    void qrzAnswer(const std::string& call, const std::string& name, bool answered);   // answered: QRZ replied (name "" = call unknown)
    // hits closest first; why: "" or why there is no list (no file, no position)
    // exact: the position is a GPS fix. Without one (a fixed position, the grid's centre) RigDeck never picks a
    // park by itself: it asks, saying where its position came from (where).
    void parkFound(int prog, const std::vector<ParkCand>& hits, const std::string& why, bool exact = true, const std::string& where = "");
    // Where we are, for parks: a GPS fix from the last 10 minutes first (2), else the fixed position or the grid's
    // centre (1: rough), else none (0).
    int parkPos(double& lat, double& lon, std::string& src) const;
    int mode() const { return mode_.load(); }

private:
    std::string seqDnw_, seqPrio_ = "\x01";       // what the sequencer's lists were built from
    std::string radioFw_;                           // the radio's firmware version as last reported
    std::mutex usbProbMtx_;
    std::string usbProb_;
    int trainBk_ = -1;                              // CW trainer: the radio's break-in before it was turned off
    int64_t slotLen() const { int m = mode_.load(); return m == DM_FT4 ? 7500 : m == DM_FT2 ? 3750 : 15000; }
    void ftxRx(const float* s, size_t n);
    void audioKeep(const float* s, size_t n);
    void recKeep(const float* s, size_t n, bool sub);
    std::mutex recMtx_;                             // the last minute of receive audio (audioSave)
    std::vector<int16_t> rec_;
    uint64_t recEnd_ = 0;
    bool recNoRam_ = false;
    void syncSeq();
    void setMode(int m);
    void startTx(int gen);
    void stopTx(const char* why);
    void logQso(const QsoRecord& q);
    void status(const std::string& s);

    std::string dir_;
    std::string relStable_, relBeta_;              // releases on the RigDeck site (setReleases)
    std::mutex mtx_;                                // sequencer, decode list, log list, status text
    std::atomic<int> mode_{DM_FT8};

    // receive
    Decimator4 dec_;
    Spectrum spec_;
    FtxMonitor mon_[2];
    CwMonitor cwMon_[2];
    int cwWpmInUse_ = 0;
    std::string rptText_;                                      // logger: a CW macro repeating (long press)
    int rptLeft_ = 0, rptDone_ = 0, rptN_ = 0;
    int64_t rptNext_ = 0;
    int64_t rptSent_ = 0, rptTxEnd_ = 0;                       // when the last one was sent / the radio stopped sending it
    bool rptTxSeen_ = false;                                   // the radio reported sending it
    uint64_t rptFreq_ = 0;                                     // the dial when the repeat started
    void rptMark(int64_t mono) { rptSent_ = mono; rptTxEnd_ = 0; rptTxSeen_ = false; }
    void stopRepeat(const char* why);
    bool jobCw_ = false;
    std::atomic<bool> reinit_{true};
    int64_t curSlot_ = -1;
    bool slotRx_ = false, triggered_ = false;
    std::atomic<int> rxPeak_{0};
    std::mutex audMtx_;                             // listening ring buffer (filled only while a page listens)
    std::vector<uint8_t> aud_;
    uint32_t audEnd_ = 0;
    std::atomic<int64_t> audUntil_{0};              // monotonic ms: keep filling until then
    Psk31Rx pskRx_;
    std::string pskText_;
    uint32_t pskSeq_ = 0;
    std::atomic<int> pskFreq_{1000};
    std::atomic<bool> pskFreqDirty_{true};
    JttyRx jttyRx_;                                 // JTTY: receiver, text heard, the lowest tone's audio frequency
    std::string jttyText_;
    uint32_t jttySeq_ = 0;
    std::atomic<int> jttyFreq_{1500};
    std::atomic<bool> jttyFreqDirty_{true};
    CwDecRx cwDec_;                                   // plain CW decoder (CW page / FT-CW mode)
    std::string cwDecText_;
    uint32_t cwDecSeq_ = 0, cwDecClr_ = 0;
    bool touchExt_ = false;                          // the touch screen's radio page is open
    int64_t webExtUntil_ = 0;                        // a web page's radio panel asked for front-panel polling until then
    int cwDecWpm_ = 0;                               // the decoder's readings, under mtx_ (see feed)
    float cwDecAfc_ = 700, cwDecQ_ = 0;
    bool cwDecKey_ = false;
    std::atomic<int> cwDecFreq_{700};
    std::atomic<bool> cwDecFreqDirty_{true};

    // decode hand-off
    std::mutex jobMtx_;
    std::condition_variable jobCv_;
    int64_t jobSlot_ = -1;
    bool jobPending_ = false;
    std::atomic<bool> decoding_{false};
    // The last 150 decodes, in PSRAM: kept in internal RAM they took ~20 kB of it once the list was
    // full, and the microSD card's reads then failed for want of a DMA buffer.
    struct DecodeKept { uint32_t id; int64_t slotMs; int parity, snr; float dt, freq; PStr text; };
    std::deque<DecodeKept, PsAlloc<DecodeKept>> decodes_;
    uint32_t nextId_ = 0;
    std::atomic<int> decodeMs_{0};

    // transmit
    enum { GEN_FTX, GEN_TUNE, GEN_PSK, GEN_APRS, GEN_VOICE, GEN_JTTY };
    // Phone microphone: 8 kHz samples from the web thread, read by the audio thread (one writer, one reader).
    static constexpr uint32_t MIC_N = 16000;                       // 2 s, in PSRAM (allocated on first use)
    std::vector<int16_t, PsAlloc<int16_t>> micRing_;
    std::atomic<uint32_t> micW_{0}, micR_{0}, micFrom_{0};       // micFrom_: where this Talk's audio starts
    std::atomic<bool> micReq_{false};
    std::atomic<int64_t> micLastMono_{0};
    bool micPlaying_ = false;                                       // audio thread: 0.2 s buffered before playing
    float micPhase_ = 0;
    float micPrev_ = 0, micCur_ = 0;

    // APRS: frames heard (audio thread -> control thread), stations, messages, what to send.
    aprs::AfskDemod aprsDem_, aprsDem2_;
    Decimator4 dec2_;
    aprs::AfskMod aprsMod_;
    std::mutex aprsInMtx_;
    std::vector<std::vector<uint8_t>> aprsIn_;
    // Stations heard (up to 300) live in PSRAM: as std::string each one took ~300 bytes of internal RAM (small
    // allocations go there), which the USB host and Wi-Fi need; a mobile unit hearing many stations ran it down.
    struct AprsSta { PStr call, comment, path; double lat = 0, lon = 0; bool pos = false; char table = '/', sym = ' '; int64_t utc = 0; int heard = 0;
                     TrackVec trail; };                         // earlier positions (map tracking 2), up to kStaTrail
    static constexpr size_t kOwnTrack = 3000, kStaTrail = 200;
    std::deque<TrackPt, PsAlloc<TrackPt>> ownTrack_;              // this unit's GPS track (map tracking)
    int64_t trackNextMono_ = 0;
    void trackTick(int64_t mono);                                 // mtx_ held: a point every few seconds while moving
    // "Track call" (1.1.78-beta): stations whose trail is kept whatever the map tracking setting, until stopped
    // or a restart; with aprsTrackKeep on, kept on the card (tracked.txt: one "CALL utc lat lon" line per
    // place heard) and loaded at start. mtx_ held.
    static constexpr size_t kTrackedTrail = 1000;
    std::set<std::string, std::less<>> aprsTracked_;
    std::string trackedPath() const { return logDir_ + "/tracked.txt"; }
    void trackedLoad();
    void trackedSave();                                           // the whole file again (after a stop / keep on)
    void trackedAppend(const std::string& call, int64_t utc, double lat, double lon);
    std::map<PStr, AprsSta, SvLess, PsAlloc<std::pair<const PStr, AprsSta>>> aprsSta_;
    struct AprsMsg { int64_t utc = 0; std::string from, to, text, id; bool out = false, acked = false; int tries = 0; int64_t nextMono = 0;
                     uint32_t n = 0; };                           // n: its number in the mailbox (delete by it)
    // The APRS mailbox (1.1.79-beta, Wayne): Inbox (heard for us) and Outbox (sent), up to kMailbox together,
    // kept on the card in RigDeck/mailbox.txt (no card: until a restart); deleting takes a message out of the
    // box only: every packet stays in the APRS day files (logs/aprs_YYYYMMDD.txt). mtx_ held.
    static constexpr size_t kMailbox = 200;
    std::deque<AprsMsg> aprsMsgs_;
    uint32_t aprsMsgN_ = 0;
    void aprsMsgAdd(AprsMsg m);
    // FM repeaters (Wayne, 2026-12-22): the operator's list, kept on the card as RigDeck/repeaters.csv (CHIRP CSV
    // with RigDeck's Grid / Lat / Lon / Hidden / Home columns); no card: until a restart. mtx_ held.
    std::vector<Repeater> rpt_;
    int rptNextId_ = 1;
    std::string rptNote_;                                         // what the last "use" could not set on the radio
    int rptCur_ = 0;                                              // id of the repeater the radio was last set to
    uint64_t dnwTime_ = 0, rptTime_ = 0;                          // change times of the shared items (shared.txt)
    std::string dnwSeen_;                                         // the do-not-work list as last stamped
    bool sharedAdopting_ = false;                                 // taking the other side's: no new change time
    void sharedLoad();
    void sharedSave();
    void sharedStampDnw();                                        // mtx_ held: a changed do-not-work list gets a time
    std::string rptPath() const { return logDir_ + "/repeaters.csv"; }
    void rptSave();
    void rptLoad();
    void rptAddAll(std::vector<Repeater>& in, bool replace);
    Repeater* rptFind(int id);
    std::string rptJson(bool showHidden);
    std::string mailboxPath() const { return logDir_ + "/mailbox.txt"; }
    void mailboxSave();
    void mailboxLoad();
    std::deque<std::pair<int64_t, std::string>> aprsRaw_;
    std::vector<std::string> aprsOut_;                 // info fields waiting to go out
    int64_t aprsNextBeacon_ = 0, aprsClearSince_ = 0, aprsLastTx_ = 0;
    int aprsMsgId_ = 0;
    uint32_t aprsSeq_ = 0;                          // changes when stations or messages change (touch screen redraws)
    void aprsFileLog(const char* dir, const std::string& tnc2);   // RigDeck/logs/aprs_YYYYMMDD.txt (card only)
    std::string textLogDir() const;
    void moveOldTextLogs();
    bool aprsTuneReq_ = false, aprsWasEnabled_ = false;
    std::string aprsMyCall() const;
    bool aprsMyPos(double& lat, double& lon, std::string& src) const;
    void aprsQueueBeacon(const std::string& info);   // one position report waiting at a time: a newer one replaces it
    // A position beacon now (mtx_ held): queued, logged ("APRS beacon queued<where>, position from ..."), added to
    // the trail. why: 'T' interval, 'S' SmartBeaconing (speed), 'C' SmartBeaconing (turn), 'H' by hand.
    bool aprsBeaconNow(const std::string& where, char why, std::string* src = nullptr);
    // Is a beacon due (mtx_ held)? Fixed interval (next), or SmartBeaconing when on and a GPS reports speed and
    // course; then next is set to the time the next one is expected (for the display).
    char aprsBeaconDue(int64_t mono, int64_t& next);
    bool gpsMotion(double& kmh, double& course) const;     // a GPS's speed / course, less than 10 s old
    int64_t aprsLastBeaconMono_ = 0;
    double aprsLastCourse_ = -1;
    std::deque<AprsTrailPt, PsAlloc<AprsTrailPt>> aprsTrail_;   // up to 1000 own beacons
    void aprsRx(const float* s, size_t n);
    void aprsTick(int64_t mono);
    void aprsHandle(const aprs::Frame& f);
    std::string aprsJson();
    // ---- packet radio on the APRS modem: monitor, connected-mode terminal, KISS for PC programs
    ax25::Link pkt_;
    std::deque<std::pair<uint32_t, std::string>> pktMon_, pktTerm_;   // numbered lines for the web page
    uint32_t pktMonN_ = 0, pktTermN_ = 0;
    std::vector<std::vector<uint8_t>> pktOut_;        // frames (with FCS) waiting for the channel
    std::mutex kissMtx_;
    std::deque<std::vector<uint8_t>> kissRx_, kissTx_;   // frames without FCS: heard -> clients, clients -> air
    bool kissTxWarned_ = false;
    std::string pktMyCall() const;
    void pktMon(const std::string& s);
    void pktTerm(const std::string& s);
    void pktTick(int64_t mono);
    std::string pktJson(uint32_t monSince, uint32_t termSince);
    // ---- packet BBS on the microSD card (RigDeck/bbs), on its own call-SSID
    bbs::Bbs bbs_;
    bool bbsLoaded_ = false;
    std::map<std::string, int64_t> pktHeard_;          // call -> UTC ms, for the BBS's J command
    std::string bbsMyCall() const;
    bool bbsActive() const { return cfg.bbsOn && logOnSd_; }
    void bbsTick(int64_t mono);
    bool pktQueue(const std::vector<uint8_t>& b);     // false: the same frame is already waiting
    std::set<std::string> kissLocal_;                  // calls of programs on our KISS port that talk to our BBS
    bool bbsLocal(const std::string& dst) const;       // addressed to this RigDeck's own BBS?
    void bbsLocalFrame(const ax25::Frame& f, int64_t mono);
    std::string bbsJson();
    double gpsLat_ = 0, gpsLon_ = 0;
    volatile float gpsKmh_ = -1, gpsCourse_ = -1;   // from the GPS's RMC sentences (set from the USB threads)
    volatile int64_t gpsMotionMono_ = 0;
    void gpsTakeMotion(const NmeaInfo& i);
    int64_t gpsPosMono_ = 0, radioGpsMono_ = 0;
    int64_t radioClockMono_ = 0;
    int64_t gridGpsMono_ = 0, gridSavedMono_ = 0;      // grid square from GPS: last check, last save
    std::atomic<int64_t> gpsLiveUntil_{0};
    std::string yaesuRefusedKey_, radioClockNote_, yaesuDumpKey_;
    long long preAprsHz_ = 0;
    int aprsSubHeard_ = 0;
    bool aprsSubTick(int64_t mono);                 // APRS sent on the FTX-1's SUB side between FT transmissions
    void aprsMsgRetries(int64_t mono);
    void aprsBuildFrames(std::vector<std::vector<uint8_t>>& frames, size_t& na, bool send, int64_t mono);
    bool aprsBeaconsOn() const;
    int64_t subNextBeacon_ = 0, subNoteMono_ = -1000000;
    bool subTxNow_ = false;                         // this transmission is APRS on SUB
    std::string subTxText_ = "APRS on SUB";         // its TX text: "APRS on SUB: message to AK9R: hello"
    static std::string aprsTxWhat(const std::string& info);
    std::string subNote_;                          // the dial before APRS, to go back to
    int64_t gpsFreshSince_ = 0, gridSampleMono_ = 0;
    double gridSampleLat_ = 0, gridSampleLon_ = 0, gridKmh_ = 0;
    std::string gridCand_;
    int radioClockNotes_ = 0, radioClockOffLogged_ = 0, radioOffMin_ = 9999;
    std::string yaesuPosKey_;                       // last time the radio's clock (Yaesu DT) set ours
    int radioClockState_ = 0;
    const char* volatile gpsSrc_ = "GPS";          // where the last position came from (a string constant: set from the USB threads)
    enum { ST_IDLE, ST_TX };
    int txState_ = ST_IDLE, gen_ = GEN_FTX;
    std::atomic<bool> txOn_{false}, genStarted_{false}, genDone_{false}, haltReq_{false}, tuneReq_{false};
    std::atomic<int64_t> genDoneMono_{0}, txStartUtc_{0}, txSlot_{-1};
    int64_t pttOnMono_ = 0, pttOffRepeat_ = 0, maxTxMs_ = 0;
    FtxSynth synth_;
    FtxSynth xsynth_[3];                         // several callers at once: the extra signals (Sequencer::extra)
    int xSynthN_ = 0;                            // how many of xsynth_ this transmission uses
    std::vector<int> txSlots_;                   // what went out: 0 main contact, 1..3 extra (Sequencer::txDoneAll)
    // TX power per band and mode (cfg.pwrMem)
    std::string pwrKey_;
    int64_t pwrKeyMono_ = 0, pwrSetMono_[3] = {}, pwrCandMono_[3] = {};   // [0] power, [1] squelch, [2] RF gain
    bool pwrApplied_ = false, pttDoubtLogged_ = false;
    int pwrCand_[3] = {-1, -1, -1};
    std::string pwrKeyNow() const;               // "20m FT8", "2m APRS", "40m CW" ("" = not known)
    void pwrTick(int64_t mono);
    void txKeepTick(int64_t mono);                  // Settings txKeep: Enable TX back on after a restart
    int txKeepState_ = -1;                          // Enable TX as last written to txon.txt
    int64_t txKeepHoldUntil_ = 0;                   // a restart or update has begun: TX turned off for it is not remembered
    bool txKeepPending_ = false;
    int64_t txKeepUntil_ = 0;
    CwSynth cwSynth_;
    bool txCw_ = false;                               // the transmission in progress is Morse
    Psk31Tx pskTx_;
    std::string pskPending_;
    std::vector<std::string> jttyPending_;          // JTTY messages to send, one transmission each
    FtxSynth jttySynth_;
    std::string jttyTxText_;
    float tunePhase_ = 0;
    std::string txText_, lastTx_;

    // log
    std::string logDir_, station_;
    bool logOnSd_ = false;
    std::string stationFile(const char* what) const { return logDir_ + "/" + station_ + "_" + what; }
    void logOpen();                                    // pick the station's files (moving older ones in) and load them
    int eraseAllLogs();                                // every log file of every station; returns files removed
    std::deque<QsoRecord, PsAlloc<QsoRecord>> recent_;
    // Names: call -> the name logged with it (archive and current log, the newest wins), and QRZ's answers so far
    // ("" = QRZ does not know the call). Both in PSRAM.
    using NameMap = std::map<PStr, PStr, std::less<>, PsAlloc<std::pair<const PStr, PStr>>>;
    NameMap names_, qrzNames_;
    std::set<std::string> qrzAsked_;                   // asked and not answered yet (cleared with each answer)
    WorkedIndex worked_;                               // own log: "CALL|band|MODE" -> latest date
    WorkedList wl_;                                    // shared list of the station call (when it uses one)
    bool wlOn_ = false;                                // the station call uses the shared list
    int wlRoleOpen_ = 0;
    std::string wlErr_;                                // last sync problem (copy) / ""
    int64_t wlLastMono_ = 0;                           // last good sync (copy) or last request from a copy (master)
    std::map<std::string, std::pair<std::string, int64_t>> wlClaims_;   // master: unit -> (key, when)
    std::vector<std::string> wlOther_;                 // copy: the other units' claims
    int64_t wlOtherMono_ = 0;
    void wlRefresh();                                  // open / close the list after a change of call or settings
    bool wlListed(const std::string& call) const;      // the call is in wlCalls (uses the shared list)
    bool workedCheck(const std::string& call, const std::string& band, const std::string& mode);
    std::string workedModeNow() const;                 // FT8 / FT4 / CW / PSK31: the worked-before mode of the digital mode in use
    std::string myClaim();                             // CALL|band|MODE of the contact in progress, or ""
    static uint32_t todayUtc();
    HashIndex workedDay_;                              // "CALL|band|mode|YYYYMMDD" (parks: once a day)
    // DX hours
    CtyDat cty_;                                       // swapped only by dxWork (read there without the lock)
    WorkedIndex dxWorked_;                             // "#ENTITY|band|MODE" -> latest date: own log and shared list
    bool dxReady_ = false;                             // dxWorked_ is built for the cty_ in use
    bool dxBuilding_ = false;                          // dxWork is building it: dxNote also keeps what it adds
    std::atomic<bool> dxDirty_{true};                  // logs or list changed: build again
    std::vector<std::pair<std::string, uint32_t>> dxPending_;
    long long ctyStamp_ = -2;                          // size and time of the cty.dat loaded (-1 none)
    bool dxAct_ = false;
    int64_t dxUntil_ = 0, dxNext_ = 0;
    std::string dxMsg_, dxWinParsed_;
    std::vector<DxWindow> dxWin_;
    std::mutex dxWorkMtx_;                             // one dxWork at a time
    std::string dxKey(int ent, const std::string& band, const std::string& mode) const;
    void dxNote(const std::string& call, const std::string& band, const std::string& mode, uint32_t date);   // mtx_ held
    int dxNewEnt(const std::string& call);             // mtx_ held: 1 new on this band and mode, 0 worked, -1 not known / not ready
    static std::string dayKey(std::string_view rec);
    int logCount_ = 0, archiveCount_ = 0;
    bool archiveBehind_ = false;                     // a QSO is in the current log but not in the archive
    // storage figures, refreshed every 30 s by the network thread
    std::atomic<uint64_t> intTotal_{0}, intUsed_{0}, sdTotal_{0}, sdUsed_{0};
    std::atomic<long> left_{-1};
    int64_t storMono_ = -100000;
    bool lowWarned_ = false;
    void storRefresh();
    void logReload();                                  // worked-before, counts and recent list from the files
    std::string logChange(bool archive, int idx, const std::string& expectCall,
                          const std::map<std::string, std::string>* fields);   // nullptr = delete; returns error or ""
    std::string logReadJson(bool archive, int from, int n, const std::string& filter);
    void trashPurge();                                 // drop deleted contacts older than 7 days
    std::string trashJson();
    std::string trashRestore(int idx);                 // returns error or ""
    std::string netLast_;                              // last forwarding attempt, for the Log tab
    int64_t netLastMs_ = 0;
    std::mutex netMtx_;
    std::condition_variable netCv_;
    struct NetItem { PStr rec; bool test = false; };
    std::deque<NetItem, PsAlloc<NetItem>> netQ_;       // contacts waiting to go to the logging program (PSRAM)
    HashIndex sent_;                                   // contacts the logging program has (key: sentKey)
    std::atomic<int> unsent_{0};                       // contacts in the current log not sent yet
    std::string sentPath() const { return stationFile("sent.txt"); }
    static std::string sentKey(std::string_view rec);
    void sentLoad();
    int countUnsent();                                 // reads the current log
    int queueUnsent(bool archive);                     // starts sending; returns how many will go
    int syncFile_ = -1;                                // "send unsent" in progress: 0 current log, 1 archive (mtx_)
    long syncOff_ = 0;                                 // how far through that file it has queued
    std::atomic<bool> syncPending_{false};
    void syncRefill();                                 // mtx_ held: queue the next batch
    std::atomic<int> netOk_{0}, netFail_{0};

    NmeaTime nmea_, nmeaMod_, nmeaUsb_;
    int64_t usbGpsMono_ = -1000000, usbGpsLastUtc_ = 0;   // when the USB GPS last set the clock, and the second it named
    float gpsErr_ = 0;
    void gpsTime(int64_t utcNow, int64_t mono, const char* src);
    // automatic TX audio level (ALC)
    struct AlcLevel { float level = 0, ceiling = 0; float cutFrom = 0; int cutAlc = 0; bool stuck = false; };
    std::map<std::string, AlcLevel> alcLevel_;
    std::atomic<float> txGain_{50.0f};
    std::string alcBand_;
    uint32_t alcSeen_ = 0;
    int alcMax_ = 0, poMax_ = 0, alcReads_ = 0, alcHot_ = 0;
    bool alcCut_ = false;
    std::vector<int> alcRd_;                           // ALC readings of this transmission
    bool alcAdjusts() const;                           // FT8/FT4 with auto level on (not QMX)
    float alcFloor() const;
    void alcStartTx();
    void alcTick(int64_t mono);
    void alcEndTx();
    std::string alcPath() const;
    void alcLoad();
    void alcSave();
    uint32_t ppsUsed_ = 0;
    std::string status_, netInfo_, wchipVer_, wchipUpd_;
    StaStatus sta_;
    int64_t lastUiMono_ = 0, bandReqHz_ = 0;
    bool watchdogTripped_ = false, wasConn_ = false;
    bool askCq_ = false, askLog_ = false;            // power-up questions still open (touch screen and web page)
    int parkAsk_ = -1;                               // a park question open (0 POTA, 1 WWFF), its list
    std::vector<ParkCand> parkList_;
    uint32_t parkSeq_ = 0;
    int parkWant_ = -1;                              // the programme of the lookup asked for last
    bool parkExact_ = true;
    std::string parkWhere_;
    void parkCheck(const char* why);                 // CQ POTA / WWFF set: look up the park we are in
    void parkSet(int prog, const std::vector<std::string>& refs, const char* how);
    int64_t lateLogSlot_ = -1, connMono_ = 0, modeCheckAt_ = 0, aprsModeNag_ = 0;
    int modeWant_ = 0, modeTries_ = 0;                // radio mode wanted after a mode change (1 USB-D, 5 FM-D), checked
    int idLogged_ = -1;
    int usbTxDrops_ = 0;                            // transmissions in a row that lost the USB link (RF in the cable?)
    bool rfTripped_ = false;                        // two of them: Enable TX switched off
    std::string levelModel_, levelCand_;               // radio whose manual TX level is in use / being detected
    int64_t levelCandMono_ = 0;
    void levelTrack(int64_t mono);
    int64_t saveDueMono_ = 0;                          // quick settings (TX offset, even/odd) saved a little later
    void saveSoon();
    bool waitShown_ = false;                           // the "press Next QSO" note was shown
    // Dead man's switch: internet reachability (-1 not checked, 0 lost, 1 there), checked every
    // 20 s by the network thread; lost after 3 failed checks in a row.
    std::atomic<int> inet_{-1};
    int inetMiss_ = 0;
    int64_t inetCheckMono_ = -100000;
    void inetCheck();
};
