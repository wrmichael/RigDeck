// "Worked before": which call / band / mode were worked, and when (the latest date).
//
// WorkedIndex: CALL|BAND|MODE as a 64-bit hash with the latest date (YYYYMMDD), sorted, in PSRAM: 16 bytes per entry,
// so an imported log of 300,000 contacts takes about 5 MB. Used for the station's own log and for the shared list.
//
// Shared list (one master RigDeck, copies on the others; per station call): a text file on the card,
//   "#RIGDECK-WORKED <epoch> <CALL>" then one line per entry: "<seq>,<CALL>,<BAND>,<MODE>,<YYYYMMDD>".
// The master gives every new or newer entry the next sequence number and appends it; a copy asks for the lines after
// the last number it has, and sends the master its own new contacts (kept in a queue file while the master cannot be
// reached). The epoch changes when the master starts a new file: a copy with another epoch starts again from 0.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include "psalloc.h"

// "FT8", "FT4" (ADIF MFSK + SUBMODE FT4), "SSB" (USB/LSB), "CW", ... upper case.
std::string workedMode(std::string_view mode, std::string_view submode);
std::string workedKey(std::string_view call, std::string_view band, std::string_view mode);
// A call of one letter, one digit, one letter (special event 1x1 calls such as K9A, N0P).
bool isOneByOne(std::string_view call);
// Earliest date (YYYYMMDD) that still counts as worked: today minus n days / months / years (unit 'd', 'm', 'y').
// n <= 0: 0 (ever).
uint32_t workedCutoff(uint32_t today, int n, char unit);

struct WorkedIndex {
    struct E { uint64_t h; uint32_t date; };
    std::vector<E, PsAlloc<E>> v;
    void clear() { v.clear(); v.shrink_to_fit(); }
    void bulkAdd(std::string_view key, uint32_t date) { v.push_back({hashOf(key), date ? date : 1}); }   // 1: date unknown
    void finish();                                     // sort; keep the latest date per key
    bool insert(std::string_view key, uint32_t date);  // true: new, or a later date than before (one at a time)
    bool insertHash(uint64_t h, uint32_t date);
    void merge(std::vector<E, PsAlloc<E>>& batch);     // many at once (an import): one pass, not one move per entry
    uint32_t date(std::string_view key) const;          // 0: not worked
    uint32_t dateHash(uint64_t h) const;
    size_t size() const { return v.size(); }
    static uint64_t hashOf(std::string_view s);
};

// One line of the shared list without its sequence number: "CALL,BAND,MODE,YYYYMMDD". False if malformed.
bool workedParse(std::string_view line, std::string& call, std::string& band, std::string& mode, uint32_t& date);

class WorkedList {
public:
    // Loads (or starts) the list file of this station call. dir: the log folder.
    void open(const std::string& dir, const std::string& call, uint32_t newEpoch);
    void close();
    bool isOpen() const { return !call_.empty(); }
    const std::string& call() const { return call_; }
    uint32_t epoch() const { return epoch_; }
    uint32_t lastSeq() const { return seq_; }
    size_t size() const { return idx_.size(); }
    uint32_t date(std::string_view key) const { return idx_.date(key); }

    // Master: entries "CALL,BAND,MODE,DATE" (one per line); new or newer ones get a number and go to the file.
    // Returns how many were new or newer.
    int add(std::string_view lines);
    // Master: the numbered lines after seq, at most max of them.
    std::string since(uint32_t seq, int max) const;
    // The same in two steps, so the file can be read without holding the app's lock: where to start, then read.
    long offsetFor(uint32_t seq) const;
    static std::string readSince(const std::string& path, long offset, uint32_t seq, uint32_t last, int max);
    // Copy: numbered lines from the master. False if one could not be used (the copy then starts again).
    bool applyNumbered(std::string_view lines);
    // Copy: start again from nothing with the master's epoch.
    void reset(uint32_t epoch);

    // Copy: own new contacts for the master, kept in a queue file until sent.
    void queue(const std::string& line);
    std::string queued() const;
    size_t queuedCount() const;
    void clearQueue();

    // Called for every entry that add() or applyNumbered() takes in (not for those open() reads): DX hours keeps
    // its worked entities up to date with it.
    std::function<void(const std::string& call, const std::string& band, const std::string& mode, uint32_t date)> onEntry;
    // Every entry of a list file, read without the list (or the app's lock): DX hours builds its index from it.
    static void forEachEntry(const std::string& path,
                             const std::function<void(const std::string& call, const std::string& band, const std::string& mode, uint32_t date)>& fn);

    // The whole list as CSV ("call,band,mode,date") or ADIF.
    std::string path() const { return path_; }

private:
    bool append(const std::string& text);
    void noteLine(const char* line, long off);
    long size_ = 0;                                    // bytes in the file
    std::vector<long, PsAlloc<long>> blockOff_;        // file offset of entry 1, 1001, 2001, ...
    std::string call_, path_, qpath_;
    uint32_t epoch_ = 0, seq_ = 0;
    WorkedIndex idx_;
};
