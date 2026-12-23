// FM repeater list: CHIRP CSV in and out, band filter by radio, closest first.
#include "repeater.h"
#include <cstdio>
#include <cmath>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main() {
    const char* chirp =
        "\xEF\xBB\xBFLocation,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE\r\n"
        "1,W9IMS,146.940000,-,0.600000,Tone,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,\"Indianapolis, IN\",,,,\r\n"
        "2,K9ABC,444.100000,+,5.000000,TSQL,100.0,131.8,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\r\n"
        "3,DSTAR,145.130000,-,0.600000,,88.5,88.5,023,NN,023,Tone->Tone,DV,5.00,,50W,,,,,\r\n"
        "4,SIX,53.130000,-,1.000000,Tone,107.2,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\r\n"
        "5,TEN,29.620000,-,0.100000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\r\n"
        "6,220,224.500000,-,1.600000,Tone,103.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\r\n"
        "7,NOAA,162.550000,off,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,\r\n";
    std::vector<Repeater> l;
    int skipped = 0;
    std::string why;
    CHECK(rptParseChirp(chirp, l, skipped, why));
    CHECK(l.size() == 6 && skipped == 1);
    CHECK(l[0].name == "W9IMS" && l[0].rxHz == 146940000 && l[0].dup == '-' && l[0].offHz == 600000 && l[0].txHz() == 146340000);
    CHECK(l[0].toneMode == 1 && l[0].txTone() == 885 && l[0].comment == "Indianapolis, IN");
    CHECK(l[1].toneMode == 2 && l[1].txTone() == 1318 && l[1].txHz() == 449100000);
    CHECK(l[5].dup == 'o' && l[5].txHz() == 0);

    // positions
    CHECK(rptSetPos(l[0], "EM69tt", why) && l[0].hasPos && l[0].grid == "EM69TT");
    CHECK(rptSetPos(l[1], "39.9, -86.1", why) && l[1].hasPos && l[1].grid.empty());
    CHECK(!rptSetPos(l[2], "ZZ99", why));
    CHECK(rptSetPos(l[2], "EN61", why));                     // SIX: Chicago, farther from Indianapolis

    // IC-705: 10/6/2/70 both ways: 1.25 m and the NOAA receiver are not shown (162.55 is outside the repeater bands)
    double me_lat = 39.77, me_lon = -86.16;                  // Indianapolis
    auto v = rptView(l, radioFm("IC-705"), true, me_lat, me_lon, false);
    CHECK(v.size() == 4);
    CHECK(l[v[0].idx].name == "K9ABC" && l[v[1].idx].name == "W9IMS" && l[v[2].idx].name == "SIX");
    CHECK(v[0].km >= 0 && v[0].km < 20 && v[2].km > 200 && v[3].km < 0);
    for (auto& x : v) CHECK(!x.rxOnly);

    // IC-7300: HF + 6 m only
    v = rptView(l, radioFm("IC-7300"), true, me_lat, me_lon, false);
    CHECK(v.size() == 2);
    // QMX: no FM at all
    CHECK(rptView(l, radioFm("QMX"), false, 0, 0, false).empty());
    // a radio RigDeck does not know: everything, the receive-only one marked
    v = rptView(l, radioFm("Icom"), false, 0, 0, false);
    CHECK(v.size() == 6 && v[5].rxOnly && !v[0].rxOnly);
    // receive only: 6 m output, input moved out of the transmit bands by a split
    l[2].dup = 's'; l[2].offHz = 162000000;
    v = rptView(l, radioFm("IC-705"), false, 0, 0, false);
    bool six = false;
    for (auto& x : v) if (l[x.idx].name == "SIX") { six = true; CHECK(x.rxOnly); }
    CHECK(six);
    l[2].dup = '-'; l[2].offHz = 1000000;
    // hidden
    l[3].hidden = true;
    CHECK(rptView(l, radioFm("IC-705"), false, 0, 0, false).size() == 3);
    CHECK(rptView(l, radioFm("IC-705"), false, 0, 0, true).size() == 4);

    // round trip through RigDeck's file (CHIRP columns + Grid, Lat, Lon, Hidden, Home)
    l[1].home = true;
    std::string out = rptToChirp(l);
    std::vector<Repeater> l2;
    CHECK(rptParseChirp(out, l2, skipped, why) && l2.size() == l.size() && skipped == 0);
    for (size_t i = 0; i < l.size() && i < l2.size(); i++) {
        CHECK(l2[i].name == l[i].name && l2[i].rxHz == l[i].rxHz && l2[i].dup == l[i].dup && l2[i].offHz == l[i].offHz);
        CHECK(l2[i].toneMode == l[i].toneMode && l2[i].rTone == l[i].rTone && l2[i].cTone == l[i].cTone);
        CHECK(l2[i].home == l[i].home && l2[i].hidden == l[i].hidden);
        CHECK(l2[i].hasPos == l[i].hasPos && l2[i].grid == l[i].grid && l2[i].hidden == l[i].hidden);
        if (l[i].hasPos) CHECK(fabs(l2[i].lat - l[i].lat) < 0.001 && fabs(l2[i].lon - l[i].lon) < 0.001);
    }
    CHECK(l2[0].comment == "Indianapolis, IN");

    // not a CHIRP file
    CHECK(!rptParseChirp("call,freq\nW9X,146.94\n", l2, skipped, why));
    printf(fails ? "t_rpt: %d failure(s)\n" : "t_rpt: all checks passed\n", fails);
    return fails ? 1 : 0;
}
