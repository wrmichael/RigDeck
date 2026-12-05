// CW trainer logic (components/core/cwtrain): timing, ICR, material, copy check, key decoding.
#include "cwtrain.h"
#include <cstdio>
#include <cstring>
#include <cctype>
#include <random>

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// Feeds a key-down/up schedule to the decoder like a perfect straight key (ms clock).
static std::string keyIt(const std::vector<int>& segs, int wpm) {
    cwt::KeyDecoder d;
    d.setWpm(wpm);
    int64_t t = 1000;
    for (int s : segs) {
        if (s > 0) { d.down(t); t += s; d.up(t); }
        else { for (int k = 0; k < -s; k += 5) { t += 5; d.tick(t); } }
    }
    for (int k = 0; k < 3000; k += 5) { t += 5; d.tick(t); }
    std::string o = d.text();
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

int main() {
    using namespace cwt;
    // ---- codes and timing
    CHECK(!strcmp(code('a'), ".-") && !strcmp(code('?'), "..--..") && code('#') == nullptr);
    CHECK(decode("-.-.") == 'C' && decode("...-.-") == '\x01' && decode("........") == 0);
    CHECK(prosigns("cq <sk> <ar><bt><kn> <xx>") == "CQ \x01 +=( <XX>");
    Timing t = timing(20, 20);
    CHECK(t.dot == 60 && t.gapC == 180 && t.gapW == 420);
    Timing f = timing(20, 10);                                   // Farnsworth: wider gaps, same dot
    CHECK(f.dot == 60 && f.gapC > 180 && f.gapW > 420 && f.gapW * 3 > f.gapC * 6);
    CHECK(timing(20, 30).gapC == 180);                           // spacing faster than the speed: not used
    // PARIS = 50 units at 20 wpm: 3 s (the last word gap is 7 units, here as char gap + word gap)
    std::vector<int> p = play("PARIS", 20, 20, 0);
    CHECK(p.front() > 0 && totalMs(p) == 60 * (50 - 4));         // ends with a character gap (3 units), not a word gap
    std::vector<int> pw = play("PARIS PARIS", 20, 20, 80);
    CHECK(pw.front() == -80 && totalMs(pw) == 80 + 60 * (50 + 46));
    bool alt = true;                                             // never two key-downs or two gaps in a row
    for (size_t i = 1; i < pw.size(); i++) if ((pw[i] > 0) == (pw[i - 1] > 0)) alt = false;
    CHECK(alt);
    CHECK(keyIt(play("CQ DE AC9HP 5NN", 20, 20), 20) == "CQ DE AC9HP 5NN");
    CHECK(keyIt(play("TEST <SK>", 25, 25), 25) == "TEST <SK>");
    {                                                            // Farnsworth: letters right, the wide gaps read as spaces
        std::string o = keyIt(play("QRS PSE", 18, 8), 18), n;
        for (char ch : o) if (ch != ' ') n += ch;
        CHECK(n == "QRSPSE");
    }

    // ---- ICR
    Icr icr;
    CHECK(icr.set() == "KM");
    std::mt19937 rng(7);
    int k = 0, m = 0;
    char last = 0;
    bool repeat = false;
    for (int i = 0; i < 400; i++) { char c = icr.pick(rng, last); if (c == 'K') k++; else if (c == 'M') m++; last = c; }
    CHECK(k + m == 400 && k > 100 && m > 100);                   // two in play: both come up
    icr.n = 5;
    last = 0;
    for (int i = 0; i < 500; i++) { char c = icr.pick(rng, last); if (c == last) repeat = true; last = c; }
    CHECK(!repeat);                                              // never the same one twice in a row
    icr.n = 2;
    char added = 0;                                              // all right and quick: R comes next
    for (int i = 0; i < 5 && !added; i++) { icr.answer('K', true, 400); added = icr.answer('M', true, 500); }
    CHECK(added == 'U' && icr.set() == "KMU");
    Icr slow;                                                    // right but slow: nothing added
    for (int i = 0; i < 6; i++) { slow.answer('K', true, 1800); CHECK(slow.answer('M', true, 1900) == 0); }
    Icr miss;                                                    // a miss weighs a character up
    for (int i = 0; i < 5; i++) { miss.answer('K', true, 400); miss.answer('M', i < 3, 400); }
    int mk = 0;
    for (int i = 0; i < 1000; i++) if (miss.pick(rng, 0) == 'M') mk++;
    CHECK(mk > 550);
    Icr all;
    all.order = ",KM";                                           // the comma survives save / load
    all.answer(',', true, 321); all.answer(',', false, 0); all.answer('K', true, 100);
    std::string sv = all.save();
    Icr back;
    back.load(sv);
    CHECK(back.stat(',') && back.stat(',')->h.size() == 2 && back.stat(',')->ms[0] == 321 && back.stat(',')->ms[1] == 5000);
    CHECK(back.stat('K') && back.stat('K')->h[0] && back.save() == sv);
    back.load("garbage;;X:1;Y:11:500,600,,");
    CHECK(back.stat('Y') && back.stat('Y')->h.size() == 2);

    // ---- material and copy check
    std::string g = groups("KMR", 10, 5, rng);
    CHECK(g.size() == 10 * 5 + 9);
    bool onlySet = true;
    for (char c : g) if (c != ' ' && !strchr("KMR", c)) onlySet = false;
    CHECK(onlySet);
    CHECK(words(0, true, rng).size() > 90 && words(1, false, rng).size() == 50);
    int good = 0;
    for (int i = 0; i < 200; i++) {
        std::string c = callsign(rng);
        bool digit = false, ok = c.size() >= 3 && c.size() <= 12;
        for (char ch : c) { if (isdigit((unsigned char)ch)) digit = true; if (!isupper((unsigned char)ch) && !isdigit((unsigned char)ch) && ch != '/') ok = false; }
        good += ok && digit;
    }
    CHECK(good == 200);
    std::string q = qso(0, rng);
    CHECK(q.find(" DE ") != std::string::npos && q.find("<SK>") != std::string::npos && keyIt(play(q, 30, 30), 30).find("<SK>") != std::string::npos);
    CHECK(qso(2, rng).find("TEST") == 0 + 3 && qso(1, rng).find("CQ POTA") == 0);
    Cmp c = compare("CQ DE K1ABC", "cq de k1abd");
    CHECK(c.total == 3 && c.ok == 2 && c.items[2].copy == "K1ABD" && !c.items[2].ok);
    CHECK(compare("A B", "").ok == 0 && compare("A B", "A B C").ok == 2);

    // ---- iambic keyer: dit held = dits; squeeze = alternating; decoded
    {
        Iambic ik; KeyDecoder d;
        ik.setWpm(20); d.setWpm(20);
        int64_t t = 0; bool tone = false; int toneMs = 0;
        auto run = [&](int ms) {
            for (int i = 0; i < ms; i++) {
                t++;
                char e = 0;
                bool on = ik.tick(t, &e);
                if (e) d.element(e, t);
                if (on) toneMs++;
                if (tone && !on) d.idle(t);
                tone = on;
                if (!ik.busy()) d.tick(t);
            }
        };
        ik.paddle(false, true); run(300); ik.paddle(false, false); run(700);   // ~3 dits (each 120 ms with its space)
        CHECK(d.text().substr(0, 1) == "S");
        CHECK(toneMs == 180);
        d.clear();
        ik.paddle(false, true); run(30); ik.paddle(true, true); run(100); ik.paddle(false, false); run(150);
        ik.paddle(true, false); run(800);                      // dit, then dah squeezed in: ".-"
        CHECK(d.text().substr(0, 1) == "A");
        CHECK(d.wpm() == 20);
    }
    // ---- straight key: operator at 15 wpm with the decoder set to 20 still reads (dot < 2 dots)
    CHECK(keyIt(play("EE TT", 15, 15), 20) == "EE TT");
    printf("t_cwtrain: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
