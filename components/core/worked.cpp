#include "worked.h"
#include <algorithm>
#include <iterator>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

static std::string up(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && isspace((unsigned char)s[a])) a++;
    while (b > a && isspace((unsigned char)s[b - 1])) b--;
    std::string o(s.substr(a, b - a));
    for (char& c : o) c = (char)toupper((unsigned char)c);
    return o;
}

std::string workedMode(std::string_view mode, std::string_view submode) {
    std::string m = up(mode), s = up(submode);
    if (m == "SSB" || m == "USB" || m == "LSB") return "SSB";   // ADIF SSB has USB / LSB as its submode
    return s.empty() ? m : s;                                   // MFSK + FT4 -> FT4, PSK + PSK31 -> PSK31
}

std::string workedKey(std::string_view call, std::string_view band, std::string_view mode) {
    std::string k = up(call);
    k += '|';
    std::string b(band);
    for (char& c : b) c = (char)tolower((unsigned char)c);
    k += b;
    k += '|';
    k += up(mode);
    return k;
}

bool isOneByOne(std::string_view c) {
    std::string s = up(c);
    return s.size() == 3 && isalpha((unsigned char)s[0]) && isdigit((unsigned char)s[1]) && isalpha((unsigned char)s[2]);
}

uint32_t workedCutoff(uint32_t today, int n, char unit) {
    if (n <= 0 || today < 19000101) return 0;
    int y = (int)(today / 10000), m = (int)(today / 100 % 100), d = (int)(today % 100);
    if (unit == 'y') y -= n;
    else if (unit == 'm') { int t = y * 12 + (m - 1) - n; y = t / 12; m = t % 12 + 1; }
    else {
        struct tm tm = {};
        tm.tm_year = y - 1900; tm.tm_mon = m - 1; tm.tm_mday = d - n; tm.tm_hour = 12;
        time_t t = mktime(&tm);                      // normalises the day count
        struct tm r;
        localtime_r(&t, &r);
        y = r.tm_year + 1900; m = r.tm_mon + 1; d = r.tm_mday;
    }
    if (d > 28) {                                     // 31 March minus 1 month: 28/29 February
        static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        int last = dim[m - 1] + (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
        if (d > last) d = last;
    }
    return (uint32_t)(y * 10000 + m * 100 + d);
}

uint64_t WorkedIndex::hashOf(std::string_view s) {
    uint64_t h = 1469598103934665603ULL;             // FNV-1a
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; }
    return h;
}

void WorkedIndex::finish() {
    std::sort(v.begin(), v.end(), [](const E& a, const E& b) { return a.h < b.h || (a.h == b.h && a.date > b.date); });
    v.erase(std::unique(v.begin(), v.end(), [](const E& a, const E& b) { return a.h == b.h; }), v.end());
}

bool WorkedIndex::insert(std::string_view key, uint32_t date) { return insertHash(hashOf(key), date); }

bool WorkedIndex::insertHash(uint64_t h, uint32_t date) {
    if (!date) date = 1;                              // date unknown: still worked ("ever")
    auto it = std::lower_bound(v.begin(), v.end(), h, [](const E& e, uint64_t x) { return e.h < x; });
    if (it != v.end() && it->h == h) {
        if (date <= it->date) return false;
        it->date = date;
        return true;
    }
    v.insert(it, {h, date});
    return true;
}

void WorkedIndex::merge(std::vector<E, PsAlloc<E>>& b) {
    if (b.empty()) return;
    auto less = [](const E& a, const E& c) { return a.h < c.h || (a.h == c.h && a.date > c.date); };
    std::sort(b.begin(), b.end(), less);
    std::vector<E, PsAlloc<E>> out;
    out.reserve(v.size() + b.size());
    std::merge(v.begin(), v.end(), b.begin(), b.end(), std::back_inserter(out), less);
    out.erase(std::unique(out.begin(), out.end(), [](const E& a, const E& c) { return a.h == c.h; }), out.end());
    v.swap(out);
    b.clear();
}

uint32_t WorkedIndex::date(std::string_view key) const { return dateHash(hashOf(key)); }

uint32_t WorkedIndex::dateHash(uint64_t h) const {
    auto it = std::lower_bound(v.begin(), v.end(), h, [](const E& e, uint64_t x) { return e.h < x; });
    return it != v.end() && it->h == h ? it->date : 0;
}

static bool field(std::string_view& s, std::string_view& out) {
    if (s.empty()) return false;
    size_t c = s.find(',');
    out = s.substr(0, c);
    s = c == std::string_view::npos ? std::string_view() : s.substr(c + 1);
    return true;
}

bool workedParse(std::string_view line, std::string& call, std::string& band, std::string& mode, uint32_t& date) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.remove_suffix(1);
    std::string_view a, b, m, d;
    if (!field(line, a) || !field(line, b) || !field(line, m) || !field(line, d) || !line.empty()) return false;
    call = up(a);
    band = std::string(b);
    for (char& c : band) c = (char)tolower((unsigned char)c);
    mode = up(m);
    if (call.size() < 3 || call.size() > 16 || band.empty() || band.size() > 6 || mode.empty() || mode.size() > 10) return false;
    for (char c : call) if (!isalnum((unsigned char)c) && c != '/') return false;
    if (d.size() != 8) return false;
    date = 0;
    for (char c : d) { if (!isdigit((unsigned char)c)) return false; date = date * 10 + (uint32_t)(c - '0'); }
    return date >= 19000101 && date <= 21001231;
}

static std::string safeCall(const std::string& c) {
    std::string o;
    for (char ch : c) o += isalnum((unsigned char)ch) ? ch : '_';
    return o;
}

// Where entry seq starts in the file, for every 1000th number (seq 1, 1001, 2001, ...): a copy asking for the entries
// after n is answered from there, not by reading the whole list from the top.
void WorkedList::noteLine(const char* line, long off) {
    uint32_t n = (uint32_t)strtoul(line, nullptr, 10);
    if (n == 0 || (n - 1) % 1000) return;
    size_t blk = (n - 1) / 1000;
    if (blk == blockOff_.size()) blockOff_.push_back(off);
    else if (blk < blockOff_.size()) blockOff_[blk] = off;
}

long WorkedList::offsetFor(uint32_t seq) const {
    size_t blk = seq / 1000;                           // the block that holds seq + 1
    if (blk < blockOff_.size()) return blockOff_[blk];
    return blockOff_.empty() ? 0 : blockOff_.back();
}

bool WorkedList::append(const std::string& text) {
    for (size_t p = 0; p < text.size();) {             // note the 1000th lines first (their place in the file)
        noteLine(text.c_str() + p, size_ + (long)p);
        size_t e = text.find('\n', p);
        p = e == std::string::npos ? text.size() : e + 1;
    }
    FILE* f = fopen(path_.c_str(), "a");               // open / write / close (no other stdio call after fwrite)
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    size_ += (long)text.size();
    return ok;
}

void WorkedList::open(const std::string& dir, const std::string& call, uint32_t newEpoch) {
    close();
    call_ = up(call);
    path_ = dir + "/worked_" + safeCall(call_) + ".txt";
    qpath_ = dir + "/worked_" + safeCall(call_) + "_queue.txt";
    FILE* f = fopen(path_.c_str(), "r");
    if (!f) { reset(newEpoch); return; }
    char line[160];
    std::string c, b, m;
    uint32_t d;
    size_ = 0;
    while (fgets(line, sizeof line, f)) {
        std::string_view s(line);
        long at = size_;
        size_ += (long)s.size();
        if (s[0] == '#') {
            unsigned long e = 0;
            if (sscanf(line, "#RIGDECK-WORKED %lu", &e) == 1) epoch_ = (uint32_t)e;
            continue;
        }
        size_t comma = s.find(',');
        if (comma == std::string_view::npos) continue;
        uint32_t n = (uint32_t)strtoul(line, nullptr, 10);
        if (!workedParse(s.substr(comma + 1), c, b, m, d)) continue;
        idx_.bulkAdd(workedKey(c, b, m), d);
        noteLine(line, at);
        if (n > seq_) seq_ = n;
    }
    fclose(f);
    idx_.finish();
    if (!epoch_) epoch_ = newEpoch;
}

void WorkedList::forEachEntry(const std::string& path,
                              const std::function<void(const std::string&, const std::string&, const std::string&, uint32_t)>& fn) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    char line[160];
    std::string c, b, m;
    uint32_t d;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        const char* comma = strchr(line, ',');
        if (comma && workedParse(comma + 1, c, b, m, d)) fn(c, b, m, d);
    }
    fclose(f);
}

void WorkedList::close() {
    call_.clear();
    path_.clear();
    qpath_.clear();
    epoch_ = seq_ = 0;
    size_ = 0;
    blockOff_.clear();
    idx_.clear();
}

void WorkedList::reset(uint32_t epoch) {
    idx_.clear();
    seq_ = 0;
    epoch_ = epoch ? epoch : 1;
    blockOff_.clear();
    size_ = 0;
    if (FILE* f = fopen(path_.c_str(), "w")) {
        std::string h = "#RIGDECK-WORKED " + std::to_string(epoch_) + " " + call_ + "\n";
        fwrite(h.data(), 1, h.size(), f);
        fclose(f);
        size_ = (long)h.size();
    }
}

int WorkedList::add(std::string_view lines) {
    // The new or newer entries of this piece, the latest date per key (a piece may name a key twice), in PSRAM.
    struct C { uint64_t h; uint32_t date, pos; std::string_view line; };
    std::vector<C, PsAlloc<C>> cand;
    std::string c, b, m;
    uint32_t d;
    while (!lines.empty()) {
        size_t e = lines.find('\n');
        std::string_view l = lines.substr(0, e);
        lines = e == std::string_view::npos ? std::string_view() : lines.substr(e + 1);
        if (!workedParse(l, c, b, m, d)) continue;
        uint64_t h = WorkedIndex::hashOf(workedKey(c, b, m));
        if (d <= idx_.dateHash(h)) continue;              // have it, as new or newer
        cand.push_back({h, d, (uint32_t)cand.size(), l});
    }
    std::sort(cand.begin(), cand.end(), [](const C& x, const C& y) { return x.h < y.h || (x.h == y.h && x.date > y.date); });
    cand.erase(std::unique(cand.begin(), cand.end(), [](const C& x, const C& y) { return x.h == y.h; }), cand.end());
    std::sort(cand.begin(), cand.end(), [](const C& x, const C& y) { return x.pos < y.pos; });   // file in the order sent
    std::vector<WorkedIndex::E, PsAlloc<WorkedIndex::E>> batch;
    batch.reserve(cand.size());
    std::string out;
    for (auto& k : cand) {
        workedParse(k.line, c, b, m, d);
        if (onEntry) onEntry(c, b, m, d);
        out += std::to_string(++seq_) + "," + c + "," + b + "," + m + "," + std::to_string(d) + "\n";
        if (out.size() > 8192) { append(out); out.clear(); }
        batch.push_back({k.h, k.date});
    }
    if (!out.empty()) append(out);
    int n = (int)batch.size();
    if (batch.size() < 8) for (auto& e : batch) idx_.insertHash(e.h, e.date);   // a contact or two: in place
    else idx_.merge(batch);
    return n;
}

std::string WorkedList::since(uint32_t seq, int max) const { return readSince(path_, offsetFor(seq), seq, seq_, max); }

std::string WorkedList::readSince(const std::string& path, long offset, uint32_t seq, uint32_t last, int max) {
    std::string o;
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return o;
    if (offset > 0) fseek(f, offset, SEEK_SET);
    char line[160];
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        uint32_t num = (uint32_t)strtoul(line, nullptr, 10);
        if (num <= seq) continue;
        if (num > last) break;                         // added after the answer's "last" was taken: next time
        o += line;
        if (o.back() != '\n') o += '\n';
        n++;
    }
    fclose(f);
    return o;
}

bool WorkedList::applyNumbered(std::string_view lines) {
    std::vector<WorkedIndex::E, PsAlloc<WorkedIndex::E>> batch;
    std::string out, c, b, m;
    uint32_t d;
    bool ok = true;
    while (!lines.empty()) {
        size_t e = lines.find('\n');
        std::string_view l = lines.substr(0, e);
        lines = e == std::string_view::npos ? std::string_view() : lines.substr(e + 1);
        if (l.empty()) continue;
        size_t comma = l.find(',');
        if (comma == std::string_view::npos) { ok = false; break; }
        uint32_t n = (uint32_t)strtoul(std::string(l.substr(0, comma)).c_str(), nullptr, 10);
        if (n <= seq_ || !workedParse(l.substr(comma + 1), c, b, m, d)) { ok = false; break; }
        batch.push_back({WorkedIndex::hashOf(workedKey(c, b, m)), d});
        if (onEntry) onEntry(c, b, m, d);
        seq_ = n;
        out += std::to_string(n) + "," + c + "," + b + "," + m + "," + std::to_string(d) + "\n";
    }
    if (!out.empty()) append(out);
    idx_.merge(batch);
    return ok;
}

void WorkedList::queue(const std::string& line) {
    if (FILE* f = fopen(qpath_.c_str(), "a")) {
        std::string l = line + "\n";
        fwrite(l.data(), 1, l.size(), f);
        fclose(f);
    }
}

std::string WorkedList::queued() const {
    std::string o;
    FILE* f = fopen(qpath_.c_str(), "r");
    if (!f) return o;
    char line[160];
    while (fgets(line, sizeof line, f)) o += line;
    fclose(f);
    return o;
}

size_t WorkedList::queuedCount() const {
    std::string q = queued();
    return (size_t)std::count(q.begin(), q.end(), '\n');
}

void WorkedList::clearQueue() { remove(qpath_.c_str()); }
