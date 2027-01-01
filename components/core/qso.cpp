#include <cmath>
#include <cctype>
#include "qso.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cctype>

bool isGrid4(const std::string& s) {
    return s.size() == 4 && s != "RR73" && s[0] >= 'A' && s[0] <= 'R' && s[1] >= 'A' && s[1] <= 'R' &&
           isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]);
}

static std::string bare(const std::string& c) {                  // "<K1ABC>" -> "K1ABC"
    if (c == "<...>") return "";                                  // a hashed call we have not heard in full: nobody to answer
    if (c.size() > 2 && c.front() == '<' && c.back() == '>') return c.substr(1, c.size() - 2);
    return c;
}

static bool isReport(const std::string& s, int& v) {             // "-12", "+05"
    if (s.size() != 3 || (s[0] != '-' && s[0] != '+') || !isdigit((unsigned char)s[1]) || !isdigit((unsigned char)s[2])) return false;
    v = atoi(s.c_str());
    return true;
}

bool parseMsg(const std::string& text, ParsedMsg& p) {
    std::vector<std::string> t;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == ' ') i++;
        size_t j = i;
        while (j < text.size() && text[j] != ' ') j++;
        if (j > i) t.push_back(text.substr(i, j - i));
        i = j;
    }
    p = ParsedMsg();
    if (t.size() < 2) return false;
    if (t[0] == "CQ") {
        p.kind = K_CQ;
        bool hasGrid = t.size() >= 3 && isGrid4(t.back());
        size_t callIdx = hasGrid ? t.size() - 2 : t.size() - 1;
        if (callIdx < 1) return false;
        p.from = bare(t[callIdx]);
        if (hasGrid) p.grid = t.back();
        if (callIdx == 2) p.cqTag = t[1];                        // "CQ DX K1ABC FN42", "CQ POTA ..."
        else if (callIdx > 2) return false;
        return true;
    }
    p.to = bare(t[0]);
    p.from = bare(t[1]);
    if (t.size() == 2) { p.kind = K_GRID; return true; }          // a bare call with no locator
    if (t.size() > 3) { p.kind = K_OTHER; return true; }          // contest exchanges etc.
    const std::string& x = t[2];
    int v;
    if (x == "RRR") p.kind = K_RRR;
    else if (x == "RR73") p.kind = K_RR73;
    else if (x == "73") p.kind = K_73;
    else if (isReport(x, v)) { p.kind = K_REPORT; p.report = v; }
    else if (x.size() == 4 && x[0] == 'R' && isReport(x.substr(1), v)) { p.kind = K_RREPORT; p.report = v; }
    else if (isGrid4(x)) { p.kind = K_GRID; p.grid = x; }
    else p.kind = K_OTHER;
    return true;
}

std::string Sequencer::compose(int n) const {
    char b[48];
    if (myCall.empty()) return "";
    std::string g = myGrid.substr(0, 4);
    int r = rptSent == UNSET ? -15 : (rptSent < -30 ? -30 : (rptSent > 30 ? 30 : rptSent));
    switch (n) {
    case 1: if (dxCall.empty()) return ""; snprintf(b, sizeof b, "%s %s %s", dxCall.c_str(), myCall.c_str(), g.c_str()); break;
    case 2: if (dxCall.empty()) return ""; snprintf(b, sizeof b, "%s %s %+03d", dxCall.c_str(), myCall.c_str(), r); break;
    case 3: if (dxCall.empty()) return ""; snprintf(b, sizeof b, "%s %s R%+03d", dxCall.c_str(), myCall.c_str(), r); break;
    case 4: if (dxCall.empty()) return ""; snprintf(b, sizeof b, "%s %s %s", dxCall.c_str(), myCall.c_str(), useRR73 ? "RR73" : "RRR"); break;
    case 5: if (dxCall.empty()) return ""; snprintf(b, sizeof b, "%s %s 73", dxCall.c_str(), myCall.c_str()); break;
    case 6:
        if (cqTag.empty()) snprintf(b, sizeof b, "CQ %s %s", myCall.c_str(), g.c_str());
        else snprintf(b, sizeof b, "CQ %s %s %s", cqTag.c_str(), myCall.c_str(), g.c_str());
        break;
    case 7: return freeText;
    default: return "";
    }
    std::string s(b);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

void Sequencer::setTx(int n) {
    if (n != txMsg) retries = 0;
    txMsg = n;
}

void Sequencer::setTxMsg(int n) {
    if (n < 0 || n > 7) return;
    setTx(n);
    if (n == 6) txParity = cqParity;
}

void Sequencer::setOpMode(int m) {
    opMode = m;
    if (m == 1 && dxCall.empty() && txEnabled) startCq();
    if (m != 1 && txMsg == 6) txMsg = 0;
}

void Sequencer::startCq() {
    clearQso();
    waitNext = false;
    cqRun = true;
    manualHold = false;
    txMsg = 6;
    txParity = cqParity;
    retries = 0;
}

void Sequencer::halt() { txEnabled = false; }

void Sequencer::clearQso() {
    dxCall.clear();
    dxGrid.clear();
    rptSent = rptRcvd = UNSET;
    logged = false;
    sentReport = false;
    retries = 0;
    txMsg = 0;
}

void Sequencer::nextQso() {
    waitNext = false;
    if (opMode == 1) startCq();                                    // Auto CQ: call CQ again; Auto hunt: the next CQ heard
}

void Sequencer::callStation(const std::string& call, const std::string& grid, int snr, int parity) {
    waitNext = false;
    if (!inExtra_) { cqRun = false; manualHold = false; }
    dxCall = call;
    dxGrid = grid;
    rptSent = snr;
    rptRcvd = UNSET;
    logged = false;
    sentReport = false;
    qsoStart = now ? now() : 0;
    txParity = 1 - parity;                                        // answer in the other slot
    txMsg = 1;
    retries = 0;
}

void Sequencer::respondTo(const ParsedMsg& p, int snr, int parity) {
    waitNext = false;
    if (!inExtra_) manualHold = false;
    bool same = (p.from == dxCall);
    if (!same) {
        dxCall = p.from;
        dxGrid.clear();
        rptSent = snr;
        rptRcvd = UNSET;
        sentReport = false;
        retries = 0;
        // They missed our RR73 and are repeating: answer again, but do not log twice.
        logged = (p.from == lastWorked && now && now() - lastWorkedAt < 180000);
        auto la = loggedAt_.find(p.from);
        if (la != loggedAt_.end() && now && now() - la->second < 180000) logged = true;
        qsoStart = now ? now() : 0;
    }
    if (rptSent == UNSET) rptSent = snr;
    txParity = 1 - parity;
    switch (p.kind) {
    case K_GRID: if (!p.grid.empty()) dxGrid = p.grid; setTx(2); break;
    case K_REPORT: rptRcvd = p.report; setTx(3); break;
    case K_RREPORT: rptRcvd = p.report; setTx(4); break;
    case K_RRR: case K_RR73: logQso(); setTx(5); break;
    case K_73: logQso(); finish(); break;
    default: break;
    }
}

void Sequencer::logQso() {
    if (logged || dxCall.empty() || rptRcvd == UNSET) return;     // no report received = not a QSO
    logged = true;
    lastWorked = dxCall;
    lastWorkedAt = now ? now() : 0;
    for (auto it = loggedAt_.begin(); it != loggedAt_.end();) { if (lastWorkedAt - it->second > 180000) it = loggedAt_.erase(it); else ++it; }
    loggedAt_[dxCall] = lastWorkedAt;
    if (onLog) {
        QsoLog q;
        q.call = dxCall; q.grid = dxGrid;
        q.rptSent = rptSent; q.rptRcvd = rptRcvd;
        q.endMs = now ? now() : qsoStart;
        q.startMs = qsoStart ? qsoStart : q.endMs;                // call typed in by hand: no start time recorded
        onLog(q);
    }
}

int Sequencer::forceLog() {
    if (dxCall.empty()) return -1;
    if (logged) return 1;
    if (!sentReport && rptRcvd == UNSET) return -2;
    logged = true;
    lastWorked = dxCall;
    lastWorkedAt = now ? now() : 0;
    if (onLog) {
        QsoLog q;
        q.call = dxCall; q.grid = dxGrid;
        q.rptSent = sentReport ? rptSent : UNSET;
        q.rptRcvd = rptRcvd;
        q.endMs = now ? now() : qsoStart;
        q.startMs = qsoStart ? qsoStart : q.endMs;                // call typed in by hand: no start time recorded
        q.partial = true;
        onLog(q);
    }
    return 0;
}

void Sequencer::finish() {
    clearQso();
    if (autoStop && (opMode == 1 || opMode == 2)) { txEnabled = false; return; }               // dead man's switch
    if (confirmEach && (opMode == 1 || opMode == 2) && txEnabled) { waitNext = true; return; }   // POTA mode
    if (opMode == 1 && txEnabled) { txMsg = 6; txParity = cqParity; }
    else if (opMode == 0) {                                        // manual: one QSO, then stand by
        if (inExtra_) return;                                      // (an extra ending: the main contact decides)
        if (!extra.empty()) manualHold = true;                     // ... once the ones beside it are done too
        else txEnabled = false;
    }
}

// Manual, several at once: the main contact ended while extras ran on; the last one done puts TX on stand-by.
void Sequencer::manualDone() {
    if (manualHold && extra.empty() && dxCall.empty()) { manualHold = false; txEnabled = false; }
}

bool Sequencer::tapExtra(const ParsedMsg& p, int snr, int parity, bool reply) {
    if (opMode != 0 || multiN < 2 || !txEnabled || autoStop) return false;
    if (dxCall.empty() || txMsg < 1 || txMsg > 5 || p.from == dxCall) return false;   // nothing under way: as before
    if (txParity != 1 - parity || (int)extra.size() >= multiN - 1) return false;
    for (const auto& x : extra) if (x.dxCall == p.from || x.txParity != txParity) return false;
    Extra x;
    for (int s = 1; s <= 3; s++)
        if (std::none_of(extra.begin(), extra.end(), [&](const Extra& e) { return e.slot == s; })) { x.slot = s; break; }
    bool ok = runExtra(x, [&] {
        if (reply) respondTo(p, snr, parity);
        else callStation(p.from, (p.kind == K_CQ || p.kind == K_GRID) ? p.grid : "", snr, parity);
    });
    if (ok) extra.push_back(x);
    return ok;
}

void Sequencer::txDone() {
    retries++;
    if (txMsg >= 2 && txMsg <= 4) sentReport = true;
    switch (txMsg) {
    case 4:
        logQso();
        if (useRR73 || retries >= maxRetries) finish();
        break;
    case 5: finish(); break;
    case 1: case 2: case 3:
        if (retries >= maxRetries) {
            if (now) ignore_[dxCall] = now() + 10 * 60 * 1000;
            finish();
        }
        break;
    case 7: txMsg = 0; if (opMode == 0) txEnabled = false; break;  // free text goes out once
    default: break;
    }
}

bool Sequencer::nextTx(int parity, std::string& text) {
    if (!txEnabled || waitNext || txMsg == 0 || parity != txParity) return false;
    text = compose(txMsg);
    return !text.empty();
}

bool Sequencer::better(const Cand& a, const Cand& b) const {
    if (prioOn) {
        auto has = [&](int rule, const Cand& c) {
            const std::string& tag = c.p.cqTag;
            switch (rule) {
            case PR_POTA: return tag == "POTA" || tag == "WWFF";
            case PR_SOTA: return tag == "SOTA";
            case PR_DX: { int km = gridKm(myGrid, c.p.grid); return km >= 0 && km > dxKm; }
            case PR_SES: {                                         // 1x1 special event call: letter, digit, letter (W9A)
                const std::string& f = c.p.from;
                return f.size() == 3 && isalpha((unsigned char)f[0]) && isdigit((unsigned char)f[1]) && isalpha((unsigned char)f[2]);
            }
            }
            return false;
        };
        for (const auto& it : prio) {
            if (!it.on) continue;
            if (it.rule == PR_WEAK || it.rule == PR_STRONG) {
                if (a.d->snr != b.d->snr) return it.rule == PR_WEAK ? a.d->snr < b.d->snr : a.d->snr > b.d->snr;
                continue;
            }
            bool ha = has(it.rule, a), hb = has(it.rule, b);
            if (ha != hb) return ha;
        }
        return false;                                              // a tie: the first heard stays
    }
    return a.d->snr > b.d->snr;                                    // the strongest, as before
}

void Sequencer::onDecodes(const std::vector<Decode>& list, int parity) {
    if (myCall.empty()) return;
    const Decode* forMe = nullptr;       // from the station we are working
    ParsedMsg forMeP;
    std::vector<Cand> callers, cqs;      // others calling us; CQs we could answer
    int64_t t = now ? now() : 0;
    for (const auto& d : list) {
        ParsedMsg p;
        if (!parseMsg(d.text, p) || p.from.empty() || p.from == myCall) continue;
        if (p.kind == K_CQ) {
            if (blocked(p.from)) continue;
            if (!p.cqTag.empty()) {
                // Directed CQ: left to the operator (CQ DX may not want us), except parks and summits: a POTA,
                // WWFF or SOTA activator can be worked again each UTC day on each band and mode.
                bool park = p.cqTag == "POTA" || p.cqTag == "WWFF" || p.cqTag == "SOTA";
                if (!park || !workedToday || workedToday(p.from)) continue;
            } else if (workedBefore && workedBefore(p.from)) continue;
            auto ig = ignore_.find(p.from);
            if (ig != ignore_.end() && ig->second > t) continue;
            if (opMode == 2 && dxAllow && !dxAllow(p.from)) continue;
            cqs.push_back({&d, p});
        } else if (p.to == myCall && p.kind != K_OTHER) {
            if (!dxCall.empty() && p.from == dxCall) { forMe = &d; forMeP = p; }
            else if (multiN > 1 && std::any_of(extra.begin(), extra.end(), [&](const Extra& x) { return x.dxCall == p.from; }))
                callers.push_back({&d, p});                        // an extra contact's (fed below)
            else if (!blocked(p.from)) callers.push_back({&d, p});
        }
    }
    auto pick = [&](std::vector<Cand>& v) -> const Cand* {
        const Cand* best = nullptr;
        for (const auto& c : v) if (!best || better(c, *best)) best = &c;
        return best;
    };
    bool multi = multiN > 1 && txEnabled && !autoStop;
    const bool takeNew = opMode != 0 || cqRun;                     // Manual: new callers only after our own CQ
    if (!multi) extra.clear();
    auto owned = [&](const std::string& c) {
        return std::any_of(extra.begin(), extra.end(), [&](const Extra& x) { return x.dxCall == c; });
    };
    bool hunt = multi && opMode == 2;
    if (forMe) {
        respondTo(forMeP, forMe->snr, parity);
        if (multi) feedExtras(callers, parity, "", takeNew);
        if (hunt) huntExtras(cqs, parity);
        return;
    }
    if (waitNext || (autoStop && dxCall.empty())) {                // POTA mode / no internet: nothing new on its own,
        if (multi) feedExtras(callers, parity, "", false);         // (contacts already under way go on)
        for (const auto& c : callers)                              // except the last station repeating
            if (c.p.from == lastWorked && c.p.kind != K_73 && !owned(c.p.from)) { respondTo(c.p, c.d->snr, parity); break; }
        return;
    }
    bool freeToAnswer = dxCall.empty() || txMsg == 6 || txMsg == 0;
    if (freeToAnswer && txEnabled && !manualHold) {             // (Manual, ended: no new contact on its own)
        std::vector<Cand> live;                                    // a 73 from someone we are not working needs no reply
        for (const auto& c : callers) if (c.p.kind != K_73 && !owned(c.p.from)) live.push_back(c);
        if (const Cand* c = pick(live)) {
            std::string took = c->p.from;
            respondTo(c->p, c->d->snr, parity);
            if (multi) feedExtras(callers, parity, took, takeNew);
            if (hunt) huntExtras(cqs, parity);
            return;
        }
    }
    if (multi) feedExtras(callers, parity, "", takeNew);
    manualDone();
    if (opMode == 2 && txEnabled && dxCall.empty()) {
        std::vector<Cand> free;                                    // not one an extra contact is already calling
        for (const auto& c : cqs) if (!owned(c.p.from)) free.push_back(c);
        if (const Cand* c = pick(free)) callStation(c->p.from, c->p.grid, c->d->snr, parity);
    }
    if (hunt) huntExtras(cqs, parity);
}

// Auto hunt with several at once: call more of the stations heard calling CQ, beside the main contact. Only CQs
// heard in this slot, and only while every contact under way sends in the same slot as they would (the other
// slot stays free to listen).
void Sequencer::huntExtras(const std::vector<Cand>& cqs, int parity) {
    int tp = 1 - parity;
    if (dxCall.empty() || txMsg < 1 || txMsg > 5 || txParity != tp) return;
    for (const auto& x : extra) if (x.txParity != tp) return;
    std::vector<const Cand*> fresh;
    for (const auto& c : cqs) {
        if (c.p.from == dxCall) continue;
        if (std::any_of(extra.begin(), extra.end(), [&](const Extra& x) { return x.dxCall == c.p.from; })) continue;
        fresh.push_back(&c);
    }
    std::stable_sort(fresh.begin(), fresh.end(), [&](const Cand* a, const Cand* b) { return better(*a, *b); });
    for (const Cand* c : fresh) {
        if ((int)extra.size() >= multiN - 1) break;
        Extra x;
        for (int s = 1; s <= 3; s++)
            if (std::none_of(extra.begin(), extra.end(), [&](const Extra& e) { return e.slot == s; })) { x.slot = s; break; }
        if (runExtra(x, [&] { callStation(c->p.from, c->p.grid, c->d->snr, parity); })) extra.push_back(x);
    }
}

// --- several callers at once (experimental) ---

void Sequencer::swapIn(Extra& x) {
    std::swap(dxCall, x.dxCall); std::swap(dxGrid, x.dxGrid);
    std::swap(rptSent, x.rptSent); std::swap(rptRcvd, x.rptRcvd);
    std::swap(txMsg, x.txMsg); std::swap(txParity, x.txParity); std::swap(retries, x.retries);
    std::swap(logged, x.logged); std::swap(sentReport, x.sentReport); std::swap(qsoStart, x.qsoStart);
}

bool Sequencer::runExtra(Extra& x, const std::function<void()>& f) {
    bool en = txEnabled, wn = waitNext;                           // only the main contact changes these
    swapIn(x);
    inExtra_ = true;
    f();
    inExtra_ = false;
    bool alive = !dxCall.empty() && txMsg >= 1 && txMsg <= 5;     // finish() clears the call / goes back to CQ
    swapIn(x);
    txEnabled = en; waitNext = wn;
    return alive;
}

void Sequencer::feedExtras(const std::vector<Cand>& callers, int parity, const std::string& mainTaken, bool takeNew) {
    for (size_t i = 0; i < extra.size();) {                       // answers from stations already being worked
        Extra& x = extra[i];
        const Cand* got = nullptr;
        for (const auto& c : callers) if (c.p.from == x.dxCall) { got = &c; break; }
        bool alive = true;
        if (got) alive = runExtra(x, [&] { respondTo(got->p, got->d->snr, parity); });
        if (alive && x.dxCall == dxCall) alive = false;           // the main contact took it over
        if (alive) i++; else extra.erase(extra.begin() + i);
    }
    if (!takeNew) return;
    std::vector<const Cand*> fresh;                               // new callers, best first, while there is room
    for (const auto& c : callers) {
        if (c.p.kind == K_73 || c.p.from == dxCall || c.p.from == mainTaken) continue;
        if (std::any_of(extra.begin(), extra.end(), [&](const Extra& x) { return x.dxCall == c.p.from; })) continue;
        fresh.push_back(&c);
    }
    std::stable_sort(fresh.begin(), fresh.end(), [&](const Cand* a, const Cand* b) { return better(*a, *b); });
    for (const Cand* c : fresh) {
        if ((int)extra.size() >= multiN - 1) break;
        Extra x;
        for (int s = 1; s <= 3; s++)                               // the lowest free offset slot
            if (std::none_of(extra.begin(), extra.end(), [&](const Extra& e) { return e.slot == s; })) { x.slot = s; break; }
        if (runExtra(x, [&] { respondTo(c->p, c->d->snr, parity); })) extra.push_back(x);
    }
}

std::string Sequencer::composeExtra(const Extra& x) const {
    Sequencer& me = const_cast<Sequencer&>(*this);
    Extra t = x;
    me.swapIn(t);
    std::string s = compose(txMsg);
    me.swapIn(t);
    return s;
}

bool Sequencer::nextTxAll(int parity, std::vector<std::string>& texts, std::vector<int>& slots) {
    texts.clear(); slots.clear();
    std::string t;
    if (nextTx(parity, t)) { texts.push_back(t); slots.push_back(0); }
    if (!txEnabled) return !texts.empty();
    for (const auto& x : extra) {                                  // (also while waiting for Next QSO: they finish)
        if (x.txParity != parity || x.txMsg < 1 || x.txMsg > 5) continue;
        std::string s = composeExtra(x);
        if (!s.empty()) { texts.push_back(s); slots.push_back(x.slot); }
    }
    return !texts.empty();
}

void Sequencer::txDoneAll(const std::vector<int>& slots) {
    for (int s : slots) {
        if (s == 0) { txDone(); continue; }
        for (size_t i = 0; i < extra.size(); i++) {
            if (extra[i].slot != s) continue;
            if (!runExtra(extra[i], [&] { txDone(); })) extra.erase(extra.begin() + i);
            break;
        }
    }
    manualDone();
}

// --- do-not-work list, grid distance, answer priority ---

static std::string upperCall(std::string s) {
    for (auto& ch : s) ch = (char)toupper((unsigned char)ch);
    return s;
}

std::vector<std::string> parseCallList(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i <= text.size(); i++) {
        char ch = i < text.size() ? text[i] : ',';
        if (ch == ',' || ch == ' ' || ch == '\n' || ch == '\r' || ch == ';' || ch == '\t') {
            if (!cur.empty()) out.push_back(upperCall(cur));
            cur.clear();
        } else cur += ch;
    }
    return out;
}

bool callListed(const std::vector<std::string>& list, const std::string& call) {
    if (list.empty() || call.empty()) return false;
    std::string c = upperCall(call);
    std::vector<std::string> parts;                                // VE3/W1ABC/P -> VE3, W1ABC, P
    size_t a = 0;
    while (a <= c.size()) { size_t b = c.find('/', a); if (b == std::string::npos) b = c.size(); parts.push_back(c.substr(a, b - a)); a = b + 1; }
    for (const auto& e : list) {
        if (e.empty()) continue;
        if (e.back() == '*') {
            std::string pre = e.substr(0, e.size() - 1);
            if (pre.empty()) continue;
            if (c.compare(0, pre.size(), pre) == 0) return true;
            for (const auto& p : parts) if (p.compare(0, pre.size(), pre) == 0 && p.size() > 2) return true;
        } else {
            if (c == e) return true;
            for (const auto& p : parts) if (p == e) return true;
        }
    }
    return false;
}

bool gridLL(const std::string& g0, double& lat, double& lon) {
    std::string g = upperCall(g0);
    if (g.size() < 4 || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' || !isdigit((unsigned char)g[2]) || !isdigit((unsigned char)g[3])) return false;
    lon = (g[0] - 'A') * 20 - 180 + (g[2] - '0') * 2 + 1.0;
    lat = (g[1] - 'A') * 10 - 90 + (g[3] - '0') + 0.5;
    if (g.size() >= 6 && g[4] >= 'A' && g[4] <= 'X' && g[5] >= 'A' && g[5] <= 'X') {
        lon += -1.0 + (g[4] - 'A') * (2.0 / 24) + 1.0 / 24;
        lat += -0.5 + (g[5] - 'A') * (1.0 / 24) + 0.5 / 24;
    }
    return true;
}

int gridKm(const std::string& a, const std::string& b) {
    double la1, lo1, la2, lo2;
    if (!gridLL(a, la1, lo1) || !gridLL(b, la2, lo2)) return -1;
    const double r = 3.14159265358979 / 180;
    double d = sin(la1 * r) * sin(la2 * r) + cos(la1 * r) * cos(la2 * r) * cos((lo2 - lo1) * r);
    if (d > 1) d = 1;
    if (d < -1) d = -1;
    return (int)(acos(d) * 6371.0 + 0.5);
}

const char* const kPrioNames[PR_COUNT] = {"pota", "sota", "dx", "ses", "weak", "strong"};

std::vector<PrioItem> parsePrio(const std::string& text) {
    std::vector<PrioItem> out;
    bool seen[PR_COUNT] = {};
    for (const auto& w0 : parseCallList(text)) {
        std::string w = w0;
        bool on = true;
        if (!w.empty() && w[0] == '-') { on = false; w.erase(0, 1); }
        for (auto& ch : w) ch = (char)tolower((unsigned char)ch);
        for (int r = 0; r < PR_COUNT; r++)
            if (w == kPrioNames[r] && !seen[r]) { seen[r] = true; out.push_back({r, on}); }
    }
    for (int r = 0; r < PR_COUNT; r++) if (!seen[r]) out.push_back({r, false});
    return out;
}

std::string prioText(const std::vector<PrioItem>& list) {
    std::string s;
    for (const auto& it : list) { if (!s.empty()) s += ','; if (!it.on) s += '-'; s += kPrioNames[it.rule]; }
    return s;
}
