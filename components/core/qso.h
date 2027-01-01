// FT8/FT4 message parsing and the QSO sequencer (what to send next, when a contact is complete).
#pragma once
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <cstdint>
#include "ftx.h"

enum MsgKind { K_CQ, K_GRID, K_REPORT, K_RREPORT, K_RRR, K_RR73, K_73, K_OTHER };

struct ParsedMsg {
    std::string to, from, grid, cqTag;
    MsgKind kind = K_OTHER;
    int report = 0;
};
bool parseMsg(const std::string& text, ParsedMsg& p);
bool isGrid4(const std::string& s);

// Do-not-work list: "W1ABC" also matches W1ABC/P, VE3/W1ABC; "XX9*" matches every call starting with XX9.
bool callListed(const std::vector<std::string>& list, const std::string& call);
std::vector<std::string> parseCallList(const std::string& text);   // commas, spaces or new lines between calls
// Distance in km between the centres of two 4- or 6-character grid squares (-1 if either is not a grid).
int gridKm(const std::string& a, const std::string& b);
// Centre of a 4- or 6-character grid square, degrees (north and east positive). False if it is not a grid.
bool gridLL(const std::string& grid, double& lat, double& lon);

// Answer priority: which station to take when several CQ (Auto hunt) or answer our CQ.
enum PrioRule { PR_POTA, PR_SOTA, PR_DX, PR_SES, PR_WEAK, PR_STRONG, PR_COUNT };
extern const char* const kPrioNames[PR_COUNT];                  // "pota", "sota", ... as stored in settings
struct PrioItem { int rule; bool on; };
std::vector<PrioItem> parsePrio(const std::string& text);         // "pota,-sota,dx,..." ('-' = off); missing rules added, off
std::string prioText(const std::vector<PrioItem>& list);

struct QsoLog {
    std::string call, grid;
    int rptSent = 0, rptRcvd = 0;
    int64_t startMs = 0, endMs = 0;
    bool partial = false;          // logged by hand before the exchange finished; a missing report is UNSET
};

class Sequencer {
public:
    static const int UNSET = -99;
    // configuration (copied from Settings by the app)
    std::string myCall, myGrid;
    std::string cqTag;                  // "CQ POTA AC9HP EM69" when set
    int opMode = 0, maxRetries = 5, cqParity = 0;
    bool useRR73 = true;
    // POTA mode (Settings "Confirm each new QSO"): in Auto CQ / Auto hunt, once a QSO ends (logged or given
    // up) nothing new starts until the operator presses Next QSO; waitNext is set meanwhile.
    bool confirmEach = false;
    // Dead man's switch: set while internet is lost. No new QSO is started; when the one in progress
    // ends, transmitting stops (Auto CQ / Auto hunt).
    bool autoStop = false;
    // hooks
    std::function<void(const QsoLog&)> onLog;
    std::function<bool(const std::string&)> workedBefore;
    // Parks (CQ POTA, CQ WWFF) count once per UTC day, band and mode: true = already worked today.
    std::function<bool(const std::string&)> workedToday;
    // DX hours: false = Auto hunt leaves this CQ alone now (its DXCC entity is not new on this band and mode, or not
    // known). Not set, or true: as usual.
    std::function<bool(const std::string&)> dxAllow;
    std::function<int64_t()> now;
    // Stations never worked automatically, and the answer priority list (off: the strongest signal first).
    std::vector<std::string> doNotWork;
    bool prioOn = false;
    std::vector<PrioItem> prio;
    int dxKm = 2500;                                               // "DX" rule: farther than this (from its grid)
    bool blocked(const std::string& call) const { return callListed(doNotWork, call); }

    // state (read by the UI)
    bool txEnabled = false;
    int txMsg = 0;                 // 0 none, 1 grid, 2 report, 3 R+report, 4 RR73/RRR, 5 73, 6 CQ, 7 free text
    int txParity = 0;
    int retries = 0;
    std::string dxCall, dxGrid, freeText, lastWorked;
    int rptSent = UNSET, rptRcvd = UNSET;
    bool logged = false;
    bool sentReport = false;       // a message carrying our report to them has gone out
    bool waitNext = false;         // POTA mode: a QSO ended; waiting for the operator to start the next
    int64_t qsoStart = 0, lastWorkedAt = 0;

    void onDecodes(const std::vector<Decode>& list, int parity);   // all decodes of one slot
    bool nextTx(int parity, std::string& text);                    // should we transmit in this slot?
    void txDone();                                                 // a transmission of txMsg finished
    std::string compose(int n) const;

    void callStation(const std::string& call, const std::string& grid, int snr, int parity);
    // Manual with several at once: a station tapped while a contact is under way runs beside it (same slot, room
    // left). False: not taken that way (the caller works it as the main contact, as before).
    bool tapExtra(const ParsedMsg& p, int snr, int parity, bool reply);
    void respondTo(const ParsedMsg& p, int snr, int parity);       // a message addressed to us
    void startCq();
    void nextQso();                                                // the operator starts the next QSO (POTA mode)
    void halt();                                                   // stop transmitting, keep QSO fields
    void clearQso();
    // Log the contact now, even unfinished (the other station faded out).
    // Returns 0 logged, 1 already logged, -1 no contact in progress, -2 no report sent or received.
    int forceLog();
    void setTxMsg(int n);
    void setOpMode(int m);

    // Answering several callers at once (experimental, Settings "multiN" > 1; Auto CQ and Auto hunt): up to multiN - 1 more
    // contacts run beside the main one (dxCall ...), each sent at its own audio offset in the same slot. Each runs
    // the same exchange as the main contact (respondTo / txDone with its fields swapped in).
    struct Extra {
        std::string dxCall, dxGrid;
        int rptSent = UNSET, rptRcvd = UNSET, txMsg = 0, txParity = 0, retries = 0, slot = 1;
        bool logged = false, sentReport = false;
        int64_t qsoStart = 0;
    };
    int multiN = 1;                                                // 1 = off
    bool cqRun = false;                                            // the main contact came from our CQ (Manual: callers taken several at once)
    bool manualHold = false;                                       // Manual: the main contact ended, extras still running
    std::vector<Extra> extra;
    // Messages for this slot: the main one (if any) first, then the extras; slot[] = 0 main, else the offset slot (1..3).
    bool nextTxAll(int parity, std::vector<std::string>& texts, std::vector<int>& slots);
    void txDoneAll(const std::vector<int>& slots);                // after nextTxAll's messages went out
    std::string composeExtra(const Extra& x) const;

private:
    bool inExtra_ = false;                                        // runExtra is running an extra's exchange
    void manualDone();                                            // Manual: last extra done -> TX on stand-by
    struct Cand { const Decode* d; ParsedMsg p; };
    void swapIn(Extra& x);                                        // exchange x with the main contact's fields
    bool runExtra(Extra& x, const std::function<void()>& f);       // f on x's fields; false = x has ended
    void feedExtras(const std::vector<Cand>& callers, int parity, const std::string& mainTaken, bool takeNew = true);
    void huntExtras(const std::vector<Cand>& cqs, int parity);    // Auto hunt: call more CQing stations
    bool better(const Cand& a, const Cand& b) const;              // a before b by the priority list
    void setTx(int n);
    void logQso();
    void finish();
    std::map<std::string, int64_t> ignore_;
    std::map<std::string, int64_t> loggedAt_;                      // calls logged lately (a repeat is not logged twice)                        // calls that did not answer: skip for a while
};
