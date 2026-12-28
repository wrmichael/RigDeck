// Names in the logger: QRZ.com's XML answers (qrzxml), and App's "callname" (the logs first, then QRZ, never waiting).
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "app.h"
#include "clock.h"
#include "qrzxml.h"
static int64_t simMs = 1000000;
static int64_t mono() { return simMs; }
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
static bool has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

int main() {
    // login answer
    qrzxml::Answer a = qrzxml::read("<?xml version=\"1.0\" ?><QRZDatabase version=\"1.34\"><Session><Key>2331uf894c4bd29f3923f3bacf02c532d7bd9</Key>"
                                    "<Count>123</Count><SubExp>Wed Jan 1 12:34:03 2025</SubExp></Session></QRZDatabase>");
    CHECK(a.key == "2331uf894c4bd29f3923f3bacf02c532d7bd9" && a.error.empty() && !a.needLogin && !a.notFound);
    // refused login
    a = qrzxml::read("<QRZDatabase><Session><Error>Username/password incorrect</Error></Session></QRZDatabase>");
    CHECK(a.key.empty() && a.error == "Username/password incorrect" && !a.notFound);
    // a lookup, with an escape in the name
    a = qrzxml::read("<QRZDatabase><Callsign><call>AA7BQ</call><fname> Fred &amp; Jo </fname><name>Lloyd</name></Callsign>"
                     "<Session><Key>abc</Key></Session></QRZDatabase>");
    CHECK(a.name == "Fred & Jo" && !a.notFound);
    CHECK(qrzxml::firstName("David B") == "David" && qrzxml::firstName("Wayne R.") == "Wayne");
    CHECK(qrzxml::firstName("Mary Ann") == "Mary Ann" && qrzxml::firstName("J") == "J" && qrzxml::firstName("Bob") == "Bob");
    CHECK(qrzxml::firstName("Jose A B") == "Jose" && qrzxml::firstName("Al 3") == "Al 3");
    // not found, and a session that ran out
    a = qrzxml::read("<QRZDatabase><Session><Error>Not found: ZZ9ZZZ</Error></Session></QRZDatabase>");
    CHECK(a.notFound && !a.needLogin && a.name.empty());
    a = qrzxml::read("<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>");
    CHECK(a.needLogin && !a.notFound);
    a = qrzxml::read("<QRZDatabase><Session><Error>Invalid session key</Error></Session></QRZDatabase>");
    CHECK(a.needLogin);

    // App: callname
    clk::init(mono);
    clk::setUtcMs(1766000000000LL, "test");
    // a new folder each run: the archive keeps every contact logged, also through "clearlog"
    std::string dir = "test/out/qz_" + std::to_string((long long)getpid()), card = dir + "_card";
    mkdir(dir.c_str(), 0755); mkdir(card.c_str(), 0755);
    {
        App app;
        app.begin(dir, card);
        app.command("clearlog", {{"confirm", "yes"}});
        std::vector<std::string> asked;
        app.qrzLookup = [&](const std::string& c) { asked.push_back(c); };
        // nothing known, no QRZ login: no name, nothing asked
        std::string r = app.command("callname", {{"call", "W1ABC"}});
        CHECK(has(r, "\"name\":\"\"") && !has(r, "pending") && asked.empty());
        // a name logged before is found, also for the call with a suffix
        CHECK(has(app.command("logqso", {{"call", "W1ABC"}, {"mode", "SSB"}, {"freq", "14.250"}, {"name", "Bob"}}), "\"ok\":true"));
        CHECK(has(app.command("callname", {{"call", "W1ABC"}}), "\"name\":\"Bob\",\"src\":\"log\""));
        CHECK(has(app.command("callname", {{"call", "w1abc/p"}}), "\"name\":\"Bob\""));
        // QRZ: only with a login and on a home network
        app.command("set", {{"qrzUser", "AC9HP"}, {"qrzPass", "secret"}});
        r = app.command("callname", {{"call", "K9XYZ"}});
        CHECK(!has(r, "pending") && asked.empty());                 // not connected: skipped
        App::StaStatus st; st.state = "connected"; st.ip = "192.168.68.10";
        app.setStaStatus(st);
        r = app.command("callname", {{"call", "K9XYZ"}});
        CHECK(has(r, "\"pending\":true") && asked.size() == 1 && asked[0] == "K9XYZ");
        app.command("callname", {{"call", "K9XYZ"}});
        CHECK(asked.size() == 1);                                   // already on its way: not asked twice
        app.qrzAnswer("K9XYZ", "Ann", true);
        CHECK(has(app.command("callname", {{"call", "K9XYZ"}}), "\"name\":\"Ann\",\"src\":\"qrz\""));
        // not in QRZ: remembered, not asked again; no answer (too slow): asked again next time
        app.command("callname", {{"call", "N0NE"}});
        app.qrzAnswer("N0NE", "", true);
        r = app.command("callname", {{"call", "N0NE"}});
        CHECK(!has(r, "pending") && asked.size() == 2);
        app.command("callname", {{"call", "KD9SLO"}});
        app.qrzAnswer("KD9SLO", "", false);
        CHECK(has(app.command("callname", {{"call", "KD9SLO"}}), "pending") && asked.size() == 4);
        // {NAME} in a macro: the Name box; left out, with its space, when empty
        CHECK(app.expandMacro("TU|TU {NAME} UR {RST}", "K9XYZ", "599", "Ann") == "TU Ann UR 5NN");
        CHECK(app.expandMacro("TU|TU {NAME} UR {RST}", "K9XYZ", "599", "") == "TU UR 5NN");
        CHECK(app.expandMacro("GM|GM {NAME}", "K9XYZ", "599", " ") == "GM");
        // the password is not in the settings JSON
        CHECK(!has(app.stateJson(0, 0, false), "secret"));
        // the name logged wins over QRZ's after the log reloads
        CHECK(has(app.command("logqso", {{"call", "K9XYZ"}, {"mode", "CW"}, {"freq", "7.030"}, {"name", "Annie"}}), "\"ok\":true"));
        CHECK(has(app.command("callname", {{"call", "K9XYZ"}}), "\"name\":\"Annie\",\"src\":\"log\""));
    }
    printf("t_qrz: %s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
