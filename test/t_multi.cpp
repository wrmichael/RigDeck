// Answering several callers at once (Sequencer::multiN, experimental): the extras run the same exchange as the
// main contact, are logged once each, and free their place when done.
#include <cstdio>
#include <string>
#include <vector>
#include <algorithm>
#include "qso.h"
#include "settings.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static int64_t t = 1000000;

static std::vector<Decode> dec(std::initializer_list<const char*> l) {
    std::vector<Decode> v;
    int snr = -5;
    for (auto s : l) { Decode d; d.text = s; d.snr = snr--; v.push_back(d); }
    return v;
}
static bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

int main() {
    Sequencer q;
    std::vector<QsoLog> logs;
    q.myCall = "AC9HP"; q.myGrid = "EM69"; q.opMode = 1; q.cqParity = 0; q.maxRetries = 3;
    q.now = [] { return t; };
    q.onLog = [&](const QsoLog& l) { logs.push_back(l); };
    q.multiN = 3;
    q.txEnabled = true;
    q.startCq();
    std::vector<std::string> tx; std::vector<int> sl;
    CHECK(q.nextTxAll(0, tx, sl) && tx.size() == 1 && tx[0] == "CQ AC9HP EM69");
    q.txDoneAll(sl);

    // Four callers answer our CQ (odd slot): the best one is the main contact, the next two extras, the fourth waits.
    q.onDecodes(dec({"AC9HP K1AAA FN42", "AC9HP K2BBB FN31", "AC9HP K3CCC FM29", "AC9HP K4DDD EM73"}), 1);
    CHECK(q.dxCall == "K1AAA");
    CHECK(q.extra.size() == 2);
    CHECK(q.nextTxAll(0, tx, sl) && tx.size() == 3);
    CHECK(has(tx, "K1AAA AC9HP -05") && has(tx, "K2BBB AC9HP -06") && has(tx, "K3CCC AC9HP -07"));
    CHECK(sl.size() == 3 && sl[0] == 0 && sl[1] != sl[2] && sl[1] >= 1 && sl[2] >= 1);
    q.txDoneAll(sl);

    // All three send R+report; K4DDD calls again.
    q.onDecodes(dec({"AC9HP K1AAA R-10", "AC9HP K2BBB R-11", "AC9HP K3CCC R-12", "AC9HP K4DDD EM73"}), 1);
    CHECK(q.nextTxAll(0, tx, sl) && tx.size() == 3);
    CHECK(has(tx, "K1AAA AC9HP RR73") && has(tx, "K2BBB AC9HP RR73") && has(tx, "K3CCC AC9HP RR73"));
    q.txDoneAll(sl);                                               // RR73 sent: all three logged, places freed
    CHECK(logs.size() == 3);
    CHECK(q.extra.empty() && q.dxCall.empty() && q.txMsg == 6);
    int k2 = 0; for (auto& l : logs) if (l.call == "K2BBB") { k2++; CHECK(l.rptRcvd == -11 && l.rptSent == -6 && l.grid == "FN31"); }
    CHECK(k2 == 1);

    // The waiting caller is taken next, and a missed RR73 repeated by K2BBB is answered without a second log.
    q.onDecodes(dec({"AC9HP K4DDD EM73", "AC9HP K2BBB R-11"}), 1);
    CHECK(q.dxCall == "K4DDD" || q.dxCall == "K2BBB");
    CHECK(q.extra.size() == 1);
    CHECK(q.nextTxAll(0, tx, sl) && tx.size() == 2);
    q.txDoneAll(sl);
    CHECK(logs.size() == 3);                                      // K2BBB not logged twice

    // An extra that stops answering is given up after maxRetries, and its place freed.
    q.onDecodes(dec({"AC9HP K4DDD R-03"}), 1);
    for (int i = 0; i < 4; i++) { if (q.nextTxAll(0, tx, sl)) q.txDoneAll(sl); q.onDecodes({}, 1); }
    CHECK(q.extra.empty());

    // Off (multiN 1): one at a time, as before.
    Sequencer s;
    s.myCall = "AC9HP"; s.myGrid = "EM69"; s.opMode = 1; s.now = [] { return t; };
    s.txEnabled = true; s.startCq();
    s.onDecodes(dec({"AC9HP K1AAA FN42", "AC9HP K2BBB FN31"}), 1);
    CHECK(s.extra.empty() && s.nextTxAll(0, tx, sl) && tx.size() == 1);

    // Auto hunt: three CQs heard in one slot are called at once; a CQ heard in the other slot is left alone.
    {
        Sequencer h;
        std::vector<QsoLog> hl;
        h.myCall = "AC9HP"; h.myGrid = "EM69"; h.opMode = 2; h.multiN = 3; h.maxRetries = 3; h.now = [] { return t; };
        h.onLog = [&](const QsoLog& l) { hl.push_back(l); };
        h.txEnabled = true;
        h.onDecodes(dec({"CQ K1AAA FN42", "CQ K2BBB FN31", "CQ K3CCC FM29", "CQ K4DDD EM73"}), 1);
        CHECK(h.dxCall == "K1AAA" && h.extra.size() == 2);
        CHECK(h.nextTxAll(0, tx, sl) && tx.size() == 3);
        CHECK(has(tx, "K1AAA AC9HP EM69") && has(tx, "K2BBB AC9HP EM69") && has(tx, "K3CCC AC9HP EM69"));
        CHECK(!h.nextTxAll(1, tx, sl));                             // nothing in the other slot
        h.nextTxAll(0, tx, sl); h.txDoneAll(sl);
        h.onDecodes(dec({"CQ K9ZZZ EN52"}), 0);                     // other slot: not taken
        CHECK(h.extra.size() == 2);
        // K1AAA and K2BBB answer with a report; K3CCC answers someone else (we keep calling it, then give up)
        h.onDecodes(dec({"AC9HP K1AAA -10", "AC9HP K2BBB -11", "W1XYZ K3CCC -03"}), 1);
        CHECK(h.nextTxAll(0, tx, sl) && has(tx, "K1AAA AC9HP R-05") && has(tx, "K2BBB AC9HP R-06"));
        h.txDoneAll(sl);
        h.onDecodes(dec({"AC9HP K1AAA RR73", "AC9HP K2BBB RR73"}), 1);
        CHECK(h.nextTxAll(0, tx, sl) && has(tx, "K1AAA AC9HP 73") && has(tx, "K2BBB AC9HP 73"));
        h.txDoneAll(sl);
        CHECK(hl.size() == 2);
        for (int i = 0; i < 4; i++) { if (h.nextTxAll(0, tx, sl)) h.txDoneAll(sl); h.onDecodes({}, 1); }
        CHECK(h.extra.empty() && hl.size() == 2);
    }

    // Auto hunt: when the main contact ends, a CQ from a station an extra is already calling is not called a
    // second time by the main one (seen on the air 2026-12-31: "VE3EB AC9HP EM69 | VE3EB AC9HP EM69").
    {
        Sequencer h;
        std::vector<QsoLog> hl;
        h.myCall = "AC9HP"; h.myGrid = "EM69"; h.opMode = 2; h.multiN = 2; h.maxRetries = 5; h.now = [] { return t; };
        h.onLog = [&](const QsoLog& l) { hl.push_back(l); };
        h.txEnabled = true;
        h.onDecodes(dec({"CQ K1AAA FN42", "CQ VE3EB FN04"}), 1);
        CHECK(h.dxCall == "K1AAA" && h.extra.size() == 1 && h.extra[0].dxCall == "VE3EB");
        h.nextTxAll(0, tx, sl); h.txDoneAll(sl);
        h.onDecodes(dec({"AC9HP K1AAA -10", "CQ VE3EB FN04"}), 1);
        h.nextTxAll(0, tx, sl); h.txDoneAll(sl);
        h.onDecodes(dec({"AC9HP K1AAA RR73", "CQ VE3EB FN04"}), 1);
        h.nextTxAll(0, tx, sl); h.txDoneAll(sl);                    // 73 to K1AAA: logged, the main one is free
        CHECK(hl.size() == 1);
        h.onDecodes(dec({"CQ VE3EB FN04"}), 1);
        CHECK(h.nextTxAll(0, tx, sl));
        CHECK(std::count(tx.begin(), tx.end(), std::string("VE3EB AC9HP EM69")) == 1);
    }

    // POTA mode (confirm each QSO): the main contact ends and waits for Next QSO; the extra one still finishes.
    {
        Sequencer p;
        std::vector<QsoLog> pl;
        p.myCall = "AC9HP"; p.myGrid = "EM69"; p.opMode = 1; p.confirmEach = true; p.multiN = 2; p.now = [] { return t; };
        p.onLog = [&](const QsoLog& l) { pl.push_back(l); };
        p.txEnabled = true; p.startCq();
        p.onDecodes(dec({"AC9HP K1AAA FN42", "AC9HP K2BBB FN31"}), 1);
        CHECK(p.extra.size() == 1);
        p.nextTxAll(0, tx, sl); p.txDoneAll(sl);
        p.onDecodes(dec({"AC9HP K1AAA R-10"}), 1);                  // the main one is ahead
        p.nextTxAll(0, tx, sl); p.txDoneAll(sl);                    // RR73 to K1AAA: logged, waiting
        CHECK(p.waitNext && pl.size() == 1);
        p.onDecodes(dec({"AC9HP K2BBB R-11", "AC9HP K5EEE EM10"}), 1);
        CHECK(p.nextTxAll(0, tx, sl) && tx.size() == 1 && tx[0] == "K2BBB AC9HP RR73");   // no new caller taken
        p.txDoneAll(sl);
        CHECK(pl.size() == 2 && p.extra.empty() && p.waitNext);
    }

    // Settings: APRS message groups and the power list.
    Settings c;
    CHECK(c.asetName(1) == "General" && c.asetMsgs(1).size() == 6 && c.asetMsgs(3)[0] == "Activating {REF} now");
    CHECK(c.set("aset6", "Club~Net tonight 8 PM~See you at the meeting"));
    CHECK(c.asetName(6) == "Club" && c.asetMsgs(6).size() == 2);
    CHECK(!c.set("aset7", "general~dup name"));                    // names unique, any case
    CHECK(!c.set("aset7", "X~" + std::string(68, 'a')));          // 67 characters at most
    CHECK(!c.set("aset7", "X~a|b"));
    CHECK(c.set("aset6", "") && c.asetName(6).empty());
    CHECK(c.set("ftMultiN", "4") && !c.set("ftMultiN", "5") && !c.set("ftMultiN", "1") && c.ftMulti == 0);
    CHECK(c.pwrFor("20m FT8") == -1);
    c.rememberPwr("20m FT8", 50); c.rememberPwr("2m APRS", 25); c.rememberPwr("20m FT8", 40);
    CHECK(c.pwrFor("20m FT8") == 40 && c.pwrFor("2m APRS") == 25 && c.pwrBy == "2m APRS:25;20m FT8:40");
    // More networks: in order, empty names left out; passwords only with the secrets.
    CHECK(c.staNets().empty());
    CHECK(c.set("staSsid", "GaMeRz") && c.set("staPass", "pw1") && c.set("staSsid3", "Phone") && c.set("staPass3", "pw3"));
    CHECK(c.staNets().size() == 2 && c.staNets()[1].first == "Phone" && c.staNets()[1].second == "pw3");
    CHECK(!c.set("staSsid2", std::string(33, 'x')));
    CHECK(c.serialize(false).find("staSsid3=Phone") != std::string::npos && c.serialize(false).find("pw3") == std::string::npos);
    CHECK(c.serialize(true).find("staPass3=pw3") != std::string::npos);
    Settings d;
    d.set("pwrBy", c.pwrBy);
    CHECK(d.pwrFor("2m APRS") == 25);
    CHECK(c.serialize(false).find("aset1=General~QSL?") != std::string::npos);

    // A caller whose call is not known ("<...>") is not answered, in Auto CQ or Auto hunt, alone or beside others.
    for (int mode = 1; mode <= 2; mode++)
        for (int n : {1, 3}) {
            Sequencer h;
            h.myCall = "AC9HP"; h.myGrid = "EM69"; h.opMode = mode; h.multiN = n; h.txEnabled = true;
            h.now = [] { return t; };
            if (mode == 1) h.startCq();
            h.onDecodes(dec({"AC9HP <...> -12"}), 1);
            CHECK(h.dxCall.empty() && h.extra.empty() && h.txEnabled);
            h.onDecodes(dec({"AC9HP <...> -12", "AC9HP K1AAA FN42"}), 1);
            CHECK(h.dxCall == "K1AAA" && h.extra.empty());
        }

    // Manual, several at once (2027-01-01): after our own CQ, callers are taken several at once; TX goes on stand-by
    // only when the last contact is done.
    {
        Sequencer m;
        std::vector<QsoLog> ml;
        m.myCall = "AC9HP"; m.myGrid = "EM69"; m.opMode = 0; m.cqParity = 0; m.maxRetries = 3; m.multiN = 3;
        m.now = [] { return t; };
        m.onLog = [&](const QsoLog& l) { ml.push_back(l); };
        m.txEnabled = true;
        m.startCq();
        std::vector<std::string> mt; std::vector<int> ms;
        CHECK(m.nextTxAll(0, mt, ms) && mt.size() == 1);
        m.txDoneAll(ms);
        m.onDecodes(dec({"AC9HP K1AAA FN42", "AC9HP K2BBB FN31", "AC9HP K3CCC FM29"}), 1);
        CHECK(m.dxCall == "K1AAA" && m.extra.size() == 2);
        CHECK(m.nextTxAll(0, mt, ms) && mt.size() == 3);
        m.txDoneAll(ms);
        // K1AAA finishes first; K2BBB and K3CCC are slower
        m.onDecodes(dec({"AC9HP K1AAA R-10"}), 1);
        CHECK(m.nextTxAll(0, mt, ms) && has(mt, "K1AAA AC9HP RR73"));
        m.txDoneAll(ms);
        CHECK(ml.size() == 1 && m.dxCall.empty() && m.extra.size() == 2 && m.txEnabled);   // TX on: two still going
        m.onDecodes(dec({"AC9HP K4DDD EM73"}), 1);                                           // no new contact on its own
        CHECK(m.dxCall.empty() && m.extra.size() == 2);
        m.onDecodes(dec({"AC9HP K2BBB R-11", "AC9HP K3CCC R-12"}), 1);
        CHECK(m.nextTxAll(0, mt, ms) && has(mt, "K2BBB AC9HP RR73") && has(mt, "K3CCC AC9HP RR73"));
        m.txDoneAll(ms);
        CHECK(ml.size() == 3 && m.extra.empty() && !m.txEnabled);                             // all done: stand-by

        // A contact tapped in Manual (not from our CQ): callers are not taken on their own, but a station tapped
        // while it runs is worked beside it.
        m.txEnabled = true;
        m.callStation("W1AW", "FN31", -3, 0);                      // their CQ in the even slot: we send odd
        CHECK(m.txParity == 1 && !m.cqRun);
        m.onDecodes(dec({"AC9HP K5EEE EM12"}), 0);                 // a caller while we call W1AW: not taken on its own
        CHECK(m.dxCall == "W1AW" && m.extra.empty());
        ParsedMsg p;
        CHECK(parseMsg("CQ K6FFF CM97", p));
        CHECK(m.tapExtra(p, -8, 0, false) && m.extra.size() == 1 && m.extra[0].dxCall == "K6FFF");
        CHECK(m.dxCall == "W1AW");
        ParsedMsg p2;
        CHECK(parseMsg("CQ K7GGG DN40", p2));
        CHECK(!m.tapExtra(p2, -9, 1, false));                      // other slot: not beside W1AW
        m.opMode = 1;
        CHECK(!m.tapExtra(p2, -9, 0, false));                      // only in Manual
    }

    printf("t_multi: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
