// Persistent settings, stored as key=value lines in a text file on the flash filesystem.
#pragma once
#include <string>
#include <vector>
#include <utility>
#include <cstdint>

enum OpMode { OP_MANUAL = 0, OP_AUTO_CQ = 1, OP_AUTO_HUNT = 2 };
enum LogProto { LOG_NONE = 0, LOG_TCP_ADIF = 1, LOG_UDP_ADIF = 2, LOG_UDP_WSJTX = 3 };

struct Settings {
    std::string rigName;                 // this unit's name ("Shack", "Mobile"): shown on the web page, used in download names
    std::string call;                    // must be set before the firmware will transmit
    std::string grid;                    // 4 or 6 character locator
    int gridGps = 0;                     // 1 = set the grid from a GPS position (6 characters; FT8 sends the first 4)
    std::string op;                      // ADIF OPERATOR: who is at the key, if different from the station callsign
    std::string mySig;                   // ADIF MY_SIG: the programme the reference below belongs to (optional, e.g. WWFF)
    int bootAskCq = 1;                   // at power-up, still CQ POTA (or a park in MY_SIG_INFO)? ask: back to plain CQ
    int bootAskLog = 1;                  // at power-up, contacts in the current log? ask: start a new log (archive keeps them)
    std::string cqTag;                   // directed CQ: "" plain, or DX / POTA / SOTA / NA ... (1-4 letters) or 3 digits
    std::string mySigInfo;               // ADIF MY_SIG_INFO: e.g. a park reference such as US-1234 (empty = not logged)
    std::string apSsid = "RigDeck";
    std::string apPass = "ft8ft8ft8";    // WPA2 needs >= 8 chars; change it in the Settings tab
    std::string staSsid;                 // optional: also join an existing network
    std::string staPass;
    // more networks, tried in turn when the one before is not found (e.g. a phone's hotspot on the road)
    std::string staSsid2, staPass2, staSsid3, staPass3, staSsid4, staPass4;
    // the networks set, in order: (name, password), empty names left out
    int staOff[4] = {0, 0, 0, 0};       // 1 = kept but skipped by auto connect (its Connect button still joins it)
    // per network of staNets(): skipped by auto connect
    std::vector<bool> staNetsOff() const {
        std::vector<bool> v;
        const std::string* n[] = {&staSsid, &staSsid2, &staSsid3, &staSsid4};
        for (int i = 0; i < 4; i++) if (!n[i]->empty()) v.push_back(staOff[i] != 0);
        return v;
    }
    std::vector<std::pair<std::string, std::string>> staNets() const {
        std::vector<std::pair<std::string, std::string>> v;
        const std::string* p[][2] = {{&staSsid, &staPass}, {&staSsid2, &staPass2}, {&staSsid3, &staPass3}, {&staSsid4, &staPass4}};
        for (auto& x : p) if (!x[0]->empty()) v.push_back({*x[0], *x[1]});
        return v;
    }
    int civAddr = 0x88;                  // IC-7100 default CI-V address
    int civBaud = 19200;
    int radioType = 0;                   // 0 = find out, 1 = Icom, 2 = Yaesu, 3 = QRP Labs QMX / QMX+,
                                         // 4 = Kenwood / Elecraft, 5 = no CAT (SignaLink or other sound card),
                                         // 6 = FX-4CR (Kenwood CAT, tried at 115200 first),
                                         // 7 = Xiegu (CI-V; X5105 reported working through a Digirig),
                                         // 8 = Kenwood TS-2000 (Kenwood CAT on its serial port: RTS handshake on,
                                         //     2 stop bits at 4800 as its manual gives)
    int pttMethod = 0;                   // 0 = CAT command, 1 = serial RTS line (Digirig), 2 = DTR, 3 = VOX
    int catRts = 0;
    // The board's speaker (7B): the radio's receive audio on it (switch on the main, SSB / CW and trainer screens)
    int spkRadio = 0, spkVol = 60;
    int logMapN = 200;                   // contacts map: the newest this many contacts of the log
    int parkNear = 2000;                 // CQ POTA / WWFF: a park whose point is this close (m) is the one we are in
    int parkUpd = 30;                    // park lists (POTA, WWFF) downloaded again after this many days; 0 = by hand only
    // CW trainer on the touch screen (the web page keeps its own in the browser)
    int ctWpm = 20, ctEff = 20, ctTone = 600, ctVol = 60, ctOrder = 0, ctN = 2, ctAuto = 1, ctKey = 0;
    int ctGroups = 10, ctGlen = 5, ctList = 0, ctOnce = 1, ctQstyle = 0;
    std::string ctStats;                 // characters: last 5 answers each (cwt::Icr::save)                      // 1 = keep the CAT port's RTS line on (hardware handshake: Kenwood TS-2000)
    long long dialHz = 14074000;         // no CAT: the dial frequency the band buttons (or typed) last set
    int dialMode = 1, dialData = 1;      // no CAT: mode (Icom numbering: 0 LSB 1 USB 3 CW ...) and DATA on/off
    int catBaud = 38400;                 // text CAT rate tried first (FTX-1 "CAT-1 RATE"; others are searched)
    // Where the radio's CAT port last answered (usb_radio.cpp), tried alone first when a radio is looked for:
    // "proto,CI-V address,baud,USB vendor ID,interface", e.g. "1,0,38400,4292,0"; "" = none yet.
    std::string catFound;
    int txFreq = 1500;                   // audio offset of our signal, Hz
    int txLevel = 50;                    // digital drive level, percent of full scale
    int micLevel = 50;                   // phone microphone (Talk) level to the radio, percent
    int loginOn = 0;                     // secure login on the web page (the password is in NVS, main/auth.cpp)
    int talkOn = 0;                      // Talk (phone microphone) offered: keeps the HTTPS server running
    int opMode = OP_MANUAL;
    int cqParity = 0;                    // 0 = transmit in even slots (:00/:30), 1 = odd
    int useRR73 = 1;
    int maxRetries = 5;                  // unanswered repeats before a QSO attempt is abandoned
    int watchdogMin = 6;                 // stop auto TX after this long with no operator activity (0 = off)
    int rfPower = -1;                    // -1 = leave the radio's setting alone, else 0..100 %
    int autoAlc = 1;                     // 1 = lower the TX audio level automatically while the radio shows ALC
    int logProto = LOG_NONE;
    std::string logHost;
    int logPort = 2237;
    // Emailing the log (web page, Log tab): SMTP over SSL/TLS (port 465), login = sender address
    std::string mailHost = "smtp.gmail.com";
    int mailPort = 465;
    std::string qrzUser, qrzPass;          // QRZ.com login: the logger looks up names (empty = off)
    std::string mailUser, mailPass, mailTo;  // mailTo: one or more addresses, comma-separated
    int cwWpm = 40;                      // FT-CW speed; both stations must use the same value
    int cwDecFreq = 700;                 // CW decoder pitch, Hz (the radio's CW pitch; FT-CW follows the waterfall tap)
    int keyWpm = 0;                      // logger: keyer speed sent to the radio when it connects (0 = leave it alone)
    int macroRptSec = 3;                 // logger: a long-pressed CW macro repeats, this many seconds after it ends
    int macroRptN = 99;                  //   and this many times in all
    // Worked before (shared list across RigDecks): 0 own log only, 1 this unit is the master, 2 copy from wlMaster
    int wlRole = 0;
    std::string wlMaster;                // the master's address on the home network (IP or name)
    int wlWithinN = 0;                   // a contact counts as worked: 0 ever, else within this many
    std::string wlWithinU = "y";         //   d days / m months / y years
    std::string wlCalls;                 // station calls that use the shared list: "AC9HP, AC9HP/M" (others do not)
    std::string macro[6] = {             // logger CW macros, "Label|text". {MYCALL} {CALL} {RST} {GRID} {REF} are filled in
        "CQ|CQ CQ DE {MYCALL} {MYCALL} K",
        "His call|{CALL}",
        "Report|{CALL} UR {RST} {RST} BK",
        "TU 73|TU 73 DE {MYCALL} E E",
        "My call|{MYCALL}",
        "AGN?|AGN?",
    };
    // CW macro sets ("POTA", "Contest", ...): up to 8, each "Name~Label|text~Label|text~..." (6 macros; '~' is not
    // Morse, so it separates). macro[] above is the chosen set (msetOn); changing a macro changes that set too.
    static const int kMsets = 8;
    std::string mset[kMsets] = {
        "General~CQ|CQ CQ DE {MYCALL} {MYCALL} K~His call|{CALL}~Report|{CALL} UR {RST} {RST} BK~TU 73|TU 73 DE {MYCALL} E E~My call|{MYCALL}~AGN?|AGN?",
        "POTA~CQ POTA|CQ POTA CQ POTA DE {MYCALL} {MYCALL} K~His call|{CALL}~Report|{CALL} GM UR {RST} {RST} BK~TU 73|RR TU 73 DE {MYCALL} {REF} E E~QRZ|QRZ POTA DE {MYCALL} K~AGN?|AGN?",
    };
    int msetOn = 1;                      // 1..8
    // APRS canned messages, in groups like the CW macro sets: up to 8, each "Name~message~message~..." (up to 10
    // messages of up to 67 characters; '~' is not allowed in APRS text). {MYCALL} {CALL} {GRID} {REF} are filled in.
    static const int kAsets = 8;
    std::string aset[kAsets] = {
        "General~QSL?~73~Thanks for the contact, 73~Copy, will reply later~Are you on the air?~QRT for now, 73",
        "Mobile~On my way~Running about 15 min late~Arriving in 10 minutes~Stopped for a break~Driving, will reply when parked~Home safe, 73",
        "POTA~Activating {REF} now~QRV at {REF}, grid {GRID}~Please spot me at {REF}~QRT from {REF}, thanks all",
        "Meet~Where are you?~Listening on 146.520~Meet on the repeater?~See you there~Can you hear me?",
        "Emergency~Need assistance at my position~All OK here~Net is active, please check in~Standing by for traffic~Message received, will relay",
    };
    int asetOn = 1;                      // the group shown first (1..8)
    std::string asetName(int n) const;   // "" = empty slot
    std::vector<std::string> asetMsgs(int n) const;
    // FT8 / FT4 in Auto CQ: answer several callers at once (experimental): each signal gets an equal share of the power
    int ftMulti = 0;                     // 1 = on
    int ftMultiN = 3;                    // how many at once, 2..4
    int txKeep = 0;                      // 1 = Enable TX comes back on after a restart or update, if it was on
    // TX power, squelch and RF gain remembered per band and mode (FT8, FT4, APRS, CW, SSB ...):
    // "20m FT8:50;2m APRS:25;2m APRS/sq:0;40m CW/rf:80" (kept by RigDeck)
    int pwrMem = 0;                      // 1 = on: a change made by hand (here or on the radio) is noted, and set again
    std::string pwrBy;
    int pwrFor(const std::string& key) const;              // -1 = none remembered
    void rememberPwr(const std::string& key, int pct);
    bool selectMacroSet(int n);          // make set n the macros on the buttons
    std::string msetName(int n) const;   // "" = empty slot
    int tuneRadio = 0;                   // 1 = Tune starts the radio's tuner / ATAS (Yaesu AC002) instead of a carrier
    int usbFullSpeed = 1;                // 1 = radio USB port at full speed (reaches chips behind a high-speed hub, FTX-1)
    int gpsClock = 0;                    // 1 = set the clock from GPS sentences on the radio's second USB serial port
    int gpsBaud = 4800;                  // must match the radio's "DVdat/GPS Out Baud"
    int gpsDelayMs = 150;                // how long after the second the receiver starts sending its sentence
    int gpsModule = 0;                   // a GPS module wired to the board's header (UART, optional PPS): 0 = auto (looked for
                                         // at the start, used if there), 1 = on, 2 = off (0 was "off" before 1.1.112)
    int gpsModBaud = 9600;               // its NMEA baud rate (most u-blox / ATGM modules: 9600)
    int gpsRxPin = 3;                    // board GPIO the module's TX goes to
    int gpsPpsPin = 4;                   // board GPIO the module's PPS goes to, -1 = not wired
    int bright = 100;                    // display backlight, % (5 - 100)
    int contrast = 100;                  // display colour contrast, % (50 - 150; 100 = as designed)
    int uiTheme = 0;                     // touch screen colour theme (0 = original; applies after a restart)
    int uiMeter = 0;                     // touch screen meter style in the header (0 = original bars)
    int uiRotate = 0;   // touch screen turned: 0 / 180 wide (cables at the bottom / top), 90 / 270 upright (after a restart)
    int uiCtl = 0;                       // Radio page level controls: 0 = sliders, 1..3 = knob style + 1
    int confirmQso = 0;
    std::string dnw;                     // do-not-work list: "W1ABC,K2XYZ,XX9*" (never worked automatically)
    int prioOn = 0;                      // 1 = choose between stations by the priority list below
    std::string prio = "pota,sota,dx,ses,-weak,strong";   // order of the rules; '-' = rule off
    int dxKm = 2500;                     // the "DX" rule: farther than this, from the grid in its message
    // DX hours (dxhours.h): in these windows Auto hunt answers only stations of a DXCC entity new on the band and mode
    int dxOn = 0;                        // 1 = on (needs RigDeck/cty.dat on the microSD card)
    std::string dxWin;                   // UTC windows: "Mon-Fri 22:00-02:00, Sat Sun 12:00-16:00"
    int dxGrey = 0;                      // 1 = the grey line too: dxGreyMin minutes either side of sunrise and sunset here
    int dxGreyMin = 30;
    // APRS (mode APRS on the web page): 1200 baud packets on FM
    std::string aprsCall;                // call-SSID on the air, e.g. AC9HP-9 (empty = the station callsign)
    std::string pktCall;                 // packet terminal call-SSID (empty = the station callsign)
    long long pktFreq = 145010000;       // packet frequency the terminal tunes to (BBS, nodes)
    int pktAccept = 1;                   // take incoming connections (keyboard to keyboard)
    int pktTxDelay = 600;                // ms of start-up tones before packet frames (radio and receiver need time to switch)
    int kissPort = 8001;                 // KISS TNC on TCP for PC programs (0 = off)
    int bbsOn = 0;                       // packet BBS (mailbox) on the microSD card, answering on bbsCall
    std::string bbsCall;                 // BBS call-SSID (empty = the packet call with -1)
    int bbsTelnet = 0;                   // the BBS over telnet on this TCP port (0 = off; 23 is telnet's own)
    std::string bbsUsers;                // telnet logins: "CALL:salt:sha256hex(salt+password),..." (no passwords kept)
    long long aprsFreq = 144390000;      // North America; 144.800 in Europe
    int aprsSub = 0;                     // APRS on the radio's second receiver (right USB audio channel) in FT modes:
                                         // 0 off, 1 receive, 2 receive and transmit (FTX-1 SUB, in the FT gaps)
    int aprsBeaconMin = 10;              // position beacon interval while TX is enabled (0 = no beacons)
    int aprsSmart = 0;                   // 1 = SmartBeaconing while a GPS reports speed and course (else aprsBeaconMin)
    int aprsSbFast = 60, aprsSbSlow = 30;  // SmartBeaconing: seconds between beacons at high speed; minutes when parked
    int aprsSbLow = 5, aprsSbHigh = 90;  // ... km/h: at or below aprsSbLow counts as parked; aprsSbHigh and up: fastest
    int aprsSbTurn = 28, aprsSbMinTurn = 15;   // ... a turn of more than aprsSbTurn degrees (more when slow) beacons
                                         //     at once, at least aprsSbMinTurn seconds after the last one
    int aprsTrack = 0;                   // map tracking (Wayne, 2026-12-19): 0 off, 1 this unit (its GPS track),
                                         // 2 this unit and the APRS stations heard (their trails); APRS mode need not be on
    int aprsTrackKeep = 0;               // tracked calls ("Track call") and their trails kept over a restart (on the card)
    int aprsTrail = 1;                   // APRS map (touch screen): show the trail of our own beacons
    std::string aprsSym = "/-";          // symbol table and code: /- house, /> car, /[ person, /k truck
    std::string aprsComment = "RigDeck";
    std::string aprsPath = "WIDE1-1,WIDE2-1";
    std::string aprsLat, aprsLon;        // fixed position, decimal degrees (empty = GPS, else the grid square's centre)
    int aprsLevel = 30;                  // TX audio level % for APRS (FM deviation)
    int deadman = 0;                     // 1 = no internet: finish the QSO in progress, then stop Auto CQ / hunt
    std::string txLevels;
    int levelFor(const std::string& radio) const;          // -1 = none remembered
    void rememberLevel(const std::string& radio, int lvl);                // manual TX level per radio, "IC-7100:8;No CAT:45" (kept by RigDeck)
    std::string deadmanHost = "1.1.1.1:53";   // what is checked for "internet" (host or IP, optional :port, TCP)                  // POTA mode: Auto CQ / hunt wait for "Next QSO" after each QSO
    int consoleLog = -1;                 // copy the console log to the microSD card (RigDeck/logs): 1 on, 0 off,
                                         // -1 = the build's default (on in Beta builds, off in Stable ones)
    int betaNotice = -1;                 // "update available" notice for new Beta releases too: 1 on, 0 off, -1 build default
    std::string updSeen;                 // release the touch screen's update notice was closed for

    bool set(const std::string& key, const std::string& value);   // false = unknown key / bad value
    std::string serialize(bool includeSecrets) const;             // key=value lines
    std::string json() const;                                     // for the web UI (no passwords)
    bool load(const std::string& path);
    bool save(const std::string& path) const;
    static std::string saveErr;           // why the last save failed (step and reason), for the operator
};

std::string upperTrim(const std::string& s);
bool validCall(const std::string& c);
bool validGrid(const std::string& g);
