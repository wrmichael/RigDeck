#include <cctype>
#include <dirent.h>
// Desktop preview of the on-device touch interface: runs the real application core with a
// simulated radio and band, renders the LVGL screen into memory and writes screenshots (PPM).
// It also taps the screen through a scripted pointer to check that the controls reach the app.
//   sh test/ui_sim.sh   (needs an LVGL 9.5 checkout; see the script)
#include "app.h"
#include "aprs.h"
#include <algorithm>
#include "clock.h"
#include "../main/ui.h"
#include "lvgl.h"
#include "../main/stallwd.h"
#include "../main/spacewx.h"
SpaceWx spacewx_get() { SpaceWx w; w.ok = true; w.sfi = 132; w.kp = 1.0f; w.gotUtc = 0; return w; }
void spacewx_refresh(App&) {}
extern "C" void stallwd_beat(int) {}              // the board's stall detector: nothing to watch here
extern "C" bool dsi_guard_resync_by_hand(const char*) { return true; }   // the screen feed guard: nothing to restart here
#include <cstdio>
#include <cstring>
#include <random>
#include <sys/stat.h>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int64_t simMs = 0;
static int64_t mono() { return simMs; }
static const int64_t T0 = 1794328740000LL;

// ---- simulated IC-7100 on the CI-V port ----------------------------------------------------------
struct FakeRadio {
    App* app;
    CivParser parser;
    bool ptt = false;
    std::string cw;                                   // text sent with command 17 (keyer)
    uint64_t freq = 14074000;
    int dataMode = 1, mode = 1, filter = 1, att = 0;
    int level[16] = {0, 90, 255, 0, 0, 0, 40, 0, 0, 0, 255, 128, 0, 0, 0, 0};
    int func[0x50] = {0};
    void reply(uint8_t cmd, std::vector<uint8_t> d) { auto f = civBuild(Radio::CTRL, 0x88, cmd, d); app->radio.onRx(f.data(), f.size()); }
    void rx(const uint8_t* d, size_t n) {
        app->radio.onRx(d, n);
        for (size_t i = 0; i < n; i++) {
            CivFrame f;
            if (!parser.feed(d[i], f) || f.to != 0x88) continue;
            if (f.cmd == 0x03) { uint8_t b[5]; civFreqToBcd(freq, b); reply(0x03, std::vector<uint8_t>(b, b + 5)); }
            else if (f.cmd == 0x05 && f.data.size() == 5) { freq = civBcdToFreq(f.data.data(), 5); reply(0xFB, {}); }
            else if (f.cmd == 0x04) reply(0x04, {(uint8_t)mode, (uint8_t)filter});
            else if (f.cmd == 0x06 && f.data.size() >= 1) { mode = f.data[0]; if (f.data.size() >= 2) filter = f.data[1]; reply(0xFB, {}); }
            else if (f.cmd == 0x14 && f.data.size() == 1 && f.data[0] < 16) { int v = level[f.data[0]]; reply(0x14, {f.data[0], (uint8_t)(((v / 1000) << 4) | ((v / 100) % 10)), (uint8_t)((((v / 10) % 10) << 4) | (v % 10))}); }
            else if (f.cmd == 0x14 && f.data.size() == 3 && f.data[0] < 16) { level[f.data[0]] = civBcdToInt(f.data.data() + 1, 2); reply(0xFB, {}); }
            else if (f.cmd == 0x16 && f.data.size() == 1 && f.data[0] < 0x50) reply(0x16, {f.data[0], (uint8_t)func[f.data[0]]});
            else if (f.cmd == 0x16 && f.data.size() == 2 && f.data[0] < 0x50) { func[f.data[0]] = f.data[1]; reply(0xFB, {}); }
            else if (f.cmd == 0x11 && f.data.empty()) reply(0x11, {(uint8_t)att});
            else if (f.cmd == 0x11) { att = f.data[0]; reply(0xFB, {}); }
            else if (f.cmd == 0x1A && f.data.size() == 1) reply(0x1A, {0x06, (uint8_t)dataMode, 0x01});
            else if (f.cmd == 0x1A && f.data.size() == 3) { dataMode = f.data[1]; reply(0xFB, {}); }
            else if (f.cmd == 0x15 && f.data.size() == 1) reply(0x15, {f.data[0], (uint8_t)(f.data[0] == 0x02 ? 0x00 : 0x01), (uint8_t)(f.data[0] == 0x02 ? 0x95 : 0x20)});
            else if (f.cmd == 0x17) { cw += std::string(f.data.begin(), f.data.end()); reply(0xFB, {}); }
            else if (f.cmd == 0x1C && f.data.size() == 1) reply(0x1C, {0x00, (uint8_t)ptt});
            else if (f.cmd == 0x1C && f.data.size() == 2) { ptt = f.data[1] != 0; reply(0xFB, {}); }
            else reply(0xFB, {});
        }
    }
};

// ---- simulated band: a handful of stations transmitting standard messages -------------------------
struct BandSim {
    struct Sig { FtxSynth syn; float amp; };
    std::vector<Sig> sigs;
    int64_t slot = -1;
    std::mt19937 rng{5};
    void newSlot(int64_t s, const std::string& myCall, bool answerMe) {
        slot = s;
        sigs.clear();
        static const char* even[] = {"CQ K1ABC FN42", "W1AW N0CALL -12", "CQ DX VK2DEF QF56", "G4AAA EA3BB R-09", "CQ PA3XYZ JO22", "JA1ZZZ W6OAT RR73"};
        static const char* odd[] = {"K1ABC WB9XYZ EN52", "CQ N4DEF EM73", "EA3BB G4AAA RR73", "CQ POTA K7PRK DN17", "VE3ABC KD9QRS -03", "CQ SP5QRP KO02"};
        const char** list = (s & 1) ? odd : even;
        std::vector<std::string> msgs(list, list + 6);
        if (answerMe && (s & 1)) msgs.push_back(myCall + " K8TST EN82");
        float f = 420;
        for (auto& m : msgs) {
            std::vector<uint8_t> tones;
            if (!ftxEncode(m, false, tones)) continue;
            Sig g;
            g.syn.start(tones, false, f, 48000);
            g.amp = 600.0f * (1 + (rng() % 5));
            sigs.push_back(g);
            f += 330 + (rng() % 60);
        }
    }
    void fill(int16_t* out, int n, int64_t utc) {
        int64_t s = utc / 15000;
        if (s != slot) return;
        int64_t pos = (utc % 15000 - 500) * 48;       // sample position of this block within the message
        for (auto& g : sigs) {
            g.syn.seek(pos);
            for (int i = 0; i < n; i++) out[i] += (int16_t)(g.amp * g.syn.next());
        }
    }
};

// ---- LVGL display + scripted pointer --------------------------------------------------------------
static int W = 1024, H = 600;                         // SIM_TALL=1: 600 x 1024, the board standing upright
static uint16_t fb[1024 * 1024];
static void flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    int w = a->x2 - a->x1 + 1;
    for (int y = a->y1; y <= a->y2; y++) memcpy(&fb[y * W + a->x1], px + (size_t)(y - a->y1) * w * 2, (size_t)w * 2);
    lv_display_flush_ready(d);
}
static bool touchDown = false;
static int touchX = 0, touchY = 0;
static void touchRead(lv_indev_t*, lv_indev_data_t* data) {
    data->point.x = touchX;
    data->point.y = touchY;
    data->state = touchDown ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static uint32_t tickCb() { return (uint32_t)simMs; }
static void savePpm(const char* path) {
    FILE* f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t p = fb[i];
        uint8_t rgb[3] = {(uint8_t)((p >> 11) * 255 / 31), (uint8_t)(((p >> 5) & 63) * 255 / 63), (uint8_t)((p & 31) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("wrote %s\n", path);
}

#define A_TAP_MAP_X 100
#define A_TAP_MAP_Y 500
#ifndef CONFIRM_X
#define CONFIRM_X 640
#define CONFIRM_Y 350
#endif
static App app;
// Sample FM repeaters (made-up names, central Indiana frequencies) for the repeater screen's pictures.
static void simRepeaters() {
    app.rptImport("Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment,URCALL,RPT1CALL,RPT2CALL,DVCODE,Grid\n"
                  "1,W9AAA,146.940000,-,0.600000,Tone,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,Downtown,,,,,EM69TS\n"
                  "2,K9BBB,444.100000,+,5.000000,TSQL,100.0,131.8,023,NN,023,Tone->Tone,FM,5.00,,50W,,,,,,EM69TT\n"
                  "3,N9CCC,147.120000,+,0.600000,Tone,107.2,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,North side,,,,,EM69UW\n"
                  "4,W9DDD,53.130000,-,1.000000,Tone,107.2,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,6 m,,,,,EM79AQ\n"
                  "5,K9EEE,29.620000,-,0.100000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,10 m,,,,,EN60\n"
                  "6,W9FFF,224.500000,-,1.600000,Tone,103.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,1.25 m,,,,,EM69\n"
                  "7,KB9GGG,145.330000,-,0.600000,Tone,151.4,88.5,023,NN,023,Tone->Tone,FM,5.00,,50W,No position given,,,,,\n", true);
    std::string l = app.command("rptlist", {});              // the first two (closest) as home repeaters
    for (int id : {1, 3}) app.command("rpthome", {{"id", std::to_string(id)}, {"v", "1"}});
    (void)l;
}
static FakeRadio radio;
static BandSim band;
static bool answerMe = false;
static lv_obj_t* taFind(lv_obj_t* o, const char* text) {   // a text box showing this text
    if (lv_obj_check_type(o, &lv_textarea_class) && !strcmp(lv_textarea_get_text(o), text)) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) if (lv_obj_t* r = taFind(lv_obj_get_child(o, (int32_t)i), text)) return r;
    return nullptr;
}
static bool taHas(lv_obj_t* scr, const char* text) { return taFind(scr, text) != nullptr; }
static void taClear(lv_obj_t* scr, const char* text) { if (lv_obj_t* t = taFind(scr, text)) lv_textarea_set_text(t, ""); }
static std::vector<int16_t> aprsPcm;                 // APRS packets mixed into the received audio
static size_t aprsPos = 0;

static void step() {                                  // 20 ms of simulated time
    simMs += 20;
    int64_t utc = clk::utcMs();
    if (utc / 15000 != band.slot) band.newSlot(utc / 15000, "AC9HP", answerMe);
    app.tick();
    static int16_t buf[960];
    static std::mt19937 rng(9);
    static std::normal_distribution<float> nd(0, 500);
    if (app.txActive()) app.txAudio48k(buf, 960);
    else {
        for (int i = 0; i < 960; i++) buf[i] = (int16_t)nd(rng);
        if (aprsPcm.empty()) band.fill(buf, 960, utc);   // FM channel for APRS: no FT8 signals
        for (int i = 0; i < 960 && aprsPos < aprsPcm.size(); i++) buf[i] = (int16_t)std::max(-32000, std::min(32000, buf[i] + aprsPcm[aprsPos++]));
        app.rxAudio48k(buf, 960);
    }
    app.decodeOnce();
    lv_timer_handler();
}
static void run(double seconds) { for (int i = 0; i < seconds * 50; i++) step(); }
static void tap(int x, int y) {
    touchX = x; touchY = y; touchDown = true;
    run(0.12);
    touchDown = false;
    run(0.2);
}
static std::string state() { return app.stateJson(0, 0, false); }

#define ASK_YES_X 700
#define ASK_YES_Y 380
int main() {
    clk::init(mono);
    mkdir("test/out", 0755);
    mkdir("test/out/ui", 0755);
    if (DIR* dp = opendir("test/out/ui")) {             // a clean start
        std::vector<std::string> names;
        while (struct dirent* e = readdir(dp)) if (strstr(e->d_name, ".adi") || strstr(e->d_name, ".txt")) names.push_back(e->d_name);
        closedir(dp);
        for (auto& n : names) remove(("test/out/ui/" + n).c_str());
    }
    if (FILE* sf = fopen("test/out/ui/settings.txt", "w")) {   // back from a POTA outing: the power-up question
        fputs("cqTag=POTA\nmySigInfo=US-1234\n", sf);
        fclose(sf);
    }
    radio.app = &app;
    app.radio.write = [](const uint8_t* d, size_t n) { radio.rx(d, n); return true; };
    app.begin("test/out/ui");
    if (FILE* vf = fopen("version.txt", "r")) {        // the splash shows the release number
        char v[32] = {};
        if (fgets(v, sizeof v, vf)) { app.fwVersion = v; while (!app.fwVersion.empty() && isspace((unsigned char)app.fwVersion.back())) app.fwVersion.pop_back(); }
        fclose(vf);
    }
    app.usbSerial = true;
    app.usbAudio = true;
    app.setNetInfo("AP \"RigDeck\" 192.168.4.1");
    app.command("set", {{"call", "AC9HP"}, {"grid", "EM69"}, {"rigName", "Shack"}});
    clk::setUtcMs(T0 + 1000, "browser");

    const bool tall = getenv("SIM_TALL") != nullptr;
    if (tall) { W = 600; H = 1024; }
    lv_init();
    lv_tick_set_cb(tickCb);
    lv_display_t* disp = lv_display_create(W, H);
    static uint8_t drawBuf[1024 * 120 * 2];
    lv_display_set_buffers(disp, drawBuf, nullptr, sizeof drawBuf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    lv_indev_t* in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, touchRead);

    ui_bind(&app);
    ui_create();
    simRepeaters();
    if (tall) {                                       // upright: screenshots of each screen, no tapping script
        run(1);
        savePpm("test/out/ui/t0_start.ppm");
        tap(300, 512);                                // the start screen away
        run(8);
        tap(438, 578);                                // "Plain CQ" (the POTA question, centred when tall)
        run(39);
        savePpm("test/out/ui/t1_main.ppm");
        app.command("set", {{"uiMeter", "2"}});       // the meter strip in the vintage style (laid out at start)
        ui_create();
        run(4.5);
        savePpm("test/out/ui/t1_main_vintage.ppm");
        for (const char* n : {"logger", "aprs"}) {
            ui_open(n);
            run(2);
            savePpm((std::string("test/out/ui/tv_") + n + ".ppm").c_str());
        }
        app.command("set", {{"uiMeter", "0"}});
        ui_create();
        run(4.5);
        static const char* scr[] = {"radio", "settings", "device", "keyboard", "orient", "style", "aprs", "log", "logger", "trainer", "gps", "prop", "logmap", "logedit", "style_themes", "style_knobs", "trainer1", "trainer2", "trainer4", "trainer5", "rpt", "rptedit"};
        for (const char* n : scr) {
            ui_open(n);
            run(2);
            char path[64];
            snprintf(path, sizeof path, "test/out/ui/t_%s.ppm", n);
            savePpm(path);
        }
        ui_open("aprs");                              // the APRS Messages tab (tabs under the two-row header)
        run(1);
        tap(343, 122 + 26 + 4 + 20);                  // Messages tab (under the two-row header and the meter strip)
        run(1);
        savePpm("test/out/ui/t_aprs_messages.ppm");
        tap(600 - 216 + 49, 122 + 26 + 48 + 32);      // Canned
        run(1);
        savePpm("test/out/ui/t_aprs_canned.ppm");
        return 0;
    }
    run(1);
    savePpm("test/out/ui/1_start.ppm");
    run(6);                                           // after the start screen: still CQ POTA with a park?
    savePpm("test/out/ui/1b_ask_cq.ppm");
    tap(ASK_YES_X, ASK_YES_Y);                        // "Plain CQ"
    run(1);
    CHECK(app.cfg.cqTag.empty() && app.cfg.mySigInfo.empty());

    run(39);                                          // three slots of band activity
    savePpm("test/out/ui/2_receiving.ppm");
    CHECK(state().find("\"decId\":0,") == std::string::npos);       // something was decoded

    // Bottom bar: tap the 40 m band button -> radio retunes.
    tap(380 + 53 * 3 + 26, 568);                      // 40 m (band buttons from x 380, 53 px each)
    run(1);
    CHECK(radio.freq == 7074000);
    tap(380 + 53 * 5 + 26, 568);                                  // back to 20 m
    run(1);
    CHECK(radio.freq == 14074000);

    // Waterfall tap sets the transmit audio frequency (x 512 -> 1500 Hz).
    tap(700, 100);
    CHECK(state().find("\"freq\":2050,") != std::string::npos);
    tap(512, 100);
    CHECK(state().find("\"freq\":1500,") != std::string::npos);

    // Operation buttons: Auto CQ, then Enable TX -> it calls CQ in the next even slot.
    tap(628 + 195, 190 + 26 + 64 + 22);
    CHECK(state().find("\"op\":1") != std::string::npos);
    tap(628 + 90, 190 + 26 + 8 + 30);
    CHECK(state().find("\"en\":true") != std::string::npos);
    answerMe = true;                                  // a station will answer our CQ
    bool keyed = false;
    for (int i = 0; i < 50 * 32 && !keyed; i++) { step(); keyed = radio.ptt; }
    CHECK(keyed);
    run(4);
    savePpm("test/out/ui/3_transmitting.ppm");
    run(60);
    savePpm("test/out/ui/4_qso.ppm");
    CHECK(state().find("K8TST") != std::string::npos);              // the caller was picked up

    // HALT must unkey and disable TX.
    for (int i = 0; i < 50 * 40 && !radio.ptt; i++) step();
    CHECK(radio.ptt);
    tap(628 + 290, 190 + 26 + 8 + 30);
    run(0.3);
    CHECK(!radio.ptt && state().find("\"en\":false") != std::string::npos);

    // Tapping a decoded CQ in the list starts a call to that station.
    app.command("op", {{"v", "0"}});
    app.command("clear", {});
    answerMe = false;
    run(32);
    savePpm("test/out/ui/5_list.ppm");
    std::string before = state();
    bool called = false;
    for (int y = 530; y > 270 && !called; y -= 27) {  // walk up the visible rows until one starts a call
        tap(300, y);
        std::string s = state();
        called = s.find("\"dx\":\"\"") == std::string::npos;
    }
    CHECK(called);
    run(1);
    savePpm("test/out/ui/6_called.ppm");
    app.command("halt", {});

    // Logbook screen: open it, clear the current log through the confirmation dialog.
    for (auto c : {"K1ABC", "VK2DEF", "G4AAA", "JA1ZZZ", "PA3XYZ"}) app.command("logqso", {{"call", c}, {"grid", "FN42"}, {"rs", "-12"}, {"rr", "+03"}});
    run(0.5);
    savePpm("test/out/ui/7_main_with_log.ppm");
    tap(628 + 78 + 36, 190 + 26 + 218 + 22);               // "Log: 5" button
    run(0.5);
    savePpm("test/out/ui/8_logbook.ppm");
    CHECK(state().find("\"log\":{\"n\":5,\"all\":5") != std::string::npos);
    // Edit: tap the newest contact, clear its grid, save; then delete it.
    tap(300, 115);
    run(0.5);
    savePpm("test/out/ui/8a_edit.ppm");
    tap(246 + 60, 176 + 27);                          // Grid field
    tap(935, 304 + 59 * 3 + 30);                      // keyboard "Clear"
    tap(110, 268);                                    // Save
    run(0.5);
    std::string lr = app.command("logread", {{"n", "1"}});
    printf("after edit: %s\n", lr.c_str());
    CHECK(lr.find("PA3XYZ") != std::string::npos && lr.find("\"GRIDSQUARE\"") == std::string::npos);
    tap(300, 115);
    run(0.5);
    tap(320, 268);                                    // Delete contact
    run(0.5);
    savePpm("test/out/ui/8b_delete_confirm.ppm");
    tap(CONFIRM_X, CONFIRM_Y);
    run(0.5);
    CHECK(state().find("\"log\":{\"n\":4,\"all\":4") != std::string::npos);
    CHECK(app.command("logread", {{"file", "all"}}).find("PA3XYZ") == std::string::npos);
    tap(1024 - 250 + 120, 32);                        // Undo delete
    run(0.5);
    savePpm("test/out/ui/8c_undo_confirm.ppm");
    tap(CONFIRM_X, CONFIRM_Y);
    run(0.5);
    CHECK(state().find("\"log\":{\"n\":5,\"all\":5") != std::string::npos);
    CHECK(app.command("logread", {{"n", "1"}}).find("PA3XYZ") != std::string::npos);
    tap(120, 562);                                    // Clear current log
    run(0.5);
    savePpm("test/out/ui/9_confirm.ppm");
    CHECK(state().find("\"log\":{\"n\":5") != std::string::npos);        // nothing cleared before confirming
    tap(CONFIRM_X, CONFIRM_Y);                        // the dialog's "Clear" button
    run(0.5);
    CHECK(state().find("\"log\":{\"n\":0,\"all\":5") != std::string::npos);
    savePpm("test/out/ui/10_cleared.ppm");
    tap(70, 32);                                      // Back
    run(0.5);
    savePpm("test/out/ui/11_back.ppm");
    ui_open("prop");                                  // Propagation (ham clock), NOAA values from the stub below
    run(2);
    savePpm("test/out/ui/60_prop.ppm");
    ui_open("rpt");                                   // FM repeaters (sample list), then a tap on the second row
    run(1);
    savePpm("test/out/ui/61_rpt.ppm");
    tap(200, 246);
    run(1);
    savePpm("test/out/ui/62_rpt_used.ppm");
    tap(1024 - 4 * 112 + 50, 600 - 66 + 33);         // Edit (K9BBB still selected)
    run(1);
    savePpm("test/out/ui/63_rpt_edit.ppm");
    tap(70, 32);                                      // Back
    run(0.5);
    ui_open("main");
    run(1);

    // Radio screen (control head): open it and work the controls against the simulated radio.
    tap(628 + 312 + 37, 190 + 26 + 218 + 22);              // "Radio" button
    run(4);                                           // let the front-panel values be polled
    savePpm("test/out/ui/12_radio.ppm");
    tap(50, 201 + 26);                                     // LSB
    run(0.5);
    CHECK(radio.mode == 0);
    uint64_t f0 = radio.freq;
    tap(822, 103 + 26);                                    // + one step (1 kHz)
    run(0.5);
    CHECK(radio.freq == f0 + 1000);
    tap(70, 103 + 26);                                     // - one step
    tap(279, 153 + 26);                                    // 40 m
    run(0.5);
    CHECK(radio.freq == 7150000);
    tap(322, 249 + 26);                                    // NB on
    run(0.5);
    CHECK(radio.func[0x22] == 1);
    tap(70, 249 + 26);                                     // ATT on (12 dB on the simulated IC-7100)
    run(0.5);
    CHECK(radio.att == 0x12);
    tap(276 + 103, 431 + 26);                              // RF power slider to the middle
    run(0.5);
    CHECK(radio.level[0x0A] > 110 && radio.level[0x0A] < 145);
    run(4);
    savePpm("test/out/ui/13_radio_changed.ppm");
    {   // the Radio page with knobs and other meter styles; transmitting (the meters' backlight); all meters
        app.command("set", {{"uiCtl", "1"}, {"uiMeter", "2"}});
        run(1.5);
        savePpm("test/out/ui/56_radio_knobs_vintage.ppm");
        app.command("set", {{"uiCtl", "3"}, {"uiMeter", "5"}});
        radio.ptt = true;                             // the simulated radio says it transmits
        run(1.5);
        savePpm("test/out/ui/57_radio_lcd_tx.ppm");
        tap(640, 330);                                // a meter: all of them
        run(1.5);
        savePpm("test/out/ui/58_radio_all_meters.ppm");
        tap(60, 32);                                  // Back
        run(0.3);
        radio.ptt = false;
        app.command("set", {{"uiCtl", "0"}, {"uiMeter", "0"}});
        run(1);
    }
    tap(953, 112);                                    // Enter: keypad
    run(0.5);
    savePpm("test/out/ui/14_keypad.ppm");
    tap(293, 241); tap(293, 333); tap(511, 518); tap(405, 241);     // 1 4 . 2
    tap(680, 333);                                    // OK
    run(0.5);
    CHECK(radio.freq == 14200000);
    tap(70, 36);                                      // Back
    run(0.5);
    tap(380 + 53 * 5 + 26, 568);                                  // 20 m on the operating screen: back to USB-D on the FT8 frequency
    run(1.5);
    CHECK(radio.freq == 14074000 && radio.mode == 1 && radio.dataMode == 1);
    tap(10 + 78 * 2 + 39, 568);                       // CW mode button
    run(0.5);
    CHECK(state().find("\"mode\":\"CW\"") != std::string::npos);
    savePpm("test/out/ui/15_cw_mode.ppm");

    // Logger screen: hand-logged CW contact with a macro.
    tap(628 + 156 + 36, 190 + 26 + 218 + 22);              // "SSB/CW" button
    run(1);
    CHECK(!app.seq.txEnabled);
    CHECK(radio.mode == 3);                           // the page opens in CW
    tap(474, 32);                                     // CW
    run(1);
    CHECK(radio.mode == 3);
    savePpm("test/out/ui/16_logger.ppm");
    // keyboard rows (290 px high, bottom of the screen): type K1ABC
    auto key = [](int row, double units, double total) {
        static const int ys[5] = {339, 397, 455, 513, 571};
        tap((int)((units + 0.5) * W / total), ys[row]);
    };
    key(2, 7, 11); key(0, 0, 12); key(2, 0, 11); key(3, 4, 11); key(3, 2, 11);
    run(0.5);
    savePpm("test/out/ui/17_logger_call.ppm");
    tap(146 + 70, 190);                               // macro 1: CQ (after the macro set button)
    run(1);
    CHECK(radio.cw.find("CQ CQ DE AC9HP") == 0);
    tap(146 + 145 + 70, 190);                         // macro 2: his call
    run(1);
    CHECK(radio.cw.find("K1ABC") != std::string::npos);
    tap(10 + 65, 190);                                // the macro set button: General -> POTA
    run(1);
    CHECK(app.cfg.msetOn == 2);
    tap(146 + 70, 190);                               // macro 1 of POTA
    run(1);
    CHECK(radio.cw.find("CQ POTA CQ POTA DE AC9HP") != std::string::npos);
    savePpm("test/out/ui/17b_logger_pota.ppm");
    tap(10 + 65, 190);                                // POTA -> General
    run(1);
    CHECK(app.cfg.msetOn == 1);
    // A band change keeps the mode chosen here (the radio loads the new band's last mode: USB here).
    radio.mode = 1;
    app.command("qsy", {{"hz", "7030000"}});
    run(2);
    CHECK(radio.mode == 3);
    tap(376, 32);                                     // SSB: on 40 m, LSB
    run(1);
    CHECK(radio.mode == 0);
    radio.mode = 3;
    app.command("qsy", {{"hz", "14200000"}});
    run(2);
    CHECK(radio.mode == 1);                           // SSB on 20 m: USB
    tap(474, 32);                                     // back to CW for the contact below
    run(1);
    CHECK(radio.mode == 3);
    tap(952, 127);                                    // LOG
    run(1);
    savePpm("test/out/ui/18_logged.ppm");
    {
        FILE* fp = fopen(app.logPath().c_str(), "r");
        std::string all; char buf[512];
        while (fp && fgets(buf, sizeof buf, fp)) all += buf;
        if (fp) fclose(fp);
        size_t p = all.find("<CALL:5>K1ABC");
        CHECK(p != std::string::npos);
        if (p != std::string::npos) {
            std::string rec = all.substr(p, all.find("<EOR>", p) - p);
            CHECK(rec.find("<MODE:2>CW") != std::string::npos && rec.find("<RST_SENT:3>599") != std::string::npos);
        }
    }
    // Typed frequency and chosen mode are logged instead of the radio's, then the box follows the radio again.
    auto key2 = [](int row, double units, double total) {
        static const int ys[5] = {339, 397, 455, 513, 571};
        tap((int)((units + 0.5) * W / total), ys[row]);
    };
    tap(222, 32);                                     // frequency box
    key2(3, 9, 11);                                   // Clear
    key2(0, 6, 12); key2(3, 8, 11); key2(0, 9, 12); key2(0, 2, 12); key2(0, 9, 12);   // 7.030
    radio.freq = 14025000;                            // the radio moves meanwhile: the typed value must stay
    run(1.5);
    tap(368, 32);                                     // SSB
    run(0.5);
    tap(135, 127);                                    // callsign box
    key2(2, 7, 11); key2(0, 1, 12); key2(2, 1, 11); key2(2, 1, 11); key2(0, 1, 12);  // K2SS2
    savePpm("test/out/ui/19_logger_typed.ppm");
    tap(952, 127);                                    // LOG
    run(1.5);
    savePpm("test/out/ui/20_logger_after.ppm");
    {
        FILE* fp = fopen(app.logPath().c_str(), "r");
        std::string all; char buf[512];
        while (fp && fgets(buf, sizeof buf, fp)) all += buf;
        if (fp) fclose(fp);
        size_t p = all.find("<CALL:5>K2SS2");
        CHECK(p != std::string::npos);
        if (p != std::string::npos) {
            std::string rec = all.substr(p, all.find("<EOR>", p) - p);
            CHECK(rec.find("<FREQ:8>7.030000") != std::string::npos && rec.find("<MODE:3>SSB") != std::string::npos);
            CHECK(rec.find("<SUBMODE:3>LSB") != std::string::npos && rec.find("<RST_SENT:2>59") != std::string::npos);
        }
    }
    tap(60, 32);                                      // Back: the radio goes back to USB-D
    run(0.5);
    CHECK(radio.mode == 1 && radio.dataMode == 1);

    // CW trainer screen: Characters, Start (no speaker in the simulator: the tone is silent, the timing runs),
    // answer the first character wrong by tapping the other key, then Groups and Send.
    tap(628 + 234 + 36, 190 + 26 + 218 + 22);              // "Trainer" button
    run(0.5);
    savePpm("test/out/ui/30_trainer_chars.ppm");
    tap(10 + 75, 128 + 4 + 28);                       // Start
    run(1.5);
    tap(10 + 40, 128 + 124 + 40);                     // first key (K)
    run(0.5);
    savePpm("test/out/ui/31_trainer_answer.ppm");
    CHECK(app.cfg.ctN >= 2);
    tap(124 + 127 + 63, 32);                          // Groups
    run(0.3);
    tap(10 + 65, 128 + 4 + 28);                       // Play
    run(0.3);
    savePpm("test/out/ui/32_trainer_groups.ppm");
    tap(124 + 5 * 127 + 63, 32);                      // Send
    run(0.3);
    savePpm("test/out/ui/33_trainer_send.ppm");
    tap(124 + 2 * 127 + 63, 32);                      // Words
    run(0.3);
    tap(10 + 65, 128 + 4 + 28);                       // Start: the keyboard comes up
    run(0.3);
    savePpm("test/out/ui/34_trainer_words.ppm");
    tap(70, 32);                                      // Back
    run(0.5);

    // GPS and clock status: tap the clock in the header.
    {
        auto nmea = [](const char* body) {
            unsigned ck = 0; char b[128];
            for (const char* p = body; *p; p++) ck ^= (unsigned char)*p;
            snprintf(b, sizeof b, "$%s*%02X\r\n", body, ck);
            return std::string(b);
        };
        for (const char* m : {"GNGSA,A,3,05,07,13,15,,,,,,,,,1.9,1.0,1.6", "GPGSV,3,1,11,05,60,100,40,07,45,200,38,13,30,300,35,15,10,050,20",
                              "GLGSV,2,1,06,65,50,100,30,66,40,200,28,67,20,300,25,68,10,050,15",
                              "GPGGA,183005.00,3946.000,N,08609.000,W,1,09,0.9,250.0,M,-33.0,M,,"}) {
            std::string s = nmea(m);
            app.usbGpsRx((const uint8_t*)s.data(), s.size());
        }
    }
    tap(960, 22);
    run(1.5);
    savePpm("test/out/ui/37_gps.ppm");
    tap(70, 32);                                      // Back
    run(0.5);

    // Settings screen: tabs down the left, (600 - 64) / 9 px each
#define STAB(n) (64 + 30 + (n) * 536 / 9)
    tap(871, 31);                                     // gear
    run(0.5);
    savePpm("test/out/ui/21_settings.ppm");
    {   // POTA parks near here: a made-up list (the board reads its card, parks_srv.cpp)
        static std::string used;
        ui_parks_view_fn = [] {
            ParksView v;
            v.haveFile = v.havePos = true; v.total = 99023; v.posSrc = "GPS module"; v.seq = 1;
            const char* rows[][3] = {{"US-10561", "Indiana War Memorial Plaza National Historical Site", "US-IN"},
                                     {"US-2236", "Eagle Creek Park", "US-IN"}, {"US-12345", "Fort Harrison State Park", "US-IN"},
                                     {"US-4567", "White River Greenway Trail", "US-IN"}, {"US-0675", "Missouri National Recreational River National Wild and Scenic River", "US-NE,US-SD"}};
            for (int i = 0; i < 5; i++) {
                parks::Hit h; h.p.ref = rows[i][0]; h.p.name = rows[i][1]; h.p.loc = rows[i][2]; h.km = 0.5 + i * 6.3; h.brg = i * 70;
                v.near.push_back(h);
            }
            return v;
        };
        ui_parks_use_fn = [](const std::string& r) { used = r; app.command("set", {{"mySigInfo", r}, {"mySig", "POTA"}}); };
        ui_open("parks");
        run(1);
        savePpm("test/out/ui/21p_parks.ppm");
        tap(260, 132 + 110 + 50);                     // the third park (two columns: row 2, left)
        run(0.5);
        CHECK(used == "US-12345" && app.cfg.mySigInfo == "US-12345" && app.cfg.mySig == "POTA");
        savePpm("test/out/ui/21q_parks_used.ppm");
    }
    tap(170 + 16 + 270 + 200, 64 + 16 + 26);          // Callsign box: the callsign keyboard
    run(0.5);
    savePpm("test/out/ui/21b_settings_callkb.ppm");
    tap(70, 575);                                     // keyboard key: close it
    run(0.3);
    tap(85, STAB(2));                        // Radio tab
    run(0.5);
    savePpm("test/out/ui/22_settings_radio.ppm");
    tap(85, STAB(3));                        // CW tab
    run(0.3);
    tap(170 + 16 + 270 + 200, 64 + 16 + 4 * 62 + 26); // macro 1 text box (after speed, repeat x2, pitch): keyboard comes up
    run(0.5);
    savePpm("test/out/ui/23_settings_kb.ppm");
    tap(70, 575);                                     // close the keyboard
    run(0.3);
    tap(85, STAB(4));                                 // APRS tab
    run(0.5);
    savePpm("test/out/ui/24_settings_aprs.ppm");
    std::string cfgBefore = app.cfg.serialize(true);
    int mapNBefore = app.cfg.logMapN;
    app.command("set", {{"logMapN", std::to_string(mapNBefore + 7)}});   // changed behind the screen's back:
    tap(944, 32);                                     // Save writes the screen's values back (every box valid, MHz round trip)
    run(0.5);
    CHECK(app.cfg.logMapN == mapNBefore);
    CHECK(app.cfg.serialize(true) == cfgBefore);
    app.command("set", {{"mySigInfo", "K-1234"}});
    {
        App::StaStatus st; st.state = "retrying"; st.ssid = "HomeNet"; st.reason = "wrong password?";
        app.setStaStatus(st);
    }
    tap(85, STAB(6));                        // Wi-Fi tab
    run(0.5);
    savePpm("test/out/ui/26_settings_wifi.ppm");
    tap(85, STAB(7));                        // Clock tab
    run(0.3);
    savePpm("test/out/ui/25_settings_clock.ppm");
    tap(85, STAB(8));                        // Device tab
    run(0.5);
    tap(170 + 16 + 200 + 240, 64 + 16 + 26);          // brightness slider, middle
    run(0.5);
    CHECK(app.cfg.bright > 40 && app.cfg.bright < 65);
    savePpm("test/out/ui/27_settings_device.ppm");
    CHECK(state().find("\"all\":0,") == std::string::npos);
    tap(170 + 16 + 130, 64 + 16 + 356 + 26);          // Erase all logs: asks twice
    run(0.5);
    tap(633, 388);                                    // "Erase" (a taller dialog than the others)
    run(0.5);
    savePpm("test/out/ui/28_erase_confirm2.ppm");
    CHECK(state().find("\"all\":0,") == std::string::npos);
    tap(CONFIRM_X, CONFIRM_Y);
    run(0.5);
    CHECK(state().find("\"log\":{\"n\":0,\"all\":0,") != std::string::npos);
    tap(85, STAB(0));                                 // Station tab
    tap(60, 32);                                      // Back ...
    run(0.3);
    tap(871, 31);                                     // ... and in again: shows the new value
    run(0.5);
    savePpm("test/out/ui/24_settings_station.ppm");
    tap(60, 32);
    run(0.3);
    // APRS on the touch screen: mode button opens the APRS screen; heard stations appear on the map and in the list.
    tap(10 + 74 * 3 + 37, 568);                       // APRS mode button
    run(1);
    CHECK(state().find("\"mode\":\"APRS\"") != std::string::npos);
    {
        using namespace aprs;
        struct P { const char* call; double lat, lon; char sym; const char* cmt; };
        const P ps[] = {{"W9ICE-10", 39.95, -86.95, '#', "W2 digi"}, {"W9RCA-10", 40.19, -85.39, '#', "Muncie digi"},
                        {"KD9LOR-1", 39.61, -86.10, '>', "mobile"}, {"N9XYZ-9", 39.17, -86.53, '>', "Bloomington"},
                        {"KC9ABC", 40.42, -86.91, '-', "home"}, {"W9TE-11", 39.47, -87.41, '_', "WX Terre Haute"}};
        std::vector<std::vector<uint8_t>> frames;
        for (const P& q : ps) {
            Frame f; f.src = q.call; f.dst = "APRS"; f.path = {"WIDE1-1"};
            f.info = encodePosition(q.lat, q.lon, q.sym == '#' ? 'S' : '/', q.sym, q.cmt, false);
            frames.push_back(encodeFrame(f));
        }
        Frame m; m.src = "KD9LOR-1"; m.dst = "APRS"; m.path = {"WIDE1-1"}; m.info = encodeMessage("AC9HP", "Testing the new map", "4");
        frames.push_back(encodeFrame(m));
        for (auto& fr : frames) {
            AfskMod mod;
            mod.start({fr}, 48000, 300);
            while (!mod.done()) aprsPcm.push_back((int16_t)(9000 * mod.next()));
            for (int i = 0; i < 9600; i++) aprsPcm.push_back(0);
        }
    }
    run(8);
    CHECK(app.aprsView(true).st.size() >= 5);
    tap(269, 568);                                    // APRS again: opens the screen if it is not already shown
    run(1);
    savePpm("test/out/ui/30_aprs_map.ppm");
    tap(A_TAP_MAP_X, A_TAP_MAP_Y);                    // nothing selected yet: tap on empty map is fine
    tap(10 + 400 / 6 * 3, 88 + 26);                        // Stations tab
    run(1);
    savePpm("test/out/ui/31_aprs_stations.ppm");
    tap(10 + 400 / 6 * 5, 88 + 26);                        // Messages tab
    run(1);
    savePpm("test/out/ui/32_aprs_messages.ppm");
    CHECK(app.aprsView(true).msgs.size() >= 1);
    {                                                      // canned messages: Canned, the Mobile group, its 2nd message
        const int A_MAP_W = 660, A_MAP_Y = 112 + 26;          // (wide; as buildAprsScreen sets them)
        tap(A_MAP_W - 112 - 104 + 49, A_MAP_Y + 6 + 26);
        run(1);
        savePpm("test/out/ui/32b_aprs_canned.ppm");
        const int gw = (A_MAP_W - 20 - 18) / 4;
        tap(10 + gw + 6 + gw / 2, A_MAP_Y + 60 + 22);          // group 2 (Mobile)
        run(1);
        const int top = 60 + 100 + 6, mh = std::min(52, (600 - A_MAP_Y - top - 6) / 5 - 6);
        tap(150, A_MAP_Y + top + 1 * (mh + 6) + mh / 2);       // its second message (left column, second row)
        run(1);
        CHECK(taHas(lv_screen_active(), "Running about 15 min late"));
        CHECK(app.cfg.asetOn == 2);
        savePpm("test/out/ui/32c_aprs_canned_used.ppm");
        taClear(lv_screen_active(), "Running about 15 min late");
    }
    tap(10 + 400 / 6, 88 + 26);                            // Map tab
    tap(660 - 36, 112 + 26 + 86);                          // zoom out
    run(1);
    savePpm("test/out/ui/33_aprs_zoom.ppm");
    if (FILE* mf = fopen("docs/map/rigdeck-map.rdm", "rb")) {   // the detailed map, as mapfile.cpp hands it over
        fseek(mf, 0, SEEK_END);
        long n = ftell(mf);
        fseek(mf, 0, SEEK_SET);
        uint8_t* m = (uint8_t*)malloc((size_t)n);
        CHECK(m && fread(m, 1, (size_t)n, mf) == (size_t)n);
        fclose(mf);
        ui_set_map(m, (size_t)n);
        for (int i = 0; i < 2; i++) { tap(660 - 36, 112 + 26 + 32); run(0.3); }   // zoom in to 100 km
        run(1);
        savePpm("test/out/ui/34_aprs_detail.ppm");
        ui_set_map(nullptr, 0);                       // removed again: built-in outlines
        run(0.5);
    }
    {                                                 // "Get detailed map" on the screen: the board's own download
        static int fetches = 0;
        ui_map_fetch_fn = [] { fetches++; return true; };
        ui_map_status_fn = [] { return std::string(fetches ? "Map: downloading 42 %" : ""); };
        tap(921, 556);
        run(0.5);
        CHECK(fetches == 1);
        savePpm("test/out/ui/35_aprs_getmap.ppm");
        ui_map_fetch_fn = nullptr;
        ui_map_status_fn = nullptr;
    }
    tap(60, 32);                                      // Back
    run(0.5);
    // APRS on the second receiver: FT8 stays, "APRS >" on the main screen opens the APRS screen
    app.command("mode", {{"m", "FT8"}});
    app.command("set", {{"aprsSub", "2"}});
    run(1);
    savePpm("test/out/ui/36a_aprs_sub_main.ppm");
    tap(985, 458);
    run(1);
    CHECK(state().find("\"mode\":\"FT8\"") != std::string::npos);
    savePpm("test/out/ui/36b_aprs_sub.ppm");
    tap(60, 32);                                      // Back
    run(0.5);
    app.command("set", {{"aprsSub", "0"}});

    // Contacts map: logbook, Map. Dots from the log's grid squares on the map file, coloured by band.
    if (FILE* mf = fopen("docs/map/rigdeck-map.rdm", "rb")) {
        fseek(mf, 0, SEEK_END);
        long n = ftell(mf);
        fseek(mf, 0, SEEK_SET);
        uint8_t* m = (uint8_t*)malloc((size_t)n);
        CHECK(m && fread(m, 1, (size_t)n, mf) == (size_t)n);
        fclose(mf);
        ui_set_map(m, (size_t)n);
        run(0.5);
        struct { const char* call; const char* grid; const char* freq; } qs[] = {
            {"K1ABC", "FN42", "14.074"}, {"W6OAT", "CM87", "14.074"}, {"N4DEF", "EM73", "7.074"}, {"K7PRK", "DN17", "7.074"},
            {"VE3ABC", "FN03", "10.136"}, {"W5XYZ", "EM12", "21.074"}, {"KD9QRS", "EN52", "3.573"}, {"K0ABC", "DM79", "28.074"},
            {"G4AAA", "IO91", "14.074"}, {"VK2DEF", "QF56", "14.074"}, {"JA1ZZZ", "PM95", "21.074"}, {"PY2AA", "GG66", "28.074"},
            {"N0GRID", "", "14.074"}};
        for (const auto& q : qs) app.command("logqso", {{"call", q.call}, {"grid", q.grid}, {"freq", q.freq}, {"mode", "CW"}});
        std::vector<App::MapContact> mc;
        int scanned = 0;
        app.logMapContacts(200, mc, scanned);
        CHECK(mc.size() == 12 && mc[0].call == "PY2AA" && mc[0].band == "10m" && fabs(mc[0].lat + 23.5) < 0.01);
        app.logMapContacts(5, mc, scanned);
        CHECK(scanned == 5 && mc.size() == 4);                     // the newest 5: one of them has no grid
        tap(628 + 78 + 36, 190 + 26 + 218 + 22);           // Log
        run(0.5);
        tap(1024 - 380 + 60, 32);                     // Map
        run(1);
        savePpm("test/out/ui/38_logmap.ppm");
        tap(300 + 28, 32);                            // zoom out: 16000 km
        tap(300 + 28, 32);                            // the world
        run(1);
        savePpm("test/out/ui/39_logmap_world.ppm");
        tap(70, 32);                                  // Back to the logbook
        run(0.3);
        tap(70, 32);                                  // Back to the main screen
        run(0.5);
        ui_set_map(nullptr, 0);
        run(0.5);
    }

    {   // "Update available" notice: a newer Beta seen on the RigDeck site, Beta notice on (build default in a Beta)
        std::string keep = app.fwVersion;
        app.fwVersion = "1.1.6-beta";
        app.setReleases("1.1.5", "1.1.7-beta");
        run(0.6);
        savePpm("test/out/ui/36_update_notice.ppm");
        { App::UiState u; app.uiState(u); CHECK(u.updVer == "1.1.7-beta"); }
        tap(757, 161);                                // OK: not shown again for this release
        run(0.6);
        { App::UiState u; app.uiState(u); CHECK(app.cfg.updSeen == "1.1.7-beta" && u.updVer.empty()); }
        app.fwVersion = keep;
    }

    {   // Display style: header meter styles on the main screen, the Display style screen, the themes
        app.radio.smeter = 150;                       // S9+15
        for (int st = 1; st <= 6; st++) {
            app.command("set", {{"uiMeter", std::to_string(st)}});
            run(1.2);
            char n[64];
            snprintf(n, sizeof n, "test/out/ui/50_meter_%d.ppm", st);
            savePpm(n);
        }
        CHECK(app.cfg.uiMeter == 6);
        tap(530, 58 + 13);                            // the meter strip: the Display style screen
        run(1.5);
        savePpm("test/out/ui/51_style_meters.ppm");
        tap(300 + 80, 32);                            // Themes tab
        run(0.5);
        savePpm("test/out/ui/52_style_themes.ppm");
        tap(12 + 253 + 122, 64 + 10 + 71);            // Claude's Choice (second card): theme, meter and knobs at once
        run(0.5);
        CHECK(app.cfg.uiTheme == 9 && app.cfg.uiMeter == 2 && app.cfg.uiCtl == 1);
        savePpm("test/out/ui/52b_claudes_choice.ppm");
        ui_open("confirmno");                         // no restart now
        ui_open("style_themes");
        run(0.3);
        tap(300 + 400, 32);                           // Knobs tab
        run(0.5);
        savePpm("test/out/ui/53_style_knobs.ppm");
        tap(300 + 240, 32);                           // back to Meters, then "Use the original bars"
        run(0.3);
        tap(150, 64 + 6 + 6 * 78 + 22);
        run(0.3);
        CHECK(app.cfg.uiMeter == 0);
        tap(60, 32);                                  // Back
        run(0.5);
        for (int t = 1; t <= 9; t++) {                // each theme as it looks after the restart (9: Claude's Choice)
            app.command("set", {{"uiTheme", std::to_string(t)}, {"uiMeter", std::to_string(t == 9 ? 2 : t % 6 + 1)}});
            ui_create();
            run(4.5);                                 // past the start-up splash
            char n[64];
            snprintf(n, sizeof n, "test/out/ui/54_theme_%d.ppm", t);
            savePpm(n);
            if (t == 2) {                             // wide, a drawn meter style: the strip on each screen
                for (const char* sc : {"logger", "aprs"}) {
                    ui_open(sc);
                    run(1.5);
                    savePpm((std::string("test/out/ui/56v_") + sc + ".ppm").c_str());
                }
                ui_open("main");
            }
        }
        ui_open("radio");                             // Claude's Choice on the Radio page: Aluminium skirt knobs
        run(1.5);
        savePpm("test/out/ui/55_claudes_choice_radio.ppm");
        ui_open("main");
        app.command("set", {{"uiTheme", "0"}, {"uiMeter", "0"}, {"uiCtl", "0"}});
    }

    ui_open("orient");                                // Settings, Device, Orientation
    run(0.5);
    savePpm("test/out/ui/59_orientation.ppm");

    printf(fails ? "ui_sim: %d of %d FAILED\n" : "ui_sim: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
