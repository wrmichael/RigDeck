// FM repeaters: a list of the operator's repeaters kept on the microSD card (RigDeck/repeaters.csv), read from and
// written as a CHIRP CSV file, so a file exported from CHIRP or RepeaterBook ("CHIRP" export) loads as it is and the
// card's file opens in CHIRP. RigDeck adds five columns CHIRP does not have (Grid, Lat, Lon, Hidden, Home), after CHIRP's.
// CHIRP files carry no position: each repeater can be given a grid square or latitude / longitude by hand, and those
// with one are listed closest first.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Repeater {
    int id = 0;                       // RigDeck's own number (stays with the repeater while RigDeck runs)
    std::string name, comment, mode = "FM", grid;
    uint64_t rxHz = 0;                // the repeater's output: what the radio receives on
    char dup = 0;                     // 0 simplex, '+' / '-' shift by offHz, 's' split (txSplitHz), 'o' receive only
    uint64_t offHz = 0;               // shift, or for 's' the transmit frequency
    int toneMode = 0;                 // 0 none, 1 tone (encode rTone), 2 tone squelch (encode and decode cTone), 3 other (DTCS, cross: not set)
    int rTone = 885, cTone = 885;     // CTCSS in tenths of Hz
    bool hasPos = false;
    double lat = 0, lon = 0;
    bool hidden = false;
    bool home = false;                // a "home" repeater: one of the four buttons on the repeater screen
    uint64_t txHz() const {
        if (dup == '+') return rxHz + offHz;
        if (dup == '-') return rxHz > offHz ? rxHz - offHz : 0;
        if (dup == 's') return offHz;
        if (dup == 'o') return 0;
        return rxHz;
    }
    int txTone() const { return toneMode == 1 ? rTone : toneMode == 2 ? cTone : 0; }   // tenths of Hz, 0 none
};

// The FM repeater bands, as bits.
enum { RB_10M = 1, RB_6M = 2, RB_2M = 4, RB_125 = 8, RB_70CM = 16, RB_33CM = 32, RB_23CM = 64,
       RB_MURS = 128, RB_FRS = 256 };     // MURS (151-155 MHz), FRS / GMRS (462-468 MHz): listening only (Part 95 radios)
uint32_t rptBand(uint64_t hz);                   // 0 outside the bands above
const char* rptBandName(uint64_t hz);            // "2 m" ...

// Which of those bands a radio receives and transmits FM on, from its model name (Radio::modelName()).
// known false: a model RigDeck has no table for (every repeater is shown). rx 0: the radio has no FM.
struct RadioFm { bool known = false; uint32_t rx = 0, tx = 0; };
RadioFm radioFm(const std::string& model);

// CHIRP CSV. parse: rows that are not a usable FM repeater (no frequency, a digital mode) are skipped and counted.
bool rptParseChirp(const std::string& text, std::vector<Repeater>& out, int& skipped, std::string& why);
std::string rptToChirp(const std::vector<Repeater>& list);
// One repeater from form fields (the web page's Add / Edit), e.g. rx=146.940 dup=- off=0.600 tone=Tone rt=88.5 ...
bool rptFromFields(Repeater& r, const std::string& rxMhz, const std::string& dup, const std::string& offMhz,
                   const std::string& tone, const std::string& rTone, const std::string& cTone, std::string& why);
bool rptSetPos(Repeater& r, const std::string& gridOrLatLon, std::string& why);   // "" clears the position

// The list as shown: hidden ones left out unless showHidden, repeaters the radio cannot receive left out, the rest
// closest first (those without a position after them, in list order). km < 0: no distance.
struct RptView { int idx; double km; bool rxOnly; };
std::vector<RptView> rptView(const std::vector<Repeater>& list, const RadioFm& fm, bool haveMe, double myLat, double myLon, bool showHidden);
double rptKm(double lat1, double lon1, double lat2, double lon2);
