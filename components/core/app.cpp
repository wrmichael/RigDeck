#include "app.h"
#include "sha256.h"
#include "cwtrain.h"
#include "version.h"
#include <ctime>
#include <thread>
#include "clock.h"
#include "netlog.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <strings.h>
#include <cmath>
#include <chrono>
#include <set>
#include <cerrno>
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

static const float kPi = 3.14159265358979f;

// ---- small helpers ------------------------------------------------------------------------------
static std::string jstr(const std::string& in) {
    std::string o = "\"";
    for (unsigned char c : in) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c < 0x20 || c >= 0x7F) o += '?';
        else o += (char)c;
    }
    return o + "\"";
}
static std::string jnum(long long v) { char b[24]; snprintf(b, sizeof b, "%lld", v); return b; }
static const char* jbool(bool b) { return b ? "true" : "false"; }
static std::string arg(const std::map<std::string, std::string>& a, const char* k, const char* def = "") {
    auto it = a.find(k);
    return it == a.end() ? def : it->second;
}
static const char* modeName(int m) {
    return m == DM_FT4 ? "FT4" : m == DM_FT2 ? "FT2" : m == DM_JTTY ? "JTTY" : m == DM_PSK31 ? "PSK31" : m == DM_CW ? "CW" : m == DM_APRS ? "APRS" : "FT8";
}
static bool ftSlotted(int m) { return m == DM_FT8 || m == DM_FT4 || m == DM_FT2; }   // 77-bit messages in time slots
static std::string rpt(int v) {
    if (v == Sequencer::UNSET) return "";
    char b[8];
    snprintf(b, sizeof b, "%+03d", v);
    return b;
}

// "Label|text" -> text with the placeholders filled in. {CALL} is left in place when there is no
// callsign yet so the caller can refuse to send it.
// {NAME} is the logger's Name box; with no name it is left out, with the space before it ("TU {NAME} UR" -> "TU UR").
std::string App::expandMacro(const std::string& macro, const std::string& call, const std::string& rst, const std::string& name) const {
    size_t bar = macro.find('|');
    std::string t = bar == std::string::npos ? macro : macro.substr(bar + 1);
    auto sub = [&t](const char* key, const std::string& v) {
        for (size_t p; (p = t.find(key)) != std::string::npos;) t.replace(p, strlen(key), v);
    };
    std::string r = rst;
    for (auto& ch : r) if (ch == '9') ch = 'N';                    // cut numbers, as sent by hand: 599 -> 5NN
    sub("{MYCALL}", cfg.call);
    sub("{RST}", r);
    sub("{GRID}", cfg.grid.substr(0, 4));
    sub("{REF}", cfg.mySigInfo);
    if (!call.empty()) sub("{CALL}", call);
    std::string nm = name;
    while (!nm.empty() && nm.back() == ' ') nm.pop_back();
    while (!nm.empty() && nm.front() == ' ') nm.erase(0, 1);
    if (nm.empty())
        for (size_t p; (p = t.find("{NAME}")) != std::string::npos;) {
            size_t from = p;
            while (from > 0 && t[from - 1] == ' ') from--;
            t.erase(from, p + 6 - from);
        }
    else sub("{NAME}", nm);
    return t;
}

// "14.250", "14.250.000", "7074" (kHz), "14250000" (Hz) -> Hz. 0 = not a frequency from 100 kHz to 1.3 GHz.
uint64_t parseDialFreq(const std::string& text) {
    std::string t;
    for (char c : text) if (c != ' ' && c != ',') t += c;
    if (t.empty()) return 0;
    for (char c : t) if (!isdigit((unsigned char)c) && c != '.') return 0;
    double v;
    size_t d1 = t.find('.');
    if (d1 != std::string::npos && t.find('.', d1 + 1) != std::string::npos) {       // 14.250.000: MHz.kHz.Hz
        std::string s = t;
        s.erase(std::remove(s.begin() + d1 + 1, s.end(), '.'), s.end());
        v = atof(s.c_str()) * 1e6;
    } else if (d1 != std::string::npos) v = atof(t.c_str()) * 1e6;                 // a decimal point: MHz
    else {
        double n = atof(t.c_str());
        v = n < 2000 ? n * 1e6 : n < 2000000 ? n * 1e3 : n;                         // MHz, kHz or Hz by size
    }
    uint64_t hz = (uint64_t)(v + 0.5);
    return hz >= 100000ULL && hz <= 1300000000ULL ? hz : 0;
}

App::App() {}

static long fileSize(const std::string& p);
static bool moveInto(const std::string& src, const std::string& dst, bool adif);
void App::begin(const std::string& dataDir, const std::string& logDir) {
    dir_ = dataDir;
    logOnSd_ = !logDir.empty() && logDir != dataDir;
    logDir_ = logOnSd_ ? logDir : dataDir;
    if (logOnSd_) mkdir(logDir_.c_str(), 0777);
    moveOldTextLogs();
    freshSettings = !cfg.load(dir_ + "/settings.txt");
    if (logOnSd_) {                                                // files left in the board's memory (it fills up: settings not saved)
        std::string big;
        long total = 0;
        std::vector<std::string> wlOld;
        if (DIR* dp = opendir(dir_.c_str())) {
            while (struct dirent* e = readdir(dp)) {
                std::string n = e->d_name;
                size_t sl = n.rfind('/');
                if (sl != std::string::npos) n = n.substr(sl + 1);
                if (n.rfind("worked_", 0) == 0) { wlOld.push_back(n); continue; }
                long sz = fileSize(dir_ + "/" + n);
                total += sz;
                if (sz >= 20000) big += (big.empty() ? "" : ", ") + n + " " + std::to_string(sz / 1000) + " kB";
            }
            closedir(dp);
        }
        // The shared worked-before list lives beside the log (on the card). A copy from before the card was fitted
        // filled .103's memory (1.7 MB of 1.9 MB: settings could no longer be saved, 2027-01-01): move it to the
        // card when the card has none, otherwise remove it.
        for (auto& n : wlOld) {
            std::string from = dir_ + "/" + n, to = logDir_ + "/" + n;
            long sz = fileSize(from);
            bool onCard = fileSize(to) > 0;
            bool done = onCard ? remove(from.c_str()) == 0 : moveInto(from, to, false);
            logLine("board memory: " + n + " (" + std::to_string(sz / 1000) + " kB) " +
                    (done ? (onCard ? "removed, the card has its own copy" : "moved to the card") : "could not be moved"));
        }
        if (total >= 200000) logLine("board memory holds " + std::to_string(total / 1000) + " kB of files: " + big);
    } else if (DIR* dp = opendir(dir_.c_str())) {
        // No card: the shared worked-before list is not kept (wlRefresh). A copy made without a card filled the car
        // unit's memory (62,718 of 133,526 entries; settings not saved, the screen flickered at each save,
        // 2027-01-02): remove it. It is only a copy: the master keeps the list.
        std::vector<std::string> wlOld;
        while (struct dirent* e = readdir(dp)) {
            std::string n = e->d_name;
            size_t sl = n.rfind('/');
            if (sl != std::string::npos) n = n.substr(sl + 1);
            if (n.rfind("worked_", 0) == 0) wlOld.push_back(n);
        }
        closedir(dp);
        for (auto& n : wlOld) {
            long sz = fileSize(dir_ + "/" + n);
            bool done = remove((dir_ + "/" + n).c_str()) == 0;
            logLine("board memory: " + n + " (" + std::to_string(sz / 1000) + " kB) " +
                    (done ? "removed: the shared worked-before list needs a microSD card" : "could not be removed"));
        }
    }
    {                                                              // Enable TX before the restart (Settings txKeep)
        char b[4] = {0};
        int fd = open((dir_ + "/txon.txt").c_str(), O_RDONLY);
        if (fd >= 0) { if (read(fd, b, 1) != 1) b[0] = 0; close(fd); }
        if (cfg.txKeep && b[0] == '1') { txKeepPending_ = true; txKeepUntil_ = clk::monoMs() + 10 * 60000; }
    }
    if (secretsFn) secretsFn({cfg.apPass, cfg.staPass, cfg.staPass2, cfg.staPass3, cfg.staPass4, cfg.mailPass, cfg.qrzPass});   // blanked out of the console log
    cwDecFreq_ = cfg.cwDecFreq;
    alcLoad();
    trackedLoad();
    mailboxLoad();
    rptLoad();
    sharedLoad();
    radio.addr = (uint8_t)cfg.civAddr;
    seq.now = [] { return clk::utcMs(); };
    seq.workedBefore = [this](const std::string& call) {        // called with mtx_ held
        return workedCheck(call, bandName(radio.freq.load()), workedModeNow());
    };
    seq.workedToday = [this](const std::string& call) {
        if (!clk::valid()) return false;
        time_t t = (time_t)(clk::utcMs() / 1000);
        struct tm tm;
        gmtime_r(&t, &tm);
        char d[12];
        strftime(d, sizeof d, "%Y%m%d", &tm);
        std::string m = workedModeNow();
        return workedDay_.contains(upperTrim(call) + "|" + bandName(radio.freq.load()) + "|" + m + "|" + d);
    };
    // DX hours: while a window is open (and cty.dat is loaded), Auto hunt takes only a CQ from an entity new on this
    // band and mode; while the index is still being built, none.
    seq.dxAllow = [this](const std::string& call) {             // called with mtx_ held
        if (!cfg.dxOn || !dxAct_) return true;
        return dxNewEnt(call) == 1;
    };
    wl_.onEntry = [this](const std::string& call, const std::string& band, const std::string& mode, uint32_t date) {
        dxNote(call, band, mode, date);                          // (mtx_ held: wlAdd, wlSyncDone)
    };
    seq.onLog = [this](const QsoLog& q) {           // called with mtx_ held
        QsoRecord r;
        r.call = q.call;
        r.grid = q.grid;
        if (mode_ == DM_FT4) { r.mode = "MFSK"; r.submode = "FT4"; }
        else if (mode_ == DM_FT2) { r.mode = "MFSK"; r.submode = "FT2"; }
        else if (mode_ == DM_CW) { r.mode = "CW"; r.comment = "FT-CW"; }
        else r.mode = "FT8";
        r.rstSent = rpt(q.rptSent);
        r.rstRcvd = rpt(q.rptRcvd);
        r.startMs = q.startMs;
        r.endMs = q.endMs;
        logQso(r);
    };
    syncSeq();
    logOpen();
    storRefresh();
    // Back home after a POTA outing: still "CQ POTA" with the park logged? Contacts still in the current log?
    askCq_ = cfg.bootAskCq && (!cfg.cqTag.empty() || !cfg.mySigInfo.empty());
    askLog_ = cfg.bootAskLog && logCount_ > 0;
}

// ---- log files ----------------------------------------------------------------------------------
static bool fileExists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

// One line (or record) appended with open / write / close, not through stdio's buffer. Mobile unit, 2026-12-11 and
// 2026-12-14: each time one station's beacon was heard, the heap check failed when aprsFileLog's fclose() freed
// the FILE's buffer (the guard word in front of it was overwritten between fopen and fclose).
static bool appendFile(const std::string& path, const std::string& s) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return false;
    size_t off = 0;
    bool ok = true;
    while (off < s.size()) {
        ssize_t w = write(fd, s.data() + off, s.size() - off);
        if (w <= 0) { ok = false; break; }
        off += (size_t)w;
    }
    return close(fd) == 0 && ok;
}
static long fileSize(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 ? (long)st.st_size : 0; }

// Moves the contents of src onto the end of dst (or renames it when dst does not exist yet and both
// are on the same store), then removes src. ADIF files: record lines only (dst gets a header if new).
static bool moveInto(const std::string& src, const std::string& dst, bool adif) {
    if (src == dst || !fileExists(src)) return true;
    if (!fileExists(dst) && rename(src.c_str(), dst.c_str()) == 0) return true;
    bool fresh = !fileExists(dst);
    FILE* out = fopen(dst.c_str(), "a");
    if (!out) return false;
    bool ok = true;
    if (adif) {
        if (fresh) ok = fputs(adifHeader().c_str(), out) >= 0;
        adifForEach(src, [&](std::string_view r, int, long) {
            ok = ok && fileWrite(out, r.data(), r.size()) && fputc('\n', out) != EOF;
            return ok;
        });
    } else {
        FILE* in = fopen(src.c_str(), "rb");
        if (in) {
            char buf[1024];
            size_t n;
            while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0) ok = fwrite(buf, 1, n, out) == n;
            fclose(in);
        }
    }
    ok = (fclose(out) == 0) && ok;
    if (ok) remove(src.c_str());
    return ok;
}

// The callsign as it appears in file names: "VE3/AC9HP/P" -> "VE3-AC9HP-P"; no callsign -> NOCALL.
static std::string fileCall(const std::string& call) {
    std::string o;
    for (char ch : upperTrim(call)) o += isalnum((unsigned char)ch) ? ch : '-';
    return o.empty() ? "NOCALL" : o.substr(0, 12);           // SPIFFS names: 31 characters at most
}

std::string App::logFile(bool archive) { std::lock_guard<std::mutex> lk(mtx_); return archive ? archivePath() : logPath(); }
std::string App::unsentFile(int* n) {
    std::lock_guard<std::mutex> lk(mtx_);
    std::lock_guard<std::mutex> nl(netMtx_);
    std::string path = stationFile("unsent.adi");
    remove(path.c_str());
    std::string out = adifHeader();
    int k = 0;
    bool ok = true;
    adifForEach(logPath(), [&](std::string_view r, int, long) {
        if (sent_.contains(sentKey(r))) return true;
        out.append(r.data(), r.size());
        out += "\n";
        k++;
        if (out.size() > 16384) { ok = appendFile(path, out); out.clear(); }   // a long log: a piece at a time
        return ok;
    });
    if (ok && !out.empty()) ok = appendFile(path, out);
    if (n) *n = k;
    return ok ? path : std::string();
}
void App::setReleases(const std::string& stable, const std::string& beta) {
    std::lock_guard<std::mutex> lk(mtx_);
    bool changed = stable != relStable_ || beta != relBeta_;
    relStable_ = stable;
    relBeta_ = beta;
    std::string v, ch;
    if (changed && ver::offer(fwVersion, stable, beta, betaNoticeOn(), v, ch))
        logLine("update available: RigDeck " + v + " (" + ch + "), running " + fwVersion);
}
std::string App::station() { std::lock_guard<std::mutex> lk(mtx_); return station_; }

static const char* const kLogKinds[] = {"log.adi", "archive.adi", "deleted.adi", "sent.txt"};

// Chooses the files of the station callsign now in Settings and loads them. On the way in:
//  - files from before per-station names (log.adi, archive.adi ...) become this station's;
//  - contacts logged while no callsign was set (NOCALL_*) become this station's;
//  - with the card in use, anything logged internally for this station (e.g. while the card was
//    out) is moved onto the card.
void App::logOpen() {
    station_ = fileCall(cfg.call);
    for (const char* k : kLogKinds) {
        bool adif = strcmp(k, "sent.txt") != 0;
        std::string dst = stationFile(k);
        moveInto(dir_ + "/" + k, dst, adif);
        if (station_ != "NOCALL") {
            moveInto(logDir_ + "/NOCALL_" + k, dst, adif);
            if (logOnSd_) moveInto(dir_ + "/NOCALL_" + k, dst, adif);
        }
        if (logOnSd_) moveInto(dir_ + "/" + station_ + "_" + k, dst, adif);
    }
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        syncFile_ = -1;
        syncPending_ = false;
    }
    sentLoad();
    logReload();
    if (!logOnSd_) trashPurge();
    if (logFn) logFn(("log: " + logPath() + " (" + std::to_string(logCount_) + " contacts), archive " + std::to_string(archiveCount_)).c_str());
    wlRefresh();
}

// "CALL|band|mode|date" of a logged contact; the mode is the submode when there is one (FT4).
std::string App::dayKey(std::string_view r) {
    std::string m = upperTrim(adifField(r, "SUBMODE"));
    if (m.empty()) m = upperTrim(adifField(r, "MODE"));
    return upperTrim(adifField(r, "CALL")) + "|" + adifField(r, "BAND") + "|" + m + "|" + adifField(r, "QSO_DATE");
}

// After the files changed (edit, delete, switch): worked-before, counts, the recent list and the
// unsent count, streaming through both files once.
void App::logReload() {
    dxDirty_ = true;                                   // DX hours: worked entities from the files again
    worked_.clear();
    workedDay_.clear();
    names_.clear();
    archiveCount_ = logCount_ = 0;
    HashIndex inArchive;                               // which contacts the archive has (to spot any it lacks)
    auto ownAdd = [this](std::string_view r) {
        std::string nm = adifField(r, "NAME");
        if (!nm.empty()) names_[pstr(upperTrim(adifField(r, "CALL")))] = pstr(nm);
        worked_.bulkAdd(workedKey(adifField(r, "CALL"), adifField(r, "BAND"), workedMode(adifField(r, "MODE"), adifField(r, "SUBMODE"))),
                        (uint32_t)atol(adifField(r, "QSO_DATE").c_str()));
    };
    adifForEach(archivePath(), [&](std::string_view r, int, long) {
        ownAdd(r);
        inArchive.bulkAdd(sentKey(r));
        workedDay_.bulkAdd(dayKey(r));
        archiveCount_++;
        return true;
    });
    inArchive.finish();
    int missing = 0;
    std::deque<PStr> last;
    int unsent = 0;
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        adifForEach(logPath(), [&](std::string_view r, int, long) {
            ownAdd(r);
            logCount_++;
            workedDay_.bulkAdd(dayKey(r));
            if (!inArchive.contains(sentKey(r))) missing++;
            if (!sent_.contains(sentKey(r))) unsent++;
            last.push_back(pstr(r));
            if (last.size() > 30) last.pop_front();
            return true;
        });
    }
    worked_.finish();
    workedDay_.finish();
    recent_.clear();
    for (auto& r : last) recent_.push_back(adifToQso(r));
    unsent_ = unsent;
    archiveBehind_ = missing > 0;
}

// Edit (fields) or delete (fields == nullptr) record idx of the current log or the archive. The
// same record in the other file (identical text) changes with it, so the two stay in step.
// expectCall guards against the list having changed since it was read.
std::string App::logChange(bool archive, int idx, const std::string& expectCall,
                           const std::map<std::string, std::string>* fields) {
    std::string path = archive ? archivePath() : logPath(), other = archive ? logPath() : archivePath();
    std::string orig;
    bool found = false;
    adifForEach(path, [&](std::string_view r, int i, long) {
        if (i != idx) return true;
        orig = sstr(r); found = true;
        return false;
    });
    if (!found || idx < 0) return "That contact is no longer in the log; reload the list";
    if (!expectCall.empty() && strcasecmp(adifField(orig, "CALL").c_str(), expectCall.c_str()))
        return "The log changed since the list was read; reload it";
    std::string repl;
    if (fields) {
        AdifFields f = adifParse(orig);
        bool bandSet = false, freqSet = false;
        for (auto& kv : *fields) {
            std::string name = upperTrim(kv.first), v = kv.second;
            if (name.empty() || name.size() > 40 || name.find_first_of("<>: ") != std::string::npos) return "Bad field name: " + kv.first;
            if (v.find('\n') != std::string::npos || v.find("<EOR>") != std::string::npos || v.find("<eor>") != std::string::npos) return "Bad value for " + name;
            while (!v.empty() && v.back() == ' ') v.pop_back();
            while (!v.empty() && v.front() == ' ') v.erase(0, 1);
            if (name == "CALL" || name == "GRIDSQUARE" || name == "MODE" || name == "SUBMODE" || name == "BAND" ||
                name == "STATION_CALLSIGN" || name == "OPERATOR" || name == "MY_GRIDSQUARE") v = upperTrim(v);
            if (name == "BAND") { for (auto& c : v) c = (char)tolower((unsigned char)c); bandSet = true; }
            if (name == "CALL" && !validCall(v)) return "Not a valid callsign: " + v;
            if (name == "FREQ" && !v.empty()) {
                double mhz = atof(v.c_str());
                if (mhz < 0.1 || mhz > 1300) return "Frequency is in MHz, e.g. 14.074";
                char b[24]; snprintf(b, sizeof b, "%.6f", mhz); v = b;
                freqSet = true;
            }
            if ((name == "QSO_DATE" || name == "QSO_DATE_OFF") && !v.empty() && (v.size() != 8 || v.find_first_not_of("0123456789") != std::string::npos))
                return name + " is YYYYMMDD";
            if ((name == "TIME_ON" || name == "TIME_OFF") && !v.empty() && ((v.size() != 4 && v.size() != 6) || v.find_first_not_of("0123456789") != std::string::npos))
                return name + " is HHMM or HHMMSS (UTC)";
            adifSetField(f, name, v);
        }
        if (freqSet && !bandSet) {                    // keep BAND matching a changed frequency
            for (auto& kv : f) if (kv.first == "FREQ") adifSetField(f, "BAND", bandName((uint64_t)(atof(kv.second.c_str()) * 1e6 + 0.5)));
        }
        if (adifField(adifBuild(f), "CALL").empty()) return "A contact needs a callsign";
        repl = adifBuild(f);
        if (repl == orig) return "";
    }
    auto change = [&](const std::string& file, int at) {
        return adifRewrite(file, [&](std::string_view, int i, std::string& out) {
            if (i != at) return true;
            out = repl;                               // empty = delete
            return false;
        });
    };
    if (change(path, idx) < 0) return "Could not save the log (storage full?)";
    int otherIdx = -1;
    adifForEach(other, [&](std::string_view r, int i, long) { if (r == orig) otherIdx = i; return true; });
    bool inOther = otherIdx >= 0;
    if (inOther) change(other, otherIdx);
    if (!fields) {                                    // into the deleted contacts (internal store: for a week)
        AdifFields f = adifParse(orig);
        int64_t now = clk::valid() ? clk::utcMs() : 0;
        char ts[24] = "0";
        if (now) { time_t t = (time_t)(now / 1000); struct tm tm; gmtime_r(&t, &tm); strftime(ts, sizeof ts, "%Y%m%d%H%M%S", &tm); }
        f.emplace_back("APP_RIGDECK_DELETED", ts);
        f.emplace_back("APP_RIGDECK_FROM", inOther ? "both" : (archive ? "all" : "cur"));
        bool fresh = !fileExists(trashPath());
        appendFile(trashPath(), (fresh ? adifHeader() : std::string()) + adifBuild(f) + "\n");
        if (!logOnSd_) trashPurge();
    }
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        syncOff_ = 0;                                 // the file changed under a "send unsent": start its scan again
    }
    logReload();
    return "";
}

// Deleted contacts carry the time of deletion and the files they came from. On the internal store
// they are dropped after 7 days (only when the clock is known; an entry deleted without a clock
// stays until the clock is set and its week starts then). On the card they are kept for good.
void App::trashPurge() {
    if (!clk::valid() || logOnSd_) return;
    time_t now = (time_t)(clk::utcMs() / 1000);
    char nowTs[24];
    { struct tm tm; gmtime_r(&now, &tm); strftime(nowTs, sizeof nowTs, "%Y%m%d%H%M%S", &tm); }
    auto verdict = [&](std::string_view r) {      // 0 keep, 1 drop, 2 restamp
        std::string d = adifField(r, "APP_RIGDECK_DELETED");
        if (d == "0" || d.size() != 14) return 2;
        QsoRecord q = adifToQso("<QSO_DATE:8>" + d.substr(0, 8) + " <TIME_ON:6>" + d.substr(8) + " <CALL:1>X <EOR>");
        return now * 1000LL - q.startMs > 7LL * 86400000LL ? 1 : 0;
    };
    bool changed = false;
    adifForEach(trashPath(), [&](std::string_view r, int, long) { changed = verdict(r) != 0; return !changed; });
    if (!changed) return;
    int left = adifRewrite(trashPath(), [&](std::string_view r, int, std::string& out) {
        int v = verdict(r);
        if (v == 0) return true;
        if (v == 2) { AdifFields f = adifParse(r); adifSetField(f, "APP_RIGDECK_DELETED", nowTs); out = adifBuild(f); }
        return false;
    });
    if (left == 0) remove(trashPath().c_str());
}

void App::uiTrashNewest(UiLogEntry& e, int& count) {
    std::lock_guard<std::mutex> lk(mtx_);
    trashPurge();
    std::string last;
    count = 0;
    adifForEach(trashPath(), [&](std::string_view r, int, long) { last = sstr(r); count++; return true; });
    e = UiLogEntry();
    if (!count) return;
    std::string_view r = last;
    e.idx = count - 1;
    e.call = adifField(r, "CALL");
    e.date = adifField(r, "QSO_DATE"); e.time = adifField(r, "TIME_ON");
    if (e.date.size() == 8 && e.time.size() >= 4) e.when = e.date.substr(0, 4) + "-" + e.date.substr(4, 2) + "-" + e.date.substr(6, 2) + " " + e.time.substr(0, 2) + ":" + e.time.substr(2, 2);
    e.band = adifField(r, "BAND");
}

// Newest first, at most 100 (the card keeps every deleted contact; the list shows the latest).
std::string App::trashJson() {
    trashPurge();
    std::deque<std::pair<int, PStr>> last;
    int total = 0;
    adifForEach(trashPath(), [&](std::string_view r, int i, long) {
        last.emplace_back(i, pstr(r));
        if (last.size() > 100) last.pop_front();
        total++;
        return true;
    });
    std::string o = "{\"ok\":true,\"total\":" + jnum(total) + ",\"keep\":" + jbool(logOnSd_) + ",\"items\":[";
    for (size_t k = last.size(); k > 0; k--) {
        o += std::string(k == last.size() ? "" : ",") + "{\"i\":" + jnum(last[k - 1].first) + ",\"f\":{";
        bool first = true;
        for (auto& kv : adifParse(last[k - 1].second)) { o += std::string(first ? "" : ",") + jstr(kv.first) + ":" + jstr(kv.second); first = false; }
        o += "}}";
    }
    return o + "]}";
}

// Put rec into an ADIF file after the last contact that started no later than it.
static bool insertByTime(const std::string& path, const std::string& rec) {
    std::string key = adifStartKey(rec);
    int after = -1;
    adifForEach(path, [&](std::string_view r, int i, long) { if (adifStartKey(r) <= key) after = i; return true; });
    bool done = false;
    int n = adifRewrite(path, [&](std::string_view r, int i, std::string& out) {
        if (after == -1 && i == 0) { out = rec + "\n" + sstr(r); done = true; return false; }
        if (i == after) { out = sstr(r) + "\n" + rec; done = true; return false; }
        return true;
    }, "");
    if (n < 0) return false;
    if (!done) {                                       // empty or missing file
        bool fresh = !fileExists(path);
        return appendFile(path, (fresh ? adifHeader() : std::string()) + rec + "\n");
    }
    return true;
}

// Put a deleted contact back where it came from (in time order) and take it off the list.
std::string App::trashRestore(int idx) {
    std::string orig;
    adifForEach(trashPath(), [&](std::string_view r, int i, long) { if (i != idx) return true; orig = sstr(r); return false; });
    if (orig.empty() || idx < 0) return "That contact is no longer in the deleted list";
    AdifFields f = adifParse(orig);
    std::string from = "cur";
    for (auto& kv : f) if (kv.first == "APP_RIGDECK_FROM") from = kv.second;
    adifSetField(f, "APP_RIGDECK_DELETED", "");
    adifSetField(f, "APP_RIGDECK_FROM", "");
    std::string rec = adifBuild(f);
    bool ok = true;
    if (from == "cur" || from == "both") ok = insertByTime(logPath(), rec) && ok;
    if (from == "all" || from == "both") ok = insertByTime(archivePath(), rec) && ok;
    if (!ok) return "Could not save the log (storage full?)";
    int left = adifRewrite(trashPath(), [&](std::string_view, int i, std::string&) { return i != idx; });
    if (left == 0) remove(trashPath().c_str());
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        syncOff_ = 0;
    }
    logReload();
    return "";
}

// One page of a log, newest first: {"total":N,"items":[{"i":index,"f":{"CALL":"..",..}}]}.
// filter (optional) matches the callsign (contains, any case). Two passes over the file: which
// records match, then the page itself.
std::string App::logReadJson(bool archive, int from, int n, const std::string& filter) {
    std::string path = archive ? archivePath() : logPath(), flt = upperTrim(filter);
    std::vector<int, PsAlloc<int>> match;            // file indices that match, oldest first
    int total = 0;
    errno = 0;
    bool opened = adifForEach(path, [&](std::string_view r, int i, long) {
        if (flt.empty()) total++;
        else if (upperTrim(adifField(r, "CALL")).find(flt) != std::string::npos) match.push_back(i);
        return true;
    });
    if (!flt.empty()) total = (int)match.size();
    if (logFn) {
        char b[200];
        snprintf(b, sizeof b, "logread %s: %s, %d record(s) (count %d)%s%s", archive ? "archive" : "current", path.c_str(), total,
                 archive ? archiveCount_ : logCount_, opened ? "" : " - cannot open: ", opened ? "" : strerror(errno));
        logFn(b);
    }
    std::vector<int> want;                             // file index of each item on the page, in page order
    for (int k = std::max(0, from); k < total && k < from + n; k++)
        want.push_back(flt.empty() ? total - 1 - k : match[match.size() - 1 - k]);
    std::map<int, std::string> items;
    if (!want.empty()) {
        int lo = *std::min_element(want.begin(), want.end()), hi = *std::max_element(want.begin(), want.end());
        std::set<int> wanted(want.begin(), want.end());
        adifForEach(path, [&](std::string_view r, int i, long) {
            if (i > hi) return false;
            if (i < lo || !wanted.count(i)) return true;
            std::string o = "{\"i\":" + jnum(i) + ",\"f\":{";
            bool first = true;
            for (auto& kv : adifParse(r)) { o += std::string(first ? "" : ",") + jstr(kv.first) + ":" + jstr(kv.second); first = false; }
            items[i] = o + "}}";
            return true;
        });
    }
    std::string o = "{\"ok\":true,\"total\":" + jnum((long long)total) + ",\"items\":[";
    bool first = true;
    for (int i : want) {
        auto it = items.find(i);
        if (it == items.end()) continue;
        o += std::string(first ? "" : ",") + it->second;
        first = false;
    }
    return o + "]}";
}

// Every RigDeck log file of every station on the log store (and old ones left internally).
int App::eraseAllLogs() {
    auto isLog = [](const std::string& n) {
        auto ends = [&](const char* s) { size_t l = strlen(s); return n.size() >= l && n.compare(n.size() - l, l, s) == 0; };
        if (n == "log.adi" || n == "archive.adi" || n == "deleted.adi" || n == "sent.txt") return true;
        size_t u = n.find('_');
        if (u == std::string::npos || u == 0) return false;
        std::string rest = n.substr(u + 1);
        return rest == "log.adi" || rest == "archive.adi" || rest == "sent.txt" || rest.compare(0, 7, "deleted") == 0 ||
               ends(".adi.tmp");
    };
    int removed = 0;
    std::vector<std::string> dirs = {logDir_};
    if (logOnSd_) dirs.push_back(dir_);
    for (auto& d : dirs) {
        std::vector<std::string> names;
        if (DIR* dp = opendir(d.c_str())) {
            while (struct dirent* e = readdir(dp)) {
                std::string n = e->d_name;
                size_t sl = n.rfind('/');                 // SPIFFS can report names with a leading '/'
                if (sl != std::string::npos) n = n.substr(sl + 1);
                if (isLog(n)) names.push_back(n);
            }
            closedir(dp);
        }
        for (auto& n : names) if (remove((d + "/" + n).c_str()) == 0) removed++;
    }
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        sent_.clear();
        netQ_.clear();
        syncFile_ = -1;
        syncPending_ = false;
    }
    recent_.clear();
    worked_.clear();
    workedDay_.clear();
    names_.clear();
    logCount_ = archiveCount_ = 0;
    unsent_ = 0;
    archiveBehind_ = false;
    return removed;
}

// Free space on both stores (and a rough count of contacts that still fit where the log is). The
// card's first free-space query can take a moment, so this runs on the network thread.
void App::storRefresh() {
    storMono_ = clk::monoMs();
    if (!fsInfo) return;
    uint64_t t = 0, u = 0;
    if (fsInfo(false, t, u)) { intTotal_ = t; intUsed_ = u; }
    bool sd = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        sd = logOnSd_;
    }
    if (sd && fsInfo(true, t, u)) { sdTotal_ = t; sdUsed_ = u; }
    uint64_t total = sd ? sdTotal_.load() : intTotal_.load(), used = sd ? sdUsed_.load() : intUsed_.load();
    std::lock_guard<std::mutex> lk(mtx_);
    long per = 330;                                     // bytes per contact in one file, from the archive when it has a few
    if (archiveCount_ >= 20) per = std::max(150L, fileSize(archivePath()) / archiveCount_);
    // Each contact goes into two files; SPIFFS also needs some room to work in.
    long long room = (long long)(total > used ? total - used : 0) - (sd ? 1048576LL : (long long)(total / 20));
    long left = total ? (long)std::max(0LL, room / (2 * per)) : -1;
    left_ = left;
    bool low = left >= 0 && left < 200;
    if (low && !lowWarned_)
        status("Log storage almost full: room for about " + std::to_string(left) + " more contacts. Download the logs and clear them" +
               (sd ? std::string(", or use a bigger card.") : std::string(", or put a microSD card in (the log moves onto it at the next start).")));
    lowWarned_ = low;
}

void App::syncSeq() {
    radio.pttMethod = cfg.radioType == 5 && cfg.pttMethod == PTT_CAT ? PTT_VOX : cfg.pttMethod;   // no CAT: VOX unless a line is set
    seq.myCall = cfg.call;
    seq.myGrid = cfg.grid;
    seq.cqTag = cfg.cqTag;
    seq.confirmEach = cfg.confirmQso != 0;
    seq.autoStop = cfg.deadman && inet_ == 0;
    if (!seq.confirmEach && seq.waitNext) seq.nextQso();          // switched off while waiting: carry on
    seq.opMode = cfg.opMode;
    seq.maxRetries = cfg.maxRetries;
    seq.cqParity = cfg.cqParity;
    seq.useRR73 = cfg.useRR73 != 0;
    if (seqDnw_ != cfg.dnw) { seqDnw_ = cfg.dnw; seq.doNotWork = parseCallList(cfg.dnw); }
    seq.prioOn = cfg.prioOn != 0;
    if (seqPrio_ != cfg.prio) { seqPrio_ = cfg.prio; seq.prio = parsePrio(cfg.prio); }
    seq.dxKm = cfg.dxKm;
    seq.multiN = cfg.ftMulti && ftSlotted(mode_) ? cfg.ftMultiN : 1;
}

void App::status(const std::string& s) { status_ = s; }
void App::logLine(const std::string& s) { if (logFn) logFn(s.c_str()); }

void App::setNetInfo(const std::string& s) {
    std::lock_guard<std::mutex> lk(mtx_);
    netInfo_ = s;
}
void App::qrzAnswer(const std::string& call, const std::string& name, bool answered) {
    std::lock_guard<std::mutex> lk(mtx_);
    qrzAsked_.erase(call);
    if (!answered) return;                              // no answer (no internet, too slow): may be asked again later
    if (qrzNames_.size() >= 500) qrzNames_.erase(qrzNames_.begin());
    qrzNames_[pstr(call)] = pstr(name);
}

void App::setStaStatus(const StaStatus& s) {
    std::lock_guard<std::mutex> lk(mtx_);
    sta_ = s;
}
void App::setWifiChip(const std::string& ver, const std::string& upd) {
    std::lock_guard<std::mutex> lk(mtx_);
    wchipVer_ = ver;
    wchipUpd_ = upd;
}
void App::note(const std::string& msg) {
    std::lock_guard<std::mutex> lk(mtx_);
    status_ = msg;
    if (logFn) logFn(msg.c_str());
}
void App::setWifiChipUpd(const std::string& upd) {
    std::lock_guard<std::mutex> lk(mtx_);
    wchipUpd_ = upd;
    if (!upd.empty()) status_ = upd;                 // also on the touch screen's status line
}
void App::setOtaStatus(const std::string& msg) {
    std::lock_guard<std::mutex> lk(mtx_);
    otaUpd_ = msg;
    if (!msg.empty()) status_ = msg;
}
App::StaStatus App::staStatus() {
    std::lock_guard<std::mutex> lk(mtx_);
    return sta_;
}

// ---- receive ------------------------------------------------------------------------------------
void App::rxAudio48k(const int16_t* s, size_t n) {
    int peak = rxPeak_.load() * 9 / 10;
    for (size_t i = 0; i < n; i++) { int a = abs(s[i]); if (a > peak) peak = a; }
    rxPeak_ = peak;
    float buf[256];
    while (n > 0) {
        size_t chunk = n > 960 ? 960 : n;
        size_t n12 = dec_.process(s, chunk, buf);
        s += chunk;
        n -= chunk;
        spec_.feed(buf, n12);
        audioKeep(buf, n12);
        recKeep(buf, n12, false);
        // The plain CW decoder runs beside the slotted modems: in FT-CW mode (listening on the
        // tapped tone) and whenever the radio itself is in CW (the SSB/CW logger page).
        bool cwDecRun = !txOn_.load() && mode_ != DM_PSK31 && mode_ != DM_APRS &&
                        (mode_ == DM_CW || radio.mode.load() == 3 || radio.mode.load() == 7 ||
                         (!radio.connected() && cfg.dialMode == 3));
        if (cwDecRun) {
            if (cwDecFreqDirty_.exchange(false)) cwDec_.setFreq((float)cwDecFreq_.load());
            std::string out;
            cwDec_.process(buf, n12, out);
            std::lock_guard<std::mutex> lk(mtx_);
            // the decoder's readings, copied for the screens and the web page (they read under mtx_;
            // the decoder itself runs here, outside it)
            cwDecWpm_ = cwDec_.wpm(); cwDecAfc_ = cwDec_.freq(); cwDecQ_ = cwDec_.quality(); cwDecKey_ = cwDec_.keyDown();
            if (!out.empty()) {
                cwDecText_ += out;
                cwDecSeq_ += (uint32_t)out.size();
                if (cwDecText_.size() > 4000) cwDecText_.erase(0, cwDecText_.size() - 3000);
            }
        }
        if (mode_ == DM_PSK31) {
            if (pskFreqDirty_.exchange(false)) pskRx_.setFreq((float)pskFreq_.load());
            std::string out;
            pskRx_.process(buf, n12, out);
            if (!out.empty()) {
                std::lock_guard<std::mutex> lk(mtx_);
                pskText_ += out;
                pskSeq_ += (uint32_t)out.size();
                if (pskText_.size() > 4000) pskText_.erase(0, pskText_.size() - 3000);
            }
        } else if (mode_ == DM_JTTY) {
            if (jttyFreqDirty_.exchange(false)) jttyRx_.setFreq((float)jttyFreq_.load());
            std::string out;
            if (!txOn_.load()) jttyRx_.process(buf, n12, out);   // (not our own signal)
            if (!out.empty()) {
                std::lock_guard<std::mutex> lk(mtx_);
                jttyText_ += out;
                jttySeq_ += (uint32_t)out.size();
                if (jttyText_.size() > 4000) jttyText_.erase(0, jttyText_.size() - 3000);
            }
        } else if (mode_ == DM_APRS) aprsRx(buf, n12);
        else ftxRx(buf, n12);
    }
}

// mu-law (G.711) of a sample scaled to +-1.0.
static uint8_t muLaw(float f) {
    int x = (int)(f * 32767.0f);
    if (x > 32635) x = 32635;
    if (x < -32635) x = -32635;
    int sign = x < 0 ? 0x80 : 0;
    if (x < 0) x = -x;
    x += 132;
    int exp = 7;
    for (int m = 0x4000; exp > 0 && !(x & m); m >>= 1) exp--;
    int mant = (x >> (exp + 3)) & 0x0F;
    return (uint8_t)~(sign | (exp << 4) | mant);
}

void App::audioKeep(const float* s, size_t n) {
    if (audUntil_.load() < clk::monoMs()) return;                  // nobody listening
    std::lock_guard<std::mutex> lk(audMtx_);
    const size_t cap = 12000 * 4;                                  // 4 s
    if (aud_.size() != cap) aud_.assign(cap, 0xFF);
    for (size_t i = 0; i < n; i++) aud_[(audEnd_ + i) % cap] = muLaw(s[i] * 4.0f);   // decoder input sits low: lift it
    audEnd_ += (uint32_t)n;
}

void App::recKeep(const float* s, size_t n, bool sub) {
    if (sub != (cfg.aprsSub && mode_ != DM_APRS)) return;          // only the receiver APRS listens on
    std::lock_guard<std::mutex> lk(recMtx_);
    const size_t cap = (size_t)kRecSec * 12000;
    if (rec_.size() != cap) {
        if (recNoRam_) return;
        if (haveRam && !haveRam(cap * 2 + 2 * 1024 * 1024)) { recNoRam_ = true; return; }   // (asked once)
        rec_.assign(cap, 0);
        recEnd_ = 0;
    }
    for (size_t i = 0; i < n; i++) {
        float v = s[i] * 32767.0f;
        rec_[(size_t)((recEnd_ + i) % cap)] = (int16_t)(v > 32767.0f ? 32767 : v < -32767.0f ? -32767 : lrintf(v));
    }
    recEnd_ += n;
}

std::string App::audioSave(std::string& err) {
    if (!logOnSd_) { err = "no microSD card"; return ""; }
    const size_t cap = (size_t)kRecSec * 12000;
    std::vector<int16_t> snap;
    {   // copied in pieces so the audio task is never held for long: it writes past the newest sample, and the
        // oldest pieces are copied first, long before it gets to them again
        uint64_t end, have;
        { std::lock_guard<std::mutex> lk(recMtx_); if (rec_.size() != cap || !recEnd_) { err = recNoRam_ ? "not enough memory for the recorder" : "no audio yet"; return ""; } end = recEnd_; }
        have = end < cap ? end : cap;
        snap.resize((size_t)have);
        for (size_t c = 0; c < have; c += 16384) {
            size_t m = have - c < 16384 ? (size_t)(have - c) : 16384;
            std::lock_guard<std::mutex> lk(recMtx_);
            for (size_t i = 0; i < m; i++) snap[c + i] = rec_[(size_t)((end - have + c + i) % cap)];
        }
    }
    time_t t = (time_t)(clk::utcMs() / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    char name[40];
    strftime(name, sizeof name, "rxaudio_%Y%m%d_%H%M%S.wav", &tm);
    const std::string dir = textLogDir(), path = dir + "/" + name;
    uint32_t bytes = (uint32_t)snap.size() * 2;
    uint8_t h[44];
    auto put32 = [&](int o, uint32_t v) { for (int k = 0; k < 4; k++) h[o + k] = (uint8_t)(v >> (8 * k)); };
    auto put16 = [&](int o, uint16_t v) { h[o] = (uint8_t)v; h[o + 1] = (uint8_t)(v >> 8); };
    memcpy(h, "RIFF", 4); put32(4, 36 + bytes); memcpy(h + 8, "WAVEfmt ", 8); put32(16, 16); put16(20, 1); put16(22, 1);
    put32(24, 12000); put32(28, 24000); put16(32, 2); put16(34, 16); memcpy(h + 36, "data", 4); put32(40, bytes);
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { err = "could not write the card"; return ""; }
    bool ok = fwrite(h, 1, sizeof h, f) == sizeof h;               // (fwrite only: see CLAUDE.md, File writing)
    for (size_t c = 0; ok && c < snap.size(); c += 16384) {
        size_t m = snap.size() - c < 16384 ? snap.size() - c : 16384;
        ok = fwrite(snap.data() + c, 2, m, f) == m;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) { remove(path.c_str()); err = "could not write the card"; return ""; }
    std::vector<std::string> old;                                  // keep the newest kRecFiles
    if (DIR* d = opendir(dir.c_str())) {
        while (struct dirent* e = readdir(d)) { std::string n = e->d_name; if (n.rfind("rxaudio_", 0) == 0 && n.size() > 4 && n.compare(n.size() - 4, 4, ".wav") == 0) old.push_back(n); }
        closedir(d);
    }
    std::sort(old.begin(), old.end());
    for (size_t i = 0; i + kRecFiles < old.size(); i++) remove((dir + "/" + old[i]).c_str());
    if (logFn) logFn(("Audio saved: " + std::string(name) + " (" + std::to_string(snap.size() / 12000) + " s)").c_str());
    return name;
}

uint32_t App::audioRead(uint32_t from, std::vector<uint8_t>& out, size_t maxBytes) {
    if (audUntil_.load() < clk::monoMs() && logFn) logFn("Listen: a web page started listening");
    audUntil_ = clk::monoMs() + 3000;
    std::lock_guard<std::mutex> lk(audMtx_);
    out.clear();
    if (aud_.empty()) return audEnd_;
    const uint32_t cap = (uint32_t)aud_.size();
    uint32_t avail = audEnd_ - from;
    if (from == 0 || avail > cap) avail = std::min<uint32_t>(audEnd_, 3600);   // new listener or too far behind
    if (avail > maxBytes) avail = (uint32_t)maxBytes;
    uint32_t start = audEnd_ - avail;
    out.resize(avail);
    for (uint32_t i = 0; i < avail; i++) out[i] = aud_[(start + i) % cap];
    return audEnd_;
}

void App::ftxRx(const float* s, size_t n) {
    const bool cw = mode_ == DM_CW;
    if (cw && cwWpmInUse_ != cfg.cwWpm) reinit_ = true;             // speed changed in Settings
    if (reinit_) {
        if (mon_[0].busy || mon_[1].busy || cwMon_[0].busy || cwMon_[1].busy) return;
        bool ft2 = mode_ == DM_FT2, ft4 = mode_ == DM_FT4 || ft2;
        // Two slot buffers of ~240 kB each; ft8_lib does not check its allocations, so ask first.
        if (haveRam && !haveRam(600 * 1024)) { memFail = true; return; }
        if (cw) {
            if (!cwMon_[0].init(cfg.cwWpm) || !cwMon_[1].init(cfg.cwWpm)) { memFail = true; return; }
            cwWpmInUse_ = cfg.cwWpm;
        } else if (!mon_[0].init(ft4, ft2) || !mon_[1].init(ft4, ft2)) { memFail = true; return; }
        memFail = false;
        reinit_ = false;
        curSlot_ = -1;
    }
    if (!clk::valid()) return;
    const int64_t L = slotLen();
    int64_t now = clk::utcMs(), slot = now / L, tIn = now - slot * L;
    FtxMonitor& m = mon_[slot & 1];
    CwMonitor& cm = cwMon_[slot & 1];
    if (slot != curSlot_) {
        curSlot_ = slot;
        triggered_ = false;
        slotRx_ = !(cw ? cm.busy.load() : m.busy.load()) && slot != txSlot_.load();
        if (slotRx_) { if (cw) cm.reset(); else m.reset(); }
        size_t keep = (size_t)(tIn * 12);                           // samples that belong to the new slot
        if (keep < n) { s += n - keep; n = keep; }
    }
    if (slot == txSlot_.load()) slotRx_ = false;                    // we transmit in this slot
    if (!slotRx_ || triggered_) return;
    if (cw) cm.feed(s, n); else m.feed(s, n);
    // Start decoding as soon as a full-length transmission (plus some timing slack) is in, so the
    // reply is ready before the next slot begins.
    // (FT2: 0.25 s + 2.52 s of signal)
    const int64_t trig = mode_ == DM_FT4 ? 6000 : mode_ == DM_FT2 ? 3000 : 13600;
    if (tIn >= trig) {
        triggered_ = true;
        if (cw) cm.busy = true; else m.busy = true;
        std::lock_guard<std::mutex> lk(jobMtx_);
        jobCw_ = cw;
        jobSlot_ = slot;
        jobPending_ = true;
        jobCv_.notify_one();
    }
}

bool App::decodeOnce() {
    int64_t slot;
    bool cw;
    {
        std::lock_guard<std::mutex> lk(jobMtx_);
        if (!jobPending_) return false;
        slot = jobSlot_;
        cw = jobCw_;
        jobPending_ = false;
        decoding_ = true;
    }
    std::vector<Decode> out;
    std::string dxForLog;
    int64_t t0 = clk::monoMs();
    if (cw) { cwMon_[slot & 1].decode(out); cwMon_[slot & 1].busy = false; }
    else { mon_[slot & 1].decode(out); mon_[slot & 1].busy = false; }
    decodeMs_ = (int)(clk::monoMs() - t0);
    if (decodeMs_ > 2500 && logFn) logFn(("decoding took " + std::to_string(decodeMs_) + " ms (" + std::to_string(out.size()) + " decodes)").c_str());
    {
        std::lock_guard<std::mutex> lk(mtx_);
        for (auto& d : out) {
            d.id = ++nextId_;
            d.slotMs = slot * slotLen();
            d.parity = (int)(slot & 1);
            decodes_.push_back({d.id, d.slotMs, d.parity, d.snr, d.dt, d.freq, pstr(d.text)});
        }
        while (decodes_.size() > 150) decodes_.pop_front();
        syncSeq();
        seq.onDecodes(out, (int)(slot & 1));
        dxForLog = seq.dxCall;
    }
    if (logFn && !cfg.call.empty()) {                              // messages to us or from the station we work, for the log
        for (const auto& d : out) {
            std::string t = " " + d.text + " ";
            if (t.find(" " + cfg.call + " ") == std::string::npos && t.find(" <" + cfg.call + "> ") == std::string::npos &&
                (dxForLog.empty() || t.find(" " + dxForLog + " ") == std::string::npos)) continue;
            char b[160];
            snprintf(b, sizeof b, "RX %+03d dB %+.1f s %4d Hz: %s", d.snr, d.dt, (int)d.freq, d.text.c_str());
            logFn(b);
        }
    }
    decoding_ = false;
    return true;
}

void App::decodeLoop() {
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(jobMtx_);
            jobCv_.wait(lk, [this] { return jobPending_; });
        }
        decodeOnce();
    }
}

// ---- transmit -----------------------------------------------------------------------------------
void App::startTx(int gen) {
    gen_ = gen;
    genStarted_ = false;
    genDone_ = false;
    haltReq_ = false;
    pttOnMono_ = clk::monoMs();
    alcStartTx();
    radio.ptt(true);
    txState_ = ST_TX;
    txOn_ = true;                                   // audio thread switches to the transmit stream
}

// ---- automatic TX audio level from the radio's ALC meter ----------------------------------------
// Keep the radio's ALC inside its zone, out of the red: overdriving it compresses the audio, which
// widens the signal and spreads splatter. Icom (and FTX-1) ALC meters read 0..255 with 120 = the top
// of the ALC zone. While transmitting, every reading (about every 0.4 s) past the zone turns the
// audio down; a transmission that stays well inside the zone lets it rise again, never past the
// Settings maximum or just below the last level that went into the red. Remembered per band.
float App::txLevelNow() const {
    if (radio.proto.load() == RP_QMX) return 100.0f;              // see txAudio48k
    return cfg.autoAlc ? txGain_.load() : (float)cfg.txLevel;
}

void App::alcStartTx() {
    alcBand_ = std::string(radio.modelName()) + " " + (subTxNow_ ? std::string("APRS on SUB") : bandName(radio.freq.load()));   // each radio has its own levels
    auto it = alcLevel_.find(alcBand_);
    float g = it != alcLevel_.end() ? it->second.level : (float)cfg.txLevel;
    txGain_ = std::min(g, (float)cfg.txLevel);
    alcSeen_ = radio.alcSeq.load();
    alcMax_ = 0;
    poMax_ = 0;
    alcReads_ = 0;
    alcHot_ = 0;
    alcCut_ = false;
    alcRd_.clear();
    if (!alcAdjusts()) return;                                     // FT-CW / PSK31: the band's FT8 level, unchanged
}

// Automatic TX audio level. The radio's ALC meter is read about every 0.4 s while transmitting.
// Decisions are made once per transmission from the whole set of readings (its upper quartile),
// not on single readings: one jumpy reading - or the spikes that Morse keying makes on every
// key-down - must not move the level. Only a reading deep in the red twice in a row cuts at once.
// FT-CW and PSK31 have no steady envelope, so they use the FT8 level learned for the band and do
// not change it. If lowering the audio does not lower the ALC (the radio's own settings hold it
// up, e.g. a low RF power setting), RigDeck stops lowering and says so instead of going to zero.
void App::alcTick(int64_t mono) {
    if (!txOn_ || mono - pttOnMono_ < 800) return;
    uint32_t seq = radio.alcSeq.load();
    if (seq == alcSeen_) return;
    alcSeen_ = seq;
    if (!genStarted_) return;                                      // no audio yet: ALC says nothing
    int a = radio.alc.load();
    alcMax_ = std::max(alcMax_, a);
    poMax_ = std::max(poMax_, radio.po.load());
    alcReads_++;
    if (alcRd_.size() < 128) alcRd_.push_back(a);
    if (!alcAdjusts()) return;
    alcHot_ = a > 180 ? alcHot_ + 1 : 0;
    if (alcHot_ >= 2 && !alcCut_) {                                // deep in the red: do not wait for the end
        auto& L = alcLevel_[alcBand_];
        if (!L.stuck) {
            float g = txGain_.load();
            txGain_ = std::max(alcFloor(), g * 0.8f);
            alcCut_ = true;
        }
    }
}

bool App::alcAdjusts() const {
    int m = mode_.load();
    return cfg.autoAlc && radio.proto.load() != RP_QMX && (ftSlotted(m) || m == DM_JTTY) && gen_ != GEN_APRS && gen_ != GEN_VOICE;
}
float App::alcFloor() const { return std::max(2.0f, cfg.txLevel * 0.12f); }

void App::alcEndTx() {
    std::vector<int> r = alcRd_;
    alcRd_.clear();
    int q75 = 0;
    if (!r.empty()) { std::sort(r.begin(), r.end()); q75 = r[(r.size() * 3) / 4]; }
    if (logFn) {
        char b[200];
        if (radio.proto.load() == RP_QMX)          // full-scale audio on purpose; the QMX reports no ALC or power
            snprintf(b, sizeof b, "TX end %s: audio full scale (QMX: power is set on the radio)", alcBand_.c_str());
        else
            snprintf(b, sizeof b, "TX end %s: audio %.1f %% (max %d %%, auto %s), ALC max %d, upper quartile %d /255 over %d readings, Po max %d/255",
                     alcBand_.c_str(), txLevelNow(), cfg.txLevel, alcAdjusts() ? "on" : "off", alcMax_, q75, alcReads_, poMax_);
        logFn(b);
    }
    // PTT by a serial line (or VOX) while the radio kept answering that it was receiving: wrong PTT method,
    // e.g. an IC-705 left on "serial RTS" after another radio.
    const int pm = radio.pttMethod.load();
    if (pm != PTT_CAT && radio.txSaidOff.load() >= 2 && radio.txSaidOn.load() == 0) {
        static const char* nm[] = {"CAT command", "serial RTS", "serial DTR", "VOX"};
        std::string m = std::string("The radio did not transmit: PTT is set to ") + (pm >= 0 && pm < 4 ? nm[pm] : "?") +
                        ". Check Settings, Radio, PTT (CAT command for most radios).";
        status(m);
        if (logFn) logFn(m.c_str());
    }
    if (!alcAdjusts() || alcBand_.empty() || !genStarted_ || r.size() < 5) return;
    auto& L = alcLevel_[alcBand_];
    float mx = (float)cfg.txLevel;
    if (L.ceiling <= 0) L.ceiling = mx;
    float g = txGain_.load(), before = L.level > 0 ? L.level : g;
    std::string note;
    if (q75 > 115 && !L.stuck) {
        // Did the last cut do anything? If the audio went down 10 % or more and the ALC stayed
        // about where it was, the ALC is not following the audio: stop lowering.
        if (L.cutFrom > 0 && g <= L.cutFrom * 0.9f && q75 >= L.cutAlc - 8) {
            L.stuck = true;
            note = "The radio's ALC stays high whatever the TX audio level (check its RF power, compressor and USB MOD level); audio kept at " +
                   std::to_string((int)lroundf(g)) + " %";
        } else {
            float f = q75 > 180 ? 0.8f : q75 > 140 ? 0.88f : 0.94f;
            if (L.cutFrom <= 0) { L.cutFrom = before; L.cutAlc = q75; }   // where this run of cuts started
            if (!alcCut_) g = std::max(alcFloor(), g * f);         // (otherwise a mid-transmission cut already happened)
            L.ceiling = std::min(L.ceiling, before);
            note = "TX audio lowered to " + std::to_string((int)lroundf(g)) + " % to keep the radio's ALC out of the red";
        }
    } else if (q75 > 115) {
        g = before;                                                // stuck: hold the level
    } else {
        if (q75 < 70 && !alcCut_) g = std::min({g * 1.06f, L.ceiling, mx});
        L.cutFrom = 0;
        L.stuck = false;
        L.ceiling = std::min(mx, L.ceiling * 1.02f + 0.1f);       // a ceiling can recover
    }
    txGain_ = g;
    bool changed = fabsf(L.level - g) >= 0.5f || !note.empty();
    L.level = g;
    if (changed) alcSave();                                        // kept across restarts (only when it moved, to spare the flash)
    if (!note.empty()) { status(note); if (logFn) logFn(note.c_str()); }
}

// Learned levels: one line per radio and band, "<radio> <band>|<level>|<ceiling>".
std::string App::alcPath() const { return dir_ + "/alc.txt"; }
void App::alcLoad() {
    alcLevel_.clear();
    FILE* f = fopen(alcPath().c_str(), "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char* a = strchr(line, '|');
        if (!a) continue;
        *a = 0;
        AlcLevel L;
        if (sscanf(a + 1, "%f|%f", &L.level, &L.ceiling) == 2 && L.level >= 1 && L.level <= 100) alcLevel_[line] = L;
    }
    fclose(f);
}
void App::alcSave() {
    FILE* f = fopen(alcPath().c_str(), "w");
    if (!f) return;
    for (auto& kv : alcLevel_)
        if (kv.second.level > 0) fprintf(f, "%s|%.1f|%.1f\n", kv.first.c_str(), kv.second.level, kv.second.ceiling);
    fclose(f);
}

std::string App::micData(const int16_t* pcm, size_t n) {
    if (!cfg.talkOn) return "Talk is off (Settings, Radio: Talk)";
    if (!usbSerial || !usbAudio) return "Radio not connected";
    int rm = radio.mode.load();
    if (rm != 0 && rm != 1 && rm != 2 && rm != 5) return "Radio is not in a voice mode (LSB, USB, AM or FM)";
    if (txOn_ && gen_ != GEN_VOICE) return "not while transmitting";
    if (micRing_.empty()) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (micRing_.empty()) micRing_.resize(MIC_N);
    }
    uint32_t w = micW_.load(), r = micR_.load();
    if (!micReq_.load() && !txOn_) { micFrom_ = w; micR_ = w; r = w; }   // a new Talk: nothing left over from the last one
    for (size_t i = 0; i < n && w - r < MIC_N; i++) micRing_[w++ % MIC_N] = pcm[i];   // more than 2 s behind: dropped
    micW_ = w;
    micLastMono_ = clk::monoMs();
    if (!micReq_.exchange(true)) logLine("Talk: audio from the page, transmitting");
    return "";
}

void App::stopTx(const char* why) {
    if (txOn_) alcEndTx();
    txOn_ = false;
    radio.ptt(false);                               // (after APRS on SUB: FT0, MAIN the transmit side again)
    radio.txSub = false;
    subTxNow_ = false;
    pttOffRepeat_ = clk::monoMs() + 300;            // belt and braces: send "receive" a second time
    txState_ = ST_IDLE;
    tuneReq_ = false;
    if (why && *why) status(why);
}

void App::txAudio48k(int16_t* out, size_t n) {
    // 100 % = just under full scale. The QMX makes RF from the audio's frequency, not its level, and
    // only keys up when the audio is above ~80 % of full scale (its "Rise threshold"), so it always
    // gets full level; its power is set on the QMX itself.
    const float amp = txLevelNow() * 320.0f;
    if (gen_ == GEN_FTX) {
        if (!genStarted_.exchange(true)) {
            // Align to the clock: negative = wait for the nominal start (slot + 0.5 s),
            // positive = we are late, begin part-way into the message.
            int64_t pos = (clk::utcMs() - txStartUtc_.load()) * 48;
            if (txCw_) cwSynth_.seek(pos); else { synth_.seek(pos); for (int k = 0; k < xSynthN_; k++) xsynth_[k].seek(pos); }
        }
        if (txCw_) {
            for (size_t i = 0; i < n; i++) out[i] = (int16_t)(amp * cwSynth_.next());
            if (cwSynth_.pos() >= cwSynth_.totalSamples() && !genDone_) { genDoneMono_ = clk::monoMs(); genDone_ = true; }
        } else {
            if (xSynthN_ == 0) for (size_t i = 0; i < n; i++) out[i] = (int16_t)(amp * synth_.next());
            else {                                                 // several signals: equal shares of the level
                float a = amp / (float)(xSynthN_ + 1);
                for (size_t i = 0; i < n; i++) {
                    float v = synth_.next();
                    for (int k = 0; k < xSynthN_; k++) v += xsynth_[k].next();
                    out[i] = (int16_t)(a * v);
                }
            }
            if (synth_.pos() >= synth_.totalSamples() && !genDone_) { genDoneMono_ = clk::monoMs(); genDone_ = true; }
        }
    } else if (gen_ == GEN_TUNE) {
        float dphi = 2 * kPi * cfg.txFreq / 48000.0f;
        for (size_t i = 0; i < n; i++) {
            out[i] = (int16_t)(amp * sinf(tunePhase_));
            tunePhase_ += dphi;
            if (tunePhase_ > 2 * kPi) tunePhase_ -= 2 * kPi;
        }
    } else if (gen_ == GEN_VOICE) {
        // Phone microphone: 8 kHz -> 48 kHz by straight lines between samples (the radio's SSB filter takes off
        // what that leaves above 3 kHz). Starts once 0.2 s is buffered and buffers again after running dry, so
        // the gaps of a Wi-Fi link come out as short pauses instead of crackle.
        const float g = cfg.micLevel / 100.0f;
        uint32_t w = micW_.load(), r = micR_.load();
        if (!micPlaying_ && w - r >= 1600) { micPlaying_ = true; genStarted_ = true; }
        for (size_t i = 0; i < n; i++) {
            if (!micPlaying_) { out[i] = 0; continue; }
            micPhase_ += 1.0f / 6;
            if (micPhase_ >= 1) {
                micPhase_ -= 1;
                micPrev_ = micCur_;
                if (r != w) micCur_ = micRing_[r++ % MIC_N];
                else { micCur_ = 0; micPlaying_ = false; }
            }
            float v = (micPrev_ + (micCur_ - micPrev_) * micPhase_) * g;
            out[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
        }
        micR_ = r;
    } else if (gen_ == GEN_JTTY) {
        for (size_t i = 0; i < n; i++) out[i] = (int16_t)(amp * jttySynth_.next());
        if (jttySynth_.pos() >= jttySynth_.totalSamples() && !genDone_) { genDoneMono_ = clk::monoMs(); genDone_ = true; }
    } else if (gen_ == GEN_APRS) {
        const float a = cfg.aprsLevel * 320.0f;                       // its own level: FM deviation, not SSB drive
        for (size_t i = 0; i < n; i++) out[i] = (int16_t)(a * aprsMod_.next());
        if (aprsMod_.done() && !genDone_) { genDoneMono_ = clk::monoMs(); genDone_ = true; }
    } else {
        for (size_t i = 0; i < n; i++) out[i] = (int16_t)(amp * pskTx_.next());
        if (pskTx_.done() && !genDone_) { genDoneMono_ = clk::monoMs(); genDone_ = true; }
    }
}

int64_t App::macroMs(const std::string& text) const {
    int wpm = radio.keySpeed.load();                                   // the radio's keyer speed if it reported one
    if (wpm <= 0) wpm = cfg.keyWpm > 0 ? cfg.keyWpm : 20;
    return cwt::totalMs(cwt::play(upperTrim(text), wpm, wpm, 0));
}

void App::stopRepeat(const char* why) {
    if (rptText_.empty()) return;
    if (why) logLine(std::string("CW repeat stopped after ") + std::to_string(rptDone_) + "/" + std::to_string(rptN_) + ": " + why);
    rptText_.clear();
    rptLeft_ = rptDone_ = rptN_ = 0;
    rptNext_ = 0;
}

// Settings txKeep: Enable TX is remembered on the card (txon.txt) each time it changes, and after a restart or an
// update turned back on once the clock is set and the radio is connected (within 10 min, else left off). Anything
// that turned it off for safety (USB link lost twice, TX watchdog, the operator) is remembered as off.
void App::txKeepTick(int64_t mono) {
    if (txKeepPending_) {
        if (mono > txKeepUntil_) {
            txKeepPending_ = false;
            logLine("Enable TX not turned back on after the restart: clock or radio not ready within 10 min");
        } else if (clk::valid() && usbSerial && usbAudio && validCall(cfg.call) && validGrid(cfg.grid)) {
            txKeepPending_ = false;
            if (cfg.txKeep && !seq.txEnabled) {
                seq.txEnabled = true;
                seq.waitNext = false;
                syncSeq();
                logLine("Enable TX turned back on after the restart (Settings: keep Enable TX on after a restart)");
                status("Enable TX back on after the restart");
            }
        }
        return;                                                    // the file keeps "on" until then
    }
    if (mono < txKeepHoldUntil_) return;                           // restarting / updating: keep what was before
    int st = seq.txEnabled ? 1 : 0;
    if (st == txKeepState_) return;
    txKeepState_ = st;
    std::string p = dir_ + "/txon.txt";
    int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { if (write(fd, st ? "1\n" : "0\n", 2) != 2) {} close(fd); }
}

void App::tick() {
    radio.poll();
    int64_t mono = clk::monoMs();
    std::lock_guard<std::mutex> lk(mtx_);
    if (!touchExt_ && radio.extPoll.load() && mono >= webExtUntil_) radio.extPoll = false;   // the web page stopped asking
    {                                                              // the radio's firmware version, once per connection
        std::string fw = radio.firmware();
        if (fw != radioFw_) { radioFw_ = fw; if (!fw.empty()) logLine(std::string("radio firmware: ") + radio.modelName() + " " + fw); }
    }

    {                                                              // the radio's own GPS (Icom command 23 00)
        double la, lo;
        int64_t m;
        if (radio.gpsPos(la, lo, m) && m != radioGpsMono_) {
            if (!radioGpsMono_) logLine("radio GPS: position received; APRS beacons use it");
            radioGpsMono_ = m;
            gpsLat_ = la; gpsLon_ = lo; gpsPosMono_ = m; gpsSrc_ = "the radio's GPS";
        }
    }
    trackTick(mono);
    pwrTick(mono);
    txKeepTick(mono);
    if (radio.pttUntrusted.load() != pttDoubtLogged_) {
        pttDoubtLogged_ = radio.pttUntrusted.load();
        if (pttDoubtLogged_) logLine(std::string("radio: ") + radio.modelName() + " has said it is transmitting for over 60 s while RigDeck "
                                     "was not keying it: its transmit report is not used until it reconnects");
    }
    {   // the radio's own clock (Yaesu FTX-1 with GPS TIME SET AUTO), with "Clock from the radio's GPS" on, while
        // nothing better has the time: no internet time and no GPS sentences in the last minute
        bool want = cfg.gpsClock && radio.proto == RP_YAESU && !ntpSynced && mono - gpsLastMono.load() > 60000;
        radio.clockWanted = want;
        int st = radio.clockState.load();
        if (want && st != radioClockState_) {
            radioClockState_ = st;
            if (st == -1) logLine("radio clock: the radio does not answer DT (date and time); not asking again until it reconnects");
            if (st == -2) logLine("radio clock: the radio does not give its time zone (menu 05-01-01 TIME ZONE), so its local time cannot be used");
        }
        if (want) {                                                // why a reading was not used (first 5 times)
            std::string note = radio.yaesuClockNote();
            if (!note.empty() && note != radioClockNote_ && radioClockNotes_ < 5) { radioClockNotes_++; logLine("radio clock: " + note); }
            radioClockNote_ = note;
        }
        int64_t utc, at;
        if (radio.radioClock(utc, at) && want && !txOn_) {
            int64_t utcNow = utc + (clk::monoMs() - at);
            int64_t diff = utcNow - clk::utcMs();
            bool first = !radioClockMono_;
            radioClockMono_ = mono;
            int tzm = radio.yaesuTzMin();
            // The offset between the radio's clock and UTC: with our clock already set (chip clock, browser,
            // internet), the nearest quarter hour to the difference, so the radio's TIME ZONE menu need not be
            // right (Wayne's FTX-1 2026-12-06: TIME ZONE 0.0 on the radio, "-010" over CAT, clock on UTC);
            // without a clock, the TIME ZONE as read.
            int offMin = 0;
            bool set = clk::valid() && strcmp(clk::source(), "none") != 0 && strcmp(clk::source(), "radio-clock") != 0;
            if (set) {
                int64_t local = utcNow + (tzm == 9999 ? 0 : (int64_t)tzm * 60000);
                offMin = (int)llround((local - clk::utcMs()) / 900000.0) * 15;
                utcNow = local - (int64_t)offMin * 60000;
                diff = utcNow - clk::utcMs();
            }
            if (set && llabs(diff) > 300000) {
                if (radioClockOffLogged_++ < 3) {
                    char b[200];
                    snprintf(b, sizeof b, "radio clock: %+.1f min from our clock (set by %s) after the time zone; not used", diff / 60000.0, clk::source());
                    logLine(b);
                }
            } else if (!clk::valid() || llabs(diff) > 100 || strcmp(clk::source(), "radio-clock") != 0) {
                clk::setUtcMs(utcNow, "radio-clock");
                char tzs[96];
                if (set) snprintf(tzs, sizeof tzs, ", the radio's clock is UTC %+.2f h", offMin / 60.0);
                else snprintf(tzs, sizeof tzs, ", the radio's clock taken as UTC");
                radioOffMin_ = set ? offMin : 9999;
                logLine("radio clock: clock set from the radio's clock (" + std::string(diff >= 0 ? "+" : "") + std::to_string((long long)diff) + " ms" + tzs + ")" +
                        (first ? "; the radio keeps it on GPS time with GPS TIME SET AUTO" : ""));
            }
        }
    }
    // Grid square from GPS (Settings, Station): checked once a minute from a fix of the last minute (the radio's
    // GPS, a USB GPS or a module on the header), changed only between contacts. The settings file is written when
    // the 4-character square changes, else at most every 10 minutes (a mobile station crosses 6-character squares
    // often). FT8 sends the first 4 characters; the log gets all 6.
    // A first fix can be some kilometres off (2026-12-06: EM69MQ, a minute later EM69OW): the position must have
    // been there for 2 minutes, and a new square must come out the same in two checks in a row.
    bool posNow = gpsPosMono_ && mono - gpsPosMono_ < 60000;
    if (!posNow) gpsFreshSince_ = 0;
    else if (!gpsFreshSince_) gpsFreshSince_ = mono;
    // Moving (over 10 km/h between two checks, from the positions themselves, any source): checked every 15 s and
    // a new square taken at once, so a mobile station is not a square behind.
    // An empty grid is filled in from GPS even with "Grid from GPS" off; one that is set is then left alone.
    if ((cfg.gridGps || cfg.grid.empty()) && posNow && mono - gpsFreshSince_ >= 120000 && mono - gridGpsMono_ >= (gridKmh_ > 10 ? 15000 : 60000) &&
        seq.dxCall.empty() && txState_ != ST_TX) {
        if (gridSampleMono_ && mono - gridSampleMono_ >= 10000)
            gridKmh_ = aprs::distanceKm(gridSampleLat_, gridSampleLon_, gpsLat_, gpsLon_) / ((mono - gridSampleMono_) / 3600000.0);
        gridSampleMono_ = mono; gridSampleLat_ = gpsLat_; gridSampleLon_ = gpsLon_;
        gridGpsMono_ = mono;
        std::string g = aprs::gridOf(gpsLat_, gpsLon_), old = cfg.grid;
        for (auto& ch : old) ch = (char)toupper((unsigned char)ch);
        bool twice = g == gridCand_ || gridKmh_ > 10;
        gridCand_ = g;
        if (!g.empty() && g != old && twice) {
            bool square = old.substr(0, 4) != g.substr(0, 4);
            cfg.grid = g;
            syncSeq();
            if (square || mono - gridSavedMono_ >= 600000) { cfg.save(dir_ + "/settings.txt"); gridSavedMono_ = mono; }
            char kmh[32] = "";
            if (gridKmh_ > 10) snprintf(kmh, sizeof kmh, ", moving %.0f km/h", gridKmh_);
            logLine("grid: " + g + " from " + std::string(gpsSrc_) + (old.empty() ? "" : " (was " + old + ")") + kmh);
        }
    }
    if (pttOffRepeat_ && mono >= pttOffRepeat_ && txState_ == ST_IDLE) { pttOffRepeat_ = 0; radio.ptt(false); }
    if (radio.proto == RP_NONE && radio.mode >= 0 && (radio.mode != cfg.dialMode || radio.dataMode != cfg.dialData)) {
        cfg.dialMode = radio.mode;                      // no CAT: the mode set on the radio screen is remembered too
        cfg.dialData = radio.dataMode > 0 ? 1 : 0;
        cfg.save(dir_ + "/settings.txt");
    }
    alcTick(mono);
    // Dead man's switch: no internet - no new QSO; once none is in progress, Auto CQ / hunt stop.
    seq.autoStop = cfg.deadman && inet_ == 0;
    if (seq.autoStop && seq.txEnabled && (seq.opMode == 1 || seq.opMode == 2) && seq.dxCall.empty() && txState_ != ST_TX) {
        seq.txEnabled = false;
        seq.waitNext = false;
        status("No internet: automatic operation stopped (dead man's switch). Enable TX again when it is back.");
    }
    if (seq.waitNext && !waitShown_) status("QSO finished. Press Next QSO to start the next one (POTA mode)");
    waitShown_ = seq.waitNext;
    bool conn = radio.connected();
    if (saveDueMono_ && mono >= saveDueMono_) { saveDueMono_ = 0; cfg.save(dir_ + "/settings.txt"); }
    if (conn) levelTrack(mono);
    if (conn && !wasConn_ && cfg.keyWpm > 0) radio.setKeySpeed(cfg.keyWpm);
    if (conn && !wasConn_ && txState_ != ST_TX) {                  // a radio (re)connected: make sure it is not left
        radio.ptt(false);                                          // transmitting (after a restart in the middle of one)
        logLine("radio connected: receive sent (in case it was left transmitting)");
    }
    if (!conn && wasConn_) stopRepeat("radio disconnected");
    if (conn && !wasConn_) connMono_ = mono;
    if (!conn) idLogged_ = -1;
    else if (radio.isText() && mono - connMono_ > 5000) {             // once its answers are in: what RigDeck took it for
        int key = radio.textId() * 10 + radio.pcHead();
        if (key != idLogged_) {
            idLogged_ = key;
            char b[160];
            snprintf(b, sizeof b, "radio identified as %s (ID answer %d, PC head %d)%s", radio.modelName(), radio.textId(),
                     radio.pcHead(), radio.isFtx1() ? ": FTX-1, transmits on MAIN (FT0 before TX1)" : "");
            logLine(b);
        }
    }
    wasConn_ = conn;
    radio.subWanted = cfg.aprsSub > 0 && mode_ != DM_APRS;         // FTX-1: SUB's frequency and mode read
    if (!rptText_.empty() && conn) {                                   // the operator taking over ends a repeat
        bool p = radio.pttState.load();
        int64_t endAt = rptSent_ + macroMs(rptText_);                  // when the message should have ended
        uint64_t f = radio.freq.load();
        if (f && rptFreq_ && (f > rptFreq_ + 500 || f + 500 < rptFreq_)) {
            stopRepeat("frequency changed");
            status("CW repeat stopped: the frequency changed");
        } else if (p && rptTxEnd_) {
            stopRepeat("the radio was keyed by hand (paddle or key)");
            status("CW repeat stopped: you keyed the radio");
        } else if (p && mono > endAt + 4000 + (endAt - rptSent_) / 3) {      // room for a slower keyer than set
            stopRepeat("the radio kept transmitting after the message (keyed by hand?)");
            status("CW repeat stopped: you keyed the radio");
        } else if (p) rptTxSeen_ = true;
        // Ended: not transmitting a while after it should have ended (a break-in gap between words, read by a poll,
        // must not count: the radio's TX state is only read every second or two).
        else if (rptTxSeen_ && !rptTxEnd_ && mono > endAt + 800) rptTxEnd_ = mono;
    }
    if (!rptText_.empty() && mono >= rptNext_) {                       // a long-pressed CW macro: the next one
        int rm = radio.mode.load();
        if (!conn) stopRepeat("radio disconnected");
        else if (rm != 3 && rm != 7) { stopRepeat("radio left CW mode"); status("CW repeat stopped: the radio is not in CW mode"); }
        else if (txState_ == ST_TX || radio.pttState.load()) rptNext_ = mono + 500;   // still sending: a little later
        else {
            radio.sendCw(rptText_);
            rptMark(mono);
            rptDone_++;
            rptLeft_--;
            status("CW repeat " + std::to_string(rptDone_) + "/" + std::to_string(rptN_) + ": " + upperTrim(rptText_));
            if (rptLeft_ <= 0) { logLine("CW repeat done: " + std::to_string(rptN_) + " times"); rptText_.clear(); rptNext_ = 0; }
            else rptNext_ = mono + macroMs(rptText_) + cfg.macroRptSec * 1000LL;
        }
    }
    bool modeReadBack = radio.proto.load() == RP_CIV || radio.proto.load() == RP_YAESU;   // mode and DATA read back
    if (modeWant_ && mono >= modeCheckAt_ && radio.connected() && txState_ != ST_TX && modeReadBack) {
        int rm = radio.mode.load(), rd = radio.dataMode.load();
        if (rm == modeWant_ && rd == 1) {
            if (modeTries_) logLine("radio mode: " + std::string(modeWant_ == 5 ? "FM-D" : "USB-D") + " taken after " + std::to_string(modeTries_) + " repeat(s)");
            modeWant_ = 0;
        } else if (modeTries_ >= 3) {
            logLine("radio mode: still mode " + std::to_string(rm) + " data " + std::to_string(rd) + " after 3 tries; set " +
                    (modeWant_ == 5 ? "FM-D" : "USB-D") + " on the radio");
            status(std::string("The radio did not take ") + (modeWant_ == 5 ? "FM-D" : "USB-D") + ": please set it on the radio");
            modeWant_ = 0;
        } else {
            modeTries_++;
            logLine("radio mode: reads mode " + std::to_string(rm) + " data " + std::to_string(rd) + ", wanted " +
                    (modeWant_ == 5 ? "FM-D" : "USB-D") + ": sent again (" + std::to_string(modeTries_) + ")");
            if (modeWant_ == 5) { radio.setMode(5, 1); radio.setData(true); } else radio.setUsbData();
            modeCheckAt_ = mono + 2500;
        }
    } else if (modeWant_ && !modeReadBack) modeWant_ = 0;
    if (bandReqHz_ && radio.connected() && txState_ != ST_TX) {    // (a mode change during a transmission: after it)
        radio.setFreq((uint64_t)bandReqHz_);
        if (mode_ == DM_APRS) { radio.setMode(5, 1); radio.setData(true); }   // FM with DATA: the USB audio goes to the modulator
        else radio.setUsbData();
        if (!cfg.pwrMem) radio.setRfPower(cfg.rfPower);              // remembered per band and mode: pwrTick
        // Check what the radio took. 2026-12-12, IC-7100: switching to FT8/FT4 left it in USB without DATA, and to
        // APRS in USB-D instead of FM-D (a band change makes the radio load that band's last mode, which can land
        // after our mode command). Read back after a moment and send the mode again (up to 3 times).
        // Icom CI-V and Yaesu (mode and DATA read back; Yaesu from 1.1.77-beta)
        modeWant_ = radio.proto.load() == RP_CIV || radio.proto.load() == RP_YAESU ? (mode_ == DM_APRS ? 5 : 1) : 0;
        modeTries_ = 0;
        modeCheckAt_ = mono + 2500;
        if (radio.proto == RP_NONE && cfg.dialHz != bandReqHz_) {   // no CAT: remember the dial for the next start
            cfg.dialHz = bandReqHz_;
            cfg.save(dir_ + "/settings.txt");
        }
        bandReqHz_ = 0;
    }
    // Nobody watching: stop automatic transmissions (same idea as the WSJT-X "Tx watchdog").
    if (seq.txEnabled && cfg.watchdogMin > 0 && mono - lastUiMono_ > (int64_t)cfg.watchdogMin * 60000) {
        seq.txEnabled = false;
        watchdogTripped_ = true;
        status("TX watchdog: no operator present (control page closed or hidden) for " + std::to_string(cfg.watchdogMin) + " min, transmit disabled");
    }

    if (txState_ == ST_TX) {
        if (haltReq_) { stopTx("Halted"); return; }
        if (!usbSerial || !usbAudio) {
            // Twice in a row the link died just after keying (2026-12-10, 10 m mobile: 0.4 s after TX1): most
            // likely RF getting into the USB cable. Keying again only repeats it: Enable TX off until pressed.
            int64_t inTx = mono - pttOnMono_;
            stopTx("USB link to the radio lost during transmit");
            usbTxDrops_++;
            logLine("USB link lost " + std::to_string(inTx) + " ms into a transmission (" + std::to_string(usbTxDrops_) + " in a row)");
            if (usbTxDrops_ >= 2 && !rfTripped_) {
                seq.txEnabled = false;
                rfTripped_ = true;
                stopRepeat("USB dropped while transmitting");
                aprsOut_.clear();
                status("USB dropped while transmitting, twice in a row (RF in the USB cable?): transmit disabled");
                logLine("TX disabled: the USB link to the radio was lost during 2 transmissions in a row; RF getting into the USB cable? Ferrites on the USB cable, a shorter cable or less power. Press Enable TX to go on.");
            }
            return;
        }
        if (gen_ == GEN_TUNE && !tuneReq_) { usbTxDrops_ = 0; stopTx(""); return; }
        if (gen_ == GEN_VOICE && (!micReq_ || mono - micLastMono_.load() > 600)) {
            if (micReq_) logLine("Talk: no audio from the page for 0.6 s, transmitter off");
            micReq_ = false;
            usbTxDrops_ = 0;
            stopTx("");
            return;
        }
        if (mono - pttOnMono_ > maxTxMs_) { if (gen_ == GEN_VOICE) micReq_ = false; stopTx(gen_ == GEN_TUNE ? "Tune ended" : "TX timeout: transmitter forced off"); return; }
        if (genDone_ && mono - genDoneMono_.load() > 200) {          // let the USB audio buffer drain
            int gen = gen_;
            usbTxDrops_ = 0;                                           // a whole transmission with the link up
            stopTx("");
            if (gen == GEN_FTX) { lastTx_ = txText_; seq.txDoneAll(txSlots_); }
        }
        return;
    }

    haltReq_ = false;
    if (!usbSerial || !usbAudio) { tuneReq_ = false; micReq_ = false; return; }
    if (tuneReq_) { maxTxMs_ = 10000; tunePhase_ = 0; startTx(GEN_TUNE); return; }
    if (micReq_) {                                                 // Talk on the web page (phone microphone)
        if (mono - micLastMono_.load() > 600) micReq_ = false;
        else {
            maxTxMs_ = 180000;
            micR_ = micFrom_.load();
            micPlaying_ = false;
            micPhase_ = 0;
            micPrev_ = micCur_ = 0;
            startTx(GEN_VOICE);
            return;
        }
    }

    if (mode_ != DM_APRS && cfg.aprsSub) {                         // APRS heard on the second receiver: stations, map,
        std::vector<std::vector<uint8_t>> in;                       // messages to us, KISS
        { std::lock_guard<std::mutex> lk(aprsInMtx_); in.swap(aprsIn_); }
        for (const auto& b : in) {
            ax25::Frame g;
            if (!ax25::decodeFcs(b.data(), b.size(), g)) continue;
            if (kissClients.load() > 0) { std::lock_guard<std::mutex> lk(kissMtx_); if (kissRx_.size() < 50) kissRx_.emplace_back(b.begin(), b.end() - 2); }
            aprs::Frame f;
            if (g.kind() == ax25::K_UI && aprs::decodeFrame(b.data(), b.size(), f)) {
                if (!aprsSubHeard_++) logLine("APRS on the second receiver: first packet heard (right audio channel)");
                aprsHandle(f);
            }
        }
    }
    if (aprsSubTick(mono)) return;                                 // APRS on SUB, between FT transmissions

    if (mode_ == DM_PSK31) {
        if (!pskPending_.empty()) {
            pskTx_.start((float)pskFreq_.load(), 48000);
            pskTx_.queue(pskPending_);
            pskTx_.finish();
            lastTx_ = pskPending_;
            pskPending_.clear();
            maxTxMs_ = 180000;
            startTx(GEN_PSK);
        }
        return;
    }
    if (mode_ == DM_JTTY) {                                         // typed text: one message per transmission
        if (!jttyPending_.empty() && radio.connected()) {
            std::string t = jttyPending_.front();
            jttyPending_.erase(jttyPending_.begin());
            std::vector<uint8_t> tones;
            int frames = 0;
            if (!jttyTones(t, tones, &frames)) return;
            jttySynth_.startRaw(tones, 1 / JTTY_BAUD, 2.0f, 0.125f, (float)jttyFreq_.load(), 48000);
            jttyTxText_ = jttyNormalize(t);
            lastTx_ = jttyTxText_;
            { std::lock_guard<std::mutex> lk(mtx_); jttyText_ += "[TX] " + jttyTxText_ + "\n"; jttySeq_ += (uint32_t)(jttyTxText_.size() + 6); }
            logLine("TX: JTTY " + jttyTxText_ + " (" + std::to_string(frames) + " frames)");
            maxTxMs_ = (int64_t)(frames * JTTY_FRAME_SEC * 1000) + 3000;
            startTx(GEN_JTTY);
        }
        return;
    }

    if (mode_ == DM_APRS) { aprsTick(mono); return; }
    if (!clk::valid() || !radio.connected() || !seq.txEnabled) return;
    const int64_t L = slotLen();
    int64_t now = clk::utcMs(), slot = now / L, tIn = now - slot * L;
    const int64_t lateLimit = mode_ == DM_FT4 ? 1000 : mode_ == DM_FT2 ? 500 : 2000;   // latest moment we may still start
    if (tIn > lateLimit || slot == txSlot_.load()) return;
    {   // The previous slot's decodes decide what we send: wait for them, but not past the point
        // where the slot would be lost. A decode that runs long (busy band) then means this slot
        // sends what was planned and the decodes act from the next one, as WSJT-X does.
        bool busy;
        {
            std::lock_guard<std::mutex> jl(jobMtx_);
            busy = jobPending_ || decoding_;
        }
        if (busy) {
            if (tIn < lateLimit - 400) return;
            if (logFn && slot != lateLogSlot_) {                   // once per slot (it was logged every 10 ms)
                lateLogSlot_ = slot;
                logFn(("decoding still running " + std::to_string(tIn) + " ms into the slot: transmitting without waiting for it").c_str());
            }
        }
    }
    syncSeq();
    std::vector<std::string> texts;
    std::vector<int> slots;
    if (!seq.nextTxAll((int)(slot & 1), texts, slots)) return;
    if (mode_ == DM_CW && texts.size() > 1) { texts.resize(1); slots.resize(1); }   // FT-CW: one at a time
    std::string text = texts[0];
    int64_t startUtc = slot * L + (mode_ == DM_FT2 ? 250 : 500);     // FT2 starts 0.25 s into its slot
    if (mode_ == DM_CW) {
        // Morse has no error correction to cover a missing beginning, so a late start sends the
        // whole message later instead; it must still end before the other side starts decoding.
        double secs = cwSeconds(text, cfg.cwWpm);
        if (secs < 0 || secs > 12.6) {
            status("\"" + text + "\" does not fit a time slot at this CW speed - transmit disabled");
            seq.txEnabled = false;
            return;
        }
        if (now + 80 > startUtc) startUtc = now + 80;
        if (startUtc + (int64_t)(secs * 1000) > slot * L + 13300) return;       // too late for this slot: try the next one
        cwSynth_.start(text, cfg.cwWpm, (float)cfg.txFreq, 48000);
        xSynthN_ = 0;
        txCw_ = true;
    } else {
        std::vector<uint8_t> tones;
        const bool ft2 = mode_ == DM_FT2, ft4 = mode_ == DM_FT4 || ft2;
        if (!ftxEncode(text, ft4, tones)) {
            status("Cannot encode \"" + text + "\" - transmit disabled");
            seq.txEnabled = false;
            return;
        }
        // Several callers at once: the first message at the TX offset, the others 60 Hz (FT4: 90 Hz, FT2: 180 Hz) apart,
        // per its offset slot (above the TX offset, or below it near the top of the passband).
        int step = ft2 ? 180 : ft4 ? 90 : 60, xn = 0;
        auto hzFor = [&](int sl) { int f = cfg.txFreq + sl * step; return f + 50 > 2950 ? cfg.txFreq - sl * step : f; };
        synth_.start(tones, ft4, (float)hzFor(slots[0]), 48000, ft2);
        for (size_t i = 1; i < texts.size() && xn < 3; i++) {
            std::vector<uint8_t> t2;
            if (!ftxEncode(texts[i], ft4, t2)) { slots[i] = -1; continue; }
            xsynth_[xn++].start(t2, ft4, (float)hzFor(slots[i]), 48000, ft2);
            text += " | " + texts[i];
        }
        xSynthN_ = xn;
        txCw_ = false;
    }
    txSlots_.clear();
    for (int sl : slots) if (sl >= 0) txSlots_.push_back(sl);
    txText_ = text;
    if (logFn) logFn(("TX: " + text).c_str());
    txStartUtc_ = startUtc;
    txSlot_ = slot;
    maxTxMs_ = L - 300;
    startTx(GEN_FTX);
}

// ---- APRS ---------------------------------------------------------------------------------------
// ---- GPS status --------------------------------------------------------------------------------
App::GpsView App::gpsView() {
    int64_t now = clk::monoMs();
    gpsLiveUntil_ = now + 30000;
    GpsView v;
    auto fromNmea = [&](const char* name, const NmeaTime& n, const char* note) {
        GpsSrcView s;
        s.name = name;
        s.nmea = true;
        s.info = n.info();
        s.seen = s.info.dataMono != 0;
        s.ageMs = s.seen ? now - s.info.dataMono : -1;
        s.fix = s.info.fixMono && now - s.info.fixMono < 5000;
        s.hasPos = n.hasPos();
        if (s.hasPos) { s.lat = n.lat(); s.lon = n.lon(); s.grid = aprs::gridOf(s.lat, s.lon); }
        s.utc = n.utcMs();
        s.note = note;
        v.src.push_back(s);
    };
    if (cfg.gpsModule != 2) {
        const int look = gpsModLook.load();
        fromNmea("GPS module (pin header)", nmeaMod_, gpsModUsed() ? (cfg.gpsPpsPin >= 0 ? "PPS on GPIO" : "no PPS wired")
                 : look == 1 ? "Auto: looking for one" : look == 2 ? "Auto: none found at the start" : "");
    }
    fromNmea("USB GPS", nmeaUsb_, "u-blox USB receiver");
    if (radio.proto != RP_NONE || nmea_.info().dataMono)
        fromNmea("Radio's GPS port", nmea_, cfg.gpsClock ? "" : "Clock from radio's GPS is off: the port is opened only for position");
    {
        GpsSrcView s;                                              // Icom command 23 00
        double la, lo;
        int64_t m;
        s.name = "Radio's position (CI-V)";
        if (radio.gpsPos(la, lo, m)) {
            s.seen = s.hasPos = true; s.lat = la; s.lon = lo; s.grid = aprs::gridOf(la, lo);
            s.ageMs = now - m; s.fix = s.ageMs < 90000;
        }
        s.note = radio.gpsState.load() < 0 ? "this radio does not answer it" : "";
        if (radio.proto == RP_CIV) v.src.push_back(s);            // (the FTX-1 has no position over CAT)
    }
    if (radio.proto == RP_YAESU) {
        GpsSrcView s;
        s.name = "Radio's clock (Yaesu DT)";
        s.seen = radioClockMono_ != 0;
        s.ageMs = s.seen ? now - radioClockMono_ : -1;
        int cs = radio.clockState.load();
        s.note = cs == -1 ? "this radio does not answer DT" : cs == -2 ? "no time from the radio" : "time only (taken as UTC), every 10 minutes when needed";
        std::string cn = radio.yaesuClockNote();
        if (!cn.empty() && cs >= 0) s.note += "; last try: " + cn;
        v.src.push_back(s);
    }
    v.clockSrc = clk::source();
    v.clockOk = clk::valid();
    v.clockAgeMs = clk::ageMs();
    std::string src;
    v.havePos = aprsMyPos(v.lat, v.lon, src);
    v.posSrc = src;
    v.grid = cfg.grid;
    v.gridGps = cfg.gridGps != 0;
    return v;
}

std::string App::gpsJson() {
    GpsView v = gpsView();
    char b[64];
    std::string o = std::string("{\"ok\":true,\"clock\":{\"src\":") + jstr(v.clockSrc) + ",\"ok\":" + jbool(v.clockOk) + ",\"age\":" + jnum(v.clockAgeMs / 1000) + "}";
    o += ",\"pos\":{\"have\":" + std::string(jbool(v.havePos)) + ",\"src\":" + jstr(v.posSrc);
    if (v.havePos) { snprintf(b, sizeof b, ",\"lat\":%.5f,\"lon\":%.5f", v.lat, v.lon); o += b; }
    o += "},\"grid\":" + jstr(v.grid) + ",\"gridGps\":" + jbool(v.gridGps) + ",\"src\":[";
    for (size_t i = 0; i < v.src.size(); i++) {
        const GpsSrcView& s = v.src[i];
        if (i) o += ',';
        o += "{\"name\":" + jstr(s.name) + ",\"seen\":" + jbool(s.seen) + ",\"age\":" + jnum(s.ageMs) + ",\"fix\":" + jbool(s.fix) +
             ",\"nmea\":" + jbool(s.nmea) + ",\"note\":" + jstr(s.note);
        if (s.hasPos) { snprintf(b, sizeof b, ",\"lat\":%.5f,\"lon\":%.5f", s.lat, s.lon); o += b; o += ",\"grid\":" + jstr(s.grid); }
        if (s.utc) o += ",\"utc\":" + jnum(s.utc);
        if (s.nmea) {
            const NmeaInfo& n = s.info;
            o += ",\"q\":" + jnum(n.fixQ) + ",\"ft\":" + jnum(n.fixType) + ",\"used\":" + jnum(n.satsUsed) + ",\"view\":" + jnum(n.satsView) +
                 ",\"sys\":" + jstr(n.talkers);
            if (n.hdop >= 0) { snprintf(b, sizeof b, ",\"hdop\":%.1f", n.hdop); o += b; }
            if (n.alt > -9000) { snprintf(b, sizeof b, ",\"alt\":%.0f", n.alt); o += b; }
            if (n.speedKn >= 0) { snprintf(b, sizeof b, ",\"kn\":%.1f", n.speedKn); o += b; }
        }
        o += '}';
    }
    return o + "]}";
}

std::string App::aprsMyCall() const { return cfg.aprsCall.empty() ? upperTrim(cfg.call) : cfg.aprsCall; }

// Where we are: a fixed position from Settings, else a GPS fix from the last 10 minutes, else the grid's centre.
bool App::aprsMyPos(double& lat, double& lon, std::string& src) const {
    if (!cfg.aprsLat.empty() && !cfg.aprsLon.empty()) { lat = atof(cfg.aprsLat.c_str()); lon = atof(cfg.aprsLon.c_str()); src = "fixed position"; return true; }
    if (gpsPosMono_ && clk::monoMs() - gpsPosMono_ < 600000) { lat = gpsLat_; lon = gpsLon_; src = gpsSrc_; return true; }
    if (aprs::gridCentre(cfg.grid, lat, lon)) { src = "grid " + cfg.grid; return true; }
    return false;
}

void App::rxAudioRight48k(const int16_t* s, size_t n) {
    if (!cfg.aprsSub || mode_ == DM_APRS || txOn_.load()) return;
    float buf[256];
    while (n > 0) {
        size_t chunk = n > 960 ? 960 : n;
        size_t n12 = dec2_.process(s, chunk, buf);
        s += chunk;
        n -= chunk;
        recKeep(buf, n12, true);
        std::vector<std::vector<uint8_t>> got;
        aprsDem2_.feed(buf, n12, got);
        if (got.empty()) continue;
        std::lock_guard<std::mutex> lk(aprsInMtx_);
        for (auto& g : got) if (aprsIn_.size() < 20) aprsIn_.push_back(std::move(g));
    }
}

void App::aprsRx(const float* s, size_t n) {
    std::vector<std::vector<uint8_t>> got;
    aprsDem_.feed(s, n, got);
    if (got.empty()) return;
    std::lock_guard<std::mutex> lk(aprsInMtx_);
    for (auto& g : got) if (aprsIn_.size() < 20) aprsIn_.push_back(std::move(g));
}

void App::aprsHandle(const aprs::Frame& heard) {                  // mtx_ held
    int64_t now = clk::utcMs();
    aprsRaw_.push_back({now, aprs::tnc2(heard).substr(0, 200)});
    logLine("APRS heard: " + aprs::tnc2(heard).substr(0, 160));
    aprsFileLog("RX", aprs::tnc2(heard));
    aprsSeq_++;
    while (aprsRaw_.size() > 30) aprsRaw_.pop_front();
    std::string me = aprsMyCall();
    // A packet an internet gateway relays to RF carries the original inside ("}N9YDO-7>APGRWO,TCPIP,...::AC9HP-9 :ack1"):
    // the station, message or ack is the one inside (mobile unit, 2026-12-20: an ack came this way and was missed).
    aprs::Frame inner;
    bool relayed = aprs::parseThirdParty(heard.info, inner) && inner.src != me;
    const aprs::Frame& f = relayed ? inner : heard;
    if (f.src == me) {                                             // our own packet, digipeated back
        std::string digi;
        bool rep = false;
        for (const auto& d : f.path) {                             // the last station that repeated it by name
            if (d.empty() || d.back() != '*') continue;
            rep = true;
            if (d.compare(0, 4, "WIDE") != 0 && d.compare(0, 5, "TRACE") != 0) digi = d.substr(0, d.size() - 1);
        }
        if (digi.empty() && rep) digi = "digi";                    // repeated, but no digipeater put its call in
        if (!digi.empty() && !aprsTrail_.empty() && now - aprsTrail_.back().utc < 120000 && !aprsTrail_.back().digi[0])
            snprintf(aprsTrail_.back().digi, sizeof aprsTrail_.back().digi, "%s", digi.c_str());
        return;
    }
    auto sit = aprsSta_.find(std::string_view(f.src));
    if (sit == aprsSta_.end()) sit = aprsSta_.emplace(pstr(f.src), AprsSta{}).first;
    auto& st = sit->second;
    st.call = pstr(f.src);
    int64_t prevUtc = st.utc;                                      // (map tracking: when it was at its last position)
    st.utc = now;
    st.heard++;
    st.path.clear();
    for (const auto& d : f.path) { if (!st.path.empty()) st.path += ','; st.path.append(d.data(), d.size()); }
    aprs::Position p;
    if (aprs::parsePosition(f, p)) {
        // map tracking 2 or a tracked call: the place it was before, when it has moved (25 m or more)
        bool tracked = aprsTracked_.count(f.src) > 0;
        bool moved = !st.pos || aprs::distanceKm(st.lat, st.lon, p.lat, p.lon) >= 0.025;
        if ((cfg.aprsTrack == 2 || tracked) && st.pos && moved) {
            st.trail.push_back({prevUtc, st.lat, st.lon});
            size_t cap = tracked ? kTrackedTrail : kStaTrail;
            if (st.trail.size() > cap) st.trail.erase(st.trail.begin(), st.trail.begin() + (st.trail.size() - cap));
        }
        if (tracked && moved) trackedAppend(f.src, now, p.lat, p.lon);
        st.pos = true; st.lat = p.lat; st.lon = p.lon; st.table = p.table; st.sym = p.symbol;
        st.comment = pstr(std::string_view(p.comment).substr(0, 60));
    } else if (!f.info.empty() && f.info[0] == '>') st.comment = pstr(std::string_view(f.info).substr(1, 60));
    aprs::Message m;
    if (aprs::parseMessage(f.info, m) && m.to == me) {
        if (m.isAck || m.isRej) {
            for (auto& o : aprsMsgs_) if (o.out && o.to == f.src && o.id == m.id) { o.acked = !m.isRej; o.tries = 99; }
            mailboxSave();
            logLine("APRS " + std::string(m.isRej ? "reject" : "ack") + " from " + f.src + " for message " + m.id);
            return;
        }
        bool dup = false;
        for (const auto& o : aprsMsgs_) if (!o.out && o.from == f.src && o.id == m.id && !m.id.empty() && now - o.utc < 600000) dup = true;
        if (!dup) {
            AprsMsg in;
            in.utc = now; in.from = f.src; in.to = me; in.text = m.text; in.id = m.id;
            aprsMsgAdd(in);
            status("APRS message from " + f.src + ": " + m.text);
            logLine("APRS message from " + f.src + ": " + m.text.substr(0, 80) + (m.id.empty() ? "" : " (id " + m.id + ")"));
        }
        if (!m.id.empty()) aprsOut_.push_back(aprs::encodeAck(f.src, m.id));   // ack every copy, as the spec asks
    }
    if (aprsSta_.size() > 300) {                                   // forget the station heard longest ago (not a tracked one)
        auto old = aprsSta_.end();
        for (auto it = aprsSta_.begin(); it != aprsSta_.end(); ++it)
            if (!aprsTracked_.count(std::string_view(it->first)) && (old == aprsSta_.end() || it->second.utc < old->second.utc)) old = it;
        if (old != aprsSta_.end()) aprsSta_.erase(old);
    }
}

void App::aprsMsgRetries(int64_t mono) {                          // mtx_ held
    for (auto& m : aprsMsgs_)
        if (m.out && !m.acked && m.tries < 3 && m.nextMono >= 0 && mono >= m.nextMono) {
            std::string info = aprs::encodeMessage(m.to, m.text, m.id);
            if (std::find(aprsOut_.begin(), aprsOut_.end(), info) != aprsOut_.end()) continue;
            aprsOut_.push_back(info);
            m.tries++;
            logLine("APRS message to " + m.to + " queued, try " + std::to_string(m.tries) + " of 3");
            m.nextMono = -1;                                               // set again when this copy is sent
            mailboxSave();                                                 // (the box shows how many tries)
        }
}

void App::aprsMsgAdd(AprsMsg m) {
    m.n = ++aprsMsgN_;
    aprsMsgs_.push_back(m);
    while (aprsMsgs_.size() > kMailbox) aprsMsgs_.pop_front();     // the oldest leaves the box (it stays in the day file)
    mailboxSave();
}

static std::string oneLine(const std::string& s) {
    std::string o = s;
    for (char& c : o) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return o;
}
void App::mailboxSave() {
    if (!logOnSd_) return;                                         // no card: the box lasts until a restart (Wayne)
    std::string o;
    char b[64];
    for (const auto& m : aprsMsgs_) {
        snprintf(b, sizeof b, "%lld\t%d\t%d\t%d\t", (long long)m.utc, m.out ? 1 : 0, m.acked ? 1 : 0, m.tries);
        o += b + oneLine(m.from) + "\t" + oneLine(m.to) + "\t" + oneLine(m.id) + "\t" + oneLine(m.text) + "\n";
    }
    std::string path = mailboxPath(), tmp = path + ".new";
    remove(tmp.c_str());
    if (o.empty()) { remove(path.c_str()); return; }
    if (!appendFile(tmp, o)) return;
    remove(path.c_str());
    rename(tmp.c_str(), path.c_str());
}
// ---- FM repeaters --------------------------------------------------------------------------------------------
static std::string readAll(const std::string& path, size_t max) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return {};
    std::string s;
    char b[1024];
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0 && s.size() < max) s.append(b, n);
    fclose(f);
    return s;
}
void App::rptSave() {
    if (!logOnSd_) return;                                         // no card: the list lasts until a restart
    std::string path = rptPath(), tmp = path + ".new";
    remove(tmp.c_str());
    if (rpt_.empty()) { remove(path.c_str()); return; }
    if (!sharedAdopting_) { rptTime_ = clk::valid() ? (uint64_t)clk::utcMs() : rptTime_ + 1; sharedSave(); }
    if (!appendFile(tmp, rptToChirp(rpt_))) return;
    remove(path.c_str());
    rename(tmp.c_str(), path.c_str());
}
void App::rptAddAll(std::vector<Repeater>& in, bool replace) {
    if (replace) rpt_.clear();
    for (auto& r : in) {
        bool dupe = false;                                         // the same repeater again: its row is updated
        for (auto& o : rpt_)
            if (o.rxHz == r.rxHz && o.name == r.name) {
                int id = o.id; bool hid = o.hidden, home = o.home, pos = o.hasPos; double la = o.lat, lo = o.lon; std::string g = o.grid;
                o = r; o.id = id;
                if (!r.hasPos && pos) { o.hasPos = true; o.lat = la; o.lon = lo; o.grid = g; }   // keep a position given by hand
                o.hidden = hid || r.hidden;
                o.home = home || r.home;
                dupe = true;
                break;
            }
        if (!dupe) { r.id = rptNextId_++; rpt_.push_back(r); }
    }
}
void App::rptLoad() {
    rpt_.clear();
    if (!logOnSd_) return;
    std::vector<Repeater> in;
    int skipped = 0;
    std::string why, t = readAll(rptPath(), 1 << 20);
    if (!t.empty() && rptParseChirp(t, in, skipped, why)) rptAddAll(in, true);
    std::string imp = logDir_ + "/repeaters_import.csv";          // a CHIRP file copied onto the card by hand
    t = readAll(imp, 1 << 20);
    if (!t.empty()) {
        if (rptParseChirp(t, in, skipped, why)) {
            rptAddAll(in, false);
            rptSave();
            logLine("repeaters: " + std::to_string(in.size()) + " from repeaters_import.csv" + (skipped ? " (" + std::to_string(skipped) + " not FM, skipped)" : ""));
        } else logLine("repeaters: repeaters_import.csv not read: " + why);
        std::string done = imp + ".done";
        remove(done.c_str());
        rename(imp.c_str(), done.c_str());
    }
    if (!rpt_.empty()) logLine("repeaters: " + std::to_string(rpt_.size()) + " on the card");
}
Repeater* App::rptFind(int id) {
    for (auto& r : rpt_) if (r.id == id) return &r;
    return nullptr;
}
std::string App::rptImport(const std::string& csv, bool replace) {
    std::vector<Repeater> in;
    int skipped = 0;
    std::string why;
    if (!rptParseChirp(csv, in, skipped, why)) return "{\"ok\":false,\"err\":" + jstr(why) + "}";
    std::lock_guard<std::mutex> lk(mtx_);
    rptAddAll(in, replace);
    rptSave();
    logLine("repeaters: " + std::to_string(in.size()) + " imported" + (replace ? " (list replaced)" : "") + (skipped ? ", " + std::to_string(skipped) + " not FM skipped" : ""));
    return "{\"ok\":true,\"n\":" + std::to_string(in.size()) + ",\"skipped\":" + std::to_string(skipped) + ",\"total\":" + std::to_string(rpt_.size()) +
           (logOnSd_ ? "" : ",\"note\":\"no microSD card: kept until a restart\"") + "}";
}
// ---- shared items (do-not-work list, repeaters) --------------------------------------------------------------------
void App::sharedLoad() {
    FILE* f = fopen((dir_ + "/shared.txt").c_str(), "r");
    char k[16];
    unsigned long long t;
    if (f) {
        while (fscanf(f, "%15s %llu", k, &t) == 2) {
            if (!strcmp(k, "dnw")) dnwTime_ = t;
            else if (!strcmp(k, "rpt")) rptTime_ = t;
        }
        fclose(f);
    }
    dnwSeen_ = cfg.dnw;
    if (!dnwTime_ && !cfg.dnw.empty()) dnwTime_ = 1;                  // lists from before sharing: oldest of all
    if (!rptTime_ && !rpt_.empty()) rptTime_ = 1;
}
void App::sharedSave() {
    std::string p = dir_ + "/shared.txt";
    remove(p.c_str());
    appendFile(p, "dnw " + std::to_string(dnwTime_) + "\nrpt " + std::to_string(rptTime_) + "\n");
}
void App::sharedStampDnw() {
    if (dnwSeen_ == cfg.dnw) return;
    dnwSeen_ = cfg.dnw;
    dnwTime_ = clk::valid() ? (uint64_t)clk::utcMs() : dnwTime_ + 1;
    sharedSave();
}
uint64_t App::sharedTime(const std::string& key) {
    std::lock_guard<std::mutex> lk(mtx_);
    sharedStampDnw();
    return key == "dnw" ? dnwTime_ : key == "rpt" ? rptTime_ : 0;
}
std::string App::sharedGet(const std::string& key, uint64_t& t) {
    std::lock_guard<std::mutex> lk(mtx_);
    sharedStampDnw();
    t = key == "dnw" ? dnwTime_ : key == "rpt" ? rptTime_ : 0;
    return key == "dnw" ? cfg.dnw : key == "rpt" ? rptToChirp(rpt_) : std::string();
}
static std::string dnwMerge(const std::string& a, const std::string& b) {
    std::vector<std::string> o;
    for (const std::string* s : {&a, &b}) {
        std::string w;
        for (size_t i = 0; i <= s->size(); i++) {
            char c = i < s->size() ? (*s)[i] : ',';
            if (c == ',' || c == ' ' || c == '\n' || c == '\r' || c == ';') {
                if (!w.empty() && std::find(o.begin(), o.end(), w) == o.end()) o.push_back(w);
                w.clear();
            } else w += (char)toupper((unsigned char)c);
        }
    }
    std::string r;
    for (auto& w : o) r += (r.empty() ? "" : ",") + w;
    return r;
}
bool App::sharedPut(const std::string& key, const std::string& text, uint64_t t, std::string* merged) {
    std::lock_guard<std::mutex> lk(mtx_);
    sharedStampDnw();
    uint64_t& mine = key == "dnw" ? dnwTime_ : rptTime_;
    if (key != "dnw" && key != "rpt") return false;
    std::string cur = key == "dnw" ? cfg.dnw : rptToChirp(rpt_);
    if (t < mine || text == cur) return false;
    bool tie = t == mine;
    uint64_t nt = tie ? std::max<uint64_t>(clk::valid() ? (uint64_t)clk::utcMs() : 0, t + 1) : t;   // a merge is newer than both
    sharedAdopting_ = true;
    if (key == "dnw") {
        cfg.dnw = tie ? dnwMerge(cur, text) : text;
        dnwSeen_ = cfg.dnw;
        cfg.save(dir_ + "/settings.txt");
        if (merged) *merged = cfg.dnw;
    } else {
        std::vector<Repeater> in;
        int skipped = 0;
        std::string why;
        if (!rptParseChirp(text, in, skipped, why) && !text.empty()) { sharedAdopting_ = false; return false; }
        rptAddAll(in, !tie);                                       // a tie: added to ours (merged)
        rptSave();
        if (merged) *merged = rptToChirp(rpt_);
    }
    sharedAdopting_ = false;
    mine = nt;
    sharedSave();
    if (logFn) logFn((std::string("shared: ") + (key == "dnw" ? "do-not-work list" : "repeater list") + (tie ? " merged" : " taken") + " from the other unit").c_str());
    return true;
}
std::string App::rptExport() {
    std::lock_guard<std::mutex> lk(mtx_);
    return rptToChirp(rpt_);
}
std::vector<Repeater> App::rptHomes() {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<Repeater> o;
    for (auto& r : rpt_) if (r.home && o.size() < 4) o.push_back(r);
    return o;
}
bool App::rptCurrent(Repeater& r, std::string& note) {
    std::lock_guard<std::mutex> lk(mtx_);
    Repeater* p = rptCur_ ? rptFind(rptCur_) : nullptr;
    if (!p) return false;
    r = *p;
    note = rptNote_;
    return true;
}
std::vector<App::RptRow> App::rptRows(bool showHidden, std::string& head, int& hidden) {
    std::lock_guard<std::mutex> lk(mtx_);
    double la = 0, lo = 0;
    std::string src;
    bool me = aprsMyPos(la, lo, src);
    std::string model = radio.connected() ? radio.modelName() : "";
    RadioFm fm = radioFm(model);
    std::vector<RptRow> out;
    for (auto& v : rptView(rpt_, fm, me, la, lo, showHidden)) out.push_back({rpt_[v.idx], v});
    hidden = 0;
    for (auto& r : rpt_) if (r.hidden) hidden++;
    head = model.empty() ? "No radio connected: every repeater shown" : !fm.known ? model + ": bands not known to RigDeck, every repeater shown"
         : !fm.rx ? model + " has no FM" : model + ": repeaters it can receive";
    if (me) head += ", distance from " + src;
    if (!logOnSd_) head += " (no microSD card: the list lasts until a restart)";
    return out;
}
std::string App::rptJson(bool showHidden) {
    double la = 0, lo = 0;
    std::string src;
    bool me = aprsMyPos(la, lo, src);
    std::string model = radio.connected() ? radio.modelName() : "";
    RadioFm fm = radioFm(model);
    auto v = rptView(rpt_, fm, me, la, lo, showHidden);
    int hidden = 0;
    for (auto& r : rpt_) if (r.hidden) hidden++;
    char b[160];
    std::string o = "{\"ok\":true,\"radio\":" + jstr(model) + ",\"known\":" + (fm.known ? "true" : "false") +
                    ",\"total\":" + std::to_string(rpt_.size()) + ",\"hidden\":" + std::to_string(hidden) +
                    ",\"card\":" + (logOnSd_ ? "true" : "false") + ",\"from\":" + jstr(me ? src : "") + ",\"note\":" + jstr(rptNote_) + ",\"list\":[";
    for (size_t i = 0; i < v.size(); i++) {
        const Repeater& r = rpt_[v[i].idx];
        const char* dup = r.dup == '+' ? "+" : r.dup == '-' ? "-" : r.dup == 's' ? "split" : r.dup == 'o' ? "off" : "";
        snprintf(b, sizeof b, "%s{\"id\":%d,\"rx\":%llu,\"tx\":%llu,\"off\":%llu,\"tm\":%d,\"rt\":%d,\"ct\":%d,\"km\":%.1f,\"rxonly\":%s,\"hid\":%s,",
                 i ? "," : "", r.id, (unsigned long long)r.rxHz, (unsigned long long)r.txHz(), (unsigned long long)r.offHz, r.toneMode, r.rTone, r.cTone,
                 v[i].km, v[i].rxOnly ? "true" : "false", r.hidden ? "true" : "false");
        o += b;
        std::string pos = r.grid;
        if (r.hasPos && pos.empty()) { snprintf(b, sizeof b, "%.5f, %.5f", r.lat, r.lon); pos = b; }
        o += "\"dup\":" + jstr(dup) + ",\"name\":" + jstr(r.name) + ",\"mode\":" + jstr(r.mode) + ",\"cm\":" + jstr(r.comment) +
             ",\"band\":" + jstr(rptBandName(r.rxHz)) + ",\"pos\":" + jstr(pos) + ",\"home\":" + (r.home ? "true" : "false") + ",\"cur\":" + (r.id == rptCur_ ? "true" : "false") + "}";
    }
    return o + "]}";
}

void App::mailboxLoad() {
    aprsMsgs_.clear();
    if (!logOnSd_) return;
    FILE* f = fopen(mailboxPath().c_str(), "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        std::vector<std::string> p;
        std::string cur;
        for (char* c = line; *c && *c != '\n' && *c != '\r'; c++) { if (*c == '\t') { p.push_back(cur); cur.clear(); } else cur += *c; }
        p.push_back(cur);
        if (p.size() != 8) continue;
        AprsMsg m;
        m.utc = atoll(p[0].c_str()); m.out = p[1] == "1"; m.acked = p[2] == "1"; m.tries = atoi(p[3].c_str());
        m.from = p[4]; m.to = p[5]; m.id = p[6]; m.text = p[7];
        m.nextMono = -2;                                           // not sent again after a restart
        m.n = ++aprsMsgN_;
        if (m.out) { int id = atoi(m.id.c_str()); if (id > aprsMsgId_ % 1000) aprsMsgId_ = id; }   // new ids go on from there
        aprsMsgs_.push_back(m);
    }
    fclose(f);
    while (aprsMsgs_.size() > kMailbox) aprsMsgs_.pop_front();
    if (!aprsMsgs_.empty()) logLine("APRS mailbox: " + std::to_string(aprsMsgs_.size()) + " message(s) from the card");
}

std::string App::aprsMailText(const std::string& box) {
    std::lock_guard<std::mutex> lk(mtx_);
    std::string o;
    int n = 0;
    for (const auto& m : aprsMsgs_) {
        if ((box == "in" && m.out) || (box == "out" && !m.out)) continue;
        time_t t = (time_t)(m.utc / 1000);
        struct tm tm;
        gmtime_r(&t, &tm);
        char d[32];
        strftime(d, sizeof d, "%Y-%m-%d %H:%M UTC", &tm);
        o += std::string(d) + "  " + (m.out ? "to " + m.to : "from " + m.from) + ": " + m.text;
        if (m.out) o += m.acked ? "  (received)" : m.tries >= 3 ? "  (no answer)" : "  (sent " + std::to_string(m.tries) + "x)";
        o += "\r\n";
        n++;
    }
    if (!n) return "";
    std::string what = box == "in" ? "APRS inbox" : box == "out" ? "APRS outbox" : "APRS messages";
    return what + " of " + aprsMyCall() + ", " + std::to_string(n) + " message(s), oldest first:\r\n\r\n" + o;
}

// Up to 3 queued APRS frames. With send false only built (to know how long they take on the air); with send true
// also logged and taken off the queue.
void App::aprsBuildFrames(std::vector<std::vector<uint8_t>>& frames, size_t& na, bool send, int64_t mono) {
    std::vector<std::string> path;
    { std::string p = cfg.aprsPath, cur; for (size_t i = 0; i <= p.size(); i++) { if (i == p.size() || p[i] == ',') { if (!cur.empty()) path.push_back(cur); cur.clear(); } else cur += p[i]; } }
    na = 0;
    if (send) subTxText_ = "APRS on SUB";
    for (size_t i = 0; i < aprsOut_.size() && i < 3; i++, na++) {
        aprs::Frame f;
        f.src = aprsMyCall(); f.dst = "APZRDK"; f.path = path; f.info = aprsOut_[i];
        frames.push_back(aprs::encodeFrame(f));
        if (!send) continue;
        if (subTxNow_) subTxText_ += (i ? "; " : ": ") + aprsTxWhat(aprsOut_[i]);
        aprsRaw_.push_back({clk::utcMs(), "TX " + aprs::tnc2(f).substr(0, 200)});
        logLine(std::string(subTxNow_ ? "APRS sent on SUB: " : "APRS sent: ") + aprs::tnc2(f).substr(0, 160));
        aprsFileLog("TX", aprs::tnc2(f));
        for (auto& m : aprsMsgs_)                                          // a message copy left: the next try in 30 s
            if (m.out && !m.acked && m.nextMono < 0 && aprs::encodeMessage(m.to, m.text, m.id) == aprsOut_[i]) m.nextMono = mono + 30000;
    }
    if (!send) return;
    if (subTxText_.size() > 64) subTxText_ = subTxText_.substr(0, 61) + "...";   // fits the touch screen's TX line
    while (aprsRaw_.size() > 30) aprsRaw_.pop_front();
    aprsOut_.erase(aprsOut_.begin(), aprsOut_.begin() + (long)na);
}

// What an APRS packet going out is, for the TX text: "beacon", "message to AK9R: hello", "ack to AK9R".
std::string App::aprsTxWhat(const std::string& info) {
    aprs::Message m;
    if (aprs::parseMessage(info, m)) {
        if (m.isAck) return "ack to " + m.to;
        if (m.isRej) return "reject to " + m.to;
        return "message to " + m.to + ": " + m.text;
    }
    if (!info.empty() && (info[0] == '!' || info[0] == '=' || info[0] == '/' || info[0] == '@')) return "beacon";
    return "packet";
}

bool App::aprsBeaconsOn() const {
    return mode_ == DM_APRS ? seq.txEnabled : cfg.aprsSub == 2 && radio.isFtx1();
}

// APRS on the FTX-1's SUB side while an FT mode runs on MAIN (Settings, APRS: second receiver "receive and
// transmit"). FT8 comes first: APRS goes out only in the last part of a slot, after the FT signals of the slot have
// ended (FT8 13.0 s, FT4 5.2 s) and done 0.3 s before the next slot, never while RigDeck transmits, and only when
// it is not heard on the SUB channel. SUB must be on the APRS frequency in FM: RigDeck does not tune SUB, it checks.
// Beacons every "beacon interval" minutes, the first one a minute after it is switched on; messages and acks too.
bool App::aprsSubTick(int64_t mono) {                              // mtx_ held, not transmitting
    if (cfg.aprsSub != 2 || mode_ == DM_APRS || !radio.connected()) { subNextBeacon_ = 0; return false; }
    // Only between FT8 / FT4 transmissions: not in the other modes, and not with the radio in CW (its keyer and the
    // macros send on MAIN, and FT1 would move the transmitter to SUB in the middle).
    int rmode = radio.mode.load();
    if ((mode_ != DM_FT8 && mode_ != DM_FT4) || rmode == 3 || rmode == 7 || !rptText_.empty()) return false;
    auto note = [&](const std::string& t) {                        // why it waits: logged when it changes, or every 10 min
        if (t != subNote_ || mono - subNoteMono_ > 600000) { logLine("APRS on SUB: " + t); subNote_ = t; subNoteMono_ = mono; }
    };
    if (!radio.isFtx1()) { note("transmitting is for the FTX-1's SUB side only"); return false; }
    if (rfTripped_) { note("not sent: transmit disabled after USB drops while transmitting (Enable TX to go on)"); aprsOut_.clear(); return false; }
    if (!subNextBeacon_) subNextBeacon_ = mono + 60000;
    if (char why = aprsBeaconDue(mono, subNextBeacon_)) {
        aprsBeaconNow(" (SUB)", why);
        subNextBeacon_ = mono + (int64_t)cfg.aprsBeaconMin * 60000;
    }
    aprsMsgRetries(mono);
    if (aprsOut_.empty()) return false;
    if (!aprs::validCallSsid(aprsMyCall())) { aprsOut_.clear(); return false; }
    uint64_t sf = radio.subFreq.load();
    int sm = radio.subMode.load();
    if (!sf || sm < 0) { note("waiting for the radio to report SUB's frequency and mode"); return false; }
    if (llabs((long long)sf - cfg.aprsFreq) >= 5000 || sm != 5) {
        char b[160];
        bool offFreq = llabs((long long)sf - cfg.aprsFreq) >= 5000;
        snprintf(b, sizeof b, "not sent: SUB is on %.3f MHz%s; APRS needs %.3f MHz FM (set SUB on the radio)", sf / 1e6,
                 sm == 5 ? "" : offFreq ? " and not in FM" : " but not in FM", cfg.aprsFreq / 1e6);
        note(b);
        aprsOut_.clear();
        for (auto& m : aprsMsgs_) if (m.out && !m.acked && m.nextMono < 0) m.nextMono = mono + 30000;   // try again later
        return false;
    }
    if (!usbSerial || !usbAudio) return false;
    if (mode_ == DM_PSK31 && !pskPending_.empty()) return false;   // PSK31 text waiting: it goes first
    if (aprsDem2_.busy()) { aprsClearSince_ = 0; return false; }   // someone on the APRS channel
    if (!aprsClearSince_) aprsClearSince_ = mono + 300 + (mono % 7) * 100;
    if (mono < aprsClearSince_ || mono - aprsLastTx_ < 3000) return false;
    std::vector<std::vector<uint8_t>> frames;
    size_t na = 0;
    aprsBuildFrames(frames, na, false, mono);
    aprsMod_.start(frames, 48000, 300);
    int64_t airMs = (int64_t)(aprsMod_.seconds() * 1000) + 400;     // + the radio switching to SUB and to transmit
    if (mode_ != DM_PSK31) {                                        // FT8, FT4, FT-CW: in the quiet end of the slot
        if (!clk::valid()) { note("waiting for the clock (FT slots)"); return false; }
        const int64_t L = slotLen();
        int64_t tIn = clk::utcMs() % L, from = L == 7500 ? 5200 : 13000;
        if (from + airMs > L - 300) {                               // too long for one gap: one frame at a time
            while (frames.size() > 1) frames.pop_back();
            na = std::min<size_t>(na, 1);
            aprsMod_.start(frames, 48000, 300);
            airMs = (int64_t)(aprsMod_.seconds() * 1000) + 400;
            if (from + airMs > L - 300) { note("not sent: the packet is too long for the gap between FT slots"); aprsOut_.erase(aprsOut_.begin()); return false; }
        }
        if (tIn < from || tIn + airMs > L - 300) return false;
    }
    frames.clear();
    subTxNow_ = true;
    aprsBuildFrames(frames, na, true, mono);                        // (the same frames, now logged and taken off)
    while (frames.size() > na) frames.pop_back();
    aprsMod_.start(frames, 48000, 300);
    maxTxMs_ = (int64_t)(aprsMod_.seconds() * 1000) + 2000;
    aprsLastTx_ = mono;
    aprsClearSince_ = 0;
    aprsSeq_++;
    subNote_.clear();
    radio.txSub = true;
    startTx(GEN_APRS);
    return true;
}

void App::aprsTick(int64_t mono) {                                 // mtx_ held, not transmitting
    if (aprsTuneReq_ && radio.connected()) { bandReqHz_ = cfg.aprsFreq; aprsTuneReq_ = false; }
    std::vector<std::vector<uint8_t>> in;
    { std::lock_guard<std::mutex> lk(aprsInMtx_); in.swap(aprsIn_); }
    pkt_.me = pktMyCall();
    pkt_.acceptIncoming = cfg.pktAccept && seq.txEnabled;             // answering on its own only with Enable TX on
    for (const auto& b : in) {                                         // every frame: monitor, KISS, terminal, APRS
        ax25::Frame g;
        if (!ax25::decodeFcs(b.data(), b.size(), g)) continue;
        pktMon(ax25::monitor(g));
        { std::string h = upperTrim(g.src); pktHeard_[h] = clk::utcMs(); if (pktHeard_.size() > 40) { auto o = pktHeard_.begin(); for (auto it = pktHeard_.begin(); it != pktHeard_.end(); ++it) if (it->second < o->second) o = it; pktHeard_.erase(o); } }
        if (bbsActive()) { if (!bbsLoaded_) bbsTick(mono); bbs_.onFrame(g, mono); }
        if (kissClients.load() > 0) { std::lock_guard<std::mutex> lk(kissMtx_); if (kissRx_.size() < 50) kissRx_.emplace_back(b.begin(), b.end() - 2); }
        pkt_.onFrame(g, mono);
        aprs::Frame f;
        if (g.kind() == ax25::K_UI && aprs::decodeFrame(b.data(), b.size(), f)) aprsHandle(f);
    }
    pktTick(mono);
    bool onAprs = radio.freq.load() == 0 || llabs((long long)radio.freq.load() - cfg.aprsFreq) < 5000;   // the terminal may have tuned away
    // Beacons only while TX is enabled (the watchdog applies as for FT8); the first one soon after enabling.
    if (seq.txEnabled && !aprsWasEnabled_) aprsNextBeacon_ = mono + 5000;
    aprsWasEnabled_ = seq.txEnabled;
    char why = seq.txEnabled && onAprs && aprsNextBeacon_ ? aprsBeaconDue(mono, aprsNextBeacon_) : 0;
    if (why) {
        aprsBeaconNow("", why);
        aprsNextBeacon_ = mono + (int64_t)cfg.aprsBeaconMin * 60000;
    }
    // Outgoing messages: up to 3 sends, 30 s apart (counted from the send), until acknowledged. The next copy is
    // queued only after the last one went out, so a busy channel does not stack them up.
    aprsMsgRetries(mono);
    // Send when the channel has been clear for a moment (a random wait, so stations do not collide).
    if (aprsDem_.busy()) { aprsClearSince_ = 0; return; }
    if (!aprsClearSince_) aprsClearSince_ = mono + 300 + (mono % 7) * 100;
    if ((aprsOut_.empty() && pktOut_.empty()) || mono < aprsClearSince_ || mono - aprsLastTx_ < (pktOut_.empty() ? 3000 : 1000)) return;
    if (!radio.connected() || !usbAudio) return;
    // Never APRS in the wrong mode: a radio that reads its mode back must be in FM-D, or the packets go out as
    // SSB audio no APRS station can decode (FTX-1, 2026-12-19: three messages unanswered in DATA-U). Hold them,
    // set FM-D again (the read-back check above), and say so every 30 s until the radio takes it.
    if (onAprs && (radio.proto.load() == RP_CIV || radio.proto.load() == RP_YAESU) &&
        (radio.mode.load() != 5 || radio.dataMode.load() != 1)) {
        if (!modeWant_ && mono >= aprsModeNag_) {                     // (not while the check after a switch runs)
            aprsModeNag_ = mono + 30000;
            logLine("APRS held: the radio reads mode " + std::to_string(radio.mode.load()) + " data " +
                    std::to_string(radio.dataMode.load()) + ", not FM-D; setting FM-D again");
            status("APRS held: radio not in FM-D (setting it again; or set DATA-FM on the radio)");
            radio.setMode(5, 1);
            radio.setData(true);
            modeWant_ = 5; modeTries_ = 0; modeCheckAt_ = mono + 2500;
        }
        return;                                                    // packet frames too: they need FM as well
    }
    std::vector<std::vector<uint8_t>> frames;
    size_t np = std::min<size_t>(pktOut_.size(), 7);                     // packet frames first: a link is waiting on them
    frames.assign(pktOut_.begin(), pktOut_.begin() + (long)np);
    pktOut_.erase(pktOut_.begin(), pktOut_.begin() + (long)np);
    if (!aprs::validCallSsid(aprsMyCall()) || !onAprs) aprsOut_.clear();   // APRS only on its own frequency
    size_t na = 0;
    aprsBuildFrames(frames, na, true, mono);
    if (frames.empty()) return;
    aprsSeq_++;
    // Packet frames get a longer start (TX delay): the radio takes a moment to switch to transmit over USB and the
    // other station's receiver to open its squelch, and the first frame of a short start was lost (QTerm on a UV-Pro
    // never heard a single UA). APRS keeps 300 ms.
    aprsMod_.start(frames, 48000, np ? std::max(300, cfg.pktTxDelay) : 300);
    maxTxMs_ = (int64_t)(aprsMod_.seconds() * 1000) + 2000;
    aprsLastTx_ = mono;
    aprsClearSince_ = 0;
    if (np) {                                     // (snprintf: std::to_string(double) pulls ~125 kB of float code)
        char b[80];
        snprintf(b, sizeof b, "on the air: %d packet frame(s)%s, %.1f s", (int)np, na ? " + APRS" : "", aprsMod_.seconds());
        pktMon(b);
    }
    startTx(GEN_APRS);
}

void App::aprsQueueBeacon(const std::string& info) {              // mtx_ held
    for (auto& o : aprsOut_)
        if (!o.empty() && (o[0] == '=' || o[0] == '!' || o[0] == '@' || o[0] == '/')) { o = info; return; }
    aprsOut_.push_back(info);
}

bool App::aprsBeaconNow(const std::string& where, char why, std::string* srcOut) {   // mtx_ held
    double la, lo, kmh, crs;
    std::string src;
    if (!aprs::validCallSsid(aprsMyCall()) || !aprsMyPos(la, lo, src)) {
        logLine(aprs::validCallSsid(aprsMyCall()) ? "APRS beacon skipped: no position (Settings, APRS)" : "APRS beacon skipped: callsign-SSID not valid");
        return false;
    }
    aprsQueueBeacon(aprs::encodePosition(la, lo, cfg.aprsSym[0], cfg.aprsSym[1], cfg.aprsComment, true));
    bool moving = gpsMotion(kmh, crs);
    std::string how = why == 'S' ? ", SmartBeaconing" : why == 'C' ? ", SmartBeaconing: turn" : "";
    if (moving && (why == 'S' || why == 'C')) {
        char b[48];
        snprintf(b, sizeof b, " at %.0f km/h, course %.0f", kmh, crs);
        how += b;
    }
    logLine("APRS beacon queued" + where + ", position from " + src + how);
    int64_t mono = clk::monoMs();
    aprsLastBeaconMono_ = mono;
    aprsLastCourse_ = moving ? crs : -1;
    AprsTrailPt t;
    t.utc = clk::utcMs(); t.lat = la; t.lon = lo; t.why = why;
    if (!aprsTrail_.empty() && aprsTrail_.back().lat == la && aprsTrail_.back().lon == lo) aprsTrail_.back() = t;   // parked
    else aprsTrail_.push_back(t);
    while (aprsTrail_.size() > 1000) aprsTrail_.pop_front();
    aprsSeq_++;                                                    // the map redraws with the new trail point
    if (srcOut) *srcOut = src;
    return true;
}

bool App::gpsMotion(double& kmh, double& course) const {
    int64_t m = gpsMotionMono_;
    if (!m || clk::monoMs() - m > 10000 || gpsKmh_ < 0) return false;
    kmh = gpsKmh_;
    course = gpsCourse_;
    return true;
}

void App::gpsTakeMotion(const NmeaInfo& i) {                       // from the USB / UART threads
    if (!i.motionMono || i.motionMono == gpsMotionMono_) return;
    gpsKmh_ = i.speedKn >= 0 ? i.speedKn * 1.852f : -1;
    gpsCourse_ = i.courseDeg;
    gpsMotionMono_ = i.motionMono;
}

char App::aprsBeaconDue(int64_t mono, int64_t& next) {             // mtx_ held
    if (cfg.aprsBeaconMin <= 0) return 0;
    double kmh, crs;
    std::string src;
    double la, lo;
    // SmartBeaconing only with a live GPS that is also the position used (not a fixed position or the grid)
    if (cfg.aprsSmart && aprsLastBeaconMono_ && gpsMotion(kmh, crs) && aprsMyPos(la, lo, src) && src.find("GPS") != std::string::npos) {
        aprs::SmartBeacon c;
        c.fastS = cfg.aprsSbFast; c.slowS = cfg.aprsSbSlow * 60; c.lowKmh = cfg.aprsSbLow; c.highKmh = cfg.aprsSbHigh;
        c.turnDeg = cfg.aprsSbTurn; c.minTurnS = cfg.aprsSbMinTurn;
        if (c.highKmh <= c.lowKmh) c.highKmh = c.lowKmh + 1;
        int r = aprs::smartBeaconDue(c, kmh, crs, aprsLastCourse_, mono - aprsLastBeaconMono_);
        next = aprsLastBeaconMono_ + (int64_t)aprs::smartBeaconRateS(c, kmh) * 1000;
        return r == 2 ? 'C' : r == 1 ? 'S' : 0;
    }
    return mono >= next ? 'T' : 0;
}

// ---- packet radio
// Queue a frame for the air, unless the very same frame is already waiting: while the channel is busy a link
// keeps repeating its poll (RR) and answers every repeated SABM with UA, and those copies all went out together
// once the channel cleared.
bool App::pktQueue(const std::vector<uint8_t>& b) {                 // mtx_ held
    if (std::find(pktOut_.begin(), pktOut_.end(), b) != pktOut_.end()) return false;
    pktOut_.push_back(b);
    return true;
}
std::string App::pktMyCall() const { return cfg.pktCall.empty() ? upperTrim(cfg.call) : cfg.pktCall; }
void App::pktMon(const std::string& s) {                              // mtx_ held
    char t[12];
    time_t u = (time_t)(clk::utcMs() / 1000);
    struct tm tm;
    gmtime_r(&u, &tm);
    snprintf(t, sizeof t, "%02d:%02d:%02d ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    pktMon_.push_back({++pktMonN_, t + s});
    while (pktMon_.size() > 200) pktMon_.pop_front();
}
void App::pktTerm(const std::string& s) {                             // mtx_ held; first character: r received, s sent, i info
    pktTerm_.push_back({++pktTermN_, s});
    while (pktTerm_.size() > 400) pktTerm_.pop_front();
}
void App::pktTick(int64_t mono) {                                    // mtx_ held
    pkt_.me = pktMyCall();
    pkt_.acceptIncoming = cfg.pktAccept && seq.txEnabled;             // answering on its own only with Enable TX on
    pkt_.tick(mono);
    for (auto& e : pkt_.takeEvents()) {
        if (e.type == ax25::Link::Event::INFO) { pktTerm("i" + e.text); logLine("Packet: " + e.text); status("Packet: " + e.text); }
        else pktTerm("r" + e.text);
    }
    bool idle = pkt_.state() == ax25::Link::DISCONNECTED;
    for (auto& f : pkt_.takeOut()) {
        if (bbsLocal(f.dst)) { pktMon("   " + ax25::monitor(f) + "  (to this RigDeck's BBS, not on the air)"); bbsLocalFrame(f, mono); continue; }
        if (idle && !seq.txEnabled) continue;                         // no automatic answers (DM) without Enable TX
        if (!pktQueue(ax25::encodeFcs(f))) continue;
        pktMon("TX " + ax25::monitor(f));
    }
    std::deque<std::vector<uint8_t>> k;
    { std::lock_guard<std::mutex> lk(kissMtx_); k.swap(kissTx_); }
    for (auto& fr : k) {
        ax25::Frame g;
        if (!ax25::decode(fr.data(), fr.size(), g)) continue;
        // A program on this RigDeck's KISS port talking to this RigDeck's own BBS: the radio cannot hear its own
        // transmission, so the frame goes straight to the BBS (and its answers straight back), not on the air.
        if (bbsLocal(g.dst)) {
            kissLocal_.insert(upperTrim(g.src));
            if (kissLocal_.size() > 8) kissLocal_.erase(kissLocal_.begin());
            pktMon("KISS " + ax25::monitor(g) + "  (to this RigDeck's BBS, not on the air)");
            bbsLocalFrame(g, mono);
            continue;
        }
        if (!seq.txEnabled) {
            if (!kissTxWarned_) { status("KISS: a program on the network wants to transmit: press Enable TX"); logLine("KISS: frame from a program dropped, TX not enabled"); }
            kissTxWarned_ = true;
            continue;
        }
        kissTxWarned_ = false;
        std::vector<uint8_t> w = fr;
        uint16_t c = aprs::fcs(w.data(), w.size());
        w.push_back((uint8_t)(c & 0xFF));
        w.push_back((uint8_t)(c >> 8));
        pktOut_.push_back(w);
        pktMon("TX " + ax25::monitor(g) + "  (KISS)");
    }
    bbsTick(mono);
    while (pktOut_.size() > 40) pktOut_.erase(pktOut_.begin());
}

// The BBS answers on its own call-SSID (default: the packet call with -1), keeps messages on the microSD card,
// and sends only while TX is enabled; with TX off nobody can connect (it does not answer at all).
std::string App::bbsMyCall() const {
    if (!cfg.bbsCall.empty()) return cfg.bbsCall;
    std::string p = pktMyCall(), b = p.substr(0, p.find('-'));
    return b + (p == b + "-1" ? "-2" : "-1");
}
void App::bbsTick(int64_t mono) {                                     // mtx_ held
    if (!bbsActive() || bbsMyCall() == pktMyCall()) {
        if (bbsLoaded_) logLine("BBS: off");
        bbsLoaded_ = false;
        bbs_.dir.clear();
        return;
    }
    bbs_.call = bbsMyCall();
    bbs_.sysop = upperTrim(cfg.call);
    bbs_.maxUsers = seq.txEnabled ? 3 : 0;
    if (!bbsLoaded_) {
        bbs_.dir = logDir_ + "/bbs";
        bbs_.utcMs = [] { return clk::utcMs(); };
        bbs_.heard = [this] {
            std::vector<std::pair<int64_t, std::string>> v;
            for (const auto& h : pktHeard_) v.push_back({h.second, h.first});
            std::sort(v.rbegin(), v.rend());
            std::string o;
            for (size_t i = 0; i < v.size() && i < 20; i++) {
                time_t t = (time_t)(v[i].first / 1000);
                struct tm tm;
                gmtime_r(&t, &tm);
                char b[40];
                snprintf(b, sizeof b, "%-10s %02d:%02dZ\n", v[i].second.c_str(), tm.tm_hour, tm.tm_min);
                o += b;
            }
            return o;
        };
        bbs_.load();
        bbsLoaded_ = true;
        logLine("BBS: " + bbs_.call + " on, " + std::to_string(bbs_.msgs().size()) + " messages in " + bbs_.dir);
    }
    bbs_.tick(mono);
    for (auto& f : bbs_.takeOut()) {
        std::string to = upperTrim(f.dst);
        // to this RigDeck's own terminal, but only while that terminal is talking to the BBS: another station may
        // use the same call (QTerm on a handheld as AC9HP while RigDeck's terminal is AC9HP too)
        if (to == upperTrim(pktMyCall()) && pkt_.state() != ax25::Link::DISCONNECTED && upperTrim(pkt_.peer()) == upperTrim(bbsMyCall())) {
            pktMon("   " + ax25::monitor(f) + "  (BBS to this RigDeck's terminal)");
            pkt_.onFrame(f, mono);
            continue;
        }
        if (kissLocal_.count(to)) {                                   // to a program on this RigDeck's KISS port
            pktMon("   " + ax25::monitor(f) + "  (BBS to a program on the KISS port)");
            std::vector<uint8_t> b = ax25::encode(f);
            std::lock_guard<std::mutex> lk(kissMtx_);
            if (kissRx_.size() < 50) kissRx_.push_back(b);
            continue;
        }
        if (!seq.txEnabled) continue;
        if (!pktQueue(ax25::encodeFcs(f))) continue;
        pktMon("TX " + ax25::monitor(f) + "  (BBS)");
    }
    for (auto& l : bbs_.takeLog()) { pktMon("BBS: " + l); logLine("BBS: " + l); }
}
bool App::bbsLocal(const std::string& dst) const {
    return bbsActive() && bbsMyCall() != pktMyCall() && upperTrim(dst) == upperTrim(bbsMyCall());
}
void App::bbsLocalFrame(const ax25::Frame& f, int64_t mono) {        // mtx_ held; no radio involved, so no Enable TX
    if (!bbsLoaded_) bbsTick(mono);
    size_t keep = bbs_.maxUsers;
    bbs_.maxUsers = 3;
    bbs_.onFrame(f, mono);
    bbs_.maxUsers = keep;
}
bool App::bbsLoginOk(const std::string& call, const std::string& pw) const {
    std::string want = upperTrim(call);
    size_t p = 0;
    while (p < cfg.bbsUsers.size()) {
        size_t e = cfg.bbsUsers.find(',', p);
        if (e == std::string::npos) e = cfg.bbsUsers.size();
        std::string it = cfg.bbsUsers.substr(p, e - p);
        p = e + 1;
        size_t a = it.find(':'), b = it.find(':', a + 1);
        if (a == std::string::npos || b == std::string::npos) continue;
        if (upperTrim(it.substr(0, a)) != want) continue;
        std::string h = sha256::hex(it.substr(a + 1, b - a - 1) + pw), w = it.substr(b + 1);
        unsigned d = h.size() != w.size();
        for (size_t i = 0; i < h.size() && i < w.size(); i++) d |= (unsigned)(h[i] ^ w[i]);
        return d == 0;
    }
    return false;
}
int App::bbsNetOpen() {
    std::lock_guard<std::mutex> lk(mtx_);
    int64_t mono = clk::monoMs();
    if (!bbsLoaded_) bbsTick(mono);
    if (!bbsLoaded_ || cfg.bbsUsers.empty()) return 0;
    bbs_.checkLogin = [this](const std::string& c, const std::string& p) { return bbsLoginOk(c, p); };
    return bbs_.netOpen();
}
void App::bbsNetIn(int id, const std::string& text) {
    std::lock_guard<std::mutex> lk(mtx_);
    bbs_.netIn(id, text);
    for (auto& l : bbs_.takeLog()) { pktMon("BBS: " + l); logLine("BBS: " + l); }
}
std::string App::bbsNetTake(int id, bool& closed, bool& hideInput) {
    std::lock_guard<std::mutex> lk(mtx_);
    return bbs_.netTake(id, closed, hideInput);
}
void App::bbsNetDrop(int id) {
    std::lock_guard<std::mutex> lk(mtx_);
    bbs_.netDrop(id);
    for (auto& l : bbs_.takeLog()) { pktMon("BBS: " + l); logLine("BBS: " + l); }
}
std::string App::bbsJson() {                                          // mtx_ held
    std::string note = !cfg.bbsOn ? "off" : !logOnSd_ ? "needs a microSD card" : bbsMyCall() == pktMyCall() ? "BBS call must differ from the packet call" : "";
    std::string o = std::string("{\"on\":") + jbool(bbsActive() && note.empty()) + ",\"call\":" + jstr(bbsMyCall()) + ",\"note\":" + jstr(note) + ",\"count\":" + jnum((long long)bbs_.msgs().size()) +
                    ",\"telnet\":" + jnum((long long)cfg.bbsTelnet) + ",\"logins\":[";
    {
        bool f1 = true;
        size_t p = 0;
        while (p < cfg.bbsUsers.size()) {
            size_t e = cfg.bbsUsers.find(',', p);
            if (e == std::string::npos) e = cfg.bbsUsers.size();
            std::string it = cfg.bbsUsers.substr(p, e - p);
            p = e + 1;
            if (it.find(':') == std::string::npos) continue;
            o += std::string(f1 ? "" : ",") + jstr(it.substr(0, it.find(':')));
            f1 = false;
        }
    }
    o += "],\"users\":[";
    bool first = true;
    for (const auto& u : bbs_.users()) { o += std::string(first ? "" : ",") + jstr(u); first = false; }
    return o + "]}";
}
void App::kissFromHost(const std::vector<uint8_t>& frame) {
    std::lock_guard<std::mutex> lk(kissMtx_);
    if (kissTx_.size() < 20 && frame.size() >= 15 && frame.size() <= 400) kissTx_.push_back(frame);
}
void App::kissTake(std::vector<std::vector<uint8_t>>& out) {
    std::lock_guard<std::mutex> lk(kissMtx_);
    for (auto& f : kissRx_) out.push_back(std::move(f));
    kissRx_.clear();
}
std::string App::pktJson(uint32_t monSince, uint32_t termSince) {    // mtx_ held
    static const char* st[] = {"disconnected", "connecting", "connected", "disconnecting"};
    std::string o = std::string("{\"ok\":true,\"aprsMode\":") + jbool(mode_ == DM_APRS) + ",\"me\":" + jstr(pktMyCall()) + ",\"state\":" + jstr(st[pkt_.state()]) +
                    ",\"peer\":" + jstr(pkt_.peer()) + ",\"via\":" + jstr(pkt_.via()) + ",\"wait\":" + jnum((long long)pkt_.waiting()) +
                    ",\"queued\":" + jnum((long long)pktOut_.size()) + ",\"dcd\":" + jbool(aprsDem_.busy()) + ",\"txen\":" + jbool(seq.txEnabled) +
                    ",\"freq\":" + jnum((long long)radio.freq.load()) + ",\"pktFreq\":" + jnum(cfg.pktFreq) + ",\"aprsFreq\":" + jnum(cfg.aprsFreq) +
                    ",\"accept\":" + jbool(cfg.pktAccept != 0) + ",\"kiss\":{\"port\":" + jnum((long long)cfg.kissPort) + ",\"clients\":" + jnum((long long)kissClients.load()) + "}";
    o += ",\"monN\":" + jnum((long long)pktMonN_) + ",\"mon\":[";
    bool first = true;
    for (const auto& m : pktMon_) if (m.first > monSince) { o += std::string(first ? "" : ",") + "[" + jnum((long long)m.first) + "," + jstr(m.second) + "]"; first = false; }
    o += "],\"termN\":" + jnum((long long)pktTermN_) + ",\"term\":[";
    first = true;
    for (const auto& m : pktTerm_) if (m.first > termSince) { o += std::string(first ? "" : ",") + "[" + jnum((long long)m.first) + "," + jstr(m.second) + "]"; first = false; }
    return o + "],\"bbs\":" + bbsJson() + "}";
}

// Every APRS packet heard and sent, one line each, in a daily file next to the logs (microSD card or the board).
void App::aprsFileLog(const char* dir, const std::string& tnc2) {        // mtx_ held
    // On the microSD card only (Wayne): without one, the last 30 packets stay in memory (aprsRaw_). It runs on the
    // audio task, whose stack is in PSRAM, where a write to internal flash is not allowed.
    if (!logOnSd_) return;
    int64_t u = clk::utcMs();
    if (!clk::valid()) return;
    time_t t = (time_t)(u / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    char name[40], head[32];
    snprintf(name, sizeof name, "/aprs_%04d%02d%02d.txt", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    snprintf(head, sizeof head, "%02d:%02d:%02dZ %s ", tm.tm_hour, tm.tm_min, tm.tm_sec, dir);
    std::string line = head + tnc2.substr(0, 300) + "\n", d = textLogDir();
    if (!appendFile(d + name, line)) { mkdir(d.c_str(), 0777); appendFile(d + name, line); }   // folder gone (card formatted)
}

// Text logs (console, APRS) on the card go in one folder, RigDeck/logs, all of it downloadable from the web page.
std::string App::textLogDir() const { return logOnSd_ ? logDir_ + "/logs" : logDir_; }

// APRS day files written by 1.1.55 and earlier sit in RigDeck/ itself: moved into RigDeck/logs.
void App::moveOldTextLogs() {
    if (!logOnSd_) return;
    std::string to = textLogDir();
    mkdir(to.c_str(), 0777);
    std::vector<std::string> old;
    if (DIR* dp = opendir(logDir_.c_str())) {
        while (struct dirent* e = readdir(dp)) {
            std::string n = e->d_name;
            if (n.size() > 9 && n.compare(0, 5, "aprs_") == 0 && n.compare(n.size() - 4, 4, ".txt") == 0) old.push_back(n);
        }
        closedir(dp);
    }
    for (auto& n : old) moveInto(logDir_ + "/" + n, to + "/" + n, false);
}

// Map tracking (1.1.78-beta): this unit's own track from its GPS, whatever the mode. A point every 5 s at most,
// when it has moved 25 m from the last one; a fixed position or the grid is not a track.
void App::trackTick(int64_t mono) {
    if (!cfg.aprsTrack) return;
    if (mono < trackNextMono_) return;
    if (!gpsPosMono_ || mono - gpsPosMono_ > 15000 || (!cfg.aprsLat.empty() && !cfg.aprsLon.empty())) return;
    trackNextMono_ = mono + 5000;
    if (!ownTrack_.empty() && aprs::distanceKm(ownTrack_.back().lat, ownTrack_.back().lon, gpsLat_, gpsLon_) < 0.025) return;
    ownTrack_.push_back({clk::utcMs(), gpsLat_, gpsLon_});
    while (ownTrack_.size() > kOwnTrack) ownTrack_.pop_front();
    aprsSeq_++;                                                    // the map redraws with the new point
}

void App::trackedAppend(const std::string& call, int64_t utc, double lat, double lon) {
    if (!cfg.aprsTrackKeep || !logOnSd_) return;                   // kept on the card only (Wayne: no card, no keeping)
    char b[96];
    snprintf(b, sizeof b, "%s %lld %.5f %.5f\n", call.c_str(), (long long)utc, lat, lon);
    appendFile(trackedPath(), b);
}
void App::trackedSave() {
    if (!logOnSd_) return;
    std::string path = trackedPath();
    if (!cfg.aprsTrackKeep) return;
    std::string o;
    char b[96];
    for (const auto& call : aprsTracked_) {
        auto it = aprsSta_.find(std::string_view(call));
        if (it == aprsSta_.end() || !it->second.pos) { o += call + " 0 0 0\n"; continue; }
        for (const auto& t : it->second.trail) { snprintf(b, sizeof b, "%s %lld %.5f %.5f\n", call.c_str(), (long long)t.utc, t.lat, t.lon); o += b; }
        snprintf(b, sizeof b, "%s %lld %.5f %.5f\n", call.c_str(), (long long)it->second.utc, it->second.lat, it->second.lon);
        o += b;
    }
    std::string tmp = path + ".new";
    remove(tmp.c_str());
    if (!appendFile(tmp, o)) return;
    remove(path.c_str());
    rename(tmp.c_str(), path.c_str());
}
void App::trackedLoad() {
    aprsTracked_.clear();
    if (!cfg.aprsTrackKeep || !logOnSd_) return;
    FILE* f = fopen(trackedPath().c_str(), "r");
    if (!f) return;
    char line[128], call[16];
    long long utc;
    double la, lo;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%15s %lld %lf %lf", call, &utc, &la, &lo) != 4) continue;
        aprsTracked_.insert(call);
        if (!utc) continue;                                         // tracked, no position yet
        auto sit = aprsSta_.find(std::string_view(call));
        if (sit == aprsSta_.end()) sit = aprsSta_.emplace(pstr(call), AprsSta{}).first;
        AprsSta& s = sit->second;
        s.call = pstr(call);
        if (s.pos) { s.trail.push_back({s.utc, s.lat, s.lon}); if (s.trail.size() > kTrackedTrail) s.trail.erase(s.trail.begin()); }
        s.pos = true; s.lat = la; s.lon = lo; s.utc = utc;
    }
    fclose(f);
    if (!aprsTracked_.empty()) logLine("APRS: tracking " + std::to_string(aprsTracked_.size()) + " station(s) again (kept over the restart)");
    trackedSave();                                                  // one line per place again
}

App::AprsView App::aprsView(bool withLists) {
    std::lock_guard<std::mutex> lk(mtx_);
    AprsView v;
    v.me = aprsMyCall();
    v.havePos = aprsMyPos(v.lat, v.lon, v.src);
    v.dcd = mode_ == DM_APRS ? aprsDem_.busy() : aprsDem2_.busy();
    v.queued = (int)aprsOut_.size();
    v.txEn = seq.txEnabled;
    v.freq = cfg.aprsFreq;
    v.seq = aprsSeq_;
    int64_t mono = clk::monoMs();
    int64_t nb = mode_ == DM_APRS ? aprsNextBeacon_ : subNextBeacon_;
    v.nextS = aprsBeaconsOn() && cfg.aprsBeaconMin > 0 && nb ? (int)std::max<int64_t>(0, (nb - mono) / 1000) : -1;
    if (!withLists) return v;
    if (cfg.aprsTrail) v.trail.assign(aprsTrail_.begin(), aprsTrail_.end());
    v.tracking = cfg.aprsTrack;
    if (cfg.aprsTrack) v.track.assign(ownTrack_.begin(), ownTrack_.end());
    for (const auto& kv : aprsSta_) {
        const AprsSta& s = kv.second;
        AprsStaView x;
        x.call = s.call; x.comment = s.comment; x.path = s.path; x.lat = s.lat; x.lon = s.lon; x.pos = s.pos;
        x.table = s.table; x.sym = s.sym; x.utc = s.utc; x.heard = s.heard;
        x.tracked = aprsTracked_.count(std::string_view(s.call)) > 0;
        if (cfg.aprsTrack == 2 || x.tracked) x.trail = s.trail;
        if (s.pos && v.havePos) { x.km = aprs::distanceKm(v.lat, v.lon, s.lat, s.lon); x.brg = aprs::bearingDeg(v.lat, v.lon, s.lat, s.lon); }
        v.st.push_back(x);
    }
    std::sort(v.st.begin(), v.st.end(), [](const AprsStaView& a, const AprsStaView& b) { return a.utc > b.utc; });
    for (const auto& m : aprsMsgs_) v.msgs.push_back({m.utc, m.from, m.to, m.text, m.out, m.acked, m.tries > 3 ? 3 : m.tries, m.n});
    return v;
}

std::string App::aprsJson() {                                     // mtx_ held
    std::string o = "{\"me\":" + jstr(aprsMyCall());
    double la = 0, lo = 0;
    std::string src;
    bool havePos = aprsMyPos(la, lo, src);
    char b[96];
    if (havePos) { snprintf(b, sizeof b, ",\"lat\":%.5f,\"lon\":%.5f,\"src\":", la, lo); o += b; o += jstr(src); }
    int64_t mono = clk::monoMs();
    int64_t nb = mode_ == DM_APRS ? aprsNextBeacon_ : subNextBeacon_;
    o += ",\"next\":" + jnum(aprsBeaconsOn() && cfg.aprsBeaconMin > 0 && nb ? std::max<int64_t>(0, (nb - mono) / 1000) : -1);
    if (mode_ != DM_APRS && cfg.aprsSub)                               // the second receiver: SUB as the radio reports it
        o += ",\"sub\":{\"f\":" + jnum((long long)radio.subFreq.load()) + ",\"m\":" + jnum(radio.subMode.load()) + ",\"tx\":" + jbool(cfg.aprsSub == 2 && radio.isFtx1()) + "}";
    o += std::string(",\"dcd\":") + jbool(mode_ == DM_APRS ? aprsDem_.busy() : aprsDem2_.busy()) + ",\"queued\":" + jnum((int64_t)aprsOut_.size()) + ",\"freq\":" + jnum(cfg.aprsFreq);
    std::vector<const AprsSta*> v;
    for (const auto& kv : aprsSta_) v.push_back(&kv.second);
    std::sort(v.begin(), v.end(), [](const AprsSta* x, const AprsSta* y) { return x->utc > y->utc; });
    if (v.size() > 60) v.resize(60);
    o += ",\"st\":[";
    for (size_t i = 0; i < v.size(); i++) {
        const AprsSta& s = *v[i];
        if (i) o += ",";
        o += "{\"c\":" + jstr(sstr(s.call)) + (aprsTracked_.count(std::string_view(s.call)) ? ",\"tr\":1" : "") + ",\"t\":" + jnum(s.utc) + ",\"n\":" + jnum(s.heard) + ",\"sym\":" + jstr(std::string(1, s.table) + s.sym) + ",\"cm\":" + jstr(sstr(s.comment)) + ",\"p\":" + jstr(sstr(s.path));
        if (s.pos) {
            snprintf(b, sizeof b, ",\"lat\":%.4f,\"lon\":%.4f", s.lat, s.lon);
            o += b;
            if (havePos) { snprintf(b, sizeof b, ",\"km\":%.1f,\"brg\":%d", aprs::distanceKm(la, lo, s.lat, s.lon), aprs::bearingDeg(la, lo, s.lat, s.lon)); o += b; }
        }
        o += "}";
    }
    // the mailbox: the newest 25 of each box (this goes out with every /api/state), and how many each holds
    int nIn = 0, nOut = 0;
    for (const auto& m : aprsMsgs_) (m.out ? nOut : nIn)++;
    o += "],\"mbIn\":" + jnum(nIn) + ",\"mbOut\":" + jnum(nOut) + ",\"msgs\":[";
    {
        int kIn = 0, kOut = 0;
        bool first = true;
        for (size_t i = 0; i < aprsMsgs_.size(); i++) {
            const auto& m = aprsMsgs_[i];
            int& k = m.out ? kOut : kIn;
            if ((m.out ? nOut : nIn) - k++ > 25) continue;
            if (!first) o += ",";
            first = false;
            o += "{\"n\":" + jnum((int64_t)m.n) + ",\"t\":" + jnum(m.utc) + ",\"f\":" + jstr(m.from) + ",\"to\":" + jstr(m.to) + ",\"x\":" + jstr(m.text) + ",\"out\":" + jbool(m.out) +
                 std::string(",\"ack\":") + jbool(m.acked) + ",\"tries\":" + jnum(m.tries > 3 ? 3 : m.tries) + "}";
        }
    }
    o += "],\"raw\":[";
    for (size_t i = 0; i < aprsRaw_.size(); i++) {
        if (i) o += ",";
        o += "[" + jnum(aprsRaw_[i].first) + "," + jstr(aprsRaw_[i].second) + "]";
    }
    return o + "]}";
}

// ---- logging ------------------------------------------------------------------------------------
static bool appendAdif(const std::string& path, const std::string& rec) {
    FILE* probe = fopen(path.c_str(), "r");
    bool fresh = !probe;
    if (probe) fclose(probe);
    return appendFile(path, (fresh ? adifHeader() : std::string()) + rec + "\n");
}

void App::logQso(const QsoRecord& in) {              // mtx_ held
    QsoRecord q = in;
    q.myCall = cfg.call;
    q.myGrid = cfg.grid;
    q.op = cfg.op;
    q.mySig = cfg.mySig;
    q.mySigInfo = cfg.mySigInfo;
    if (!q.freqHz) q.freqHz = radio.freq.load() + (uint64_t)(mode_ == DM_PSK31 ? pskFreq_.load() : mode_ == DM_JTTY ? jttyFreq_.load() : cfg.txFreq);
    std::string rec = adifRecord(q);
    // Every QSO goes to two files: the current log, which the operator can clear, and the
    // archive, which keeps everything. Clearing the current log therefore never loses a contact.
    bool saved = true;
    // (header first when a file is new, so programs that expect one read it)
    for (const std::string& p : {archivePath(), logPath()})
        if (!fileExists(p)) { if (FILE* f = fopen(p.c_str(), "w")) { fputs(adifHeader().c_str(), f); fclose(f); } }
    if (appendAdif(archivePath(), rec)) archiveCount_++;
    else { archiveBehind_ = true; saved = false; }
    if (appendAdif(logPath(), rec)) logCount_++;
    else saved = false;
    {
        std::string band = adifField(rec, "BAND"), m = workedMode(adifField(rec, "MODE"), adifField(rec, "SUBMODE"));
        uint32_t d = (uint32_t)atol(adifField(rec, "QSO_DATE").c_str());
        worked_.insert(workedKey(q.call, band, m), d);
        dxNote(q.call, band, m, d);
        if (wlOn_ && d) {                                            // the shared list: the master adds it, a copy queues it
            std::string line = upperTrim(q.call) + "," + band + "," + m + "," + std::to_string(d);
            if (cfg.wlRole == 1) wl_.add(line);
            else if (cfg.wlRole == 2) wl_.queue(line);
        }
    }
    workedDay_.insert(dayKey(rec));
    if (!q.name.empty()) names_[pstr(upperTrim(q.call))] = pstr(q.name);
    recent_.push_back(q);
    while (recent_.size() > 30) recent_.pop_front();
    status(saved ? "Logged " + q.call : "QSO with " + q.call + " could not be saved to the device (storage full?)");
    if (cfg.logProto != LOG_NONE && !cfg.logHost.empty()) {
        std::lock_guard<std::mutex> nl(netMtx_);
        if (netQ_.size() < 50) netQ_.push_back({pstr(rec), false});
        netCv_.notify_one();
    }
    unsent_++;
}

// A contact's identity for "already sent": call, start and band/mode, so an edited comment or
// report does not make it go again, but a changed call or time does.
std::string App::sentKey(std::string_view rec) {
    return upperTrim(adifField(rec, "CALL")) + "|" + adifField(rec, "QSO_DATE") + "|" + adifField(rec, "TIME_ON").substr(0, 4) + "|" +
           adifField(rec, "BAND") + "|" + adifField(rec, "MODE") + "|" + adifField(rec, "SUBMODE");
}
void App::sentLoad() {
    std::lock_guard<std::mutex> nl(netMtx_);
    sent_.clear();
    FILE* f = fopen(sentPath().c_str(), "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (n) sent_.bulkAdd(line);
    }
    fclose(f);
    sent_.finish();
}
int App::countUnsent() {                               // mtx_ held
    std::lock_guard<std::mutex> nl(netMtx_);
    int n = 0;
    adifForEach(logPath(), [&](std::string_view r, int, long) { if (!sent_.contains(sentKey(r))) n++; return true; });
    return n;
}
// "Send unsent": counts what the logging program does not have, then the network thread queues it
// in batches (syncRefill), so a whole archive never sits in memory.
int App::queueUnsent(bool archive) {                   // mtx_ held
    int n = 0;
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        PSet queued;                                   // already on their way: not counted twice
        for (auto& it : netQ_) queued.insert(pstr(sentKey(it.rec)));
        adifForEach(archive ? archivePath() : logPath(), [&](std::string_view r, int, long) {
            std::string k = sentKey(r);
            if (!sent_.contains(k) && !queued.count(k)) n++;
            return true;
        });
        if (!n) return 0;
        syncFile_ = archive ? 1 : 0;
        syncOff_ = 0;
        syncPending_ = true;
    }
    syncRefill();
    return n;
}
void App::syncRefill() {                               // mtx_ held
    std::lock_guard<std::mutex> nl(netMtx_);
    if (syncFile_ < 0) { syncPending_ = false; return; }
    std::string path = syncFile_ ? archivePath() : logPath();
    PSet queued;
    for (auto& it : netQ_) queued.insert(pstr(sentKey(it.rec)));
    int scanned = 0;
    bool more = false;
    long off = syncOff_;
    adifForEach(path, [&](std::string_view r, int, long end) {
        if (++scanned > 2000 || netQ_.size() >= 100) { more = true; return false; }   // the rest next time
        std::string k = sentKey(r);
        if (!sent_.contains(k) && !queued.count(k)) { queued.insert(pstr(k)); netQ_.push_back({pstr(r), false}); }
        off = end;
        return true;
    }, syncOff_);
    syncOff_ = off;
    if (!more) { syncFile_ = -1; syncPending_ = false; }
    netCv_.notify_one();
}

bool App::netOnce() {
    std::string rec, host;
    QsoRecord q;
    int proto, port;
    bool isTest = false;
    bool refill;
    { std::lock_guard<std::mutex> nl(netMtx_); refill = netQ_.empty() && syncPending_; }
    if (refill) { std::lock_guard<std::mutex> lk(mtx_); syncRefill(); }
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        if (netQ_.empty()) return false;
        rec = sstr(netQ_.front().rec);
        isTest = netQ_.front().test;
    }
    q = adifToQso(rec);                              // the record is the one source (also for a resend)
    {
        std::lock_guard<std::mutex> lk(mtx_);
        proto = cfg.logProto; host = cfg.logHost; port = cfg.logPort;
    }
    bool ok = false;
    // UDP has no answer: a packet to the logger's LAN address leaves even when the board is out on a phone's hotspot
    // (or only its own), and the contact was marked sent (mobile unit, 2026-12-30 trip: 21 contacts lost). Sent only
    // when the logger is on a network the board is on; otherwise it waits in the queue, as a TCP failure does.
    bool away = proto != LOG_TCP_ADIF && proto != LOG_NONE && netCanReach && !netCanReach(host);
    static std::string primed;                       // a first packet to a host can be lost while its address is looked up
    if (!away && proto != LOG_TCP_ADIF && proto != LOG_NONE && primed != host) {
        static const uint8_t z = 0;
        netSendUdp(host, 9, &z, 1);                  // discard port; only makes the network learn the host
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        primed = host;
    }
    if (away) {
        ok = false;
    } else if (proto == LOG_TCP_ADIF) {
        std::string line = rec + "\r\n";
        ok = netSendTcp(host, port, (const uint8_t*)line.data(), line.size());
    } else if (proto == LOG_UDP_ADIF) {
        ok = netSendUdp(host, port, (const uint8_t*)rec.data(), rec.size());
    } else if (proto == LOG_UDP_WSJTX) {
        auto hb = wsjtxHeartbeat("RigDeck", fwVersion);
        auto p5 = wsjtxQsoLogged("RigDeck", q);
        auto p12 = wsjtxLoggedAdif("RigDeck", rec);
        netSendUdp(host, port, hb.data(), hb.size());
        ok = netSendUdp(host, port, p5.data(), p5.size());
        ok = netSendUdp(host, port, p12.data(), p12.size()) && ok;
    } else ok = true;                                // forwarding was switched off: drop it
    static const char* const pn[] = {"off", "TCP ADIF", "UDP ADIF", "UDP WSJT-X"};
    char m[160];
    snprintf(m, sizeof m, "%s %s to %s:%d (%s)%s", ok ? "sent" : "could not send", q.call.c_str(), host.c_str(), port,
             proto >= 0 && proto <= 3 ? pn[proto] : "?", away ? ": not on the logger's network" : "");
    {
        std::lock_guard<std::mutex> nl(netMtx_);
        if (logFn && (ok || netLast_ != m)) logFn(m);   // the same failure every 15 s is logged once
    }
    std::lock_guard<std::mutex> nl(netMtx_);
    netLast_ = m;
    netLastMs_ = clk::valid() ? clk::utcMs() : 0;
    if (ok) {
        netQ_.pop_front();
        netOk_++;
        if (!isTest && proto != LOG_NONE) {          // remember it, so "Send unsent" skips it
            std::string k = sentKey(rec);
            if (sent_.insert(k)) {
                appendFile(sentPath(), k + "\n");
                if (unsent_ > 0) unsent_--;
            }
        }
    } else netFail_++;
    return ok;
}

// Dead man's switch: can the internet be reached? (Settings: deadman, deadmanHost "host[:port]",
// TCP port 53 by default.) Runs on the network thread; up to 3 s per check.
void App::inetCheck() {
    inetCheckMono_ = clk::monoMs();
    std::string host;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!cfg.deadman) { inet_ = -1; inetMiss_ = 0; return; }
        host = cfg.deadmanHost;
    }
    int port = 53;
    size_t c = host.rfind(':');
    if (c != std::string::npos && c + 1 < host.size()) { port = atoi(host.c_str() + c + 1); host = host.substr(0, c); }
    if (port <= 0 || port > 65535) port = 53;
    bool ok = netReachable(host, port, 3000);
    std::lock_guard<std::mutex> lk(mtx_);
    if (ok) {
        inetMiss_ = 0;
        if (inet_ == 0) status("Internet is back (" + host + "). Automatic operation stays off until you enable TX.");
        inet_ = 1;
    } else if (++inetMiss_ >= 3 && inet_ != 0) {
        inet_ = 0;
        if (logFn) logFn(("dead man's switch: " + host + ":" + std::to_string(port) + " not reachable 3 times in a row").c_str());
        if (seq.txEnabled && (seq.opMode == 1 || seq.opMode == 2))
            status(seq.dxCall.empty() ? "No internet: stopping automatic operation (dead man's switch)"
                                      : "No internet: finishing the QSO with " + seq.dxCall + ", then stopping (dead man's switch)");
    }
}

void App::netLoop() {
    for (;;) {
        bool work;
        {
            std::unique_lock<std::mutex> nl(netMtx_);
            netCv_.wait_for(nl, std::chrono::seconds(10), [this] { return !netQ_.empty() || syncPending_.load(); });
            work = !netQ_.empty();
        }
        if (clk::monoMs() - storMono_ >= 30000) storRefresh();
        if (clk::monoMs() - inetCheckMono_ >= 20000) inetCheck();
        if (!work) {
            if (syncPending_) { std::lock_guard<std::mutex> lk(mtx_); syncRefill(); }
            continue;
        }
        if (netOnce()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));   // a whole log: do not flood the receiver
            bool empty;
            { std::lock_guard<std::mutex> nl(netMtx_); empty = netQ_.empty(); }
            if (empty) {
                std::lock_guard<std::mutex> lk(mtx_);
                if (syncPending_) syncRefill();
                else unsent_ = countUnsent();
            }
        } else {                                     // keep it queued and try again in a while
            std::unique_lock<std::mutex> nl(netMtx_);
            netCv_.wait_for(nl, std::chrono::seconds(15));
        }
    }
}

// ---- web API ------------------------------------------------------------------------------------
// Dial frequencies per mode and band (the same as the web page's band buttons). Changing the mode moves the radio
// to the new mode's frequency on the band it is on, so FT8 on 40 m -> FT4 goes to 7.0475 MHz; APRS goes to the
// APRS frequency in FM-D, and leaving APRS goes back to the band used before it.
static long long modeBandHz(int mode, const std::string& band) {
    // FT2 and JTTY: the dials RigDeck-Surface (the Pi version) uses; both modes are new and these may still move.
    struct E { const char* b; long long ft8, ft4, cw, psk, ft2, jtty; };
    static const E t[] = {{"160m", 1840000, 0, 1835000, 0, 1843000, 1838000}, {"80m", 3573000, 3575000, 3565000, 3580000, 3578000, 3575000},
                          {"60m", 5357000, 0, 0, 0, 5360000, 0}, {"40m", 7074000, 7047500, 7065000, 7070000, 7062000, 7090000},
                          {"30m", 10136000, 10140000, 10125000, 10142000, 10144000, 10140000},
                          {"20m", 14074000, 14080000, 14065000, 14070000, 14084000, 14090000},
                          {"17m", 18100000, 18104000, 18095000, 18100000, 18108000, 18100000},
                          {"15m", 21074000, 21140000, 21065000, 21070000, 21144000, 21090000},
                          {"12m", 24915000, 24919000, 24910000, 24920000, 24923000, 24920000},
                          {"10m", 28074000, 28180000, 28065000, 28120000, 28184000, 28090000},
                          {"6m", 50313000, 50318000, 50095000, 0, 50316000, 50160000},
                          {"2m", 144174000, 144170000, 144065000, 0, 144077000, 144160000}};
    for (const E& e : t)
        if (band == e.b) return mode == DM_FT4 ? e.ft4 : mode == DM_FT2 ? e.ft2 : mode == DM_JTTY ? e.jtty : mode == DM_CW ? e.cw : mode == DM_PSK31 ? e.psk : e.ft8;
    return 0;
}

void App::setMode(int m) {
    if (m < 0 || m > DM_JTTY || m == mode_) return;
    long long cur = radio.proto != RP_NONE && radio.freq ? (long long)radio.freq.load() : cfg.dialHz;
    if (m == DM_APRS) {
        if (mode_ != DM_APRS && cur) preAprsHz_ = cur;              // to come back to
    } else {
        long long from = mode_ == DM_APRS && preAprsHz_ ? preAprsHz_ : cur;
        long long hz = from ? modeBandHz(m, bandName((uint64_t)from)) : 0;
        if (!hz && mode_ == DM_APRS) hz = from;                      // no frequency for this mode there: the old one
        if (hz && hz != cur) bandReqHz_ = hz;                        // set in tick() once not transmitting, with USB-D
        else if (hz && mode_ == DM_APRS) bandReqHz_ = hz;            // same frequency: still back to USB-D
    }
    if (m == DM_APRS) { aprsTuneReq_ = true; aprsNextBeacon_ = 0; }
    if (m == DM_CW) { cwDecFreq_ = cfg.txFreq; cwDecFreqDirty_ = true; }   // FT-CW: the decoder follows the tapped tone
    else if (mode_ == DM_CW) { cwDecFreq_ = cfg.cwDecFreq; cwDecFreqDirty_ = true; }
    logLine(std::string("mode ") + modeName(mode_) + " -> " + modeName(m) +
            (m == DM_APRS ? ", radio to FM-D " + std::to_string(cfg.aprsFreq) + " Hz" : bandReqHz_ ? ", radio to USB-D " + std::to_string(bandReqHz_) + " Hz" : ""));
    if (txState_ == ST_TX) haltReq_ = true;
    stopRepeat("mode changed");
    seq.txEnabled = false;
    seq.clearQso();
    mode_ = m;
    reinit_ = true;
    decodes_.clear();
}

// For the console log: which settings a save changes ("key: old -> new"; passwords only named).
static std::string settingsDiff(const Settings& cur, const std::map<std::string, std::string>& a) {
    // The current values are looked up in the saved text itself, not copied into a map: a map of all
    // ~200 settings is ~200 small blocks, which on the board come from internal RAM (the mobile unit,
    // 2026-12-31: a save from the touch screen took DMA-capable RAM to 0 kB twice).
    std::string t = "\n" + cur.serialize(false);                    // one block, in PSRAM on the board
    auto oldOf = [&](const std::string& k, std::string& v) {
        size_t p = t.find("\n" + k + "=");
        if (p == std::string::npos) return false;
        p += k.size() + 2;
        v.assign(t, p, t.find('\n', p) - p);
        return true;
    };
    auto cut = [](const std::string& v) { return v.size() > 60 ? v.substr(0, 60) + "..." : v; };
    std::string o;
    int n = 0;
    for (const auto& kv : a) {
        if (kv.first == "c" || kv.first == "msetFor") continue;
        std::string ov;
        bool had = oldOf(kv.first, ov);
        if (had && ov == kv.second) continue;
        if (had && !ov.empty() && !kv.second.empty()) {                // the same number written another way (0x88, 136)
            char *e1 = nullptr, *e2 = nullptr;
            long a1 = strtol(ov.c_str(), &e1, 0), a2 = strtol(kv.second.c_str(), &e2, 0);
            if (!*e1 && !*e2 && a1 == a2) continue;
        }
        bool secret = kv.first.find("Pass") != std::string::npos;
        if (n++ < 12) o += (o.empty() ? "" : "; ") + kv.first + (secret ? " (changed)" : ": " + cut(ov) + " -> " + cut(kv.second));
    }
    if (n > 12) o += "; and " + std::to_string(n - 12) + " more";
    return o.empty() ? "no changes" : o;
}

static int parkProg(const std::string& tag);

std::string App::command(const std::string& c, const std::map<std::string, std::string>& a) {
    if (c == "otanet") {                                           // Install latest from the internet (board downloads)
        std::string err;
        if (!otaNetFn) err = "not on this build";
        else if (otaNetFn(arg(a, "ch") == "beta", err)) return "{\"ok\":true}";
        return "{\"ok\":false,\"err\":" + jstr("Could not start the update: " + err) + "}";
    }
    if (c == "audsave") {                                          // (web handler / touch screen, not the audio task)
        std::string err, n = audioSave(err);
        return n.empty() ? "{\"ok\":false,\"err\":" + jstr("Could not save the audio: " + err) + "}" : "{\"ok\":true,\"file\":" + jstr(n) + "}";
    }
    if (c == "aprsmailtext") return "{\"ok\":true,\"text\":" + jstr(aprsMailText(arg(a, "box"))) + "}";   // (Share; takes mtx_)
    if (c == "bootask" && arg(a, "item") == "log") {                   // power-up question: start a new log?
        { std::lock_guard<std::mutex> lk(mtx_); askLog_ = false; }
        if (arg(a, "v") == "yes") return command("clearlog", {{"confirm", "yes"}});
        return "{\"ok\":true}";
    }
    std::lock_guard<std::mutex> lk(mtx_);
    if (c != "time" && c != "gpsinfo") lastUiMono_ = clk::monoMs();                   // the page's background clock sync is not operator activity
    auto ok = [] { return std::string("{\"ok\":true}"); };
    auto err = [](const std::string& e) { return "{\"ok\":false,\"err\":" + jstr(e) + "}"; };
    auto needCall = [&]() { return !validCall(cfg.call) || !validGrid(cfg.grid); };

    if (c == "gpsinfo") return gpsJson();
    if (c == "time") {
        long long ms = atoll(arg(a, "ms").c_str());
        if (ms < 1600000000000LL) return err("bad time");
        // NTP and GPS win over the browser's clock; never step mid-transmission.
        if (ntpSynced || txState_ == ST_TX || clk::monoMs() - gpsLastMono.load() < 60000) return ok();
        if (radioClockMono_ && clk::monoMs() - radioClockMono_ < 15 * 60000) return ok();   // the radio's clock is set from GPS
        if (!clk::valid() || llabs(ms - clk::utcMs()) > 150) clk::setUtcMs(ms, "browser");
        return ok();
    }
    if (c == "wifi") {                                               // home network: do=connect (saved settings) | disconnect
        std::string d = arg(a, "do");                                // net=1..4: that settings slot first
        if (d != "connect" && d != "disconnect") return err("bad wifi action");
        if (d == "connect" && cfg.staNets().empty()) return err("Enter the home network name first");
        if (!wifiControl) return err("not available");
        int net = 0;
        if (d == "connect" && !arg(a, "net").empty()) {
            int slot = atoi(arg(a, "net").c_str());
            const std::string* names[] = {&cfg.staSsid, &cfg.staSsid2, &cfg.staSsid3, &cfg.staSsid4};
            if (slot < 1 || slot > 4) return err("bad network number");
            if (names[slot - 1]->empty()) return err(slot == 1 ? "Enter the home network name first" : "Enter network " + std::to_string(slot) + "'s name first");
            for (int k = 0; k < slot; k++) if (!names[k]->empty()) net++;   // its place among the networks set
        }
        wifiControl(d == "connect" ? net : -1);
        return ok();
    }
    if (c == "ping") return ok();                                    // operator activity only (feeds the TX watchdog)
    if (c == "trim") { clk::trim(atoi(arg(a, "ms").c_str())); return ok(); }
    if (c == "mode") {
        std::string m = arg(a, "m");
        setMode(m == "FT4" ? DM_FT4 : m == "FT2" ? DM_FT2 : m == "JTTY" ? DM_JTTY : m == "PSK31" ? DM_PSK31 : m == "CW" ? DM_CW : m == "APRS" ? DM_APRS : DM_FT8);
        return ok();
    }
    if (c == "band" || c == "freq") {
        long long hz = atoll(arg(a, "hz").c_str());
        if (hz < 100000 || hz > 470000000LL) return err("frequency out of range");
        if (txState_ == ST_TX) return err("not while transmitting");
        bandReqHz_ = hz;
        seq.clearQso();
        return ok();
    }
    // ---- front-panel style radio control (the "radio" screen) ----
    // The front-panel settings are polled while the touch screen's radio page is open, or while a web page asked
    // within the last 15 s (it repeats the ask while its radio panel is shown).
    if (c == "rext") {
        if (arg(a, "src") == "web") webExtUntil_ = clk::monoMs() + 15000;
        else touchExt_ = arg(a, "v") == "1";
        radio.extPoll = touchExt_ || clk::monoMs() < webExtUntil_;
        return ok();
    }
    if (c == "rwidth" || c == "rpitch" || c == "rrit" || c == "rriton") {
        int v = atoi(arg(a, "v").c_str());
        if (c == "rwidth") { if (v < 50 || v > 10000) return err("bad width"); radio.setWidth(v); }
        else if (c == "rpitch") { if (v < 300 || v > 900) return err("pitch 300..900 Hz"); radio.setPitch(v); }
        else if (c == "rrit") { if (v < -9999 || v > 9999) return err("RIT -9999..9999 Hz"); radio.setRit(v); }
        else radio.setRitOn(v != 0);
        return ok();
    }
    if (c == "qsy" || c == "rstep") {                                // change frequency only; mode is left alone
        long long hz = c == "qsy" ? atoll(arg(a, "hz").c_str()) : (long long)radio.freq.load() + atoll(arg(a, "d").c_str());
        if (hz < 30000 || hz > 470000000LL) return err("frequency out of range");
        if (txState_ == ST_TX) return err("not while transmitting");
        radio.setFreq((uint64_t)hz);
        radio.freq = (uint64_t)hz;                                   // show it at once; the radio's reply confirms
        if (radio.proto == RP_NONE) { cfg.dialHz = hz; cfg.save(dir_ + "/settings.txt"); }
        return ok();
    }
    if (c == "rmode" || c == "rdata" || c == "rvfo") {
        if (txState_ == ST_TX) return err("not while transmitting");
        seq.txEnabled = false;                                       // leaving the digital setup: no automatic transmissions
        seq.clearQso();
        modeWant_ = 0;                                               // the operator's own mode: no USB-D / FM-D re-check
        if (c == "rmode") radio.setMode((uint8_t)strtol(arg(a, "m").c_str(), nullptr, 16), (uint8_t)atoi(arg(a, "fil", "1").c_str()));
        else if (c == "rdata") radio.setData(arg(a, "v") == "1");
        else radio.vfo((uint8_t)strtol(arg(a, "v").c_str(), nullptr, 16));
        return ok();
    }
    // ---- FM repeaters ----
    if (c == "rptlist") return rptJson(arg(a, "hidden") == "1");
    if (c == "rptuse") {
        Repeater* r = rptFind(atoi(arg(a, "id").c_str()));
        if (!r) return err("no such repeater");
        if (txState_ == ST_TX) return err("not while transmitting");
        if (!radio.connected() && radio.proto.load() != RP_NONE) return err("no radio connected");
        seq.txEnabled = false;                                       // no automatic transmissions in FM
        seq.clearQso();
        modeWant_ = 0;                                               // FM is the operator's choice: no USB-D re-check
        rptNote_ = radio.setRepeater(r->rxHz, r->dup, r->offHz, r->toneMode, r->txTone());
        rptCur_ = r->id;
        if (radio.proto.load() != RP_NONE) radio.freq = r->rxHz;
        char b[96];
        snprintf(b, sizeof b, "repeater: %s %.4f MHz %s%s", r->name.c_str(), r->rxHz / 1e6, r->dup == '+' ? "+" : r->dup == '-' ? "-" : "",
                 r->toneMode ? (" tone " + std::to_string(r->txTone() / 10) + "." + std::to_string(r->txTone() % 10)).c_str() : "");
        logLine(std::string(b) + (rptNote_.empty() ? "" : " (" + rptNote_ + ")"));
        return "{\"ok\":true,\"note\":" + jstr(rptNote_) + "}";
    }
    if (c == "rpthome") {                                            // a home repeater (the four buttons), v=1 / 0
        Repeater* r = rptFind(atoi(arg(a, "id").c_str()));
        if (!r) return err("no such repeater");
        bool on = arg(a, "v", "1") == "1";
        if (on && !r->home) {
            int n = 0;
            for (auto& x : rpt_) if (x.home) n++;
            if (n >= 4) return err("four home repeaters already: take one off first");
        }
        r->home = on;
        rptSave();
        return ok();
    }
    if (c == "rpthide" || c == "rptdel") {
        int id = atoi(arg(a, "id").c_str());
        if (c == "rptdel" && arg(a, "all") == "yes") { rpt_.clear(); rptSave(); logLine("repeaters: list cleared"); return ok(); }
        for (size_t i = 0; i < rpt_.size(); i++)
            if (rpt_[i].id == id) {
                if (c == "rptdel") rpt_.erase(rpt_.begin() + i); else rpt_[i].hidden = arg(a, "v", "1") == "1";
                rptSave();
                return ok();
            }
        return err("no such repeater");
    }
    if (c == "rptadd" || c == "rptedit") {
        Repeater n;
        Repeater* r = c == "rptedit" ? rptFind(atoi(arg(a, "id").c_str())) : &n;
        if (!r) return err("no such repeater");
        Repeater t = *r;
        std::string why;
        if (!rptFromFields(t, arg(a, "rx"), arg(a, "dup"), arg(a, "off"), arg(a, "tone"), arg(a, "rt"), arg(a, "ct"), why)) return err(why);
        if (!rptSetPos(t, arg(a, "pos"), why)) return err(why);
        t.name = arg(a, "name");
        t.comment = arg(a, "cm");
        std::string m = arg(a, "mode");
        t.mode = m.empty() ? "FM" : m;                               // FM unless the operator says otherwise (Wayne)
        if (c == "rptadd") { t.id = rptNextId_++; rpt_.push_back(t); } else *r = t;
        rptSave();
        return "{\"ok\":true,\"id\":" + std::to_string(t.id) + "}";
    }
    if (c == "rptpos") {                                             // touch screen: a grid square or lat, lon for one
        Repeater* r = rptFind(atoi(arg(a, "id").c_str()));
        if (!r) return err("no such repeater");
        std::string why;
        if (!rptSetPos(*r, arg(a, "pos"), why)) return err(why);
        rptSave();
        return ok();
    }
    if (c == "rdigital") {                                           // back to the digital setup (leaving SSB/CW)
        if (txState_ == ST_TX) return err("not while transmitting");
        int want = mode_ == DM_APRS ? 5 : 1;                         // FM-D for APRS, USB-D for the rest
        if (want == 5) { radio.setMode(5, 1); radio.setData(true); } else radio.setUsbData();
        bool readBack = radio.proto.load() == RP_CIV || radio.proto.load() == RP_YAESU;
        modeWant_ = readBack ? want : 0;                             // checked and sent again like after a band change
        modeTries_ = 0;
        modeCheckAt_ = clk::monoMs() + 2500;
        return ok();
    }
    if (c == "rlevel") {
        int sub = (int)strtol(arg(a, "sub").c_str(), nullptr, 16), v = atoi(arg(a, "v").c_str());
        if (sub < 1 || sub > 15 || v < 0 || v > 100) return err("bad level");
        radio.setLevel((uint8_t)sub, v);
        radio.level[sub] = v;
        return ok();
    }
    if (c == "rfunc") {
        int sub = (int)strtol(arg(a, "sub").c_str(), nullptr, 16), v = atoi(arg(a, "v").c_str());
        if (sub < 0 || sub >= 0x50 || v < 0 || v > 9) return err("bad function");
        radio.setFunc((uint8_t)sub, (uint8_t)v);
        return ok();
    }
    if (c == "ratt") { radio.setAtt((uint8_t)strtol(arg(a, "v").c_str(), nullptr, 16)); return ok(); }
    if (c == "txen") {
        bool on = arg(a, "v") == "1";
        if (on && needCall()) return err("Set your callsign and grid in Settings first");
        if (on && !clk::valid()) return err("Clock not set yet");
        seq.txEnabled = on;
        if (on) seq.waitNext = false;                               // enabling TX starts things: no extra prompt
        watchdogTripped_ = false;
        rfTripped_ = false; usbTxDrops_ = 0;
        syncSeq();
        if (on && cfg.opMode == OP_AUTO_CQ && seq.dxCall.empty()) seq.startCq();
        if (!on) tuneReq_ = false;
        return ok();
    }
    if (c == "halt") {
        // an update stops transmitting first (ota.cpp, why=update): Enable TX as it was is what comes back after it
        if (arg(a, "why") == "update") txKeepHoldUntil_ = clk::monoMs() + 10 * 60000;
        seq.halt();
        tuneReq_ = false;
        pskPending_.clear();
        if (txState_ == ST_TX) haltReq_ = true;
        return ok();
    }
    if (c == "op") {
        cfg.set("opMode", arg(a, "v"));
        cfg.save(dir_ + "/settings.txt");
        syncSeq();
        seq.setOpMode(cfg.opMode);
        return ok();
    }
    if (c == "cq") {
        if (needCall()) return err("Set your callsign and grid in Settings first");
        syncSeq();
        seq.startCq();
        return ok();
    }
    if (c == "nextqso") {                                            // POTA mode: start the next QSO
        if (needCall()) return err("Set your callsign and grid in Settings first");
        syncSeq();
        seq.nextQso();
        if (clk::valid()) seq.txEnabled = true;
        watchdogTripped_ = false;
        rfTripped_ = false; usbTxDrops_ = 0;
        lastUiMono_ = clk::monoMs();
        status(seq.opMode == 2 ? "Next QSO: answering the next CQ heard" : "Next QSO: calling CQ");
        return ok();
    }
    if (c == "call") {                                               // work the sender of a decoded message
        if (needCall()) return err("Set your callsign and grid in Settings first");
        uint32_t id = (uint32_t)atoll(arg(a, "id").c_str());
        for (auto& d : decodes_) {
            if (d.id != id) continue;
            ParsedMsg p;
            if (!parseMsg(sstr(d.text), p) || p.from.empty() || p.from == cfg.call) return err("Nothing to call in that message");
            syncSeq();
            if (seq.blocked(p.from)) return err(p.from + " is on your do-not-work list (Settings, Choosing stations)");
            bool reply = p.to == cfg.call && p.kind != K_OTHER && p.kind != K_CQ;
            if (seq.tapExtra(p, d.snr, d.parity, reply)) { status("Also working " + p.from); return ok(); }
            if (reply) seq.respondTo(p, d.snr, d.parity);
            else seq.callStation(p.from, (p.kind == K_CQ || p.kind == K_GRID) ? p.grid : "", d.snr, d.parity);
            if (clk::valid()) seq.txEnabled = true;
            watchdogTripped_ = false;
            rfTripped_ = false; usbTxDrops_ = 0;
            return ok();
        }
        return err("That decode has scrolled away");
    }
    if (c == "dx") {
        std::string call = upperTrim(arg(a, "call")), grid = upperTrim(arg(a, "grid"));
        if (!validCall(call)) return err("bad callsign");
        seq.dxCall = call;
        seq.dxGrid = isGrid4(grid) ? grid : "";
        if (!arg(a, "rpt").empty()) seq.rptSent = atoi(arg(a, "rpt").c_str());
        return ok();
    }
    if (c == "txmsg") { syncSeq(); seq.setTxMsg(atoi(arg(a, "n").c_str())); return ok(); }
    if (c == "free") {
        std::string t = upperTrim(arg(a, "text"));
        if (t.empty() || t.size() > 13) return err("free text is 1-13 characters");
        seq.freeText = t;
        seq.setTxMsg(7);
        return ok();
    }
    if (c == "clear") { seq.clearQso(); return ok(); }
    if (c == "logdx") {                                              // log the contact now, even unfinished, then CQ
        if (needCall()) return err("Set your callsign and grid in Settings first");
        std::string call = seq.dxCall;
        int r = seq.forceLog();
        if (r == -1) return err("No QSO in progress to log");
        if (r == -2) return err("No signal report sent or received yet; nothing to log");
        syncSeq();
        if (seq.confirmEach && (seq.opMode == 1 || seq.opMode == 2)) {   // POTA mode: the operator starts the next one
            seq.clearQso();
            seq.waitNext = true;
            status((r == 1 ? call + " was already logged" : "Logged " + call) + "; press Next QSO to start the next one");
            if (txState_ == ST_TX) haltReq_ = true;
            return ok();
        }
        status(r == 1 ? call + " was already logged; calling CQ" : "Logged " + call + "; calling CQ");
        seq.startCq();
        if (txState_ == ST_TX) haltReq_ = true;                     // stop the call to them; CQ in the next slot
        if (clk::valid()) seq.txEnabled = true;
        watchdogTripped_ = false;
        rfTripped_ = false; usbTxDrops_ = 0;
        return ok();
    }
    if (c == "txfreq") {
        if (!cfg.set("txFreq", arg(a, "hz"))) return err("200-2900 Hz");
        if (mode_ == DM_CW) { cwDecFreq_ = cfg.txFreq; cwDecFreqDirty_ = true; }   // decoder listens where you tapped
        saveSoon();                                                  // kept over a restart
        return ok();
    }
    if (c == "cwdecfreq") {
        int f = atoi(arg(a, "hz").c_str());
        if (f < 200 || f > 2900) return err("200-2900 Hz");
        cwDecFreq_ = f;
        cwDecFreqDirty_ = true;
        return ok();
    }
    if (c == "cwdecclr") { cwDecText_.clear(); cwDecClr_++; return ok(); }
    if (c == "parity") {
        if (!cfg.set("cqParity", arg(a, "v"))) return err("0 or 1");
        seq.cqParity = seq.txParity = cfg.cqParity;
        saveSoon();
        return ok();
    }
    if (c == "tune") {
        if (arg(a, "v") == "1" && cfg.tuneRadio && radio.proto.load() == RP_YAESU) {   // the radio's tuner / ATAS
            if (!usbSerial) return err("Radio not connected");
            if (!radio.startTuner()) return err("This radio has no tuner command");
            logLine("Tune: radio tuner started (AC002)");
            return ok();
        }
        if (arg(a, "v") == "1" && (!usbSerial || !usbAudio)) return err("Radio not connected");
        tuneReq_ = arg(a, "v") == "1";
        return ok();
    }
    if (c == "pskfreq") {
        int f = atoi(arg(a, "hz").c_str());
        if (f < 200 || f > 2900) return err("200-2900 Hz");
        pskFreq_ = f;
        pskFreqDirty_ = true;
        return ok();
    }
    if (c == "jttyfreq") {                                           // the lowest tone, for sending and listening
        int f = atoi(arg(a, "hz").c_str());
        if (f < 200 || f > 2800) return err("200-2800 Hz");
        jttyFreq_ = f;
        jttyFreqDirty_ = true;
        return ok();
    }
    if (c == "jttytx") {
        if (needCall()) return err("Set your callsign and grid in Settings first");
        if (mode_ != DM_JTTY) return err("Switch to JTTY first");
        std::string t = jttyNormalize(arg(a, "text"));
        if (t.empty()) return err("Nothing to send");
        if (jttyPending_.size() >= 5) return err("transmit queue full");
        jttyPending_.push_back(t);                                   // up to 80 characters, one transmission
        return ok();
    }
    if (c == "jttyclr") { std::lock_guard<std::mutex> lk(mtx_); jttyText_.clear(); return ok(); }
    if (c == "psktx") {
        if (needCall()) return err("Set your callsign and grid in Settings first");
        if (mode_ != DM_PSK31) return err("Switch to PSK31 first");
        std::string t = arg(a, "text");
        if (t.empty() || t.size() > 500) return err("1-500 characters");
        if (pskPending_.size() + t.size() > 1000) return err("transmit queue full");
        pskPending_ += t;                                            // sent as the next over
        return ok();
    }
    if (c == "callname") {                                           // the name for a call being typed in the logger
        // From the logs first (a name logged before), then QRZ's answers so far; else QRZ is asked in the background
        // and "pending" tells the page to ask again shortly. Nothing here waits on the network.
        std::string call = upperTrim(arg(a, "call"));
        if (!validCall(call)) return "{\"ok\":true,\"name\":\"\",\"src\":\"\"}";
        auto look = [&](const NameMap& m, const std::string& k) -> const PStr* {
            auto it = m.find(std::string_view(k));
            return it == m.end() ? nullptr : &it->second;
        };
        // the call as typed, then without a prefix or suffix (W1ABC/P, VE3/W1ABC -> W1ABC)
        std::string base = call;
        {
            size_t best = 0, from = 0;
            std::string pick;
            while (from <= call.size()) {
                size_t sl = call.find('/', from);
                std::string part = call.substr(from, sl == std::string::npos ? std::string::npos : sl - from);
                if (part.size() > best) { best = part.size(); pick = part; }
                if (sl == std::string::npos) break;
                from = sl + 1;
            }
            if (!pick.empty()) base = pick;
        }
        for (const std::string& k : {call, base}) if (const PStr* n = look(names_, k))
            return "{\"ok\":true,\"name\":" + jstr(std::string(n->data(), n->size())) + ",\"src\":\"log\"}";
        if (cfg.qrzUser.empty() || cfg.qrzPass.empty() || !qrzLookup) return "{\"ok\":true,\"name\":\"\",\"src\":\"\"}";
        if (const PStr* n = look(qrzNames_, base))
            return "{\"ok\":true,\"name\":" + jstr(std::string(n->data(), n->size())) + ",\"src\":\"" + (n->empty() ? "" : "qrz") + "\"}";
        if (sta_.state != "connected") return "{\"ok\":true,\"name\":\"\",\"src\":\"\"}";   // no internet: skip
        if (!qrzAsked_.count(base)) {                                // one at a time: the newest call typed replaces the last
            qrzAsked_.clear();
            qrzAsked_.insert(base);
            qrzLookup(base);
        }
        return "{\"ok\":true,\"name\":\"\",\"src\":\"\",\"pending\":true}";
    }
    if (c == "qrztest") {                                            // Settings: log in to QRZ.com and look up our own call
        if (cfg.qrzUser.empty() || cfg.qrzPass.empty()) return err("Enter the QRZ.com user and password, then Save");
        if (!qrzLookup) return err("not available on this board");
        if (sta_.state != "connected") return err("Not on a network with internet: join one first (Settings, Network)");
        std::string me = upperTrim(cfg.call.empty() ? cfg.qrzUser : cfg.call);
        qrzNames_.erase(pstr(me));
        qrzAsked_.clear();
        qrzLookup("!" + me);                                         // "!": a test, the answer goes to the status line
        return ok();
    }
    if (c == "logqso") {                                             // manual entry: the logger, PSK31, or a fix-up
        QsoRecord q;
        q.call = upperTrim(arg(a, "call"));
        if (!validCall(q.call)) return err("bad callsign");
        q.grid = upperTrim(arg(a, "grid"));
        if (!q.grid.empty() && !validGrid(q.grid)) return err("bad grid");
        // The logger names the mode; without one the digital mode in use is logged.
        std::string m = upperTrim(arg(a, "mode"));
        if (m == "AUTO") {                                           // whatever the radio is doing
            int rm = radio.mode.load();
            m = rm == 3 || rm == 7 ? "CW" : rm == 2 ? "AM" : rm == 5 ? "FM" : rm == 4 || rm == 8 ? "RTTY" : rm == 0x17 ? "DIGITALVOICE" : "SSB";
        }
        bool manual = !m.empty();
        if (m == "SSB" || m == "CW" || m == "AM" || m == "FM" || m == "RTTY" || m == "DIGITALVOICE") {
            q.mode = m;
        } else if (manual) return err("bad mode");
        else if (mode_ == DM_PSK31) { q.mode = "PSK"; q.submode = "PSK31"; }
        else if (mode_ == DM_FT4) { q.mode = "MFSK"; q.submode = "FT4"; }
        else if (mode_ == DM_FT2) { q.mode = "MFSK"; q.submode = "FT2"; }
        else if (mode_ == DM_JTTY) { q.mode = "MFSK"; q.submode = "JTTY"; }
        else if (mode_ == DM_CW) q.mode = "CW";
        else q.mode = "FT8";
        const char* dflt = q.mode == "SSB" || q.mode == "AM" || q.mode == "FM" || q.mode == "DIGITALVOICE" ? "59" : "599";
        q.rstSent = arg(a, "rs", dflt).substr(0, 6);
        q.rstRcvd = arg(a, "rr", dflt).substr(0, 6);
        if (q.rstSent.empty()) q.rstSent = dflt;
        if (q.rstRcvd.empty()) q.rstRcvd = dflt;
        q.name = arg(a, "name").substr(0, 30);
        q.comment = arg(a, "comment").substr(0, 60);
        if (manual) {                                                // the dial frequency, not dial + audio offset
            std::string ft = arg(a, "freq");                           // typed by the operator: MHz, kHz or Hz
            long long hz = atoll(arg(a, "hz", "0").c_str());
            if (!ft.empty()) {
                hz = (long long)parseDialFreq(ft);
                if (!hz) return err("Frequency not understood: enter MHz, e.g. 14.250");
            }
            q.freqHz = hz > 0 ? (uint64_t)hz : radio.freq.load();
            if (!q.freqHz) return err("Frequency unknown: connect the radio or enter a frequency");
            if (q.mode == "SSB") {                                      // the radio's sideband if it is on this frequency, else the convention
                int rm = radio.mode.load();
                if (hz <= 0 && (rm == 0 || rm == 1)) q.submode = rm == 0 ? "LSB" : "USB";
                else q.submode = q.freqHz < 10000000ULL && !(q.freqHz >= 5000000ULL && q.freqHz < 5600000ULL) ? "LSB" : "USB";
            }
        }
        if (!clk::valid()) return err("Clock not set yet");
        bool dupe = workedCheck(q.call, bandName(q.freqHz ? q.freqHz : radio.freq.load()), workedMode(q.mode, q.submode));
        q.startMs = q.endMs = clk::utcMs();
        logQso(q);
        if (dupe) status("Logged " + q.call + " (worked before on this band)");
        return ok();
    }
    // ---- CW through the radio's own keyer (logger macros) ----
    if (c == "cwsend" || c == "macro") {
        bool wasRpt = !rptText_.empty();
        stopRepeat("another message pressed");                         // any macro pressed ends a repeat, sent or not
        if (wasRpt) status("CW repeat stopped");
        if (!radio.connected()) return err("Radio not connected");
        if (txState_ == ST_TX) return err("not while transmitting");
        int rm = radio.mode.load();
        if (rm != 3 && rm != 7) return err("Radio is not in CW mode");
        std::string text;
        if (c == "macro") {
            int n = atoi(arg(a, "n").c_str());
            if (n < 1 || n > 6) return err("bad macro");
            text = expandMacro(cfg.macro[n - 1], upperTrim(arg(a, "call")), arg(a, "rs", "599"), arg(a, "name"));
            if (text.find("{CALL}") != std::string::npos) return err("Enter a callsign first");
        } else text = arg(a, "text");
        if (upperTrim(text).empty()) return err("nothing to send");
        if (text.size() > Radio::cwMax(radio.proto)) return err("Too long for this radio's keyer");
        stopRepeat(nullptr);
        seq.txEnabled = false;
        logLine(c == "macro" ? "CW macro " + arg(a, "n") + " of set \"" + cfg.msetName(cfg.msetOn) + "\"" +
                                   (arg(a, "repeat") == "1" ? " (long press)" : "") + ": " + upperTrim(text)
                             : "CW typed: " + upperTrim(text));
        radio.sendCw(text);
        if (c == "macro" && arg(a, "repeat") == "1" && cfg.macroRptN > 1) {   // long press: send it again and again
            rptText_ = text;
            rptN_ = cfg.macroRptN;
            rptDone_ = 1;
            rptLeft_ = cfg.macroRptN - 1;
            rptNext_ = clk::monoMs() + macroMs(text) + cfg.macroRptSec * 1000LL;
            rptMark(clk::monoMs());
            rptFreq_ = radio.freq.load();
            status("CW repeat 1/" + std::to_string(rptN_) + ": " + upperTrim(text));
            logLine("CW repeat: " + upperTrim(text) + ", " + std::to_string(rptN_) + " times, " + std::to_string(cfg.macroRptSec) + " s apart");
        } else {
            status("CW: " + upperTrim(text));
        }
        return ok();
    }
    if (c == "cwstop") {
        bool wasRpt = !rptText_.empty();
        stopRepeat(wasRpt ? "Stop" : nullptr);
        radio.stopCw();
        status(wasRpt ? "CW repeat stopped" : "CW stopped");
        return ok();
    }
    // ---- APRS ----
    if (c == "aprsbeacon" || c == "aprsmsg") {
        if (mode_ != DM_APRS && !(cfg.aprsSub == 2 && radio.isFtx1()))   // or on the FTX-1's SUB, between FT transmissions
            return err("Switch to APRS first (or Settings, APRS: second receiver, receive and transmit)");
        if (!aprs::validCallSsid(aprsMyCall())) return err("Set your callsign in Settings first");
        if (c == "aprsbeacon") {
            double la, lo;
            std::string src;
            if (!aprsMyPos(la, lo, src)) return err("No position: set a grid, a fixed position, or a GPS");
            aprsBeaconNow(" by hand", 'H', &src);
            status("APRS: position beacon queued (" + src + ")");
            return ok();
        }
        std::string to = upperTrim(arg(a, "to")), text = expandMacro("|" + arg(a, "text"), arg(a, "to").empty() ? "" : upperTrim(arg(a, "to")), "");
        if (!aprs::validCallSsid(to)) return err("Address the message to a callsign, e.g. W9ABC-7");
        if (text.empty() || text.size() > 67) return err("Message text: 1 to 67 characters");
        for (unsigned char ch : text) if (ch < 32 || ch > 126 || ch == '|' || ch == '~' || ch == '{') return err("Plain letters, digits and punctuation only");
        AprsMsg m;
        m.utc = clk::utcMs(); m.from = aprsMyCall(); m.to = to; m.text = text; m.out = true;
        m.id = std::to_string(++aprsMsgId_ % 1000);
        m.tries = 0; m.nextMono = 0;                                       // the first copy goes at once
        aprsMsgAdd(m);
        aprsSeq_++;
        return ok();
    }
    // ---- packet terminal (APRS mode: the same modem) ----
    if (c == "pktview") return pktJson((uint32_t)atol(arg(a, "mon").c_str()), (uint32_t)atol(arg(a, "term").c_str()));
    if (c == "pktconn" || c == "pktsend" || c == "pktui" || c == "pkttune") {
        if (mode_ != DM_APRS) return err("Switch to APRS first: packet uses the APRS modem (2 m FM)");
        int64_t now = clk::monoMs();
        if (c == "pkttune") {
            long long hz = arg(a, "f") == "aprs" ? cfg.aprsFreq : arg(a, "f") == "pkt" ? cfg.pktFreq : atoll(arg(a, "f").c_str());
            if (hz < 1800000 || hz > 450000000) return err("Not a frequency");
            bandReqHz_ = hz;
            logLine("Packet: radio to " + std::to_string(hz) + " Hz");
            return ok();
        }
        if (c == "pktconn") {
            std::string e;
            pkt_.me = pktMyCall();
            if (!pkt_.connect(upperTrim(arg(a, "call")), arg(a, "via"), now, e)) return err(e);
            pktTick(now);
            return ok();
        }
        if (c == "pktsend") {
            std::string t = arg(a, "text");
            if (t.size() > 2000) return err("Too long");
            if (pkt_.state() != ax25::Link::CONNECTED) return err("Not connected");
            pkt_.send(t + "\n");
            pktTerm("s" + t + "\n");
            pktTick(now);
            return ok();
        }
        // unproto: a UI frame to anyone (CQ, a beacon), through digipeaters if wanted
        std::string to = upperTrim(arg(a, "to")), t = arg(a, "text");
        if (to.empty()) to = "CQ";
        if (!ax25::validCall(to) || !ax25::validCall(pktMyCall())) return err("Callsigns: letters and digits, -SSID 0..15");
        if (t.empty() || t.size() > 256) return err("Text: 1 to 256 characters");
        ax25::Frame f;
        f.dst = to; f.src = pktMyCall(); f.ctl = ax25::ctlU(ax25::K_UI, false); f.pid = 0xF0; f.info = t;
        std::string v = upperTrim(arg(a, "via")), cur;
        for (size_t i = 0; i <= v.size(); i++) { char ch = i < v.size() ? v[i] : ','; if (ch == ',' || ch == ' ') { if (!cur.empty()) f.path.push_back(cur); cur.clear(); } else cur += ch; }
        for (const auto& d : f.path) if (!ax25::validCall(d)) return err("Not a digipeater call: " + d);
        pktOut_.push_back(ax25::encodeFcs(f));
        pktMon("TX " + ax25::monitor(f));
        pktTerm("s[UI to " + to + "] " + t + "\n");
        return ok();
    }
    // ---- BBS sysop (web page): list, read, post, kill
    // ---- BBS telnet logins (web page): call + password; an empty password removes the login
    if (c == "bbsuser") {
        std::string call = upperTrim(arg(a, "call")), pw = arg(a, "pw");
        if (!ax25::validCall(call)) return err("Not a callsign: " + call);
        if (!pw.empty() && pw.size() < 6) return err("Use a password of at least 6 characters");
        std::string keep;
        size_t p = 0;
        while (p < cfg.bbsUsers.size()) {
            size_t e = cfg.bbsUsers.find(',', p);
            if (e == std::string::npos) e = cfg.bbsUsers.size();
            std::string it = cfg.bbsUsers.substr(p, e - p);
            p = e + 1;
            if (it.empty() || upperTrim(it.substr(0, it.find(':'))) == call) continue;
            keep += (keep.empty() ? "" : ",") + it;
        }
        if (!pw.empty()) {
            std::string salt = sha256::hex(call + std::to_string(clk::utcMs()) + std::to_string(clk::monoMs())).substr(0, 16);
            keep += (keep.empty() ? "" : ",") + call + ":" + salt + ":" + sha256::hex(salt + pw);
        }
        if (keep.size() > 2000) return err("Too many logins");
        cfg.bbsUsers = keep;
        if (!cfg.save(dir_ + "/settings.txt")) return err("Could not save the settings");
        logLine("BBS: telnet login " + std::string(pw.empty() ? "removed" : "set") + " for " + call);
        return ok();
    }
    if (c == "bbslist" || c == "bbsread" || c == "bbspost" || c == "bbskill") {
        if (!bbsActive()) return err(cfg.bbsOn ? "The BBS needs a microSD card" : "The BBS is off (Settings, Packet)");
        if (!bbsLoaded_) bbsTick(clk::monoMs());
        if (!bbsLoaded_) return err("The BBS call must differ from the packet call");
        if (c == "bbslist") {
            std::string o = "{\"ok\":true,\"msgs\":[";
            int k = 0;
            for (auto it = bbs_.msgs().rbegin(); it != bbs_.msgs().rend() && k < 200; ++it, ++k) {
                const bbs::Msg& m = it->second;
                o += std::string(k ? "," : "") + "{\"n\":" + jnum(m.n) + ",\"from\":" + jstr(m.from) + ",\"to\":" + jstr(m.to) + ",\"subj\":" + jstr(m.subject) +
                     ",\"date\":" + jstr(m.date) + ",\"read\":" + jbool(m.read) + ",\"size\":" + jnum((long long)m.body.size()) + "}";
            }
            return o + "]}";
        }
        int n = atoi(arg(a, "n").c_str());
        if (c == "bbsread") {
            auto it = bbs_.msgs().find(n);
            if (it == bbs_.msgs().end()) return err("No message " + std::to_string(n));
            return "{\"ok\":true,\"body\":" + jstr(it->second.body) + "}";
        }
        if (c == "bbskill") { if (!bbs_.kill(n)) return err("No message " + std::to_string(n)); logLine("BBS: sysop killed message " + std::to_string(n)); return ok(); }
        std::string e;
        if (!bbs_.post(upperTrim(cfg.call), arg(a, "to"), arg(a, "subj"), arg(a, "body"), e)) return err(e);
        for (auto& l : bbs_.takeLog()) { pktMon("BBS: " + l); logLine("BBS: " + l); }
        return ok();
    }
    if (c == "pktdisc") { pkt_.disconnect(clk::monoMs()); pktTick(clk::monoMs()); return ok(); }
    if (c == "aprsclear") {                                         // (tracked stations stay)
        for (auto it = aprsSta_.begin(); it != aprsSta_.end();) it = aprsTracked_.count(std::string_view(it->first)) ? std::next(it) : aprsSta_.erase(it);
        aprsRaw_.clear(); return ok();                              // (the mailbox has its own Delete)
    }
    if (c == "aprsdel") {                                           // mailbox: n=<number>, or box=in|out (all of it)
        std::string box = arg(a, "box");
        uint32_t n = (uint32_t)atol(arg(a, "n").c_str());
        if (!n && box != "in" && box != "out") return err("Which message?");
        size_t before = aprsMsgs_.size();
        for (auto it = aprsMsgs_.begin(); it != aprsMsgs_.end();)
            if (n ? it->n == n : (box == "out") == it->out) it = aprsMsgs_.erase(it); else ++it;
        size_t gone = before - aprsMsgs_.size();
        if (!gone) return err("Already deleted");
        mailboxSave();
        aprsSeq_++;
        logLine("APRS mailbox: " + std::to_string(gone) + " message(s) deleted" + (n ? "" : box == "in" ? " (the whole inbox)" : " (the whole outbox)"));
        return ok();
    }
    if (c == "aprstrack") {                                         // Track call: c=CALL-SSID, on=1 / 0
        std::string call = upperTrim(arg(a, "c"));
        bool on = arg(a, "on") != "0";
        // (any station heard can be tracked: objects and items have names other than callsigns)
        if (call.empty() || call.size() > 9 || call.find_first_of(" \t\r\n") != std::string::npos) return err("Not a station: " + call);
        if (on) {
            if (!aprsTracked_.insert(call).second) return ok();
            auto it = aprsSta_.find(std::string_view(call));
            if (it != aprsSta_.end() && it->second.pos) trackedAppend(call, it->second.utc, it->second.lat, it->second.lon);
            else trackedAppend(call, 0, 0, 0);
            logLine("APRS: tracking " + call);
            status("Tracking " + call + ": its trail is kept while it moves");
        } else {
            if (!aprsTracked_.erase(call)) return ok();
            auto it = aprsSta_.find(std::string_view(call));
            if (it != aprsSta_.end() && cfg.aprsTrack < 2) it->second.trail.clear();
            trackedSave();
            logLine("APRS: stopped tracking " + call);
            status("Stopped tracking " + call);
        }
        aprsSeq_++;
        return ok();
    }
    // ---- CW trainer through the radio's sidetone: break-in off, so the keyer does not transmit ----
    if (c == "cwtrain") {
        bool on = arg(a, "on") == "1";
        if (!on) {
            if (trainBk_ > 0 && radio.connected()) radio.setBreakIn(trainBk_);   // put back what the radio had
            logLine("CW trainer: radio released" + std::string(trainBk_ > 0 ? ", break-in set back to " + std::to_string(trainBk_) : ""));
            trainBk_ = -1;
            status("CW trainer: radio released");
            return ok();
        }
        if (!radio.connected()) return err("Radio not connected");
        if (!radio.canPracticeCw()) return err("Radio sidetone practice needs an Icom or Yaesu radio; use the browser's sound instead");
        if (txState_ == ST_TX) return err("not while transmitting");
        int rm = radio.mode.load();
        if (rm != 3 && rm != 7) return err("Put the radio in CW mode first");
        seq.txEnabled = false;
        if (trainBk_ < 0) trainBk_ = radio.breakIn();
        radio.setBreakIn(0);
        logLine("CW trainer: radio sidetone on " + std::string(radio.modelName()) + ", break-in was " + std::to_string(trainBk_) + ", asked for off");
        status("CW trainer: break-in off, the keyer only makes sidetone");
        return ok();
    }
    if (c == "cwtrainsend") {
        if (!radio.connected()) return err("Radio not connected");
        if (txState_ == ST_TX || seq.txEnabled) return err("Transmit is enabled: the trainer does not use the radio while it is");
        if (radio.breakIn() != 0) {
            logLine("CW trainer: not sent, the radio reports break-in " + std::to_string(radio.breakIn()));
            return err("The radio has not confirmed break-in off yet");
        }
        int rm = radio.mode.load();
        if (rm != 3 && rm != 7) return err("Put the radio in CW mode first");
        std::string text = arg(a, "text");
        if (upperTrim(text).empty()) return err("nothing to send");
        radio.sendCwPractice(text);
        logLine("CW trainer: keyer sends \"" + upperTrim(text).substr(0, 60) + "\" with break-in off");
        return ok();
    }
    if (c == "cwspeed") {
        int w = atoi(arg(a, "wpm").c_str());
        if (w < 6 || w > 48) return err("speed must be 6 to 48 wpm");
        radio.setKeySpeed(w);
        return ok();
    }
    if (c == "parkset") {                                            // the park question answered: refs=US-1,US-2 ("" = keep)
        if (parkAsk_ < 0) return err("no park question open");
        int prog = parkAsk_;
        parkAsk_ = -1;
        std::vector<std::string> refs;
        std::string r = arg(a, "refs"), cur;
        for (size_t i = 0; i <= r.size(); i++) {
            char ch = i < r.size() ? r[i] : ',';
            if (ch == ',' || ch == ' ') { if (!cur.empty()) refs.push_back(cur); cur.clear(); }
            else cur += (char)toupper((unsigned char)ch);
        }
        if (refs.empty()) { status("Park reference left as it was" + (cfg.mySigInfo.empty() ? std::string(" (none)") : ": " + cfg.mySigInfo)); return ok(); }
        std::string j;
        for (const auto& x : refs) j += (j.empty() ? "" : ",") + x;
        Settings t = cfg;
        if (!t.set("mySigInfo", j)) return err("those references do not fit (40 characters at most)");
        parkSet(prog, refs, "chosen");
        return ok();
    }
    if (c == "parklook") {                                           // "Find my park" (button): prog=wwff|pota, else CQ's, else POTA
        std::string p = arg(a, "prog");
        int prog = p == "wwff" ? 1 : p == "pota" ? 0 : parkProg(cfg.cqTag) >= 0 ? parkProg(cfg.cqTag) : 0;
        if (!parkLookup) return err("no park list on this RigDeck");
        parkWant_ = prog;
        logLine(std::string("parks: Find my park (") + (prog == 1 ? "WWFF" : "POTA") + ")");
        parkLookup(prog);
        return ok();
    }
    if (c == "bootask") {                                            // power-up question: back to plain CQ?
        if (arg(a, "item") != "cq") return err("bad item");
        askCq_ = false;
        if (arg(a, "v") != "yes") return ok();
        std::string was = cfg.cqTag.empty() ? std::string("CQ") : "CQ " + cfg.cqTag;
        if (!cfg.mySigInfo.empty()) was += ", " + cfg.mySigInfo;
        cfg.cqTag.clear(); cfg.mySig.clear(); cfg.mySigInfo.clear();
        syncSeq();
        if (!cfg.save(dir_ + "/settings.txt")) return err("Could not save the settings");
        logLine("power-up: back to plain CQ, no reference (was " + was + ")");
        status("Plain CQ, no park reference");
        return ok();
    }
    if (c == "clearlog") {                                           // start a new current log; the archive keeps everything
        if (arg(a, "confirm") != "yes") return err("confirm=yes required");
        // Contacts the archive lacks (a failed write, an archive-only delete) are copied into it first,
        // so clearing never loses one. (Quick: allowed while transmitting.)
        if (archiveBehind_) {
            HashIndex inArchive;
            adifForEach(archivePath(), [&](std::string_view r, int, long) { inArchive.bulkAdd(sentKey(r)); return true; });
            inArchive.finish();
            int copied = 0;
            bool fresh = !fileExists(archivePath());
            FILE* f = fopen(archivePath().c_str(), "a");
            if (!f) return err("Could not write the archive (storage full?); the current log was not cleared");
            if (fresh) fputs(adifHeader().c_str(), f);
            bool okw = true;
            adifForEach(logPath(), [&](std::string_view r, int, long) {
                if (inArchive.contains(sentKey(r))) return true;
                okw = okw && fileWrite(f, r.data(), r.size()) && fputc('\n', f) != EOF;
                copied++;
                return okw;
            });
            okw = (fclose(f) == 0) && okw;
            if (!okw) return err("Could not write the archive (storage full?); the current log was not cleared");
            archiveCount_ += copied;
            if (logFn) logFn(("clear log: copied " + std::to_string(copied) + " contact(s) the archive did not have").c_str());
        }
        std::string kept;
        if (logOnSd_ && fileExists(logPath())) {            // on the card the cleared log is kept, renamed
            char ts[32] = "nodate";
            if (clk::valid()) { time_t t = (time_t)(clk::utcMs() / 1000); struct tm tm; gmtime_r(&t, &tm); strftime(ts, sizeof ts, "%Y%m%d_%H%M%S", &tm); }
            kept = stationFile((std::string("deleted_") + ts + ".adi").c_str());
            remove(kept.c_str());
            if (rename(logPath().c_str(), kept.c_str()) != 0) return err("Could not rename the log on the card");
        } else remove(logPath().c_str());
        {
            std::lock_guard<std::mutex> nl(netMtx_);
            if (syncFile_ == 0) { syncFile_ = -1; syncPending_ = false; }
        }
        recent_.clear();
        logCount_ = 0;
        unsent_ = 0;
        archiveBehind_ = false;
        status(kept.empty() ? std::string("Current log cleared") : "Current log cleared (kept on the card as " + kept.substr(kept.rfind('/') + 1) + ")");
        parkCheck("new log");                                        // still CQ POTA / WWFF: which park now? (Wayne)
        return ok();
    }
    if (c == "logtest") {                                            // send a test contact to the logging program only
        if (cfg.logProto == LOG_NONE || cfg.logHost.empty()) return err("Choose where to send the log first (Settings)");
        QsoRecord q;
        q.call = "T1EST";
        q.mode = "SSB"; q.submode = "USB";
        q.rstSent = "59"; q.rstRcvd = "59";
        q.freqHz = radio.freq.load() ? radio.freq.load() : 14250000;
        q.startMs = q.endMs = clk::valid() ? clk::utcMs() : 0;
        q.myCall = cfg.call; q.myGrid = cfg.grid;
        q.comment = "RigDeck test - delete me";
        std::lock_guard<std::mutex> nl(netMtx_);
        netQ_.push_back({pstr(adifRecord(q)), true});
        netCv_.notify_one();
        status("Test contact T1EST queued for " + cfg.logHost + ":" + std::to_string(cfg.logPort));
        return ok();
    }
    if (c == "logsync") {                                            // send every contact the logging program does not have yet
        if (cfg.logProto == LOG_NONE || cfg.logHost.empty()) return err("Choose where to send the log first (Settings)");
        int n = queueUnsent(arg(a, "file") == "all");
        status(n ? "Sending " + std::to_string(n) + " contact(s) to " + cfg.logHost : std::string("Nothing to send: the logging program has every contact"));
        return "{\"ok\":true,\"queued\":" + jnum(n) + "}";
    }
    if (c == "logmarksent") {                                        // the logging program already has these: do not send them
        if (arg(a, "confirm") != "yes") return err("confirm=yes required");
        {
            std::lock_guard<std::mutex> nl(netMtx_);
            FILE* f = fopen(sentPath().c_str(), "a");
            adifForEach(arg(a, "file") == "all" ? archivePath() : logPath(), [&](std::string_view r, int, long) {
                std::string k = sentKey(r);
                if (!sent_.contains(k)) { if (f) { fputs(k.c_str(), f); fputc('\n', f); } sent_.bulkAdd(k); }
                return true;
            });
            if (f) fclose(f);
            sent_.finish();
            syncFile_ = -1;
            syncPending_ = false;
        }
        unsent_ = countUnsent();
        status("Marked as already in the logging program");
        return ok();
    }
    if (c == "logtrash") return trashJson();                          // recently deleted contacts
    if ((c == "logrestore" || c == "logedit" || c == "logdel") && txState_ == ST_TX) return err("not while transmitting");
    if (c == "logrestore") {
        std::string call = arg(a, "call");
        std::string e = trashRestore(atoi(arg(a, "i", "-1").c_str()));
        if (!e.empty()) return err(e);
        status("Contact " + call + " restored");
        return ok();
    }
    if (c == "logread") {                                            // a page of the log for editing, newest first
        int from = atoi(arg(a, "from").c_str()), n = atoi(arg(a, "n", "50").c_str());
        return logReadJson(arg(a, "file") == "all", from, std::max(1, std::min(n, 200)), arg(a, "q"));
    }
    if (c == "logedit" || c == "logdel") {                           // file=cur|all, i=index, call=expected call, f.NAME=value
        bool archive = arg(a, "file") == "all";
        if (arg(a, "i").empty()) return err("i required");
        std::map<std::string, std::string> f;
        for (auto& kv : a) if (kv.first.size() > 2 && !kv.first.compare(0, 2, "f.")) f[kv.first.substr(2)] = kv.second;
        if (c == "logedit" && f.empty()) return err("nothing to change");
        std::string call = arg(a, "call");
        std::string e = logChange(archive, atoi(arg(a, "i").c_str()), call, c == "logedit" ? &f : nullptr);
        if (!e.empty()) return err(e);
        status(c == "logedit" ? "Contact updated" : "Contact " + call + " deleted");
        return ok();
    }
    if (c == "sdformat") {
        if (arg(a, "confirm") != "yes") return err("confirm=yes required");
        if (!sdFormat) return err("This board has no microSD card slot");
        if (txState_ == ST_TX) return err("not while transmitting");
        bool wasSd = logOnSd_;
        if (wasSd) {                                    // keep this station's log in the board's memory meanwhile
            long need = 0;
            for (const char* k : kLogKinds) need += fileSize(stationFile(k));
            long long room = (long long)intTotal_.load() - (long long)intUsed_.load() - (long long)intTotal_.load() / 10;
            if (need > room)
                return err("This station's log (" + std::to_string(need / 1000) + " kB) does not fit in the board's memory while the card is formatted. "
                           "Download the logs, Erase all logs, then format.");
            for (const char* k : kLogKinds) moveInto(stationFile(k), dir_ + "/" + station_ + "_" + k, strcmp(k, "sent.txt") != 0);
        }
        std::string msg;
        int r = sdFormat(msg);
        if (r != 0) {
            if (wasSd) { logOnSd_ = false; logDir_ = dir_; logOpen(); }
            status(msg + (wasSd ? ". The log stays in the board's memory." : ""));
            return err(msg);
        }
        sdInfo = msg;
        storMono_ = -100000;                            // new free-space figures on the next network-thread pass
        if (wasSd) {
            logOpen();                                  // moves this station's log back onto the card
            status("microSD card formatted (" + msg + "); this station's log is back on it");
        } else {
            status("microSD card formatted (" + msg + "); restarting to use it");
            rebootReq = true;
        }
        return "{\"ok\":true,\"info\":" + jstr(msg) + "}";
    }
    if (c == "eraselogs") {                                          // current log and archive, and worked-before with them
        if (arg(a, "confirm") != "yes") return err("confirm=yes required");
        int n = eraseAllLogs();
        status("All logs erased (" + std::to_string(n) + " files)");
        return "{\"ok\":true,\"files\":" + jnum(n) + "}";
    }
    if (c == "set") {
        // The web page names the macro set its six macro boxes were loaded from. If the set was switched since
        // (on the touch screen), its boxes hold another set's macros: saving them would copy that set over this one
        // (2026-12-19, the mobile unit: the POTA set got the General macros, "CQ fp").
        {
            auto f = a.find("msetFor");
            bool macros = false;
            for (int i = 1; i <= 6; i++) if (a.count("macro" + std::to_string(i))) macros = true;
            if (f != a.end() && macros && atoi(f->second.c_str()) != cfg.msetOn)
                return err("The macro set was changed on the device (now \"" + cfg.msetName(cfg.msetOn) +
                           "\"): nothing was saved. The macro boxes now show that set; check them and save again.");
        }
        std::string diff = settingsDiff(cfg, a);
        Settings n = cfg;
        std::string bad;
        bool wifi = false;
        for (auto& kv : a) {
            if (kv.first == "c" || kv.first == "msetFor") continue;
            if (!n.set(kv.first, kv.second)) bad += (bad.empty() ? "" : ", ") + kv.first;
            else if (kv.first.compare(0, 2, "ap") == 0 || kv.first.compare(0, 3, "sta") == 0) wifi = true;
        }
        if (!bad.empty()) return err("Invalid value for: " + bad);
        // The hotspot's own name/password need a restart; the home network is re-joined right away.
        bool wifiChanged = wifi && (n.apSsid != cfg.apSsid || n.apPass != cfg.apPass);
        bool staChanged = wifi && (n.staNets() != cfg.staNets() || n.staNetsOff() != cfg.staNetsOff());
        bool alcReset = n.txLevel != cfg.txLevel || n.autoAlc != cfg.autoAlc;   // start again from the new level
        if (n.txLevel != cfg.txLevel && !levelModel_.empty()) n.rememberLevel(levelModel_, n.txLevel);   // per radio
        bool newStation = fileCall(n.call) != station_;
        if (newStation && txState_ == ST_TX) return err("Change the callsign when not transmitting");
        bool msetChanged = n.msetOn != cfg.msetOn;
        bool keepChanged = n.aprsTrackKeep != cfg.aprsTrackKeep;
        if (n.aprsTrack != cfg.aprsTrack) {                          // map tracking: off forgets the tracks
            if (n.aprsTrack == 0) ownTrack_.clear();
            if (n.aprsTrack < 2)
                for (auto& kv : aprsSta_) if (!aprsTracked_.count(std::string_view(kv.first))) kv.second.trail.clear();
            aprsSeq_++;
        }
        bool parkTag = n.cqTag != cfg.cqTag;                         // CQ POTA / WWFF picked: which park? (Wayne)
        cfg = n;
        if (parkTag && parkProg(cfg.cqTag) != parkAsk_) parkAsk_ = -1;
        if (secretsFn) secretsFn({cfg.apPass, cfg.staPass, cfg.staPass2, cfg.staPass3, cfg.staPass4, cfg.mailPass, cfg.qrzPass});
        if (mode_ != DM_CW) { cwDecFreq_ = cfg.cwDecFreq; cwDecFreqDirty_ = true; }
        if (newStation) {                                            // each station callsign has its own log files
            logOpen();
            status("Station " + station_ + ": " + std::to_string(logCount_) + " contacts in the current log, " + std::to_string(archiveCount_) + " in the archive");
        }
        if (alcReset) { alcLevel_.clear(); alcSave(); }
        wlRefresh();
        radio.addr = (uint8_t)cfg.civAddr;
        syncSeq();
        if (!cfg.save(dir_ + "/settings.txt")) {
            logLine("settings not saved: " + Settings::saveErr);
            return err("Could not save settings (" + Settings::saveErr + ")");
        }
        logLine("settings saved: " + diff);
        if (keepChanged) {                                           // tracked calls on the card, or not
            if (cfg.aprsTrackKeep) trackedSave(); else remove(trackedPath().c_str());
        }
        if (msetChanged && radio.connected()) {                      // another macro set: the CW being sent stops (Wayne)
            bool wasRpt = !rptText_.empty();
            stopRepeat(wasRpt ? "macro set changed" : nullptr);
            radio.stopCw();
            if (wasRpt) status("CW repeat stopped: macro set changed");
        }
        if (staChanged && wifiControl) wifiControl(cfg.staNets().empty() ? -1 : 0);
        if (parkTag) parkCheck("CQ set");
        // A logger address on neither of RigDeck's networks is most likely a typo (e.g. 196. for 192.).
        std::string warn;
        if (cfg.logProto != LOG_NONE && !cfg.logHost.empty() && isdigit((unsigned char)cfg.logHost[0])) {
            auto net16 = [](const std::string& ip) { size_t d = ip.find('.'); d = d == std::string::npos ? d : ip.find('.', d + 1); return ip.substr(0, d); };
            std::string h = net16(cfg.logHost);
            bool onSta = !sta_.ip.empty() && h == net16(sta_.ip);
            bool onAp = h == "192.168" && cfg.logHost.compare(0, 10, "192.168.4.") == 0;
            if (!onSta && !onAp)
                warn = "Saved, but the logger address " + cfg.logHost + " is not on RigDeck's networks (home network " +
                       (sta_.ip.empty() ? std::string("not joined") : sta_.ip) + ", hotspot 192.168.4.x). Check for a typo.";
        }
        if (!warn.empty()) status(warn);
        return std::string("{\"ok\":true,\"restart\":") + jbool(wifiChanged) + (warn.empty() ? "" : ",\"warn\":" + jstr(warn)) + "}";
    }
    if (c == "reboot") {
        txKeepHoldUntil_ = clk::monoMs() + 10 * 60000;            // Enable TX as it was comes back after the restart
        if (txState_ == ST_TX) haltReq_ = true;
        seq.txEnabled = false;
        rebootReq = true;
        return ok();
    }
    return err("unknown command");
}

// --- CQ POTA / WWFF: which park are we in? (Wayne, 2026-12-27) ---
static int parkProg(const std::string& tag) { return tag == "POTA" ? 0 : tag == "WWFF" ? 1 : -1; }

void App::parkCheck(const char* why) {                // (mtx_ held)
    int prog = parkProg(cfg.cqTag);
    if (prog < 0 || !parkLookup) return;
    parkWant_ = prog;
    logLine(std::string("parks: CQ ") + cfg.cqTag + " (" + why + "): looking up the park we are in");
    parkLookup(prog);
}

void App::parkSet(int prog, const std::vector<std::string>& refs, const char* how) {   // (mtx_ held)
    std::string j;
    for (const auto& r : refs) j += (j.empty() ? "" : ",") + r;
    cfg.mySig = prog == 1 ? "WWFF" : "POTA";
    cfg.mySigInfo = j;
    syncSeq();
    cfg.save(dir_ + "/settings.txt");
    logLine(std::string("parks: reference ") + j + " (" + cfg.mySig + ", " + how + ")");
    status((refs.size() > 1 ? "Parks " : "Park ") + j + " (" + cfg.mySig + ") logged with every contact");
}

int App::parkPos(double& lat, double& lon, std::string& src) const {
    if (gpsPosMono_ && clk::monoMs() - gpsPosMono_ < 600000) { lat = gpsLat_; lon = gpsLon_; src = gpsSrc_; return 2; }
    return aprsMyPos(lat, lon, src) ? 1 : 0;
}

void App::parkFound(int prog, const std::vector<ParkCand>& hits, const std::string& why, bool exact, const std::string& where) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (prog != parkWant_) return;                    // another lookup asked for since (CQ changed)
    const char* pn = prog == 1 ? "WWFF" : "POTA";
    if (hits.empty()) {
        status(std::string("CQ ") + pn + ": no park found" + (why.empty() ? "" : ": " + why) + ". Set the reference by hand (Settings).");
        logLine(std::string("parks: no ") + pn + " park found" + (why.empty() ? "" : " (" + why + ")"));
        return;
    }
    std::vector<ParkCand> list = hits;
    if (list.size() > 10) list.resize(10);
    int within = 0;
    for (auto& h : list) { h.on = exact && h.km * 1000 <= cfg.parkNear; within += h.on; }
    char b[200];
    snprintf(b, sizeof b, "parks: %d %s park(s) within %d m; closest %s %.1f km%s%s", within, pn, cfg.parkNear, list[0].ref.c_str(), list[0].km,
             exact ? "" : "; no GPS fix, position: ", exact ? "" : where.c_str());
    logLine(b);
    parkExact_ = exact;
    parkWhere_ = where;
    if (within == 1) {                                // the one we are in: set it, no question
        std::vector<std::string> one;
        for (auto& h : list) if (h.on) one.push_back(h.ref);
        parkAsk_ = -1;
        parkSet(prog, one, "the park within reach");
        return;
    }
    // several within reach (two-fer: all ticked) or none (the closest to choose from)
    parkAsk_ = prog;
    parkList_ = list;
    parkSeq_++;
}

void App::uiState(UiState& u) {
    std::lock_guard<std::mutex> lk(mtx_);
    int64_t L = slotLen();
    u.utc = clk::utcMs();
    u.clkOk = clk::valid();
    u.clkSrc = clk::source();
    u.ser = usbSerial; u.aud = usbAudio; u.civ = radio.connected(); u.ptt = radio.pttState;
    u.mode = mode_; u.op = cfg.opMode;
    u.freq = radio.freq.load(); u.band = bandName(u.freq);
    u.rmode = radio.mode; u.data = radio.dataMode;
    u.model = radio.connected() ? radio.modelName() : "";
    u.radioFw = radio.connected() ? radioFw_ : "";
    u.wpm = radio.keySpeed;
    if (!rptText_.empty()) { u.rptN = rptDone_; u.rptOf = rptN_; }
    u.txLvl = (int)lroundf(txLevelNow());
    u.staState = sta_.state; u.staIp = sta_.ip; u.staReason = sta_.reason; u.staRssi = sta_.rssi; u.staSsid = sta_.ssid; u.staIdx = sta_.idx; u.staCount = sta_.count; u.wchipVer = wchipVer_;
    u.smeter = radio.smeter; u.po = radio.po; u.swr = radio.swr; u.alc = radio.alc;
    u.comp = radio.comp; u.vd = radio.vd; u.idd = radio.idd; u.meters = radio.metersShown();
    // The FTX-1 reports ALC 0..255 over its whole meter: FT8 at 22 % audio read 149-155 (mobile unit log), about
    // the middle of the radio's own ALC bar, which the CI-V scale (120 = top of the zone) showed as 100 % (2026-12-21).
    u.alcFull = radio.proto.load() == RP_YAESU ? 255 : 120;
    u.slotLen = (int)L; u.slotT = (int)(u.utc % L);
    u.txEn = seq.txEnabled; u.txOn = txState_ == ST_TX; u.tune = tuneReq_; u.wd = watchdogTripped_; u.rf = rfTripped_;
    u.askCq = askCq_; u.askLog = askLog_ && logCount_ > 0; u.askTag = cfg.cqTag; u.askRef = cfg.mySigInfo;
    u.parkAsk = parkAsk_; u.parkSeq = parkSeq_; u.parkExact = parkExact_; u.parkWhere = parkWhere_;
    if (parkAsk_ >= 0) u.parkList = parkList_; else u.parkList.clear();
    u.waitNext = seq.waitNext;
    u.txMsg = seq.txMsg; u.txPar = seq.txParity; u.txFreq = cfg.txFreq; u.tries = seq.retries;
    u.txText = u.txOn ? (gen_ == GEN_TUNE ? "TUNE" : (gen_ == GEN_PSK ? "PSK31" : gen_ == GEN_JTTY ? jttyTxText_ : (gen_ == GEN_APRS ? (subTxNow_ ? subTxText_ : std::string("APRS")) : txText_))) : "";
    u.nextText = seq.compose(seq.txMsg);
    for (const auto& x : seq.extra) { std::string t = seq.composeExtra(x); if (!t.empty()) u.nextText += (u.nextText.empty() ? "" : " | ") + t; }
    u.dx = seq.dxCall; u.grid = seq.dxGrid; u.rptSent = seq.rptSent; u.rptRcvd = seq.rptRcvd;
    int pk = rxPeak_.load();
    u.lvlDb = pk > 0 ? (int)lroundf(20 * log10f(pk / 32768.0f)) : -99;
    u.decId = nextId_; u.decodeMs = decodeMs_;
    u.logN = logCount_; u.logAll = archiveCount_; u.netOk = netOk_; u.netFail = netFail_; u.unsent = unsent_;
    { std::string up = usbProblemText(); u.status = memFail ? "Not enough RAM for the decoder" : !up.empty() ? up : status_; }
    u.net = netInfo_; u.call = cfg.call; u.myGrid = cfg.grid; u.rigName = cfg.rigName;
    if (ver::offer(fwVersion, relStable_, relBeta_, betaNoticeOn(), u.updVer, u.updCh) && u.updVer == cfg.updSeen) { u.updVer.clear(); u.updCh.clear(); }
    u.otaUpd = otaUpd_;
    u.logSd = logOnSd_; u.sdIn = logOnSd_; u.station = station_; u.sdInfo = sdInfo;
    u.intTotal = intTotal_; u.intUsed = intUsed_; u.sdTotal = sdTotal_; u.sdUsed = sdUsed_; u.left = left_;
    u.bright = cfg.bright; u.contrast = cfg.contrast;
    // The touch screens show a rolling window of the last 50 characters: the line scrolls
    // as new copy arrives instead of filling up and clipping. (The web page keeps the
    // full scrolling transcript.)
    u.cwDecText = cwDecText_.size() > 50 ? cwDecText_.substr(cwDecText_.size() - 50) : cwDecText_;
    u.cwDecWpm = cwDecWpm_; u.cwDecFreq = (int)lroundf(cwDecAfc_); u.cwDecKey = cwDecKey_;
    u.dxOn = cfg.dxOn != 0; u.dxAct = cfg.dxOn && dxAct_; u.dxUntil = dxUntil_; u.dxNext = dxNext_; u.dxMsg = cfg.dxOn ? dxMsg_ : "";
}

bool App::uiWorked(const std::string& call) {
    std::lock_guard<std::mutex> lk(mtx_);
    return workedCheck(call, bandName(radio.freq.load()), workedModeNow());
}

void App::uiLogTail(size_t max, std::vector<UiLogEntry>& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    RecVec recs;
    int first = -1;
    errno = 0;
    if (!adifTail(logPath(), max, recs, first) && logCount_ > 0 && logFn)
        logFn(("logbook: cannot open " + logPath() + ": " + strerror(errno)).c_str());
    if (first < 0) first = logCount_ - (int)recs.size();
    for (size_t i = recs.size(); i > 0 && out.size() < max; i--) {
        std::string_view r = recs[i - 1];
        UiLogEntry e;
        e.idx = first + (int)i - 1;
        e.call = adifField(r, "CALL");
        e.date = adifField(r, "QSO_DATE"); e.time = adifField(r, "TIME_ON");
        if (e.date.size() == 8 && e.time.size() >= 4) e.when = e.date.substr(4, 2) + "-" + e.date.substr(6, 2) + " " + e.time.substr(0, 2) + ":" + e.time.substr(2, 2);
        e.grid = adifField(r, "GRIDSQUARE"); e.band = adifField(r, "BAND");
        e.mode = adifField(r, "SUBMODE");
        if (e.mode.empty()) e.mode = adifField(r, "MODE");
        e.sent = adifField(r, "RST_SENT"); e.rcvd = adifField(r, "RST_RCVD");
        e.freq = adifField(r, "FREQ"); e.name = adifField(r, "NAME"); e.comment = adifField(r, "COMMENT");
        out.push_back(e);
    }
}

void App::logMapContacts(size_t max, std::vector<MapContact>& out, int& scanned) {
    out.clear();
    scanned = 0;
    std::lock_guard<std::mutex> lk(mtx_);
    RecVec recs;
    int first = -1;
    if (!adifTail(logPath(), max, recs, first)) return;
    scanned = (int)recs.size();
    for (size_t i = recs.size(); i > 0; i--) {
        std::string_view r = recs[i - 1];
        MapContact c;
        c.grid = adifField(r, "GRIDSQUARE");
        for (auto& ch : c.grid) ch = (char)toupper((unsigned char)ch);
        if (c.grid.size() > 6) c.grid.resize(6);
        if (!aprs::gridCentre(c.grid, c.lat, c.lon)) continue;
        c.call = adifField(r, "CALL");
        c.band = adifField(r, "BAND");
        c.mode = adifField(r, "SUBMODE");
        if (c.mode.empty()) c.mode = adifField(r, "MODE");
        std::string d = adifField(r, "QSO_DATE"), t = adifField(r, "TIME_ON");
        if (d.size() == 8 && t.size() >= 4) c.when = d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2) + " " + t.substr(0, 2) + ":" + t.substr(2, 2) + "Z";
        out.push_back(c);
    }
}

// The time in an NMEA sentence is the second it describes; the receiver starts sending it a
// little later (cfg.gpsDelayMs). After the first fix the clock is only nudged when the averaged
// error passes 25 ms, and never while transmitting, so slot timing does not jitter.
void App::gpsRx(const uint8_t* data, size_t n) {
    int64_t mono = clk::monoMs();
    if (clk::valid()) nmea_.setDateHint(clk::utcMs());
    if (!nmea_.feed(data, n, mono)) return;
    if (nmea_.hasPos()) { gpsLat_ = nmea_.lat(); gpsLon_ = nmea_.lon(); gpsPosMono_ = mono; gpsSrc_ = "GPS"; gpsTakeMotion(nmea_.info()); }
    if (!cfg.gpsClock || txOn_) return;
    if (gpsModUsed() && mono - gpsLastMono.load() < 5000 && !strncmp(clk::source(), "gps-", 4)) return;   // the module's PPS is better
    if (mono - usbGpsMono_ < 5000) return;                     // a USB GPS is plugged in and has the time
    gpsTime(nmea_.utcMs() + cfg.gpsDelayMs + (mono - nmea_.sentenceStartMono()), mono, "gps");
}

// GPS module on the header. With PPS wired, the pulse marks the start of the second the next
// sentence names (u-blox, ATGM and most others), which pins the clock to within a millisecond or two.
// Without PPS it is handled like the radio's GPS (sentence arrival + cfg.gpsDelayMs).
void App::gpsModuleRx(const uint8_t* data, size_t n) {
    int64_t mono = clk::monoMs();
    if (clk::valid()) nmeaMod_.setDateHint(clk::utcMs());
    if (!nmeaMod_.feed(data, n, mono)) return;
    if (nmeaMod_.hasPos()) { gpsLat_ = nmeaMod_.lat(); gpsLon_ = nmeaMod_.lon(); gpsPosMono_ = mono; gpsSrc_ = "GPS module"; gpsTakeMotion(nmeaMod_.info()); }
    if (!gpsModUsed() || txOn_) return;
    uint32_t pc = ppsCount.load();
    int64_t sentence = nmeaMod_.sentenceStartMono();
    int32_t sincePps = (int32_t)((uint32_t)sentence - ppsMono32.load());
    if (cfg.gpsPpsPin >= 0 && pc != ppsUsed_ && sincePps >= 0 && sincePps < 950) {
        ppsUsed_ = pc;
        int64_t ppsMono = sentence - sincePps;
        int64_t utcNow = nmeaMod_.utcMs() + (mono - ppsMono);
        int64_t diff = utcNow - clk::utcMs();
        if (!clk::valid() || strcmp(clk::source(), "gps-pps") != 0 || llabs(diff) > 2) clk::setUtcMs(utcNow, "gps-pps");
        gpsLastMono = mono;
        return;
    }
    // Pulses seen in the last 3 s but none for this sentence: keep the PPS time rather than step
    // to the rougher sentence timing. Only when the pulses stop does the sentence timing take over.
    if (cfg.gpsPpsPin >= 0 && pc != 0 && (int32_t)((uint32_t)mono - ppsMono32.load()) < 3000 && !strcmp(clk::source(), "gps-pps")) {
        gpsLastMono = mono;
        return;
    }
    gpsTime(nmeaMod_.utcMs() + cfg.gpsDelayMs + (mono - sentence), mono, "gps-nmea");
}

// A USB GPS receiver on the USB port (on its own, or next to the radio behind a hub). Plugging one in
// is the opt-in, no setting. No PPS: the arrival of the first time sentence of each second is used,
// adjusted by cfg.gpsDelayMs, as for a header module without PPS. u-blox receivers send RMC and then
// GGA for the same second; only the first one counts, the later one would read about 70 ms late.
void App::usbGpsRx(const uint8_t* data, size_t n) {
    int64_t mono = clk::monoMs();
    if (clk::valid()) nmeaUsb_.setDateHint(clk::utcMs());
    if (!nmeaUsb_.feed(data, n, mono)) return;
    if (nmeaUsb_.hasPos()) { gpsLat_ = nmeaUsb_.lat(); gpsLon_ = nmeaUsb_.lon(); gpsPosMono_ = mono; gpsSrc_ = "USB GPS"; gpsTakeMotion(nmeaUsb_.info()); }
    if (nmeaUsb_.utcMs() == usbGpsLastUtc_) return;
    usbGpsLastUtc_ = nmeaUsb_.utcMs();
    if (txOn_) return;
    const char* cs = clk::source();                            // a module on the header goes first
    if (gpsModUsed() && mono - gpsLastMono.load() < 5000 && (!strcmp(cs, "gps-pps") || !strcmp(cs, "gps-nmea"))) return;
    usbGpsMono_ = mono;
    gpsTime(nmeaUsb_.utcMs() + cfg.gpsDelayMs + (mono - nmeaUsb_.sentenceStartMono()), mono, "gps-usb");
}

void App::gpsTime(int64_t utcNow, int64_t mono, const char* src) {
    int64_t diff = utcNow - clk::utcMs();
    if (!clk::valid() || llabs(diff) > 1000 || strcmp(clk::source(), src) != 0) {
        clk::setUtcMs(utcNow, src);
        gpsErr_ = 0;
    } else {
        gpsErr_ = 0.8f * gpsErr_ + 0.2f * (float)diff;         // average out arrival-time jitter
        if (gpsErr_ > 25 || gpsErr_ < -25) { clk::trim((int)gpsErr_); gpsErr_ = 0; }
    }
    gpsLastMono = mono;
}

void App::uiDecodes(uint32_t since, std::vector<UiDecode>& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (auto& d : decodes_) {
        if (d.id <= since) continue;
        UiDecode r{d.id, d.slotMs, d.snr, d.dt, (int)lroundf(d.freq), sstr(d.text), false, false, false};
        r.cq = r.text.compare(0, 3, "CQ ") == 0;
        ParsedMsg p;
        r.newEnt = cfg.dxOn && dxReady_ && parseMsg(r.text, p) && !p.from.empty() && dxNewEnt(p.from) == 1;
        r.toMe = !cfg.call.empty() && r.text.compare(0, cfg.call.size() + 1, cfg.call + " ") == 0;
        out.push_back(r);
    }
}

std::string App::spectrumJson() {
    uint8_t b[Spectrum::BINS];
    uint32_t seq;
    spec_.snapshot(b, seq);
    static const char hex[] = "0123456789abcdef";
    std::string o;
    o.reserve(Spectrum::BINS * 2 + 64);
    o += "{\"seq\":" + jnum(seq) + ",\"hz\":11.71875,\"d\":\"";
    for (int i = 0; i < Spectrum::BINS; i++) { o += hex[b[i] >> 4]; o += hex[b[i] & 15]; }
    return o + "\"}";
}

// The manual TX audio level is remembered per radio: radios differ a lot in how much USB audio they
// need (an IC-7100 wants ~8 %, a SignaLink ~45 %). Once a radio has been the same for 5 s (model
// detection can take a few answers), its remembered level is put back; a radio seen for the first
// time keeps the current level, which is then remembered for it. Caller holds the lock.
void App::levelTrack(int64_t mono) {
    std::string m = radio.modelName();
    if (m.empty() || m == levelModel_) { levelCand_.clear(); return; }
    if (m != levelCand_) { levelCand_ = m; levelCandMono_ = mono; return; }
    if (mono - levelCandMono_ < 5000) return;
    levelModel_ = m;
    levelCand_.clear();
    int l = cfg.levelFor(m);
    if (l < 0) {
        cfg.rememberLevel(m, cfg.txLevel);
    } else if (l != cfg.txLevel) {
        cfg.txLevel = l;
        status("TX audio level " + std::to_string(l) + " % (remembered for the " + m + ")");
    } else return;
    cfg.save(dir_ + "/settings.txt");
}

void App::saveSoon() { saveDueMono_ = clk::monoMs() + 5000; }

int App::wdLeftSec() const {                                       // seconds until the TX watchdog trips, -1 = not counting
    if (!seq.txEnabled || cfg.watchdogMin <= 0) return -1;
    int64_t left = (int64_t)cfg.watchdogMin * 60000 - (clk::monoMs() - lastUiMono_);
    return left > 0 ? (int)(left / 1000) : 0;
}
void App::activity() {
    std::lock_guard<std::mutex> lk(mtx_);
    lastUiMono_ = clk::monoMs();
}

std::string App::healthJson() {
    std::lock_guard<std::mutex> lk(mtx_);
    bool ser = usbSerial, aud = usbAudio, civ = radio.connected(), ck = clk::valid(), wd = watchdogTripped_;
    std::string why;
    auto add = [&](bool bad, const char* t) { if (bad) why += (why.empty() ? "" : ", ") + std::string(t); };
    add(!ser, "no USB serial");
    add(!civ, "radio not answering");
    add(!aud, "no USB audio");
    add(!ck, "clock not set");
    add(wd, "TX watchdog stopped TX");
    uint64_t f = radio.freq.load();
    std::string upd, updCh;                                       // a newer release for this unit (All stations: arrow)
    if (!ver::offer(fwVersion, relStable_, relBeta_, betaNoticeOn(), upd, updCh)) upd.clear();
    return std::string("{\"ver\":") + jstr(fwVersion) + ",\"upd\":" + jstr(upd) + ",\"name\":" + jstr(cfg.rigName) + ",\"call\":" + jstr(cfg.call) +
           ",\"ok\":" + jbool(why.empty()) + ",\"why\":" + jstr(why) + ",\"ser\":" + jbool(ser) + ",\"civ\":" + jbool(civ) +
           ",\"aud\":" + jbool(aud) + ",\"clk\":" + jbool(ck) + ",\"wd\":" + jbool(wd) + ",\"txon\":" + jbool(txState_ == ST_TX) +
           ",\"txen\":" + jbool(seq.txEnabled) + ",\"freq\":" + jnum((long long)f) + ",\"band\":" + jstr(bandName(f)) + "}";
}

std::string App::stateJson(uint32_t sinceDecode, uint32_t sincePsk, bool withCfg, uint32_t sinceCwDec, uint32_t sinceJtty) {
    std::lock_guard<std::mutex> lk(mtx_);                          // polling is not operator activity (TX watchdog)
    int64_t now = clk::utcMs(), L = slotLen();
    uint64_t f = radio.freq.load();
    std::string o;
    o.reserve(withCfg ? 24576 : 16384);                // one big block (external RAM) instead of many growing ones
    o += "{";
    o += "\"utc\":" + jnum(now);
    o += std::string(",\"clk\":{\"ok\":") + jbool(clk::valid()) + ",\"src\":" + jstr(clk::source()) + ",\"age\":" + jnum(clk::ageMs() / 1000) + "}";
    o += std::string(",\"mode\":\"") + modeName(mode_) + "\",\"op\":" + jnum(cfg.opMode) + ",\"mset\":" + jnum(cfg.msetOn);
    if (mode_ == DM_APRS || cfg.aprsSub) o += ",\"aprs\":" + aprsJson();   // (second receiver: stations heard while in FT8)
    o += std::string(",\"radio\":{\"ser\":") + jbool(usbSerial) + ",\"aud\":" + jbool(usbAudio) + ",\"civ\":" + jbool(radio.connected());
    o += ",\"model\":" + jstr(radio.connected() ? radio.modelName() : "") + ",\"fw\":" + jstr(radio.connected() ? radioFw_ : "") + ",\"freq\":" + jnum((long long)f) + ",\"band\":" + jstr(bandName(f)) + ",\"rmode\":" + jnum(radio.mode.load()) + ",\"data\":" + jnum(radio.dataMode.load());
    o += std::string(",\"ptt\":") + jbool(radio.pttState) + ",\"s\":" + jnum(radio.smeter.load()) + ",\"po\":" + jnum(radio.po.load());
    o += ",\"swr\":" + jnum(radio.swr.load()) + ",\"alc\":" + jnum(radio.alc.load()) + ",\"alcFull\":" + jnum(radio.proto.load() == RP_YAESU ? 255 : 120) + ",\"ng\":" + jnum(radio.ng.load());
    o += ",\"proto\":" + jnum(radio.proto.load()) + ",\"wpm\":" + jnum(radio.keySpeed.load()) + ",\"bk\":" + jnum(radio.breakIn()) +
         ",\"cwp\":" + jnum(radio.canPracticeCw() ? 1 : 0);
    if (!rptText_.empty()) o += ",\"rpt\":{\"n\":" + jnum(rptDone_) + ",\"of\":" + jnum(rptN_) + ",\"t\":" + jstr(upperTrim(rptText_)) + "}";
    if (radio.extPoll.load()) {                                        // front-panel settings, while a radio page is open
        o += ",\"rc\":{\"w\":" + jnum(radio.widthHz.load()) + ",\"p\":" + jnum(radio.pitchHz.load()) + ",\"rit\":" + jnum(radio.ritHz.load()) +
             ",\"ritOn\":" + jnum(radio.ritOn.load()) + ",\"pre\":" + jnum(radio.func[0x02].load()) + ",\"agc\":" + jnum(radio.func[0x12].load()) +
             ",\"nb\":" + jnum(radio.func[0x22].load()) + ",\"nr\":" + jnum(radio.func[0x40].load()) + ",\"att\":" + jnum(radio.att.load()) +
             ",\"fil\":" + jnum(radio.filter.load()) + "}";
    }
    o += "}";
    o += ",\"slot\":{\"len\":" + jnum(L) + ",\"t\":" + jnum(now % L) + ",\"par\":" + jnum((now / L) & 1) + "}";
    o += std::string(",\"tx\":{\"en\":") + jbool(seq.txEnabled) + ",\"wait\":" + jbool(seq.waitNext) + ",\"on\":" + jbool(txState_ == ST_TX) + ",\"msg\":" + jnum(seq.txMsg) + ",\"par\":" + jnum(seq.txParity);
    o += ",\"text\":" + jstr(txState_ == ST_TX ? (gen_ == GEN_TUNE ? "TUNE" : (gen_ == GEN_PSK ? "PSK31" : gen_ == GEN_JTTY ? jttyTxText_ : (gen_ == GEN_APRS ? (subTxNow_ ? subTxText_ : std::string("APRS")) : txText_))) : "") + ",\"last\":" + jstr(lastTx_);
    o += ",\"freq\":" + jnum(cfg.txFreq) + ",\"lvl\":" + jnum(cfg.txLevel) + ",\"txLvl\":" + jnum((int)lroundf(txLevelNow())) + std::string(",\"tune\":") + jbool(tuneReq_) + std::string(",\"wd\":") + jbool(watchdogTripped_) + std::string(",\"rf\":") + jbool(rfTripped_) +
         ",\"wdLeft\":" + jnum(wdLeftSec()) + ",\"wdMin\":" + jnum(cfg.watchdogMin) + "}";
    o += ",\"qso\":{\"dx\":" + jstr(seq.dxCall) + ",\"grid\":" + jstr(seq.dxGrid) + ",\"rs\":" + jnum(seq.rptSent) + ",\"rr\":" + jnum(seq.rptRcvd) + ",\"try\":" + jnum(seq.retries) + ",\"m\":[";
    for (int i = 1; i <= 7; i++) o += (i > 1 ? "," : "") + jstr(seq.compose(i));
    o += "]}";
    if (!seq.extra.empty()) {                                      // several callers at once: the others being worked
        o += ",\"xq\":[";
        for (size_t i = 0; i < seq.extra.size(); i++)
            o += std::string(i ? "," : "") + "{\"dx\":" + jstr(seq.extra[i].dxCall) + ",\"t\":" + jstr(seq.composeExtra(seq.extra[i])) +
                 ",\"try\":" + jnum(seq.extra[i].retries) + "}";
        o += "]";
    }
    int pk = rxPeak_.load();
    o += ",\"lvl\":" + jnum(pk > 0 ? (long long)lroundf(20 * log10f(pk / 32768.0f)) : -99);
    o += ",\"dec\":[";
    bool first = true;
    for (auto& d : decodes_) {
        if (d.id <= sinceDecode) continue;
        char b[96];
        snprintf(b, sizeof b, "%s{\"id\":%u,\"t\":%lld,\"p\":%d,\"snr\":%d,\"dt\":%.1f,\"f\":%d,\"m\":", first ? "" : ",", (unsigned)d.id, (long long)d.slotMs, d.parity, d.snr, d.dt, (int)lroundf(d.freq));
        o += b + jstr(sstr(d.text));
        ParsedMsg pm;                                                   // DX hours: sender from a new entity here
        if (cfg.dxOn && dxReady_ && parseMsg(sstr(d.text), pm) && !pm.from.empty() && dxNewEnt(pm.from) == 1) o += ",\"nx\":1";
        o += "}";
        first = false;
    }
    o += "],\"decId\":" + jnum(nextId_) + ",\"decMs\":" + jnum(decodeMs_.load());
    o += ",\"psk\":{\"seq\":" + jnum(pskSeq_) + ",\"f\":" + jnum(pskFreq_.load()) + ",\"afc\":" + jnum((long long)lroundf(pskRx_.freq())) + ",\"q\":" + jnum((long long)(pskRx_.quality() * 100)) + ",\"text\":";
    uint32_t fresh = pskSeq_ - sincePsk;
    if (sincePsk > pskSeq_ || fresh > pskText_.size()) fresh = (uint32_t)pskText_.size();
    o += jstr(pskText_.substr(pskText_.size() - fresh)) + "}";
    if (mode_ == DM_JTTY || sinceJtty) {                                // JTTY ("jt" in the query: the last seq seen)
        uint32_t fj = jttySeq_ - sinceJtty;
        if (sinceJtty > jttySeq_ || fj > jttyText_.size()) fj = (uint32_t)jttyText_.size();
        o += ",\"jtty\":{\"seq\":" + jnum(jttySeq_) + ",\"f\":" + jnum(jttyFreq_.load()) + ",\"heard\":" +
             jnum((long long)lroundf(jttyRx_.lastFreq())) + ",\"q\":" + jnum((long long)jttyPending_.size()) + ",\"text\":" +
             jstr(jttyText_.substr(jttyText_.size() - fj)) + "}";
    }
    o += ",\"cwdec\":{\"seq\":" + jnum(cwDecSeq_) + ",\"clr\":" + jnum(cwDecClr_) + ",\"f\":" + jnum(cwDecFreq_.load()) + ",\"afc\":" + jnum((long long)lroundf(cwDecAfc_)) + ",\"wpm\":" + jnum(cwDecWpm_) + ",\"q\":" + jnum((long long)(cwDecQ_ * 100)) + ",\"key\":" + jbool(cwDecKey_) + ",\"text\":";
    uint32_t cfresh = cwDecSeq_ - sinceCwDec;
    if (sinceCwDec > cwDecSeq_ || cfresh > cwDecText_.size()) cfresh = (uint32_t)cwDecText_.size();
    o += jstr(cwDecText_.substr(cwDecText_.size() - cfresh)) + "}";
    if (askCq_ || (askLog_ && logCount_ > 0))                           // power-up questions still open
        o += std::string(",\"ask\":{\"cq\":") + jbool(askCq_) + ",\"tag\":" + jstr(cfg.cqTag) + ",\"ref\":" + jstr(cfg.mySigInfo) + ",\"log\":" + jnum(askLog_ ? logCount_ : 0) + "}";
    if (parkAsk_ >= 0) {                                               // which park? (CQ POTA / WWFF)
        o += std::string(",\"parkAsk\":{\"prog\":") + jstr(parkAsk_ == 1 ? "WWFF" : "POTA") + ",\"near\":" + jnum(cfg.parkNear) + ",\"seq\":" + jnum((int64_t)parkSeq_) +
             ",\"exact\":" + jbool(parkExact_) + ",\"where\":" + jstr(parkWhere_) + ",\"list\":[";
        for (size_t i = 0; i < parkList_.size(); i++) {
            char km[16]; snprintf(km, sizeof km, "%.2f", parkList_[i].km);
            o += std::string(i ? "," : "") + "{\"ref\":" + jstr(parkList_[i].ref) + ",\"name\":" + jstr(parkList_[i].name) + ",\"loc\":" + jstr(parkList_[i].loc) +
                 ",\"km\":" + km + ",\"on\":" + jbool(parkList_[i].on) + "}";
        }
        o += "]}";
    }
    if (cfg.dxOn)                                                       // DX hours
        o += ",\"dxh\":{\"cty\":" + jnum((long long)cty_.entities()) + ",\"ready\":" + jbool(dxReady_) + ",\"act\":" + jbool(dxAct_) +
             ",\"until\":" + jnum((long long)dxUntil_) + ",\"next\":" + jnum((long long)dxNext_) + ",\"n\":" + jnum((long long)dxWorked_.size()) +
             ",\"msg\":" + jstr(dxMsg_) + "}";
    if (cfg.wlRole > 0) {                                               // the shared worked-before list
        o += std::string(",\"wl\":{\"role\":") + jnum(cfg.wlRole) + ",\"on\":" + jbool(wlOn_) + ",\"call\":" + jstr(wlOn_ ? wl_.call() : std::string()) +
             ",\"n\":" + jnum((long long)(wlOn_ ? wl_.size() : 0)) + ",\"seq\":" + jnum((long long)(wlOn_ ? wl_.lastSeq() : 0)) +
             ",\"queued\":" + jnum((long long)(wlOn_ && cfg.wlRole == 2 ? wl_.queuedCount() : 0)) +
             ",\"ago\":" + jnum(wlLastMono_ ? (long long)((clk::monoMs() - wlLastMono_) / 1000) : -1LL) +
             ",\"claims\":" + jnum((long long)(cfg.wlRole == 1 ? wlClaims_.size() : wlOther_.size())) + ",\"err\":" + jstr(wlErr_) + "}";
    }
    o += ",\"log\":{\"n\":" + jnum(logCount_) + ",\"all\":" + jnum(archiveCount_) + std::string(",\"behind\":") + jbool(archiveBehind_) + ",\"ok\":" + jnum(netOk_.load()) + ",\"fail\":" + jnum(netFail_.load()) + ",\"unsent\":" + jnum(unsent_.load()) + ",\"fwd\":" + [this] { std::lock_guard<std::mutex> nl(netMtx_); return jstr(netLast_) + ",\"fwdT\":" + jnum((long long)netLastMs_); }() + ",\"last\":[";
    first = true;
    for (auto& q : recent_) {
        o += std::string(first ? "" : ",") + "{\"call\":" + jstr(q.call) + ",\"grid\":" + jstr(q.grid) + ",\"t\":" + jnum(q.endMs) + ",\"band\":" + jstr(bandName(q.freqHz));
        o += ",\"mode\":" + jstr(q.submode.empty() ? q.mode : q.submode) + ",\"rs\":" + jstr(q.rstSent) + ",\"rr\":" + jstr(q.rstRcvd) + "}";
        first = false;
    }
    o += "]}";
    std::string usbP = usbProblemText();
    o += ",\"msg\":" + jstr(memFail ? "Not enough RAM for the decoder - this firmware needs a board with PSRAM" : !usbP.empty() ? usbP : status_) + ",\"net\":" + jstr(netInfo_) + ",\"ver\":" + jstr(fwVersion) + ",\"site\":" + jstr(siteDir) + ",\"k0dog\":" + jbool(k0dogReady.load()) + ",\"conlog\":" + jbool(consoleLogOn()) + ",\"betan\":" + jbool(betaNoticeOn()) + ",\"rel\":{\"stable\":" + jstr(relStable_) + ",\"beta\":" + jstr(relBeta_) + "}" +
         ",\"sta\":{\"state\":" + jstr(sta_.state) + ",\"ssid\":" + jstr(sta_.ssid) + ",\"ip\":" + jstr(sta_.ip) +
         ",\"rssi\":" + jnum(sta_.rssi) + ",\"reason\":" + jstr(sta_.reason) + ",\"idx\":" + jnum(sta_.idx) + ",\"n\":" + jnum(sta_.count) + "}" +
         ",\"inet\":" + jnum(cfg.deadman ? inet_.load() : -2) +
         ",\"wchip\":{\"ver\":" + jstr(wchipVer_) + ",\"upd\":" + jstr(wchipUpd_) + "}" +
         ",\"ota\":{\"slot\":" + jstr(otaInfo) + ",\"upd\":" + jstr(otaUpd_) + "}" +
         ",\"stor\":{\"sd\":" + jbool(logOnSd_) + ",\"station\":" + jstr(station_) + ",\"sdInfo\":" + jstr(sdInfo) +
         ",\"intT\":" + jnum((long long)intTotal_.load()) + ",\"intU\":" + jnum((long long)intUsed_.load()) +
         ",\"sdT\":" + jnum((long long)sdTotal_.load()) + ",\"sdU\":" + jnum((long long)sdUsed_.load()) + ",\"left\":" + jnum(left_.load()) + "}";
    if (withCfg) o += ",\"cfg\":" + cfg.json();
    return o + "}";
}

// ---- Shared worked-before list ---------------------------------------------------------------------------------------

uint32_t App::todayUtc() {
    if (!clk::valid()) return 0;
    time_t t = (time_t)(clk::utcMs() / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    return (uint32_t)((tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday);
}

// ---- TX power per band and mode (cfg.pwrMem) ----
std::string App::pwrKeyNow() const {
    std::string b = bandName(radio.freq.load());
    if (b.empty()) return "";
    if (mode_ == DM_APRS) return b + " APRS";
    int m = radio.mode.load(), d = radio.dataMode.load();
    if (d > 0 || m < 0) return b + " " + workedModeNow();            // DATA on (or not reported): the digital mode
    switch (m) {
    case 0: case 1: return b + " SSB";
    case 2: return b + " AM";
    case 3: case 7: return b + " CW";
    case 4: case 8: return b + " RTTY";
    case 5: return b + " FM";
    default: return b + " " + workedModeNow();
    }
}

// Levels the radio reports (TX power: command 14 0A / PC;, squelch 14 03 / SQ0;, RF gain 14 02 / RG0;) are learnt for
// the band and mode once they have stayed put for 3 s; on coming back to a band and mode they are set again after 1.5 s
// (the radio loads its own band memory first). Kept in cfg.pwrBy as "20m FT8:50", "2m APRS/sq:0", "40m CW/rf:80".
void App::pwrTick(int64_t mono) {
    radio.pwrPoll = cfg.pwrMem != 0;
    if (!cfg.pwrMem || !radio.connected() || txState_ == ST_TX) return;
    std::string key = pwrKeyNow();
    if (key.empty()) return;
    static const struct { uint8_t sub; const char* sfx; const char* name; } L[3] = {
        {0x0A, "", "TX power"}, {0x03, "/sq", "squelch"}, {0x02, "/rf", "RF gain"}};
    if (key != pwrKey_) {
        pwrKey_ = key; pwrKeyMono_ = mono; pwrApplied_ = false;
        for (int i = 0; i < 3; i++) pwrCand_[i] = -1;
        return;
    }
    if (!pwrApplied_) {
        if (mono - pwrKeyMono_ < 1500) return;
        pwrApplied_ = true;
        std::string set;
        for (int i = 0; i < 3; i++) {
            int v = cfg.pwrFor(key + L[i].sfx), lvl = radio.level[L[i].sub].load();
            if (v < 0 || (lvl >= 0 && std::abs(lvl - v) <= 1)) continue;
            if (i == 0) radio.setRfPower(v); else radio.setLevel(L[i].sub, v);
            pwrSetMono_[i] = mono;
            set += std::string(set.empty() ? "" : ", ") + L[i].name + " " + std::to_string(v) + " %";
        }
        if (!set.empty()) {
            logLine(set + " for " + key + " (remembered)");
            status(set + " for " + key);
        }
        return;
    }
    if (mono - pwrKeyMono_ < 6000) return;                         // (fresh readings for this band)
    for (int i = 0; i < 3; i++) {
        int lvl = radio.level[L[i].sub].load();
        if (lvl < 0 || mono - pwrSetMono_[i] < 4000) continue;
        std::string k = key + L[i].sfx;
        int had = cfg.pwrFor(k);
        if (had >= 0 && std::abs(lvl - had) <= 1) { pwrCand_[i] = -1; continue; }
        if (lvl != pwrCand_[i]) { pwrCand_[i] = lvl; pwrCandMono_[i] = mono; continue; }
        if (mono - pwrCandMono_[i] < 3000) continue;
        cfg.rememberPwr(k, lvl);
        cfg.save(dir_ + "/settings.txt");
        logLine(std::string(L[i].name) + ": " + std::to_string(lvl) + " % noted for " + key);
        pwrCand_[i] = -1;
    }
}

std::string App::workedModeNow() const {
    int m = mode_.load();
    return m == DM_APRS ? "FT8" : modeName(m);                       // (APRS: as before)
}

// Worked before = the own log or the shared list has CALL|band|mode with a date inside "worked before: within ...",
// or (shared list) another unit is working that station on this band and mode right now.
bool App::workedCheck(const std::string& call, const std::string& band, const std::string& mode) {
    std::string k = workedKey(call, band, mode);
    uint32_t d = worked_.date(k);
    if (wlOn_) d = std::max(d, wl_.date(k));
    if (d && d >= workedCutoff(todayUtc(), cfg.wlWithinN, cfg.wlWithinU.empty() ? 'y' : cfg.wlWithinU[0])) return true;
    if (wlOn_) {
        int64_t now = clk::monoMs();
        if (cfg.wlRole == 1) {
            for (auto& c : wlClaims_) if (c.second.first == k && now - c.second.second < 120000) return true;
        } else if (now - wlOtherMono_ < 120000) {
            for (auto& c : wlOther_) if (c == k) return true;
        }
    }
    return false;
}

std::string App::myClaim() {
    if (seq.dxCall.empty() || seq.logged) return "";
    return workedKey(seq.dxCall, bandName(radio.freq.load()), workedModeNow());
}

// wlCalls: the station calls that use the shared list, separated by commas or spaces ("AC9HP, AC9HP/M").
// (An earlier beta wrote "AC9HP=1,W9AIM=0": "=0" there still means not listed.)
bool App::wlListed(const std::string& call) const {
    std::string c = upperTrim(call), item;
    for (char ch : cfg.wlCalls + ",") {
        if (ch == ',' || ch == ' ' || ch == ';') {
            size_t eq = item.find('=');
            if (!item.empty() && upperTrim(item.substr(0, eq)) == c && (eq == std::string::npos || item.substr(eq + 1) != "0")) return true;
            item.clear();
        } else item += ch;
    }
    return false;
}

// mtx_ held (or during begin). Opens the list of the station call when it is listed in wlCalls.
void App::wlRefresh() {
    std::string call = upperTrim(cfg.call);
    bool want = cfg.wlRole > 0 && call.size() >= 3 && wlListed(call);
    if (want && wl_.isOpen() && wl_.call() == call && wlRoleOpen_ == cfg.wlRole) { wlOn_ = true; return; }
    if (want && !logOnSd_) {                                       // the list (100k+ entries) does not fit the board's memory
        if (wl_.isOpen()) { wl_.close(); dxDirty_ = true; }
        wlOn_ = false;
        std::string e = "the shared worked-before list needs a microSD card";
        if (wlErr_ != e && logFn) logFn(("worked list: not kept: " + e).c_str());
        wlErr_ = e;
        return;
    }
    if (!want) {
        if (wl_.isOpen()) { wl_.close(); dxDirty_ = true; }
        wlOn_ = false;
        return;
    }
    static uint32_t opens = 0;
    uint32_t epoch = (uint32_t)(clk::monoMs() * 2654435761u) ^ (uint32_t)clk::utcMs() ^ (uint32_t)(clk::utcMs() >> 32) ^ (++opens * 40503u);
    wl_.open(logDir_, call, epoch ? epoch : 1);
    dxDirty_ = true;
    wlRoleOpen_ = cfg.wlRole;
    wlOn_ = true;
    wlErr_.clear();
    if (logFn) logFn(("worked list: " + wl_.path() + " (" + std::to_string(wl_.size()) + " entries, " +
                      (cfg.wlRole == 1 ? "master" : "copy of " + cfg.wlMaster) + ")").c_str());
}

std::string App::wlPath() { std::lock_guard<std::mutex> lk(mtx_); return wlOn_ ? wl_.path() : ""; }
std::string App::wlCall() { std::lock_guard<std::mutex> lk(mtx_); return wlOn_ ? wl_.call() : ""; }

std::string App::wlSince(const std::string& call, uint32_t epoch, uint32_t seq, int max) {
    std::string path, head;
    long off = 0;
    uint32_t last = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (cfg.wlRole != 1 || !wlOn_) return "ERR this RigDeck is not the master of a worked-before list\n";
        if (upperTrim(call) != wl_.call()) return "ERR the master keeps the list of " + wl_.call() + ", not " + upperTrim(call) + "\n";
        if (epoch != wl_.epoch()) seq = 0;                             // a new list on the master: all of it
        wlLastMono_ = clk::monoMs();
        head = "OK " + std::to_string(wl_.epoch()) + " " + std::to_string(wl_.lastSeq()) + "\n";
        path = wl_.path();
        off = wl_.offsetFor(seq);
        last = wl_.lastSeq();
    }
    // The card is read without the lock: FT8, the radio and the screen carry on meanwhile. Entries added during the
    // read are appended after what it returns, and their numbers come next time.
    return head + WorkedList::readSince(path, off, seq, last, max < 1 ? 1 : max > 5000 ? 5000 : max);
}

std::string App::wlAdd(const std::string& call, const std::string& lines) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (cfg.wlRole != 1 || !wlOn_) return "ERR this RigDeck is not the master of a worked-before list\n";
    if (upperTrim(call) != wl_.call()) return "ERR the master keeps the list of " + wl_.call() + ", not " + upperTrim(call) + "\n";
    int n = wl_.add(lines);
    return "OK " + std::to_string(n) + " " + std::to_string(wl_.size()) + "\n";
}

std::string App::wlClaim(const std::string& unit, const std::string& key) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (cfg.wlRole != 1 || !wlOn_) return "ERR this RigDeck is not the master of a worked-before list\n";
    int64_t now = clk::monoMs();
    if (!unit.empty()) wlClaims_[unit] = {key, now};
    std::string o = "OK\n", mine = myClaim();
    if (!mine.empty()) o += mine + "\n";                               // the master's own contact
    for (auto it = wlClaims_.begin(); it != wlClaims_.end();) {
        if (now - it->second.second > 120000) { it = wlClaims_.erase(it); continue; }
        if (it->first != unit && !it->second.first.empty()) o += it->second.first + "\n";
        ++it;
    }
    return o;
}

bool App::wlSyncPlan(WlSync& s) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (cfg.wlRole != 2 || !wlOn_ || cfg.wlMaster.empty()) return false;
    s.master = cfg.wlMaster;
    s.call = wl_.call();
    s.epoch = wl_.epoch();
    s.seq = wl_.lastSeq();
    s.queued = wl_.queued();
    s.claim = myClaim();
    return true;
}

bool App::wlSyncDone(const WlSync& s, const WlResult& r) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!wlOn_ || cfg.wlRole != 2 || wl_.call() != s.call) return false;
    if (!r.ok) { wlErr_ = r.err; return false; }
    if (r.queuedSent && !s.queued.empty() && wl_.queued() == s.queued) wl_.clearQueue();   // (none added meanwhile)
    wlOther_.clear();
    {
        std::string c = r.claims;
        size_t p = 0;
        while (p < c.size()) {
            size_t e = c.find('\n', p);
            if (e == std::string::npos) e = c.size();
            std::string k = c.substr(p, e - p);
            if (!k.empty() && k != "OK") wlOther_.push_back(k);
            p = e + 1;
        }
        wlOtherMono_ = clk::monoMs();
    }
    // "OK <epoch> <lastSeq>" then the lines
    size_t nl = r.since.find('\n');
    unsigned long ep = 0, last = 0;
    if (nl == std::string::npos || sscanf(r.since.c_str(), "OK %lu %lu", &ep, &last) != 2) {
        wlErr_ = r.since.compare(0, 4, "ERR ") == 0 ? r.since.substr(4, r.since.find('\n') - 4) : "the master's answer was not understood";
        return false;
    }
    if ((uint32_t)ep != wl_.epoch() || (uint32_t)last < wl_.lastSeq()) {   // (fewer entries than we have: also a new list)
        wl_.reset((uint32_t)ep);                                       // the master has a new list: start again
        dxDirty_ = true;
        if (logFn) logFn("worked list: the master has a new list, copying all of it");
    }
    if (!wl_.applyNumbered(std::string_view(r.since).substr(nl + 1))) {
        wl_.reset((uint32_t)ep);
        dxDirty_ = true;
        wlErr_ = "a line from the master could not be used; copying again";
        return true;
    }
    wlErr_.clear();
    wlLastMono_ = clk::monoMs();
    return wl_.lastSeq() < (uint32_t)last;
}

// ---- DX hours ---------------------------------------------------------------------------------------------------------

std::string App::dxKey(int ent, const std::string& band, const std::string& mode) const {
    return workedKey("#" + cty_.prefix(ent), band, mode);
}

void App::dxNote(const std::string& call, const std::string& band, const std::string& mode, uint32_t date) {
    if (!cty_.ok()) return;
    int e = cty_.lookup(call);
    if (e < 0) return;
    std::string k = dxKey(e, band, mode);
    dxWorked_.insert(k, date);
    if (dxBuilding_) dxPending_.push_back({k, date});
}

int App::dxNewEnt(const std::string& call) {
    if (!cty_.ok() || !dxReady_) return -1;
    int e = cty_.lookup(call);
    if (e < 0) return -1;
    uint32_t d = dxWorked_.date(dxKey(e, bandName(radio.freq.load()), workedModeNow()));
    if (d && d >= workedCutoff(todayUtc(), cfg.wlWithinN, cfg.wlWithinU.empty() ? 'y' : cfg.wlWithinU[0])) return 0;
    return 1;
}

static std::string hhmmUtc(int64_t ms) {
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    char b[24];
    strftime(b, sizeof b, "%a %H:%M UTC", &tm);
    return b;
}

void App::dxWork() {
    std::lock_guard<std::mutex> one(dxWorkMtx_);
    bool on;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        on = cfg.dxOn != 0;
        if (!on) {                                                 // off: give the memory back
            if (cty_.ok() || dxWorked_.size()) { cty_.clear(); dxWorked_.clear(); }
            dxReady_ = dxAct_ = false;
            dxUntil_ = dxNext_ = 0;
            dxMsg_.clear();
            ctyStamp_ = -2;
            dxDirty_ = true;
            return;
        }
    }
    // cty.dat: (again) when it appears, changes or goes
    std::string cp = ctyPath();
    long long stamp = -1;
    struct stat st;
    if (!cp.empty() && stat(cp.c_str(), &st) == 0) stamp = (long long)st.st_size * 1000003LL + (long long)st.st_mtime;
    if (stamp != ctyStamp_) {
        CtyDat fresh;
        bool ok = stamp >= 0 && fresh.load(cp);
        size_t n = fresh.entities();
        {
            std::lock_guard<std::mutex> lk(mtx_);
            std::swap(cty_, fresh);
            ctyStamp_ = stamp;
            dxReady_ = false;
            dxWorked_.clear();
            dxDirty_ = true;
        }
        if (stamp >= 0) logLine(ok ? "DX hours: cty.dat read, " + std::to_string(n) + " DXCC entities" : "DX hours: " + cp + " could not be read");
    }
    // worked entities per band and mode, from the files, outside the lock
    if (dxDirty_ && cty_.ok()) {
        std::string arch, cur, wl;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            dxDirty_ = false;
            dxBuilding_ = true;
            dxPending_.clear();
            arch = archivePath();
            cur = logPath();
            wl = wlOn_ ? wl_.path() : "";
        }
        int64_t t0 = clk::monoMs();
        WorkedIndex idx;
        auto add = [&](const std::string& call, const std::string& band, const std::string& mode, uint32_t date) {
            int e = cty_.lookup(call);
            if (e >= 0) idx.bulkAdd(dxKey(e, band, mode), date);
        };
        auto adif = [&](std::string_view r, int, long) {
            std::string b = adifField(r, "BAND");
            for (char& c : b) c = (char)tolower((unsigned char)c);
            add(adifField(r, "CALL"), b, workedMode(adifField(r, "MODE"), adifField(r, "SUBMODE")), (uint32_t)atol(adifField(r, "QSO_DATE").c_str()));
            return true;
        };
        adifForEach(arch, adif);
        {
            std::lock_guard<std::mutex> nl(netMtx_);
            adifForEach(cur, adif);
        }
        if (!wl.empty()) WorkedList::forEachEntry(wl, add);
        idx.finish();
        size_t n;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!dxDirty_) {                                       // (changed meanwhile: build again next time)
                dxWorked_.v.swap(idx.v);
                for (auto& p : dxPending_) dxWorked_.insert(p.first, p.second);
                dxReady_ = true;
            }
            dxBuilding_ = false;
            dxPending_.clear();
            n = dxWorked_.size();
        }
        logLine("DX hours: " + std::to_string(n) + " entity / band / mode combinations worked (" + std::to_string(clk::monoMs() - t0) + " ms)");
    }
    // the windows
    std::lock_guard<std::mutex> lk(mtx_);
    if (dxWinParsed_ != cfg.dxWin) {
        std::string err;
        parseDxWindows(cfg.dxWin, dxWin_, err);
        dxWinParsed_ = cfg.dxWin;
    }
    DxPlan p;
    p.win = dxWin_;
    p.grey = cfg.dxGrey != 0;
    p.greyMin = cfg.dxGreyMin;
    if (gpsPosMono_ && clk::monoMs() - gpsPosMono_ < 600000) { p.havePos = true; p.lat = gpsLat_; p.lon = gpsLon_; }
    else p.havePos = gridLL(cfg.grid, p.lat, p.lon);
    bool was = dxAct_;
    DxNow nw;
    if (clk::valid()) nw = dxNow(p, clk::utcMs());
    std::string msg;
    if (!cty_.ok()) msg = cp.empty() ? "no microSD card (cty.dat goes there)" : ctyStamp_ < 0 ? "no cty.dat on the microSD card yet" : "cty.dat could not be read";
    else if (!dxReady_) msg = "reading the log";
    else if (p.win.empty() && !p.grey) msg = "no time window set";
    else if (p.win.empty() && !p.havePos) msg = "grey line: no position (grid square or GPS)";
    else if (!clk::valid()) msg = "clock not set";
    dxMsg_ = msg;
    dxAct_ = cty_.ok() && nw.active;                               // without cty.dat: off, Auto hunt as usual
    dxUntil_ = dxAct_ ? nw.until : 0;
    dxNext_ = nw.next;
    if (dxAct_ != was) {
        if (dxAct_) logLine("DX hours: window open until " + hhmmUtc(dxUntil_) + ": Auto hunt answers only new DXCC entities on this band and mode");
        else logLine("DX hours: window closed" + (dxNext_ ? ", next " + hhmmUtc(dxNext_) : std::string()));
    }
}
