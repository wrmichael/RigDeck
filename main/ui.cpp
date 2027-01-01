// On-device touch interface (LVGL 9) for the 1024 x 600 display.
// Everything here runs in the LVGL task: ui_create() is called with the display lock held, and
// all later work happens in LVGL timers and event callbacks. It talks to the application only
// through App::uiState/uiDecodes/uiSpectrum (read) and App::command (the same commands the web
// page sends), so the screen and the web page can be used side by side.
#include "stallwd.h"
#include "dsi_guard.h"
#include "ui.h"
#include "app.h"
#include "lvgl.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <map>
#include <algorithm>
#include <mutex>
#include "mapdata.h"
#include "clock.h"
#include "dxhours.h"
#include "qso.h"
#include "spacewx.h"
#include "cwtrain.h"
#include "speaker.h"
#include <random>
#include <ctime>
#include <strings.h>


namespace {

App* g_app = nullptr;

// The picture: 1024 x 600, or 600 x 1024 when the board stands upright (Settings, Device, Orientation). Set by
// layoutInit() from the display before any screen is built; TALL screens lay themselves out top to bottom.
int W = 1024, H = 600;
bool TALL = false;
int HEAD_H = 58, SLOT_H = 6, WF_Y, WF_H = 90, LINE_Y, LINE_H = 36;
int MAIN_Y, BOT_H = 64, MAIN_H, TABLE_W = 620, PANEL_X = 628, PANEL_Y, PANEL_H;   // MAIN_H: the band activity's height
int SUB_X = 262, SUB_END = 432;
const int BAR_H = 26;                                  // the bar meter strip under the header (ui_style.inc barStrip)
bool NEEDLES = false;                                  // a drawn meter style is chosen: the strip holds those meters
// The meter strip's height on a screen: bars (Original style) or the chosen meters. The wide SSB/CW screen has the
// least room (its keyboard), so its meters are lower there.
int stripH(bool logger = false) { return !NEEDLES ? BAR_H : TALL ? 84 : logger ? 52 : 70; }                        // band / mode / model text in the header, and where it ends
void layoutInit() {
    lv_display_t* d = lv_display_get_default();
    if (d) { W = lv_display_get_horizontal_resolution(d); H = lv_display_get_vertical_resolution(d); }
    TALL = H > W;
    NEEDLES = g_app && g_app->cfg.uiMeter > 0 && g_app->cfg.uiMeter < 7;   // MS_COUNT (ui_style.inc)
    // upright: header in two rows, a taller waterfall, the band activity, then the controls and two rows of bands
    HEAD_H = TALL ? 100 : 58;
    WF_H = TALL ? 120 : 90;
    BOT_H = TALL ? 150 : 64;
    WF_Y = HEAD_H + stripH() + SLOT_H;
    LINE_Y = WF_Y + WF_H;
    MAIN_Y = LINE_Y + LINE_H;
    TABLE_W = TALL ? W : 620;
    PANEL_X = TALL ? 10 : 628;
    PANEL_H = TALL ? 270 : H - MAIN_Y - BOT_H;
    MAIN_H = H - MAIN_Y - BOT_H - (TALL ? PANEL_H : 0);
    PANEL_Y = TALL ? MAIN_Y + MAIN_H : MAIN_Y;
    SUB_X = TALL ? 236 : 262;
    SUB_END = TALL ? 398 : 432;
}

// Every colour goes through C(); the Contrast setting (50-150 %) stretches each channel around a
// dark grey (the UI is mostly dark panels with light text), so higher contrast makes panels darker
// and text and dim labels much brighter; lower contrast greys everything towards the panels.
// Read once at start-up.
int gContrast = 100;
uint32_t themed(uint32_t rgb);                       // ui_style.inc: the colour theme (0 = original: unchanged)
void headMeterRefresh();                             // ui_style.inc: the header meter (uiMeter > 0)
void meterVals(const App::UiState& s);
bool themeMono();                                    // ui_style.inc: a one-colour theme (night red, amber, green)
int gTheme = 0;
inline lv_color_t C(uint32_t rgb) {
    if (gTheme) rgb = themed(rgb);
    if (gContrast != 100) {
        auto f = [](int v) { v = 60 + (v - 60) * gContrast / 100; return v < 0 ? 0 : v > 255 ? 255 : v; };
        rgb = (uint32_t)(f((rgb >> 16) & 255) << 16 | f((rgb >> 8) & 255) << 8 | f(rgb & 255));
    }
    return lv_color_hex(rgb);
}
const uint32_t BG = 0x0d1317, PAN = 0x151e25, PAN2 = 0x1c2831, LINE = 0x2a3944, TXC = 0xff5b5b, RXC = 0x3fcf8e,
               AMB = 0xf6b93b, TXT = 0xdce5ea, DIM = 0x8498a5, CQC = 0x7fd0ff, MEC = 0xff9d9d, NXC = 0x5fff5f;

struct BandDef { const char* name; uint32_t ft8, ft4, cw, ft2, jtty; };   // dial frequencies per mode (0 = none; as app.cpp modeBandHz)
const BandDef kBands[] = {{"160", 1840000, 0, 1835000, 1843000, 1838000}, {"80", 3573000, 3575000, 3565000, 3578000, 3575000},
                          {"60", 5357000, 0, 0, 5360000, 0}, {"40", 7074000, 7047500, 7065000, 7062000, 7090000},
                          {"30", 10136000, 10140000, 10125000, 10144000, 10140000}, {"20", 14074000, 14080000, 14065000, 14084000, 14090000},
                          {"17", 18100000, 18104000, 18095000, 18108000, 18100000}, {"15", 21074000, 21140000, 21065000, 21144000, 21090000},
                          {"12", 24915000, 24919000, 24910000, 24923000, 24920000}, {"10", 28074000, 28180000, 28065000, 28184000, 28090000},
                          {"6", 50313000, 50318000, 50095000, 50316000, 50160000}, {"2", 144174000, 144170000, 144065000, 144077000, 144160000}};
uint32_t bandFreq(int i, int mode) {
    const BandDef& b = kBands[i];
    return mode == DM_FT4 ? b.ft4 : mode == DM_FT2 ? b.ft2 : mode == DM_JTTY ? b.jtty : mode == DM_CW ? b.cw : b.ft8;
}
const int kNumBands = sizeof kBands / sizeof kBands[0];
const char* kBandMap[kNumBands + 2];                  // + a line break (upright: two rows)
const char* kModeMap[] = {"FT8", "FT4", "FT2", "CW", "APRS", "RPT", ""};   // RPT: FM repeaters (ui_rpt.inc)   // CW = FT-CW: FT8-style contacts in Morse
int modeIndex(int mode) { return mode == DM_FT8 ? 0 : mode == DM_FT4 ? 1 : mode == DM_FT2 ? 2 : mode == DM_CW ? 3 : mode == DM_APRS ? 4 : -1; }
const char* kOpMap[] = {"Manual", "Auto CQ", "Auto hunt", ""};   // hunt = answer CQs automatically

// widgets
lv_obj_t *bCq, *lCq;
lv_obj_t *gDxBadge, *gDxBadgeLbl;                     // DX hours badge in the header (hidden while DX hours is off)
std::string gDxDetail;                                 // what a tap on it shows
void onDxBadge(lv_event_t*);
lv_obj_t *lRig, *lFreq, *lSub, *barS, *lS, *barLvl, *lLvl, *lDot[4], *lClock, *lCall, *barSlot, *canvas, *marker, *lTx, *lStatus;
void gaugeUpdate(lv_obj_t* o);
void gaugeSetStyle(lv_obj_t* o, int style);
int rpStyle();
void meterRow(lv_obj_t* parent, int x, int y, int w, int h, lv_obj_t** out);
void meterRowUpdate(lv_obj_t** g);
void meterStrip(lv_obj_t* parent, int y, int h);
void barStripsUpdate();
lv_obj_t *lAprsGo, *table, *bTxEn, *lTxEn, *bTune, *lTune, *mxOp, *mxMode, *mxBand, *lQso, *lMeters, *bPar, *lPar, *lLogBtn, *lPsk;
lv_obj_t *cwStrip, *lCwDec, *lCwDecInfo;              // CW decoder strip under the band activity (FT-CW mode)
bool shownCwStrip = false;
std::string shownCwDec;
lv_obj_t *scrMain, *scrLog, *scrLogger, *logTable, *lLogCounts, *lLogInfo;        // second screen: logbook
void onOpenRadio(lv_event_t*);
void onOpenAprs(lv_event_t*);
void buildAprsScreen();
void aRefresh();
void buildRadioScreen();
void refreshRadioScreen(const App::UiState& s);
void onOpenLogger(lv_event_t*);
void onOpenSettings(lv_event_t*);
void buildLoggerScreen();
void refreshLogger(const App::UiState& s);
void buildTrainerScreen();                        // CW trainer (ui_trainer.inc)
void refreshTrainer();
void onOpenTrainer(lv_event_t*);
void onOpenStyle(lv_event_t*);                       // ui_style.inc: the Display style screen
void onOpenOrient(lv_event_t*);
void onPicRestart(lv_event_t*);                       // ui_style.inc: the picture slipped: start the feed again                      // ui_style.inc: Settings, Device, Orientation
void radioPanelBuild(lv_obj_t* scr, int y);         // ui_style.inc: Radio page levels and meters
void radioPanelRefresh(const App::UiState& s);
lv_obj_t* spkButton(lv_obj_t* parent, int x, int y, int w, int h);   // speaker switch (radio audio on the board's speaker)
void refreshSpk(const App::UiState& s);
void buildPropScreen();                           // Propagation / ham clock (ui_prop.inc)
void onOpenProp(lv_event_t*);
void buildRptScreen();                            // FM repeaters (ui_rpt.inc)
void onOpenRpt(lv_event_t*);
void refreshRpt(bool force);
void buildRptEditScreen();
void refreshProp(bool force);
void buildGpsScreen();                            // GPS and clock status (ui_gps.inc)
void buildLogMapScreen();                         // contacts map (ui_logmap.inc)
void onOpenLogMap(lv_event_t*);
void refreshGps(bool force);
void onOpenGps(lv_event_t*);
int shownLogN = -1, shownLogAll = -1;
uint16_t* wfBuf = nullptr;
uint16_t lut[256];
uint32_t specSeq = 0xFFFFFFFF;

// band activity model
struct Row { uint32_t id; int kind; int par; std::string c[5]; };   // kind: 0 normal, 1 CQ, 2 to me, 3 our TX, 4 new DXCC entity
std::vector<Row> rows;
uint32_t lastDecId = 0;
std::string lastTxText;
uint32_t lastTouchTick = 0;
int shownOp = -1, shownMode = -1, shownBand = -2;
std::string noteText;
uint32_t noteUntil = 0;

// Labels that end a long text in "...": RigDeck shortens the text itself and gives LVGL the finished copy (clip
// mode). LVGL's own dots mode writes the dots into the label's text in place whenever it measures the label, while
// the two drawing threads may be reading that text: the touch screen froze twice inside the text drawing
// (1.1.78: a macro label; 1.1.95, the mobile unit: the status note), each time on a dots label.
struct FitText { std::string full; int w = -1; };
std::map<lv_obj_t*, FitText> gFit;
std::string fitDots(lv_obj_t* l, const std::string& s, int w) {
    const lv_font_t* f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
    int32_t ls = lv_obj_get_style_text_letter_space(l, LV_PART_MAIN);
    auto width = [&](const std::string& t) { lv_point_t p; lv_text_get_size(&p, t.c_str(), f, ls, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE); return (int)p.x; };
    if (w <= 0 || width(s) <= w) return s;
    std::string t = s;
    while (!t.empty()) {
        size_t n = t.size() - 1;
        while (n > 0 && ((unsigned char)t[n] & 0xC0) == 0x80) n--;   // whole UTF-8 characters
        t.resize(n);
        if (width(t + "...") <= w) break;
    }
    return t + "...";
}
void dotsMode(lv_obj_t* l) {                           // instead of dotsMode(l)
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    gFit[l].full = lv_label_get_text(l);
    gFit[l].w = -1;
}
void setText(lv_obj_t* l, const std::string& s) {
    auto it = gFit.find(l);
    if (it != gFit.end()) {
        int w = lv_obj_get_width(l);
        if (it->second.full == s && it->second.w == w) return;
        it->second.full = s;
        it->second.w = w;
        std::string t = fitDots(l, s, w);
        if (strcmp(lv_label_get_text(l), t.c_str()) != 0) lv_label_set_text(l, t.c_str());
        return;
    }
    if (strcmp(lv_label_get_text(l), s.c_str()) != 0) lv_label_set_text(l, s.c_str());
}
void setTextColor(lv_obj_t* o, uint32_t rgb) {
    lv_color_t c = C(rgb);
    if (!lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), c)) lv_obj_set_style_text_color(o, c, LV_PART_MAIN);
}
void setBg(lv_obj_t* o, uint32_t rgb, lv_part_t part = LV_PART_MAIN) {
    lv_color_t c = C(rgb);
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, part), c)) lv_obj_set_style_bg_color(o, c, part);
}

void note(const std::string& s) {                  // short-lived message on the status line
    noteText = s;
    noteUntil = lv_tick_get() + 6000;
}

// Send a command; show the error text if the application refuses it.
bool cmd(const char* c, std::map<std::string, std::string> args = {}) {
    if (!g_app) return false;
    std::string r = g_app->command(c, args);
    if (r.find("\"ok\":true") != std::string::npos) return true;
    size_t p = r.find("\"err\":\"");
    if (p != std::string::npos) {
        size_t e = r.find('"', p + 7);
        note(r.substr(p + 7, e == std::string::npos ? std::string::npos : e - p - 7));
    }
    return false;
}
std::string num(long long v) { char b[24]; snprintf(b, sizeof b, "%lld", v); return b; }

// ---- construction helpers -----------------------------------------------------------------------
lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, uint32_t bg) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, C(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
lv_obj_t* label(lv_obj_t* parent, int x, int y, const lv_font_t* font, uint32_t color, const char* text = "") {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, C(color), 0);
    lv_label_set_text(l, text);
    return l;
}
lv_obj_t* button(lv_obj_t* parent, int x, int y, int w, int h, const char* text, lv_event_cb_t cb, lv_obj_t** lbl = nullptr,
                 uint32_t bg = PAN2) {
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, C(bg), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, C(LINE), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(l, C(TXT), 0);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    if (lbl) *lbl = l;
    return b;
}
lv_obj_t* matrix(lv_obj_t* parent, int x, int y, int w, int h, const char* const map[], lv_event_cb_t cb) {
    lv_obj_t* m = lv_buttonmatrix_create(parent);
    lv_obj_set_pos(m, x, y);
    lv_obj_set_size(m, w, h);
    lv_buttonmatrix_set_map(m, map);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m, 0, 0);
    lv_obj_set_style_pad_all(m, 0, 0);
    lv_obj_set_style_pad_gap(m, 6, 0);
    lv_obj_set_style_text_font(m, &lv_font_montserrat_20, 0);
    lv_obj_set_style_bg_color(m, C(PAN2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(m, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_radius(m, 8, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(m, 0, LV_PART_ITEMS);
    lv_obj_set_style_border_width(m, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_color(m, C(LINE), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(m, C(AMB), (lv_style_selector_t)LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(m, C(0x1a1300), (lv_style_selector_t)LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_event_cb(m, cb, LV_EVENT_VALUE_CHANGED, nullptr);
    return m;
}
void matrixCheck(lv_obj_t* m, int count, int which) {     // show exactly one (or no) button as selected
    for (int i = 0; i < count; i++) {
        if (i == which) lv_buttonmatrix_set_button_ctrl(m, i, LV_BUTTONMATRIX_CTRL_CHECKED);
        else lv_buttonmatrix_clear_button_ctrl(m, i, LV_BUTTONMATRIX_CTRL_CHECKED);
    }
}
lv_obj_t* meter(lv_obj_t* parent, int x, int y, int w) {
    lv_obj_t* b = lv_bar_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, 10);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_bg_color(b, C(0x0b1014), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, C(RXC), LV_PART_INDICATOR);
    lv_obj_set_style_radius(b, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 3, LV_PART_INDICATOR);
    return b;
}

// ---- events -------------------------------------------------------------------------------------
void touched() { lastTouchTick = lv_tick_get(); }

void onTxEn(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    cmd("txen", {{"v", s.txEn ? "0" : "1"}});
}
void onHalt(lv_event_t*) { cmd("halt"); }
void onTune(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    cmd("tune", {{"v", s.tune ? "0" : "1"}});
}
bool gWaitNext = false;
void onCq(lv_event_t*) { cmd(gWaitNext ? "nextqso" : "cq"); }   // POTA mode: the CQ button becomes Next QSO
void onClear(lv_event_t*) { cmd("clear"); }
void onCwDecClear(lv_event_t*) { cmd("cwdecclr"); }
void onLogDx(lv_event_t*) { cmd("logdx"); }
void onParity(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    cmd("parity", {{"v", s.txPar ? "0" : "1"}});
}
void onOp(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < 3) cmd("op", {{"v", num(id)}});
    shownOp = -1;
}
void onMode(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < 5 && cmd("mode", {{"m", kModeMap[id]}})) { rows.clear(); lv_table_set_row_count(table, 0); }
    if (id == 4) onOpenAprs(nullptr);
    if (id == 5) onOpenRpt(nullptr);
    shownMode = -1;
    shownBand = -2;
}
void onBand(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < (uint32_t)kNumBands) {
        uint32_t hz = bandFreq((int)id, g_app->mode());
        if (hz) cmd("band", {{"hz", num(hz)}});
        else note("No frequency for this mode on that band");
    }
    shownBand = -2;
}
void onWaterfall(lv_event_t*) {
    lv_indev_t* in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int hz = (int)((long)p.x * 3000 / W / 10) * 10;
    if (hz >= 200 && hz <= 2900) cmd("txfreq", {{"hz", num(hz)}});
}
void onTable(lv_event_t* e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_SCROLL) { touched(); return; }
    if (code == LV_EVENT_LONG_PRESSED) {                                 // hold the list: clear it
        rows.clear();
        lv_table_set_row_count(table, 0);
        note("Band activity cleared");
        return;
    }
    if (code != LV_EVENT_VALUE_CHANGED) return;
    uint32_t r, c;
    lv_table_get_selected_cell(table, &r, &c);
    if (r >= rows.size() || rows[r].id == 0) return;
    if (cmd("call", {{"id", num(rows[r].id)}})) note("Calling the sender of: " + rows[r].c[4]);
}
// Row colours: text by message type, background alternating by time slot.
void onTableDraw(lv_event_t* e) {
    lv_draw_task_t* t = lv_event_get_draw_task(e);
    lv_draw_dsc_base_t* base = (lv_draw_dsc_base_t*)lv_draw_task_get_draw_dsc(t);
    if (!base || base->part != LV_PART_ITEMS || base->id1 >= rows.size()) return;
    const Row& r = rows[base->id1];
    lv_draw_label_dsc_t* ld = lv_draw_task_get_label_dsc(t);
    if (ld) {
        ld->color = C(r.kind == 1 ? CQC : (r.kind == 2 ? MEC : (r.kind == 3 ? AMB : (r.kind == 4 ? NXC : TXT))));
        ld->align = base->id2 == 4 ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT;
    }
    lv_draw_fill_dsc_t* fd = lv_draw_task_get_fill_dsc(t);
    if (fd) {
        fd->color = C(r.par ? 0x0b1014 : 0x131c23);
        fd->opa = LV_OPA_COVER;
    }
}

// ---- logbook screen ---------------------------------------------------------------------------
std::vector<App::UiLogEntry> gLogRows;             // what the logbook table shows, newest first
void fillLogTable() {
    std::vector<App::UiLogEntry>& e = gLogRows;
    e.clear();
    g_app->uiLogTail(60, e);
    lv_table_set_row_count(logTable, (uint32_t)e.size() + 1);
    static const char* head[7] = {"UTC", "Call", "Grid", "Band", "Mode", "Sent", "Rcvd"};
    for (int c = 0; c < 7; c++) lv_table_set_cell_value(logTable, 0, c, head[c]);
    for (size_t r = 0; r < e.size(); r++) {
        const std::string* f[7] = {&e[r].when, &e[r].call, &e[r].grid, &e[r].band, &e[r].mode, &e[r].sent, &e[r].rcvd};
        for (int c = 0; c < 7; c++) lv_table_set_cell_value(logTable, (uint32_t)r + 1, c, f[c]->c_str());
    }
    lv_obj_scroll_to_y(logTable, 0, LV_ANIM_OFF);
}
void onLogDraw(lv_event_t* e) {
    lv_draw_task_t* t = lv_event_get_draw_task(e);
    lv_draw_dsc_base_t* base = (lv_draw_dsc_base_t*)lv_draw_task_get_draw_dsc(t);
    if (!base || base->part != LV_PART_ITEMS) return;
    lv_draw_label_dsc_t* ld = lv_draw_task_get_label_dsc(t);
    if (ld) ld->color = C(base->id1 == 0 ? DIM : (base->id2 == 1 ? AMB : TXT));
    lv_draw_fill_dsc_t* fd = lv_draw_task_get_fill_dsc(t);
    if (fd) { fd->color = C(base->id1 == 0 ? PAN : (base->id1 % 2 ? 0x0b1014 : 0x131c23)); fd->opa = LV_OPA_COVER; }
}
void onOpenLog(lv_event_t*) {
    cmd("ping");                                    // counts as operator activity for the TX watchdog
    fillLogTable();
    shownLogN = -1;
    lv_screen_load(scrLog);
}
void onCloseLog(lv_event_t*) { lv_screen_load(scrMain); }

// Confirmation dialog: runs `command` (with its arguments and confirm=yes) when the operator presses the action button.
struct Confirm { lv_obj_t* box; const char* command; std::map<std::string, std::string> args; };
Confirm g_confirm = {nullptr, nullptr, {}};
lv_obj_t* scrLogEdit = nullptr;
void confirm(const char* title, const std::string& text, const char* action, const char* command,
             const std::map<std::string, std::string>& args = {});
void onShareLog(lv_event_t*);
void onFwMenu(lv_event_t*);
void onConfirmNo(lv_event_t*) {
    if (g_confirm.box) lv_msgbox_close(g_confirm.box);
    g_confirm.box = nullptr;
}
void onConfirmYes(lv_event_t*) {
    const char* c = g_confirm.command;
    std::map<std::string, std::string> args = g_confirm.args;
    args["confirm"] = "yes";
    onConfirmNo(nullptr);
    if (c && !strcmp(c, "sdfmt1")) {
        confirm("Format microSD card - last chance", "Really erase the card?\nIt takes up to a minute; wait for it.", "Format", "sdformat");
        return;
    }
    if (c && !strcmp(c, "nuke1")) {                    // erasing every log asks twice
        confirm("Erase contact logs - last chance", "Really erase every contact of every station?\nThere is no undo.", "Erase all", "eraselogs");
        return;
    }
    if (c && cmd(c, args)) {
        fillLogTable();
        shownLogN = -1;
        if (lv_screen_active() == scrLogEdit) lv_screen_load(scrLog);   // the contact that was open is gone
    }
}
void confirm(const char* title, const std::string& text, const char* action, const char* command,
             const std::map<std::string, std::string>& args) {
    if (g_confirm.box) return;
    lv_obj_t* m = lv_msgbox_create(nullptr);
    g_confirm = {m, command, args};
    lv_obj_set_width(m, 560);
    lv_obj_set_style_text_font(m, &lv_font_montserrat_20, 0);
    lv_msgbox_add_title(m, title);
    lv_msgbox_add_text(m, text.c_str());
    lv_obj_t* no = lv_msgbox_add_footer_button(m, "Cancel");
    lv_obj_t* yes = lv_msgbox_add_footer_button(m, action);
    lv_obj_set_style_bg_color(yes, C(0x9a2a2a), 0);
    lv_obj_set_style_min_height(lv_msgbox_get_footer(m), 84, 0);
    lv_obj_set_size(no, 170, 56);                   // finger-sized
    lv_obj_set_size(yes, 170, 56);
    lv_obj_add_event_cb(no, onConfirmNo, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(yes, onConfirmYes, LV_EVENT_CLICKED, nullptr);
}
void onClearLog(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    if (s.logN == 0) { note("The current log is already empty"); return; }
    confirm("Clear current log", "Remove " + num(s.logN) + " contact(s) from the current log?\nThey stay in the archive.", "Clear", "clearlog");
}
lv_obj_t *bLogSync, *lLogSync;
int shownUnsent = -1;
// Send unsent: to the logger (Settings, "Send log to"), or by email as an ADIF file (Wayne, 2026-12-30: back from a
// trip whose contacts never reached the logger).
void mailWatch();
void onLogSyncSend(lv_event_t*) { onConfirmNo(nullptr); cmd("logsync"); }
void onLogSyncMail(lv_event_t*) {
    onConfirmNo(nullptr);
    if (!ui_mail_fn) { note("Email them from the web page"); return; }
    ui_mail_fn("unsent");
    mailWatch();
}
void onLogSync(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    if (!s.unsent) { note("Every contact in the current log has been sent to the logger"); return; }
    if (g_confirm.box) return;
    lv_obj_t* m = lv_msgbox_create(nullptr);
    g_confirm = {m, nullptr, {}};
    lv_obj_set_width(m, 600);
    lv_obj_set_style_text_font(m, &lv_font_montserrat_20, 0);
    lv_msgbox_add_title(m, ("Send unsent (" + num(s.unsent) + ")").c_str());
    lv_msgbox_add_text(m, (num(s.unsent) + " contact(s) in the current log have not been sent to the logger.\n"
                           "Send them to it now (Settings, Send log to), or email them as an ADIF file (Settings, Log: email)?").c_str());
    lv_obj_t* no = lv_msgbox_add_footer_button(m, "Cancel");
    lv_obj_t* mail = lv_msgbox_add_footer_button(m, LV_SYMBOL_ENVELOPE " Email");
    lv_obj_t* send = lv_msgbox_add_footer_button(m, LV_SYMBOL_UPLOAD " Send");
    lv_obj_set_style_bg_color(send, C(0x1f5a3a), 0);
    lv_obj_set_style_min_height(lv_msgbox_get_footer(m), 84, 0);
    lv_obj_set_size(no, 150, 56);
    lv_obj_set_size(mail, 170, 56);
    lv_obj_set_size(send, 170, 56);
    lv_obj_add_event_cb(no, onConfirmNo, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(mail, onLogSyncMail, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(send, onLogSyncSend, LV_EVENT_CLICKED, nullptr);
}
void onUndoDelete(lv_event_t*) {
    App::UiLogEntry e;
    int n = 0;
    g_app->uiTrashNewest(e, n);
    if (e.idx < 0) { note("Nothing was deleted in the last 7 days"); return; }
    confirm("Restore deleted contact", "Put back " + e.call + (e.when.empty() ? "" : " (" + e.when + " UTC, " + e.band + ")") +
            "?\n" + num(n) + " deleted contact(s) are kept for 7 days; the web page lists them all.", "Restore", "logrestore",
            {{"i", num(e.idx)}, {"call", e.call}});
}
void onEraseAll(lv_event_t*) {
    App::UiState s;
    g_app->uiState(s);
    confirm("Erase everything", "Erase the archive (" + num(s.logAll) + " contacts) AND the current log?\n"
            "Download them from the web page first. This cannot be undone.", "Erase all", "eraselogs");
}

extern const lv_buttonmatrix_ctrl_t kLogKeyCtrl[];   // logger keyboard layout (defined with the logger)
// ---- edit one contact (tap it in the logbook) ----------------------------------------------------
lv_obj_t *eField[10], *eKb, *eTitle, *eMsg;
int eFocus = 0;
App::UiLogEntry eRec;                                 // the contact as it was when opened
// Call, date, time, MHz, mode, sent, rcvd, grid, name, comment
const char* const kEditAdif[10] = {"CALL", "QSO_DATE", "TIME_ON", "FREQ", "", "RST_SENT", "RST_RCVD", "GRIDSQUARE", "NAME", "COMMENT"};
const char* kEditKeys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
                           "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
                           "A", "S", "D", "F", "G", "H", "J", "K", "L", "+", "-", "\n",
                           "Z", "X", "C", "V", "B", "N", "M", ",", ".", "Clear", "\n",
                           "Next", " ", LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, "SAVE", ""};
std::string eOrig(int i) {
    const App::UiLogEntry& r = eRec;
    const std::string* v[10] = {&r.call, &r.date, &r.time, &r.freq, &r.mode, &r.sent, &r.rcvd, &r.grid, &r.name, &r.comment};
    return *v[i];
}
void editFocus(int i) {
    eFocus = i;
    lv_keyboard_set_textarea(eKb, eField[i]);
    for (int k = 0; k < 10; k++) lv_obj_set_style_border_color(eField[k], C(k == i ? AMB : LINE), 0);
}
void editSave() {
    std::map<std::string, std::string> a = {{"file", "cur"}, {"i", num(eRec.idx)}, {"call", eRec.call}};
    for (int i = 0; i < 10; i++) {
        std::string v = lv_textarea_get_text(eField[i]);
        if (v == eOrig(i)) continue;
        if (i == 4) {                                 // mode as shown (USB, FT8, FT4, CW...) -> MODE + SUBMODE
            std::string m, sm;
            adifModeFromText(v, m, sm);
            a["f.MODE"] = m;
            a["f.SUBMODE"] = sm;
        } else a[std::string("f.") + kEditAdif[i]] = v;
    }
    if (a.size() == 3) { lv_screen_load(scrLog); return; }   // nothing changed
    if (!cmd("logedit", a)) { setText(eMsg, "Not saved - see the message at the top"); return; }
    fillLogTable();
    shownLogN = -1;
    lv_screen_load(scrLog);
}
void onEditField(lv_event_t* e) { editFocus((int)(intptr_t)lv_event_get_user_data(e)); }
void onEditKey(lv_event_t* e) {
    lv_obj_t* kb = (lv_obj_t*)lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char* t = lv_buttonmatrix_get_button_text(kb, id);
    if (!t) return;
    if (!strcmp(t, "Next")) editFocus((eFocus + 1) % 10);
    else if (!strcmp(t, "SAVE")) editSave();
    else if (!strcmp(t, "Clear")) lv_textarea_set_text(eField[eFocus], "");
    else lv_keyboard_def_event_cb(e);
}
void onEditSave(lv_event_t*) { editSave(); }
void onEditBack(lv_event_t*) { lv_screen_load(scrLog); }
void onEditDelete(lv_event_t*) {
    confirm("Delete contact", "Delete the contact with " + eRec.call + (eRec.when.empty() ? "" : " (" + eRec.when + ")") +
            "\nfrom the current log and the archive? This cannot be undone.", "Delete", "logdel",
            {{"file", "cur"}, {"i", num(eRec.idx)}, {"call", eRec.call}});
}
void openLogEdit(const App::UiLogEntry& r) {
    cmd("ping");
    eRec = r;
    for (int i = 0; i < 10; i++) lv_textarea_set_text(eField[i], eOrig(i).c_str());
    setText(eTitle, "Edit contact: " + r.call);
    setText(eMsg, "");
    editFocus(0);
    lv_screen_load(scrLogEdit);
}
void onLogTable(lv_event_t* e) {
    uint32_t row = LV_TABLE_CELL_NONE, col = LV_TABLE_CELL_NONE;
    lv_table_get_selected_cell((lv_obj_t*)lv_event_get_target(e), &row, &col);
    if (row == LV_TABLE_CELL_NONE || row == 0 || row > gLogRows.size()) return;
    openLogEdit(gLogRows[row - 1]);
}

void buildLogEditScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28;
    scrLogEdit = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrLogEdit, C(BG), 0);
    lv_obj_set_style_bg_opa(scrLogEdit, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrLogEdit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = box(scrLogEdit, 0, 0, W, 64, PAN);
    button(head, 10, 8, 130, 48, LV_SYMBOL_LEFT "  Back", onEditBack);
    eTitle = label(head, 160, 16, f28, TXT, "Edit contact");
    // Upright (TALL): the ten fields in four rows (tall[] below), the buttons and the note under them.
    static const struct { const char* hint; int x, y, w, max; const char* chars; } fd[10] = {
        {"Callsign", 10, 92, 230, 11, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/"},
        {"Date YYYYMMDD", 248, 92, 190, 8, "0123456789"},
        {"UTC HHMM", 446, 92, 140, 6, "0123456789"},
        {"MHz", 594, 92, 170, 11, "0123456789."},
        {"Mode", 772, 92, 242, 8, nullptr},
        {"Sent", 10, 176, 110, 6, nullptr}, {"Rcvd", 128, 176, 110, 6, nullptr},
        {"Grid", 246, 176, 130, 8, nullptr},
        {"Name", 384, 176, 230, 30, nullptr}, {"Comment", 622, 176, 392, 80, nullptr}};
    static const struct { int x, y, w; } tall[10] = {
        {10, 92, 230}, {248, 92, 190}, {446, 92, 144}, {10, 176, 170}, {188, 176, 180},
        {376, 176, 100}, {484, 176, 106}, {10, 260, 130}, {148, 260, 442}, {10, 344, 580}};
    static const char* cap[10] = {"Call", "Date (UTC)", "Time", "Frequency", "Mode", "Sent", "Rcvd", "Grid", "Name", "Comment"};
    for (int i = 0; i < 10; i++) {
        const int x = TALL ? tall[i].x : fd[i].x, y = TALL ? tall[i].y : fd[i].y, w = TALL ? tall[i].w : fd[i].w;
        label(scrLogEdit, x + 2, y - 22, f16, DIM, cap[i]);
        lv_obj_t* ta = lv_textarea_create(scrLogEdit);
        lv_obj_set_pos(ta, x, y);
        lv_obj_set_size(ta, w, 54);
        lv_textarea_set_one_line(ta, true);
        lv_textarea_set_max_length(ta, (uint32_t)fd[i].max);
        if (fd[i].chars) lv_textarea_set_accepted_chars(ta, fd[i].chars);
        lv_textarea_set_placeholder_text(ta, fd[i].hint);
        lv_obj_set_style_text_font(ta, f20, 0);
        lv_obj_set_style_pad_ver(ta, 12, 0);
        lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
        lv_obj_set_style_text_color(ta, C(TXT), 0);
        lv_obj_set_style_border_color(ta, C(LINE), 0);
        lv_obj_set_style_border_width(ta, 2, 0);
        lv_obj_set_style_radius(ta, 8, 0);
        lv_obj_add_event_cb(ta, onEditField, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        eField[i] = ta;
    }
    lv_obj_t* lSave;
    const int by = TALL ? 412 : 240, mx = TALL ? 14 : 436, my = TALL ? by + 66 : 248;
    button(scrLogEdit, 10, by, TALL ? 284 : 200, 56, "Save", onEditSave, &lSave, 0x1f6b45);
    button(scrLogEdit, TALL ? 306 : 220, by, TALL ? 284 : 200, 56, "Delete contact", onEditDelete, nullptr, 0x7a2020);
    eMsg = label(scrLogEdit, mx, my, f16, DIM, "");
    lv_obj_set_width(eMsg, W - mx - 10);
    label(scrLogEdit, mx, my + 24, f16, DIM, "Changes apply to the current log and the archive.");
    eKb = lv_keyboard_create(scrLogEdit);
    lv_keyboard_set_map(eKb, LV_KEYBOARD_MODE_USER_1, kEditKeys, kLogKeyCtrl);
    lv_keyboard_set_mode(eKb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(eKb, W, 296);
    lv_obj_align(eKb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(eKb, f20, 0);
    lv_obj_set_style_bg_color(eKb, C(PAN), 0);
    lv_obj_set_style_bg_color(eKb, C(PAN2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(eKb, C(TXT), LV_PART_ITEMS);
    lv_obj_remove_event_cb(eKb, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(eKb, onEditKey, LV_EVENT_VALUE_CHANGED, nullptr);
}

void buildLogScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28;
    scrLog = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrLog, C(BG), 0);
    lv_obj_set_style_bg_opa(scrLog, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrLog, LV_OBJ_FLAG_SCROLLABLE);
    // Upright (TALL): Share, Map and Undo delete on a second header row; the table in a smaller font with narrower
    // columns; the bottom buttons in two rows.
    const int headH = TALL ? 124 : 64, botH = TALL ? 140 : 76, r2 = TALL ? 68 : 8;
    lv_obj_t* head = box(scrLog, 0, 0, W, headH, PAN);
    button(head, 10, 8, 130, 48, LV_SYMBOL_LEFT "  Back", onCloseLog);
    label(head, 160, 16, f28, TXT, "Logbook");
    lLogCounts = label(head, TALL ? 310 : 320, 22, f20, AMB);
    if (TALL) { lv_obj_set_width(lLogCounts, W - 320); dotsMode(lLogCounts); }
    button(head, TALL ? 330 : W - 250, r2, TALL ? 260 : 240, 48, LV_SYMBOL_REFRESH "  Undo delete", onUndoDelete);
    button(head, TALL ? 170 : W - 380, r2, TALL ? 152 : 120, 48, LV_SYMBOL_GPS "  Map", onOpenLogMap);
    button(head, TALL ? 10 : W - 500, r2, TALL ? 152 : 112, 48, LV_SYMBOL_UPLOAD " Share", onShareLog);

    const int TH = H - headH - botH;
    logTable = lv_table_create(scrLog);
    lv_obj_set_pos(logTable, 0, headH);
    lv_obj_set_size(logTable, W, TH);
    lv_table_set_column_count(logTable, 7);
    static const int colW[7] = {170, 200, 120, 110, 120, 140, 152}, colT[7] = {120, 140, 76, 64, 80, 60, 60};
    for (int c = 0; c < 7; c++) lv_table_set_column_width(logTable, c, TALL ? colT[c] : colW[c]);
    lv_obj_set_style_bg_color(logTable, C(0x0b1014), 0);
    lv_obj_set_style_border_width(logTable, 0, 0);
    lv_obj_set_style_radius(logTable, 0, 0);
    lv_obj_set_style_pad_all(logTable, 0, 0);
    lv_obj_set_style_text_font(logTable, TALL ? f16 : f20, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(logTable, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(logTable, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(logTable, TALL ? 8 : 5, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(logTable, TALL ? 6 : 10, LV_PART_ITEMS);
    lv_obj_add_event_cb(logTable, onLogDraw, LV_EVENT_DRAW_TASK_ADDED, nullptr);
    lv_obj_add_event_cb(logTable, onLogTable, LV_EVENT_VALUE_CHANGED, nullptr);   // tap a contact to edit it
    lv_obj_add_flag(logTable, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);

    lv_obj_t* bot = box(scrLog, 0, H - botH, W, botH, PAN);
    button(bot, 10, 10, TALL ? 284 : 200, 56, "Clear current log", onClearLog);
    button(bot, TALL ? 306 : 218, 10, TALL ? 284 : 200, 56, "Erase archive + log", onEraseAll, nullptr, 0x7a2020);
    bLogSync = button(bot, TALL ? 10 : 426, TALL ? 74 : 10, TALL ? 284 : 220, 56, "Send unsent", onLogSync, &lLogSync, 0x1f5a3a);
    lLogInfo = label(bot, TALL ? 306 : 656, TALL ? 70 : 6, f16, DIM);
    lv_obj_set_width(lLogInfo, TALL ? W - 316 : W - 656 - 10);
}

// ---- radio screen: a control head for the transceiver --------------------------------------------
lv_obj_t *scrRadio, *rFreq, *rInfo, *rBarS, *rMeter, *mxStep, *mxRBand, *mxRMode, *mxFil, *bData, *lData, *kbBox, *kbText;
struct FuncBtn { const char* name; uint8_t sub; int states; lv_obj_t* btn; lv_obj_t* lbl; int shown; };
FuncBtn rFunc[] = {{"PRE", 0x02, 3, nullptr, nullptr, -2}, {"NB", 0x22, 2, nullptr, nullptr, -2}, {"NR", 0x40, 2, nullptr, nullptr, -2},
                   {"NOTCH", 0x41, 2, nullptr, nullptr, -2}, {"AGC", 0x12, 3, nullptr, nullptr, -2}, {"COMP", 0x44, 2, nullptr, nullptr, -2},
                   {"VOX", 0x46, 2, nullptr, nullptr, -2}};
lv_obj_t *bAtt, *lAtt;
int shownAtt = -2;
struct LevelCtl { const char* name; uint8_t sub; lv_obj_t* slider; lv_obj_t* lbl; int shown; };
LevelCtl rLevel[] = {{"AF gain", 0x01, nullptr, nullptr, -2}, {"RF gain", 0x02, nullptr, nullptr, -2}, {"Squelch", 0x03, nullptr, nullptr, -2},
                     {"RF power", 0x0A, nullptr, nullptr, -2}, {"Mic gain", 0x0B, nullptr, nullptr, -2}, {"NR level", 0x06, nullptr, nullptr, -2}};
const long kSteps[] = {10, 100, 1000, 10000, 100000, 1000000};
const char* kStepMap[] = {"10 Hz", "100 Hz", "1 kHz", "10 kHz", "100 kHz", "1 MHz", ""};
int stepIdx = 2;
struct RBand { const char* name; uint32_t lo, hi, home; };
const RBand kRBands[] = {{"160", 1800000, 2000000, 1900000}, {"80", 3500000, 4000000, 3750000}, {"60", 5250000, 5450000, 5357000},
                         {"40", 7000000, 7300000, 7150000}, {"30", 10100000, 10150000, 10120000}, {"20", 14000000, 14350000, 14200000},
                         {"17", 18068000, 18168000, 18130000}, {"15", 21000000, 21450000, 21250000}, {"12", 24890000, 24990000, 24950000},
                         {"10", 28000000, 29700000, 28400000}, {"6", 50000000, 54000000, 50125000}, {"2", 144000000, 148000000, 144200000},
                         {"70cm", 420000000, 450000000, 432100000}};
const int kNumRBands = sizeof kRBands / sizeof kRBands[0];
const char* kRBandMap[kNumRBands + 2];                 // + a line break (upright: two rows)
struct RMode { const char* name; uint8_t code; };
const RMode kRModes[] = {{"LSB", 0x00}, {"USB", 0x01}, {"CW", 0x03}, {"AM", 0x02}, {"FM", 0x05}, {"RTTY", 0x04}, {"DV", 0x17}};
const int kNumRModes = sizeof kRModes / sizeof kRModes[0];
const char* kRModeMap[kNumRModes + 1];
const char* kFilMap[] = {"FIL1", "FIL2", "FIL3", ""};
int shownRBand = -2, shownRMode = -2, shownFil = -2, shownData = -2;

std::string hex(int v) { char b[8]; snprintf(b, sizeof b, "%02X", v); return b; }
lv_obj_t* radioReturn = nullptr;                      // the screen "Back" goes to
void onOpenRadio(lv_event_t*) {
    cmd("rext", {{"v", "1"}});
    radioReturn = scrMain;
    lv_screen_load(scrRadio);
}
void onCloseRadio(lv_event_t*) {
    if (radioReturn && radioReturn != scrMain) { lv_screen_load(radioReturn); return; }   // back to the logger, which also polls
    cmd("rext", {{"v", "0"}});
    lv_screen_load(scrMain);
}
void onStepSel(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < 6) stepIdx = (int)id;
    matrixCheck(mxStep, 6, stepIdx);
}
void onTuneDown(lv_event_t*) { cmd("rstep", {{"d", num(-kSteps[stepIdx])}}); }
void onTuneUp(lv_event_t*) { cmd("rstep", {{"d", num(kSteps[stepIdx])}}); }
void onRBand(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < (uint32_t)kNumRBands) cmd("qsy", {{"hz", num(kRBands[id].home)}});
    shownRBand = -2;
}
void onRMode(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    int fil = g_app->radio.filter.load();
    if (id < (uint32_t)kNumRModes) cmd("rmode", {{"m", hex(kRModes[id].code)}, {"fil", num(fil >= 1 && fil <= 3 ? fil : 1)}});
    shownRMode = -2;
}
void onFil(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    int m = g_app->radio.mode.load();
    if (id < 3 && m >= 0) cmd("rmode", {{"m", hex(m)}, {"fil", num(id + 1)}});
    shownFil = -2;
}
void onData(lv_event_t*) { cmd("rdata", {{"v", g_app->radio.dataMode.load() == 1 ? "0" : "1"}}); }
void onVfoSwap(lv_event_t*) { cmd("rvfo", {{"v", "B0"}}); }
void onFunc(lv_event_t* e) {
    FuncBtn* f = (FuncBtn*)lv_event_get_user_data(e);
    int cur = g_app->radio.func[f->sub].load();
    int next;
    if (f->sub == 0x12) next = cur == 1 ? 2 : (cur == 2 ? 3 : 1);          // AGC: fast -> mid -> slow
    else next = (cur < 0 ? 0 : cur + 1) % f->states;
    cmd("rfunc", {{"sub", hex(f->sub)}, {"v", num(next)}});
}
void onAtt(lv_event_t*) {
    // 12 dB on the IC-7100, 20 dB on the IC-705; the radio rejects the value it does not have.
    bool is705 = g_app->radio.addr == 0xA4;
    cmd("ratt", {{"v", g_app->radio.att.load() > 0 ? "00" : (is705 ? "20" : "12")}});
}
void onLevel(lv_event_t* e) {
    LevelCtl* l = (LevelCtl*)lv_event_get_user_data(e);
    cmd("rlevel", {{"sub", hex(l->sub)}, {"v", num(lv_slider_get_value(l->slider))}});
    l->shown = -2;
}
// Direct frequency entry: a numeric keypad; the value is in MHz (14.250) or, without a point, kHz (7150).
void closeKeypad() { lv_obj_add_flag(kbBox, LV_OBJ_FLAG_HIDDEN); }
void onKeypad(lv_event_t* e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CANCEL) { closeKeypad(); return; }
    if (code != LV_EVENT_READY) return;
    std::string t = lv_textarea_get_text(kbText);
    double v = atof(t.c_str());
    long long hz = t.find('.') != std::string::npos ? (long long)(v * 1e6 + 0.5) : (long long)(v * 1e3 + 0.5);
    if (cmd("qsy", {{"hz", num(hz)}})) closeKeypad();
}
void onOpenKeypad(lv_event_t*) {
    lv_textarea_set_text(kbText, "");
    lv_obj_remove_flag(kbBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(kbBox);
}

void buildRadioScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f36 = &lv_font_montserrat_36;
    scrRadio = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrRadio, C(BG), 0);
    lv_obj_set_style_bg_opa(scrRadio, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrRadio, LV_OBJ_FLAG_SCROLLABLE);

    // Upright (TALL): the header in two rows, the tuning keys over the steps, bands in two rows, DATA and the filters
    // under the modes, the functions in two rows; then the levels and the meters (radioPanelBuild).
    const int headH = TALL ? 112 : 72;
    lv_obj_t* head = box(scrRadio, 0, 0, W, headH, PAN);
    button(head, 10, 12, TALL ? 104 : 120, 48, LV_SYMBOL_LEFT " Back", onCloseRadio);
    rFreq = label(head, TALL ? 126 : 150, 14, f36, AMB, "--.---.---");
    lv_obj_add_flag(rFreq, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(rFreq, onOpenKeypad, LV_EVENT_CLICKED, nullptr);
    rInfo = label(head, TALL ? 14 : 410, TALL ? 64 : 12, TALL ? f16 : f20, TXT);
    rBarS = meter(head, TALL ? 300 : 650, TALL ? 70 : 20, TALL ? 280 : 230);
    rMeter = label(head, TALL ? 300 : 650, TALL ? 86 : 38, f16, DIM);
    lv_obj_add_flag(rBarS, LV_OBJ_FLAG_HIDDEN);            // the meter strip under the header shows S / SWR / ALC
    lv_obj_add_flag(rMeter, LV_OBJ_FLAG_HIDDEN);
    meterStrip(scrRadio, headH, stripH());
    button(head, W - (TALL ? 110 : 124), 12, TALL ? 100 : 114, 48, "A / B", onVfoSwap);

    // tuning
    int y = headH + stripH() + 8;                     // rows 46 / 42 high: room below for the levels and the meters
    lv_obj_t* lb;
    if (TALL) {
        const int kw = (W - 20 - 12) / 3;
        lv_obj_t* dn = button(scrRadio, 10, y, kw, 46, LV_SYMBOL_MINUS, onTuneDown, &lb);
        lv_obj_add_event_cb(dn, onTuneDown, LV_EVENT_LONG_PRESSED_REPEAT, nullptr);
        lv_obj_t* up = button(scrRadio, 10 + kw + 6, y, kw, 46, LV_SYMBOL_PLUS, onTuneUp, &lb);
        lv_obj_add_event_cb(up, onTuneUp, LV_EVENT_LONG_PRESSED_REPEAT, nullptr);
        button(scrRadio, 10 + 2 * (kw + 6), y, W - 20 - 2 * (kw + 6), 46, "Enter", onOpenKeypad);
        y += 52;
        mxStep = matrix(scrRadio, 10, y, W - 20, 46, kStepMap, onStepSel);
    } else {
        lv_obj_t* dn = button(scrRadio, 10, y, 120, 46, LV_SYMBOL_MINUS, onTuneDown, &lb);
        lv_obj_add_event_cb(dn, onTuneDown, LV_EVENT_LONG_PRESSED_REPEAT, nullptr);
        mxStep = matrix(scrRadio, 140, y, 612, 46, kStepMap, onStepSel);
        lv_obj_t* up = button(scrRadio, 762, y, 120, 46, LV_SYMBOL_PLUS, onTuneUp, &lb);
        lv_obj_add_event_cb(up, onTuneUp, LV_EVENT_LONG_PRESSED_REPEAT, nullptr);
        button(scrRadio, 892, y, 122, 46, "Enter", onOpenKeypad);
    }
    matrixCheck(mxStep, 6, stepIdx);

    // bands
    y += 52;
    {
        int n = 0, half = (kNumRBands + 1) / 2;
        for (int i = 0; i < kNumRBands; i++) {
            if (TALL && i == half) kRBandMap[n++] = "\n";
            kRBandMap[n++] = kRBands[i].name;
        }
        kRBandMap[n] = "";
    }
    mxRBand = matrix(scrRadio, 10, y, W - 20, TALL ? 88 : 42, kRBandMap, onRBand);
    if (TALL) y += 46;

    // mode, data, filter
    y += 48;
    for (int i = 0; i < kNumRModes; i++) kRModeMap[i] = kRModes[i].name;
    kRModeMap[kNumRModes] = "";
    if (TALL) {
        mxRMode = matrix(scrRadio, 10, y, W - 20, 42, kRModeMap, onRMode);
        y += 48;
        bData = button(scrRadio, 10, y, 140, 42, "DATA", onData, &lData);
        mxFil = matrix(scrRadio, 160, y, W - 170, 42, kFilMap, onFil);
    } else {
        mxRMode = matrix(scrRadio, 10, y, 590, 42, kRModeMap, onRMode);
        bData = button(scrRadio, 610, y, 110, 42, "DATA", onData, &lData);
        mxFil = matrix(scrRadio, 730, y, W - 740, 42, kFilMap, onFil);
    }

    // functions
    y += 48;
    const int nf = sizeof rFunc / sizeof rFunc[0], perRow = TALL ? 4 : 8, fw = (W - 20 - (perRow - 1) * 6) / perRow;
    bAtt = button(scrRadio, 10, y, fw, 42, "ATT", onAtt, &lAtt);
    for (int i = 0; i < nf; i++) {
        rFunc[i].btn = lv_button_create(scrRadio);
        lv_obj_set_pos(rFunc[i].btn, 10 + ((i + 1) % perRow) * (fw + 6), y + ((i + 1) / perRow) * 48);
        lv_obj_set_size(rFunc[i].btn, fw, 42);
        lv_obj_set_style_bg_color(rFunc[i].btn, C(PAN2), 0);
        lv_obj_set_style_radius(rFunc[i].btn, 8, 0);
        lv_obj_set_style_shadow_width(rFunc[i].btn, 0, 0);
        lv_obj_set_style_border_width(rFunc[i].btn, 1, 0);
        lv_obj_set_style_border_color(rFunc[i].btn, C(LINE), 0);
        lv_obj_add_event_cb(rFunc[i].btn, onFunc, LV_EVENT_CLICKED, &rFunc[i]);
        rFunc[i].lbl = lv_label_create(rFunc[i].btn);
        lv_obj_set_style_text_font(rFunc[i].lbl, f20, 0);
        lv_obj_set_style_text_color(rFunc[i].lbl, C(TXT), 0);
        lv_label_set_text(rFunc[i].lbl, rFunc[i].name);
        lv_obj_center(rFunc[i].lbl);
    }

    // levels (sliders or knobs) and the radio's meters: ui_style.inc
    radioPanelBuild(scrRadio, y + (TALL ? 100 : 52));
    // keypad overlay
    kbBox = box(scrRadio, 0, 0, W, H, 0x000000);
    lv_obj_set_style_bg_opa(kbBox, LV_OPA_80, 0);
    lv_obj_add_flag(kbBox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* kbL = label(kbBox, TALL ? 20 : 232, 40, f20, TXT, "Frequency in MHz (14.250), or kHz without a point (7150)");
    if (TALL) { lv_obj_set_width(kbL, W - 40); lv_label_set_long_mode(kbL, LV_LABEL_LONG_MODE_WRAP); }
    kbText = lv_textarea_create(kbBox);
    lv_obj_set_pos(kbText, (W - 400) / 2, TALL ? 110 : 80);
    lv_obj_set_size(kbText, 400, 64);
    lv_textarea_set_one_line(kbText, true);
    lv_textarea_set_max_length(kbText, 10);
    lv_textarea_set_accepted_chars(kbText, "0123456789.");
    lv_obj_set_style_text_font(kbText, f36, 0);
    lv_obj_t* kb = lv_keyboard_create(kbBox);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    lv_keyboard_set_textarea(kb, kbText);
    lv_obj_set_size(kb, 560, 380);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, 0);
    lv_obj_add_event_cb(kb, onKeypad, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(kb, onKeypad, LV_EVENT_CANCEL, nullptr);
    lv_obj_add_flag(kbBox, LV_OBJ_FLAG_HIDDEN);
}

void refreshRadioScreen(const App::UiState& s) {
    if (lv_screen_active() != scrRadio) return;
    Radio& r = g_app->radio;
    char b[96];
    if (s.freq) {
        snprintf(b, sizeof b, "%u.%03u.%03u", (unsigned)(s.freq / 1000000), (unsigned)(s.freq / 1000 % 1000), (unsigned)(s.freq % 1000));
        setText(rFreq, b);
    } else setText(rFreq, "--.---.---");
    int mi = -1;
    for (int i = 0; i < kNumRModes; i++) if (kRModes[i].code == s.rmode) mi = i;
    snprintf(b, sizeof b, "%s%s  %s\n%s", mi >= 0 ? kRModes[mi].name : (s.rmode == 7 ? "CW-R" : (s.rmode == 8 ? "RTTY-R" : "--")),
             s.data == 1 ? "-D" : "", s.band.c_str(), s.civ ? s.model.c_str() : "radio not connected");
    setText(rInfo, b);
    bool tx = s.txOn || s.ptt;
    lv_bar_set_value(rBarS, tx ? std::min(100, s.po * 100 / 213) : std::min(100, s.smeter * 100 / 241), LV_ANIM_OFF);
    setBg(rBarS, tx ? TXC : RXC, LV_PART_INDICATOR);
    if (tx) snprintf(b, sizeof b, "TX  Po %d%%  ALC %d%%  audio %d%%", std::min(100, s.po * 100 / 213), std::min(100, s.alc * 100 / s.alcFull), s.txLvl);
    else if (s.smeter <= 120) snprintf(b, sizeof b, "S%d", (s.smeter * 9 + 60) / 120);
    else snprintf(b, sizeof b, "S9+%d dB", (s.smeter - 120) / 2);
    setText(rMeter, b);

    int band = -1;
    for (int i = 0; i < kNumRBands; i++) if (s.freq >= kRBands[i].lo && s.freq <= kRBands[i].hi) band = i;
    if (band != shownRBand) { shownRBand = band; matrixCheck(mxRBand, kNumRBands, band); }
    if (mi != shownRMode) { shownRMode = mi; matrixCheck(mxRMode, kNumRModes, mi); }
    int fil = r.filter.load();
    if (fil != shownFil) { shownFil = fil; matrixCheck(mxFil, 3, fil - 1); }
    if (s.data != shownData) { shownData = s.data; setBg(bData, s.data == 1 ? AMB : PAN2); setTextColor(lData, s.data == 1 ? 0x1a1300 : TXT); }

    for (auto& f : rFunc) {
        int v = r.func[f.sub].load();
        if (v == f.shown) continue;
        f.shown = v;
        std::string t = f.name;
        if (f.sub == 0x02 && v > 0) t = "PRE " + num(v);
        if (f.sub == 0x12) t = v == 1 ? "AGC F" : (v == 2 ? "AGC M" : (v == 3 ? "AGC S" : "AGC"));
        setText(f.lbl, t);
        bool on = f.sub == 0x12 ? false : v > 0;
        setBg(f.btn, on ? AMB : PAN2);
        setTextColor(f.lbl, on ? 0x1a1300 : (v < 0 ? DIM : TXT));
    }
    int att = r.att.load();
    if (att != shownAtt) {
        shownAtt = att;
        setText(lAtt, att > 0 ? "ATT " + num(att) : std::string("ATT"));
        setBg(bAtt, att > 0 ? AMB : PAN2);
        setTextColor(lAtt, att > 0 ? 0x1a1300 : (att < 0 ? DIM : TXT));
    }
    radioPanelRefresh(s);
}

// ---- logger screen: hand-entered SSB / CW contacts and CW macros ---------------------------------
// The keyboard is a custom layout (callsign characters, no shift), the macros go out through the
// radio's own keyer, and the contact is written with whatever frequency and mode the radio reports.
lv_obj_t *gStopLbl, *gInfo, *gSsb, *gCw, *gWpm, *gStatus, *gRecent, *gDupe, *gKb, *gMacroLbl[6], *gMsetLbl;
lv_obj_t *gDec, *gDecInfo;
int gLRy = 0;
//                                 // SSB/CW screen in CW: meters instead of the decoder (Wayne)
                           // CW decoder copy, shown instead of recent contacts in CW
std::string gShownDec;
lv_obj_t *gField[6];                                  // call, sent, rcvd, name, note, frequency
// Frequency and mode follow the radio until the operator types a frequency or taps SSB / CW; what
// they chose is kept until the contact is logged.
bool gFreqManual = false, gSettingFreq = false;
char gLogMode = 0;                                    // 0 = follow the radio, 'S' = SSB, 'C' = CW
int gFocus = 0, gShownLogN = -1, gShownRm = -2, gShownMode = -3;
std::string gShownMacros;

const char* kLogKeys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
                          "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
                          "A", "S", "D", "F", "G", "H", "J", "K", "L", "?", "-", "\n",
                          "Z", "X", "C", "V", "B", "N", "M", ",", ".", "Clear", "\n",
                          "Next", " ", LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, "LOG", ""};
const lv_buttonmatrix_ctrl_t kLogKeyCtrl[] = {
    (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)2,
    (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
    (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
    (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)2,
    (lv_buttonmatrix_ctrl_t)2, (lv_buttonmatrix_ctrl_t)5, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)3};

std::string fieldText(int i) { return lv_textarea_get_text(gField[i]); }
bool voiceMode(int rm) { return rm != 3 && rm != 7 && rm != 4 && rm != 8; }
void loggerFocus(int i) {
    gFocus = i;
    lv_keyboard_set_textarea(gKb, gField[i]);
    for (int k = 0; k < 6; k++) lv_obj_set_style_border_color(gField[k], C(k == i ? AMB : LINE), 0);
}
struct NameAsk { std::string call, autoName, src; int tries = 0; lv_timer_t* t = nullptr; };
NameAsk gNm;                                          // the logger's name lookup (below)
void loggerDupe() {
    std::string c = fieldText(0);
    bool dupe = c.size() >= 3 && g_app->uiWorked(c);
    std::string t = dupe ? "WORKED BEFORE on this band" : "";
    if (!gNm.autoName.empty() && fieldText(3) == gNm.autoName)   // the name found for this call, and where from
        t += (t.empty() ? "" : "   ") + gNm.autoName + (gNm.src == "qrz" ? " (QRZ.com)" : " (your log)");
    setText(gDupe, t);
}
void loggerLog() {
    bool radioFreq = !gFreqManual && g_app->radio.connected();
    if (!cmd("logqso", {{"call", fieldText(0)}, {"mode", gLogMode == 'S' ? "SSB" : gLogMode == 'C' ? "CW" : "AUTO"},
                        {"rs", fieldText(1)}, {"rr", fieldText(2)}, {"name", fieldText(3)}, {"comment", fieldText(4)},
                        {"freq", radioFreq ? "" : fieldText(5)}})) return;
    for (int i = 0; i < 5; i++) lv_textarea_set_text(gField[i], "");
    gFreqManual = false;                              // back to following the radio
    gLogMode = 0;
    gShownMode = -3;
    loggerFocus(0);
    loggerDupe();
}
void onLoggerField(lv_event_t* e) { loggerFocus((int)(intptr_t)lv_event_get_user_data(e)); }
// The name for the call typed (App "callname": the logs, else QRZ.com in the background). Only an empty Name box, or one
// filled here for the last call, is filled; asked again while QRZ's answer is still on its way. Never waits.
std::string jsonStr(const std::string& j, const char* key) {    // a string value from a small JSON answer
    std::string k = std::string("\"") + key + "\":\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return "";
    std::string o;
    for (size_t i = p + k.size(); i < j.size() && j[i] != '"'; i++) {
        if (j[i] == '\\' && i + 1 < j.size()) { i++; if (j[i] == 'u' && i + 4 < j.size()) { o += '?'; i += 4; continue; } }
        o += j[i];
    }
    return o;
}
void loggerNameAsk(lv_timer_t*) {
    lv_timer_pause(gNm.t);                            // once; resumed below while QRZ is still answering
    if (!g_app || gNm.call != fieldText(0) || gNm.call.size() < 3) return;
    std::string r = g_app->command("callname", {{"call", gNm.call}});
    std::string n = jsonStr(r, "name");
    std::string cur = fieldText(3);
    if (!n.empty()) {
        if (cur.empty() || cur == gNm.autoName) {
            gNm.autoName = n;
            gNm.src = jsonStr(r, "src");
            lv_textarea_set_text(gField[3], n.c_str());
            loggerDupe();
        }
    } else if (r.find("\"pending\":true") != std::string::npos && ++gNm.tries < 5) {
        lv_timer_set_period(gNm.t, 1500);
        lv_timer_reset(gNm.t);
        lv_timer_resume(gNm.t);
    }
}
void onLoggerCall(lv_event_t*) {
    std::string c = fieldText(0);
    if (c == gNm.call) { loggerDupe(); return; }
    gNm.call = c;
    gNm.tries = 0;
    if (!gNm.autoName.empty() && fieldText(3) == gNm.autoName) lv_textarea_set_text(gField[3], "");   // the last call's name goes
    gNm.autoName.clear();
    if (!gNm.t) { gNm.t = lv_timer_create(loggerNameAsk, 700, nullptr); lv_timer_set_repeat_count(gNm.t, -1); }
    lv_timer_set_period(gNm.t, 700);
    lv_timer_reset(gNm.t);
    if (c.size() >= 3) lv_timer_resume(gNm.t); else lv_timer_pause(gNm.t);
    loggerDupe();
}
void onLoggerFreq(lv_event_t*) { if (!gSettingFreq) gFreqManual = true; }
void onLoggerKey(lv_event_t* e) {
    lv_obj_t* kb = (lv_obj_t*)lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char* t = lv_buttonmatrix_get_button_text(kb, id);
    if (!t) return;
    if (!strcmp(t, "Next")) loggerFocus(gFocus >= 4 ? 0 : gFocus + 1);
    else if (!strcmp(t, "LOG")) loggerLog();
    else if (!strcmp(t, "Clear")) { lv_textarea_set_text(gField[gFocus], ""); if (gFocus == 0) loggerDupe(); }
    else lv_keyboard_def_event_cb(e);                 // characters, backspace, cursor keys
}
void onLoggerLog(lv_event_t*) { loggerLog(); }
void onMacroSet(lv_event_t*) {                    // the next macro set
    if (!g_app) return;
    int cur = g_app->cfg.msetOn;
    for (int k = 1; k <= Settings::kMsets; k++) {
        int n = (cur - 1 + k) % Settings::kMsets + 1;
        if (!g_app->cfg.msetName(n).empty()) { if (n != cur) cmd("set", {{"msetOn", num(n)}}); break; }
    }
}
bool gMacroLong = false;                              // a long press started a repeat: skip the click that follows
void onMacro(lv_event_t* e) {
    int n = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) { gMacroLong = false; return; }
    bool lng = lv_event_get_code(e) == LV_EVENT_LONG_PRESSED;
    if (!lng && gMacroLong) { gMacroLong = false; return; }
    if (lng) gMacroLong = true;
    std::string rs = fieldText(1);
    std::map<std::string, std::string> a = {{"n", num(n)}, {"call", fieldText(0)}, {"rs", rs.empty() ? "599" : rs}, {"name", fieldText(3)}};
    if (lng) a["repeat"] = "1";
    cmd("macro", a);
}
void onCwStop(lv_event_t*) { cmd("cwstop"); }
void onDxBadge(lv_event_t*) { if (!gDxDetail.empty()) note(gDxDetail); }
// SSB / CW choose the mode that is logged, whatever the radio says, and switch the radio too when it
// is connected (the CW macros need it in CW).
// gLogSel: the mode last chosen here (CW when the page opens); a band change while on this page (or on the Radio page
// opened from it, or with the radio's own band key) sets it again, as the radio loads that band's last mode.
char gLogSel = 'C';
int gLogBand = -2;                                    // the band the radio was on (loggerBand), -2: not known yet
bool loggerLsb(uint64_t f) { return f < 10000000ULL && !(f >= 5000000ULL && f < 5600000ULL); }   // 60 m is upper sideband
void loggerSendMode(uint64_t f) {
    if (!g_app->radio.connected()) return;
    if (gLogSel == 'C') cmd("rmode", {{"m", "03"}, {"fil", "1"}});
    else cmd("rmode", {{"m", loggerLsb(f) ? "00" : "01"}, {"fil", "1"}});
}
void onLoggerSsb(lv_event_t*) {
    gLogMode = 'S';
    gLogSel = 'S';
    gShownMode = -3;
    if (!g_app->radio.connected()) return;
    uint64_t f = gFreqManual ? parseDialFreq(fieldText(5)) : g_app->radio.freq.load();
    if (!f) f = g_app->radio.freq.load();
    loggerSendMode(f);
}
void onLoggerCw(lv_event_t*) {
    gLogMode = 'C';
    gLogSel = 'C';
    gShownMode = -3;
    loggerSendMode(0);
}
void onWpm(lv_event_t* e) {
    int w = g_app->radio.keySpeed.load();
    if (w < 6) w = 20;
    cmd("cwspeed", {{"wpm", num(w + (int)(intptr_t)lv_event_get_user_data(e))}});
}
void onOpenLogger(lv_event_t*) {
    cmd("txen", {{"v", "0"}});                        // no automatic transmissions while logging by hand
    cmd("rext", {{"v", "1"}});
    gShownLogN = -1; gShownRm = -2;
    loggerFocus(0);
    lv_screen_load(scrLogger);
    onLoggerCw(nullptr);                              // opens in CW (button and radio); SSB is one tap away
    gLogBand = -2;
}
void onCloseLogger(lv_event_t*) {
    if (g_app->radio.connected()) cmd("rdigital");    // the radio back to USB-D (FM-D in APRS) for the digital modes
    cmd("rext", {{"v", "0"}});
    lv_screen_load(scrMain);
}
void onLoggerRadio(lv_event_t*) { radioReturn = scrLogger; lv_screen_load(scrRadio); }

void buildLoggerScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28;
    scrLogger = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrLogger, C(BG), 0);
    lv_obj_set_style_bg_opa(scrLogger, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrLogger, LV_OBJ_FLAG_SCROLLABLE);

    // Upright (TALL): the header in two rows (CW speed, Stop CW and Radio on the second), the fields in two rows,
    // the CW macros three by two beside the set button.
    const int headH = TALL ? 124 : 64, r2 = TALL ? 68 : 8, r2x = TALL ? 10 - 540 : 0;   // r2x: shifts row 2 left
    lv_obj_t* head = box(scrLogger, 0, 0, W, headH, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseLogger);
    {
        lv_obj_t* ta = lv_textarea_create(head);           // frequency, MHz: follows the radio until typed in
        lv_obj_set_pos(ta, 122, 6);
        lv_obj_set_size(ta, 200, 52);
        lv_textarea_set_one_line(ta, true);
        lv_textarea_set_max_length(ta, 12);
        lv_textarea_set_accepted_chars(ta, "0123456789.");
        lv_textarea_set_placeholder_text(ta, "MHz");
        lv_obj_set_style_text_font(ta, f28, 0);
        lv_obj_set_style_pad_ver(ta, 6, 0);
        lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
        lv_obj_set_style_text_color(ta, C(AMB), 0);
        lv_obj_set_style_border_color(ta, C(LINE), 0);
        lv_obj_set_style_border_width(ta, 2, 0);
        lv_obj_set_style_radius(ta, 8, 0);
        lv_obj_add_event_cb(ta, onLoggerField, LV_EVENT_CLICKED, (void*)(intptr_t)5);
        lv_obj_add_event_cb(ta, onLoggerFreq, LV_EVENT_VALUE_CHANGED, nullptr);
        gField[5] = ta;
    }
    gSsb = button(head, 330, 8, TALL ? 124 : 92, 48, "SSB", onLoggerSsb);
    gCw = button(head, TALL ? 462 : 428, 8, TALL ? 128 : 92, 48, "CW", onLoggerCw);
    lv_obj_t* b = button(head, r2x + 540, r2, 56, 48, LV_SYMBOL_MINUS, onWpm);
    lv_obj_remove_event_cb(b, onWpm);
    lv_obj_add_event_cb(b, onWpm, LV_EVENT_CLICKED, (void*)(intptr_t)-1);
    gWpm = label(head, r2x + 604, r2 + 12, f20, TXT, "-- wpm");
    lv_obj_set_width(gWpm, 92);
    lv_obj_set_style_text_align(gWpm, LV_TEXT_ALIGN_CENTER, 0);
    b = button(head, r2x + 702, r2, 56, 48, LV_SYMBOL_PLUS, onWpm);
    lv_obj_remove_event_cb(b, onWpm);
    lv_obj_add_event_cb(b, onWpm, LV_EVENT_CLICKED, (void*)(intptr_t)1);
    button(head, r2x + 776, r2, TALL ? 160 : 110, 48, "Stop CW", onCwStop, &gStopLbl, 0x7a2020);
    button(head, TALL ? W - 190 : 896, r2, TALL ? 180 : 118, 48, "Radio " LV_SYMBOL_RIGHT, onLoggerRadio);

    // entry fields
    static const struct { const char* hint; int x, w, max; const char* chars; } fd[5] = {
        {"Callsign", 10, 250, 11, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/"},
        {"Sent", 268, 104, 6, nullptr}, {"Rcvd", 380, 104, 6, nullptr},
        {"Name", 492, 180, 30, nullptr}, {"Note", 680, 200, 60, nullptr}};
    meterStrip(scrLogger, headH, stripH(true));
    const int fy = headH + stripH(true) + 8;                           // the fields' row (upright: Name and Note on a second row)
    for (int i = 0; i < 5; i++) {
        lv_obj_t* ta = lv_textarea_create(scrLogger);
        if (TALL && i >= 3) {
            lv_obj_set_pos(ta, i == 3 ? 10 : 306, fy + 66);
            lv_obj_set_size(ta, i == 3 ? 288 : W - 316, 58);
        } else {
            lv_obj_set_pos(ta, fd[i].x, fy);
            lv_obj_set_size(ta, fd[i].w, 58);
        }
        lv_textarea_set_one_line(ta, true);
        lv_textarea_set_max_length(ta, (uint32_t)fd[i].max);
        if (fd[i].chars) lv_textarea_set_accepted_chars(ta, fd[i].chars);
        lv_textarea_set_placeholder_text(ta, fd[i].hint);
        lv_obj_set_style_text_font(ta, i == 0 ? f28 : f20, 0);
        lv_obj_set_style_pad_ver(ta, i == 0 ? 8 : 14, 0);
        lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
        lv_obj_set_style_text_color(ta, C(TXT), 0);
        lv_obj_set_style_border_color(ta, C(LINE), 0);
        lv_obj_set_style_border_width(ta, 2, 0);
        lv_obj_set_style_radius(ta, 8, 0);
        lv_obj_add_event_cb(ta, onLoggerField, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        gField[i] = ta;
    }
    lv_obj_add_event_cb(gField[0], onLoggerCall, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_obj_t* lLog;
    button(scrLogger, TALL ? 492 : 890, fy, TALL ? W - 502 : 124, 58, "LOG", onLoggerLog, &lLog, 0x1f6b45);
    lv_obj_set_style_text_font(lLog, f28, 0);

    // CW macros, after the set button (tap: the next set)
    const int setW = 130, mcols = TALL ? 3 : 6, mw = (W - 20 - setW - 6 * mcols) / mcols;
    const int my = fy + (TALL ? 132 : 66);              // the macros' first row
    button(scrLogger, 10, my, setW, TALL ? 110 : 52, "", onMacroSet, &gMsetLbl, 0x3a2f12);
    dotsMode(gMsetLbl);
    lv_obj_set_width(gMsetLbl, setW - 12);
    lv_obj_set_style_text_align(gMsetLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(gMsetLbl, C(AMB), 0);
    for (int i = 0; i < 6; i++) {
        lv_obj_t* mb = button(scrLogger, 10 + setW + 6 + (i % mcols) * (mw + 6), my + (i / mcols) * 58, mw, 52, "", onMacro, &gMacroLbl[i]);
        lv_obj_remove_event_cb(mb, onMacro);
        lv_obj_add_event_cb(mb, onMacro, LV_EVENT_CLICKED, (void*)(intptr_t)(i + 1));
        lv_obj_add_event_cb(mb, onMacro, LV_EVENT_LONG_PRESSED, (void*)(intptr_t)(i + 1));   // long press: repeat
        lv_obj_add_event_cb(mb, onMacro, LV_EVENT_PRESSED, (void*)(intptr_t)(i + 1));
        dotsMode(gMacroLbl[i]);
        lv_obj_set_width(gMacroLbl[i], mw - 12);
        lv_obj_set_style_text_align(gMacroLbl[i], LV_TEXT_ALIGN_CENTER, 0);
    }

    // messages and the last contacts
    // upright: the radio line and the speaker, then "worked before" and the CW status on a row of their own
    // upright: "worked before" + the name, then the status on a row each, so they never draw over each other
    const int iy = my + (TALL ? 116 : 62), ry = iy + (TALL ? 82 : 26);   // ry: the recent contacts / CW decoder
    gInfo = label(scrLogger, 14, iy, f16, DIM);
    lv_obj_set_width(gInfo, TALL ? W - 170 : 330);
    dotsMode(gInfo);
    gDupe = label(scrLogger, TALL ? 14 : 350, TALL ? iy + 26 : iy - 2, f20, TXC);
    lv_obj_set_width(gDupe, TALL ? W - 28 : W - 374 - 350 - 8);   // landscape: ends before the status
    dotsMode(gDupe);
    gStatus = label(scrLogger, 0, iy - 2, f16, DIM);
    lv_obj_set_size(gStatus, TALL ? W - 28 : 230, 22);
    dotsMode(gStatus);
    lv_obj_set_style_text_align(gStatus, TALL ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(gStatus, TALL ? 14 : W - 374, TALL ? iy + 54 : iy);
    spkButton(scrLogger, W - 134, iy - 6, 124, 30);
    gRecent = label(scrLogger, 14, ry, f20, TXT);
    lv_obj_set_style_text_line_space(gRecent, 4, 0);

    // CW decoder: replaces the recent-contacts lines while CW is the logger mode. Tap to clear.
    gDecInfo = label(scrLogger, 14, ry, f16, DIM, "");
    gDec = label(scrLogger, 14, ry + 22, f20, TXT, "");
    lv_obj_set_width(gDec, W - 28);
    lv_obj_set_height(gDec, TALL ? 170 : 56);
    lv_label_set_long_mode(gDec, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_add_flag(gDec, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gDec, onCwDecClear, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(gDec, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(gDecInfo, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(gDecInfo, W - 150, 22);
    dotsMode(gDecInfo);

    // keyboard
    gKb = lv_keyboard_create(scrLogger);
    lv_keyboard_set_map(gKb, LV_KEYBOARD_MODE_USER_1, kLogKeys, kLogKeyCtrl);
    lv_keyboard_set_mode(gKb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(gKb, W, !TALL && NEEDLES ? 262 : 290);   // wide with drawn meters: room for the decoder's lines
    lv_obj_align(gKb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(gKb, &lv_font_montserrat_20, 0);
    lv_obj_set_style_bg_color(gKb, C(PAN), 0);
    lv_obj_set_style_bg_color(gKb, C(PAN2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(gKb, C(TXT), LV_PART_ITEMS);
    lv_obj_remove_event_cb(gKb, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(gKb, onLoggerKey, LV_EVENT_VALUE_CHANGED, nullptr);
    loggerFocus(0);
}

// Band changes while SSB/CW is in use (this page, or the Radio page opened from it): the chosen mode again.
void loggerBandWatch(const App::UiState& s) {
    lv_obj_t* a = lv_screen_active();
    if (!(a == scrLogger || (a == scrRadio && radioReturn == scrLogger)) || !s.civ || !s.freq) return;
    int b = -1;
    for (int i = 0; i < kNumRBands; i++) if (s.freq >= kRBands[i].lo && s.freq <= kRBands[i].hi) { b = i; break; }
    if (b < 0) return;                                // between bands: wait
    if (gLogBand != -2 && b != gLogBand) {
        loggerSendMode(s.freq);
        if (!gLogMode) { gLogMode = gLogSel; gShownMode = -3; }   // after a logged contact: show the mode again
    }
    gLogBand = b;
}
void refreshLogger(const App::UiState& s) {
    if (lv_screen_active() != scrLogger) return;
    char b[96];
    if (!gFreqManual) {                               // follow the radio
        if (s.civ && s.freq) snprintf(b, sizeof b, "%u.%06u", (unsigned)(s.freq / 1000000), (unsigned)(s.freq % 1000000));
        else b[0] = 0;
        if (strcmp(lv_textarea_get_text(gField[5]), b)) {
            gSettingFreq = true;
            lv_textarea_set_text(gField[5], b);
            gSettingFreq = false;
        }
    }
    lv_obj_set_style_text_color(gField[5], C(gFreqManual ? TXT : AMB), 0);   // white = typed in, amber = from the radio
    static const struct { int code; const char* name; } mn[] = {{0, "LSB"}, {1, "USB"}, {2, "AM"}, {3, "CW"}, {4, "RTTY"}, {5, "FM"}, {7, "CW-R"}, {8, "RTTY-R"}, {0x17, "DV"}};
    const char* m = "--";
    for (auto& x : mn) if (x.code == s.rmode) m = x.name;
    snprintf(b, sizeof b, "Radio: %s%s  %s  %s", m, s.data == 1 && (s.rmode == 0 || s.rmode == 1 || s.rmode == 2 || s.rmode == 5) ? "-D" : "", s.band.c_str(), s.civ ? s.model.c_str() : "radio not connected");
    setText(gInfo, b);
    if (s.rmode != gShownRm || gShownMode != gLogMode) {
        gShownRm = s.rmode;
        gShownMode = gLogMode;
        bool cw = gLogMode ? gLogMode == 'C' : s.rmode == 3 || s.rmode == 7;
        bool ssb = gLogMode ? gLogMode == 'S' : (s.rmode == 0 || s.rmode == 1) && s.data != 1;
        setBg(gCw, cw ? AMB : PAN2);
        setBg(gSsb, ssb ? AMB : PAN2);
        setTextColor(lv_obj_get_child(gCw, 0), cw ? 0x1a1300 : TXT);
        setTextColor(lv_obj_get_child(gSsb, 0), ssb ? 0x1a1300 : TXT);
        const char* dflt = (gLogMode ? gLogMode == 'S' : voiceMode(s.rmode)) ? "59" : "599";      // what is logged when the field is left empty
        lv_textarea_set_placeholder_text(gField[1], dflt);
        lv_textarea_set_placeholder_text(gField[2], dflt);
    }
    if (s.wpm > 0) snprintf(b, sizeof b, "%d wpm", s.wpm); else snprintf(b, sizeof b, "-- wpm");
    setText(gWpm, b);
    if (s.rptOf) snprintf(b, sizeof b, "Stop %d/%d", s.rptN, s.rptOf); else snprintf(b, sizeof b, "Stop CW");
    setText(gStopLbl, b);                             // a long-pressed macro repeating: how far
    std::string macros = g_app->cfg.msetName(g_app->cfg.msetOn) + "\n";
    for (int i = 0; i < 6; i++) macros += g_app->cfg.macro[i].substr(0, g_app->cfg.macro[i].find('|')) + "\n";
    if (macros != gShownMacros) {
        gShownMacros = macros;
        size_t p = 0;
        { size_t e = macros.find('\n', p); setText(gMsetLbl, LV_SYMBOL_LOOP " " + macros.substr(p, e - p)); p = e + 1; }
        for (int i = 0; i < 6; i++) { size_t e = macros.find('\n', p); setText(gMacroLbl[i], macros.substr(p, e - p)); p = e + 1; }
    }
    bool noteOn = !noteText.empty() && (int32_t)(noteUntil - lv_tick_get()) > 0;
    setText(gStatus, noteOn ? noteText : s.status);
    setTextColor(gStatus, noteOn ? AMB : DIM);
    if (s.logN != gShownLogN) {
        gShownLogN = s.logN;
        std::vector<App::UiLogEntry> e;
        g_app->uiLogTail(2, e);
        std::string t;
        for (auto& q : e) t += q.when.substr(q.when.size() > 5 ? 6 : 0) + "  " + q.call + "  " + q.band + " " + q.mode + "  " + q.sent + " / " + q.rcvd + "\n";
        snprintf(b, sizeof b, "%d in the current log", s.logN);
        setText(gRecent, t + b);
    }
    bool cwActive = gLogMode ? gLogMode == 'C' : (s.rmode == 3 || s.rmode == 7);
    {   // CW: the decoder; otherwise the recent contacts
        auto vis = [](lv_obj_t* o, bool on) {
            if (on == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) { if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
        };
        vis(gDec, cwActive);
        vis(gDecInfo, cwActive);
        vis(gRecent, !cwActive);
    }
    if (cwActive) {
        snprintf(b, sizeof b, "CW decoder: %d Hz, %d wpm%s  (tap the text to clear)", s.cwDecFreq, s.cwDecWpm, s.cwDecKey ? "  KEY" : "");
        setText(gDecInfo, b);
        setTextColor(gDecInfo, s.cwDecKey ? AMB : DIM);
        if (s.cwDecText != gShownDec) {
            gShownDec = s.cwDecText;
            setText(gDec, gShownDec.size() > 200 ? gShownDec.substr(gShownDec.size() - 200) : gShownDec);
        }
    }
}

// ---- settings screen: everything on the web page's Settings tab ----------------------------------
// One tab per group down the left side; a full keyboard rises from the bottom while a box is being
// typed in. Values are read from the live settings when the screen opens and written with the same
// "set" command the web page uses, so the same checks apply.
enum SKind { SK_TEXT, SK_UPPER, SK_NUM, SK_HEX, SK_PASS, SK_DROP, SK_MACRO, SK_MHZ };   // SK_MHZ: Hz kept, MHz shown
struct SField { const char* key; const char* label; int tab; SKind kind; int maxLen; const char* opts; const char* vals; const char* hint; };
const char* kSetTabs[] = {"Station", "Operating", "Radio", "CW", "APRS", "Logging", "Wi-Fi", "Clock", "Device"};
constexpr int kSetTabN = sizeof kSetTabs / sizeof kSetTabs[0];
const SField kSet[] = {
    {"rigName", "RigDeck name", 0, SK_TEXT, 24, nullptr, nullptr, "optional, e.g. Shack or Mobile"},
    {"call", "Callsign", 0, SK_UPPER, 11, nullptr, nullptr, ""},
    {"grid", "Grid locator", 0, SK_UPPER, 6, nullptr, nullptr, ""},
    {"gridGps", "Grid from GPS", 0, SK_DROP, 0, "Off\nOn (FT8 sends 4 characters)", "0|1", nullptr},
    {"op", "Operator (ADIF OPERATOR)", 0, SK_UPPER, 11, nullptr, nullptr, "optional"},
    {"mySigInfo", "Reference (MY_SIG_INFO)", 0, SK_UPPER, 40, nullptr, nullptr, "e.g. US-1234, empty = none"},
    {"mySig", "Programme (MY_SIG)", 0, SK_UPPER, 12, nullptr, nullptr, "optional, e.g. WWFF"},
    {"cqTag", "Call CQ as", 0, SK_DROP, 0, "CQ\nCQ DX\nCQ POTA\nCQ SOTA\nCQ WWFF\nCQ NA\nCQ EU\nCQ TEST", "|DX|POTA|SOTA|WWFF|NA|EU|TEST", nullptr},
    {"bootAskCq", "At power-up, not plain CQ", 0, SK_DROP, 0, "Ask: back to plain CQ?\nDo not ask", "1|0", nullptr},
    {"parkNear", "Park within (m)", 0, SK_NUM, 5, nullptr, nullptr, "CQ POTA / WWFF: the park this close is yours (100 - 50000)"},
    {"parkUpd", "Park lists updated", 0, SK_DROP, 0, "By hand only\nEvery 7 days\nEvery 30 days\nEvery 90 days", "0|7|30|90", nullptr},
    {"txLevel", "TX audio level % (maximum)", 1, SK_NUM, 3, nullptr, nullptr, "1 - 100"},
    {"autoAlc", "Lower audio when ALC shows", 1, SK_DROP, 0, "On (recommended)\nOff", "1|0", nullptr},
    {"rfPower", "RF power %", 1, SK_NUM, 3, nullptr, nullptr, "-1 = leave the radio's"},
    {"pwrMem", "Power, squelch, RF gain per band+mode", 1, SK_DROP, 0, "Off\nOn: remember and set again", "0|1", nullptr},
    {"useRR73", "Sign off with", 1, SK_DROP, 0, "RR73\nRRR, then 73", "1|0", nullptr},
    {"maxRetries", "Repeats before giving up", 1, SK_NUM, 2, nullptr, nullptr, ""},
    {"watchdogMin", "TX watchdog, minutes", 1, SK_NUM, 3, nullptr, nullptr, ""},
    {"cwWpm", "FT-CW speed, wpm", 1, SK_NUM, 2, nullptr, nullptr, "20 - 50, same at both stations"},
    {"ftMulti", "Several callers at once (test)", 1, SK_DROP, 0, "Off\nOn: Auto CQ / hunt, FT8 / FT4", "0|1", nullptr},
    {"ftMultiN", "How many at once", 1, SK_DROP, 0, "2 (6 dB less each)\n3 (9.5 dB less each)\n4 (12 dB less each)", "2|3|4", nullptr},
    {"confirmQso", "POTA mode: confirm each QSO", 1, SK_DROP, 0, "Off\nOn: press Next QSO after each", "0|1", nullptr},
    {"dnw", "Do-not-work list", 1, SK_TEXT, 600, nullptr, nullptr, "e.g. W1ABC, XX9* (more on the web page)"},
    {"prioOn", "Answer priority", 1, SK_DROP, 0, "Off: strongest first\nOn: order set on the web page", "0|1", nullptr},
    {"dxOn", "DX hours (Auto hunt)", 1, SK_DROP, 0, "Off\nOn: only new DXCC entities in the windows", "0|1", nullptr},
    {"dxWin", "DX hours windows (UTC)", 1, SK_TEXT, 300, nullptr, nullptr, "e.g. Mon-Fri 22:00-02:00, Sat Sun 12:00-16:00"},
    {"dxGrey", "DX hours on the grey line", 1, SK_DROP, 0, "Off\nOn: around sunrise and sunset here", "0|1", nullptr},
    {"dxGreyMin", "Grey line: minutes either side", 1, SK_NUM, 3, nullptr, nullptr, "5 - 120"},
    {"radioType", "Radio", 2, SK_DROP, 0, "Find automatically\nIcom (CI-V)\nYaesu (FTX-1, FTDX10, FT-991A...)\nQRP Labs QMX / QMX+\nKenwood / Elecraft (TS-2000, K2, KX2...)\nNo CAT (SignaLink / sound card)\nFX-4CR\nXiegu (CI-V)\nKenwood TS-2000", "0|1|2|3|4|5|6|7|8", nullptr},
    {"pttMethod", "PTT", 2, SK_DROP, 0, "CAT command\nSerial RTS (Digirig)\nSerial DTR\nVOX (sound card keys it)", "0|1|2|3", nullptr},
    {"catRts", "CAT cable RTS", 2, SK_DROP, 0, "Off\nOn (TS-2000 handshake)", "0|1", nullptr},
    {"spkRadio", "Radio audio on the speaker", 2, SK_DROP, 0, "Off\nOn (muted while transmitting)", "0|1", nullptr},
    {"spkVol", "Speaker volume", 2, SK_NUM, 3, nullptr, nullptr, "0 - 100"},
    {"catBaud", "CAT rate tried first", 2, SK_DROP, 0, "4800\n9600\n19200\n38400\n57600\n115200", "4800|9600|19200|38400|57600|115200", nullptr},
    {"civAddr", "CI-V address (hex)", 2, SK_HEX, 4, nullptr, nullptr, "88 7100 A4 705 94 7300 A2 9700"},
    {"civBaud", "CI-V baud", 2, SK_DROP, 0, "4800\n9600\n19200\n38400\n57600\n115200", "4800|9600|19200|38400|57600|115200", nullptr},
    {"keyWpm", "Keyer speed for logger, wpm", 3, SK_NUM, 2, nullptr, nullptr, "0 = leave the radio's"},
    {"macroRptSec", "Macro repeat: seconds between", 3, SK_NUM, 3, nullptr, nullptr, "long press a macro to repeat"},
    {"macroRptN", "Macro repeat: times", 3, SK_NUM, 3, nullptr, nullptr, "1 - 999"},
    {"cwDecFreq", "CW decoder pitch, Hz", 3, SK_NUM, 4, nullptr, nullptr, "200 - 2900, the radio's CW pitch"},
    {"macro1", "Macro 1", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"macro2", "Macro 2", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"macro3", "Macro 3", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"macro4", "Macro 4", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"macro5", "Macro 5", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"macro6", "Macro 6", 3, SK_MACRO, 80, nullptr, nullptr, "text to send"},
    {"aprsCall", "APRS call-SSID", 4, SK_UPPER, 9, nullptr, nullptr, "e.g. AC9HP-9 (mobile)"},
    {"aprsTrack", "Map tracking", 4, SK_DROP, 0, "Off\nThis unit only\nThis unit and APRS stations", "0|1|2", nullptr},
    {"aprsTrackKeep", "Tracked calls over restart", 4, SK_DROP, 0, "No\nYes (on the microSD card)", "0|1", nullptr},
    {"aprsSub", "APRS on 2nd receiver", 4, SK_DROP, 0, "Off\nReceive (FTX-1 SUB, while FT runs)\nReceive + transmit (FTX-1 SUB, between FT)", "0|1|2", nullptr},
    {"aprsBeaconMin", "Beacon interval, minutes", 4, SK_NUM, 3, nullptr, nullptr, "0 = no beacons"},
    {"aprsSmart", "SmartBeaconing", 4, SK_DROP, 0, "Off (fixed interval)\nOn while a GPS reports speed", "0|1", nullptr},
    {"aprsSbFast", "Smart: seconds at high speed", 4, SK_NUM, 3, nullptr, nullptr, "20 - 600 (60)"},
    {"aprsSbSlow", "Smart: minutes when parked", 4, SK_NUM, 3, nullptr, nullptr, "1 - 120 (30)"},
    {"aprsSbLow", "Smart: parked below, km/h", 4, SK_NUM, 3, nullptr, nullptr, "1 - 50 (5)"},
    {"aprsSbHigh", "Smart: high speed from, km/h", 4, SK_NUM, 3, nullptr, nullptr, "10 - 200 (90)"},
    {"aprsSbTurn", "Smart: turn, degrees", 4, SK_NUM, 2, nullptr, nullptr, "5 - 90 (28), more when slow"},
    {"aprsSbMinTurn", "Smart: seconds between turns", 4, SK_NUM, 3, nullptr, nullptr, "5 - 120 (15)"},
    {"aprsFreq", "APRS frequency, MHz", 4, SK_MHZ, 8, nullptr, nullptr, "144.390"},
    {"aprsComment", "Beacon comment", 4, SK_TEXT, 40, nullptr, nullptr, "optional"},
    {"aprsSym", "Symbol (2 characters)", 4, SK_TEXT, 2, nullptr, nullptr, "/> car, /- house"},
    {"aprsPath", "Path", 4, SK_UPPER, 40, nullptr, nullptr, "WIDE1-1,WIDE2-1"},
    {"aprsLevel", "APRS audio level %", 4, SK_NUM, 3, nullptr, nullptr, "1 - 100 (FM deviation)"},
    {"aprsLat", "Fixed position: latitude", 4, SK_TEXT, 12, nullptr, nullptr, "empty = GPS, else grid"},
    {"aprsLon", "Fixed position: longitude", 4, SK_TEXT, 12, nullptr, nullptr, "e.g. -86.15"},
    {"bootAskLog", "At power-up, contacts in log", 5, SK_DROP, 0, "Ask: start a new log?\nDo not ask", "1|0", nullptr},
    {"logProto", "Send log to", 5, SK_DROP, 0, "Nowhere (file only)\nTCP, ADIF text\nUDP, ADIF text\nUDP, WSJT-X format", "0|1|2|3", nullptr},
    {"logHost", "Logger address", 5, SK_TEXT, 40, nullptr, nullptr, "192.168.4.2"},
    {"logPort", "Logger port", 5, SK_NUM, 5, nullptr, nullptr, "2237"},
    {"qrzUser", "QRZ.com user", 5, SK_TEXT, 40, nullptr, nullptr, "optional: names in the logger"},
    {"qrzPass", "QRZ.com password", 5, SK_PASS, 64, nullptr, nullptr, "unchanged"},
    {"logMapN", "Contacts on the map", 5, SK_NUM, 4, nullptr, nullptr, "10 - 2000, the newest (Logbook, Map)"},
    {"apSsid", "Hotspot name", 6, SK_TEXT, 32, nullptr, nullptr, "own name per unit, e.g. RigDeck-Mobile"},
    {"apPass", "Hotspot password", 6, SK_PASS, 63, nullptr, nullptr, "unchanged"},
    {"staSsid", "Home network name", 6, SK_TEXT, 32, nullptr, nullptr, "optional, 2.4 GHz"},
    {"staPass", "Home network password", 6, SK_PASS, 63, nullptr, nullptr, "unchanged"},
    {"staOff1", "Home network: auto connect", 6, SK_DROP, 0, "Use\nSkip (its Connect button only)", "0|1", nullptr},
    {"staSsid2", "Network 2 name", 6, SK_TEXT, 32, nullptr, nullptr, "tried when the one above is not found"},
    {"staPass2", "Network 2 password", 6, SK_PASS, 63, nullptr, nullptr, "unchanged"},
    {"staOff2", "Network 2: auto connect", 6, SK_DROP, 0, "Use\nSkip (its Connect button only)", "0|1", nullptr},
    {"staSsid3", "Network 3 name", 6, SK_TEXT, 32, nullptr, nullptr, "optional"},
    {"staPass3", "Network 3 password", 6, SK_PASS, 63, nullptr, nullptr, "unchanged"},
    {"staOff3", "Network 3: auto connect", 6, SK_DROP, 0, "Use\nSkip (its Connect button only)", "0|1", nullptr},
    {"staSsid4", "Network 4 name", 6, SK_TEXT, 32, nullptr, nullptr, "optional"},
    {"staPass4", "Network 4 password", 6, SK_PASS, 63, nullptr, nullptr, "unchanged"},
    {"staOff4", "Network 4: auto connect", 6, SK_DROP, 0, "Use\nSkip (its Connect button only)", "0|1", nullptr},
    {"deadman", "Dead man's switch", 6, SK_DROP, 0, "Off\nOn: no internet = stop auto", "0|1", nullptr},
    {"deadmanHost", "Internet check address", 6, SK_TEXT, 60, nullptr, nullptr, "1.1.1.1:53"},
    {"gpsClock", "Clock from the radio's GPS", 7, SK_DROP, 0, "Off\nOn (Icom: GPS Out to USB; FTX-1: GPS TIME SET AUTO)", "0|1", nullptr},
    {"gpsBaud", "Radio's GPS Out baud", 7, SK_DROP, 0, "4800\n9600", "4800|9600", nullptr},
    {"gpsDelayMs", "GPS sentence delay, ms", 7, SK_NUM, 4, nullptr, nullptr, "used without PPS"},
    {"gpsModule", "GPS module on the header", 7, SK_DROP, 0, "Auto (used if found)\nOn\nOff", "0|1|2", nullptr},
    {"gpsModBaud", "Module baud", 7, SK_DROP, 0, "4800\n9600\n38400\n115200", "4800|9600|38400|115200", nullptr},
    {"gpsRxPin", "Module TX to board GPIO", 7, SK_NUM, 2, nullptr, nullptr, "3"},
    {"gpsPpsPin", "Module PPS to board GPIO", 7, SK_NUM, 2, nullptr, nullptr, "4, or -1 if not wired"},
};
constexpr int kSetN = sizeof kSet / sizeof kSet[0];
lv_obj_t *scrSettings, *sTabs, *sKb, *sStatus, *sWifi, *sWidget[kSetN], *sMacroLbl[kSetN];
lv_obj_t *sBright, *sBrightL, *sContrast, *sContrastL, *sStor, *sConsole, *sBetaN, *sLogin, *sLoginL;
std::map<std::string, std::string> sLoaded;
void onParksOpen(lv_event_t*);                        // ui_parks.inc
int SET_HEAD = 64;                                     // upright: 112, the status on a second row
const int SET_KB = 270;

std::string dropValue(const SField& f, uint32_t idx) {
    std::string v = f.vals;
    size_t p = 0;
    for (uint32_t i = 0; i < idx && p != std::string::npos; i++) { p = v.find('|', p); if (p != std::string::npos) p++; }
    if (p == std::string::npos) return "";
    return v.substr(p, v.find('|', p) - p);
}
void settingsKbHide() {
    lv_obj_add_flag(sKb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_height(sTabs, H - SET_HEAD);
    lv_obj_t* ta = lv_keyboard_get_textarea(sKb);
    if (ta) lv_obj_remove_state(ta, LV_STATE_FOCUSED);
    lv_keyboard_set_textarea(sKb, nullptr);
}
// Callsign / grid keyboard: digits and capitals on one page, with / and - (portable and suffix calls);
// "1#" still reaches every other character.
static const char* kCallKeys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
                                  "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
                                  "A", "S", "D", "F", "G", "H", "J", "K", "L", "-", "\n",
                                  "Z", "X", "C", "V", "B", "N", "M", "1#", LV_SYMBOL_OK, "\n",
                                  LV_SYMBOL_KEYBOARD, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, ""};
#define KC_K(w) (lv_buttonmatrix_ctrl_t)(w)
#define KC_C(w) (lv_buttonmatrix_ctrl_t)((w) | LV_BUTTONMATRIX_CTRL_CHECKED)
static const lv_buttonmatrix_ctrl_t kCallCtrl[] = {
    KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_C(3),
    KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2),
    KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2),
    KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_K(2), KC_C(3), KC_C(4),
    KC_C(2), KC_C(2), KC_K(8), KC_C(2)};
void onSettingsTa(lv_event_t* e) {
    lv_obj_t* ta = (lv_obj_t*)lv_event_get_target(e);
    const SField& f = kSet[(int)(intptr_t)lv_event_get_user_data(e)];
    lv_keyboard_set_textarea(sKb, ta);
    lv_keyboard_set_mode(sKb, f.kind == SK_NUM || f.kind == SK_MHZ ? LV_KEYBOARD_MODE_NUMBER
                              : f.kind == SK_UPPER ? LV_KEYBOARD_MODE_USER_2
                              : f.kind == SK_HEX || f.kind == SK_MACRO ? LV_KEYBOARD_MODE_TEXT_UPPER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_remove_flag(sKb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_height(sTabs, H - SET_HEAD - SET_KB);
    lv_obj_update_layout(sTabs);
    lv_obj_scroll_to_view_recursive(ta, LV_ANIM_OFF);
}
void onSettingsKbDone(lv_event_t*) { settingsKbHide(); }
void onSettingsTab(lv_event_t*) { settingsKbHide(); }

void settingsLoad() {
    sLoaded.clear();
    std::string t = g_app->cfg.serialize(false);
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p), q = t.find('=', p);
        if (e == std::string::npos) e = t.size();
        if (q != std::string::npos && q < e) sLoaded[t.substr(p, q - p)] = t.substr(q + 1, e - q - 1);
        p = e + 1;
    }
    for (int i = 0; i < kSetN; i++) {
        const SField& f = kSet[i];
        std::string v = sLoaded[f.key];
        if (f.kind == SK_DROP) {
            uint32_t idx = 0;
            for (uint32_t k = 0; k < 8; k++) if (dropValue(f, k) == v) { idx = k; break; }
            lv_dropdown_set_selected(sWidget[i], idx);
        } else if (f.kind == SK_PASS) lv_textarea_set_text(sWidget[i], "");
        else if (f.kind == SK_HEX) { char b[8]; snprintf(b, sizeof b, "%02X", atoi(v.c_str())); lv_textarea_set_text(sWidget[i], b); }
        else if (f.kind == SK_MHZ) { char b[16]; snprintf(b, sizeof b, "%.3f", atoll(v.c_str()) / 1e6); lv_textarea_set_text(sWidget[i], b); }
        else if (f.kind == SK_MACRO) {                                // "Label|text" in two boxes
            size_t bar = v.find('|');
            lv_textarea_set_text(sMacroLbl[i], bar == std::string::npos ? "" : v.substr(0, bar).c_str());
            lv_textarea_set_text(sWidget[i], bar == std::string::npos ? v.c_str() : v.substr(bar + 1).c_str());
        }
        else lv_textarea_set_text(sWidget[i], v.c_str());
    }
}
void onSettingsSave(lv_event_t*) {
    settingsKbHide();
    std::map<std::string, std::string> a;
    bool wifi = false;
    for (int i = 0; i < kSetN; i++) {
        const SField& f = kSet[i];
        std::string v;
        if (f.kind == SK_DROP) v = dropValue(f, lv_dropdown_get_selected(sWidget[i]));
        else v = lv_textarea_get_text(sWidget[i]);
        if (f.kind == SK_PASS && v.empty()) continue;                 // empty = keep the old password
        if (f.kind == SK_HEX && v.compare(0, 2, "0x") && v.compare(0, 2, "0X")) v = "0x" + v;
        if (f.kind == SK_MHZ) v = std::to_string(llround(atof(v.c_str()) * 1e6));
        if (f.kind == SK_MACRO) {
            std::string lb = lv_textarea_get_text(sMacroLbl[i]);
            if (lb.empty()) lb = std::string("M") + f.key[5];
            v = lb + "|" + v;
        }
        if (!strcmp(f.key, "apPass") || (!strcmp(f.key, "apSsid") && v != sLoaded[f.key])) wifi = true;   // hotspot changes need a restart
        a[f.key] = v;
    }
    if (cmd("set", a)) {
        note(wifi ? "Saved. Restart to apply the hotspot changes." : "Settings saved");
        settingsLoad();
    }
}
void onWifiConnect(lv_event_t* e) {
    onSettingsSave(e);                                // a changed name/password is saved (and joined) first
    cmd("wifi", {{"do", "connect"}});
}
void onQrzTest(lv_event_t* e) { onSettingsSave(e); cmd("qrztest"); }   // the answer comes on the status line
template <int N> void onWifiJoin(lv_event_t* e) {     // the Connect button beside network N's name
    onSettingsSave(e);
    cmd("wifi", {{"do", "connect"}, {"net", std::to_string(N)}});
}
void onWifiDisconnect(lv_event_t*) { cmd("wifi", {{"do", "disconnect"}}); }
std::string staText(const App::UiState& s) {
    if (s.staState == "off" || s.staState.empty()) return "Home network: not set up (enter its name above, then Connect)";
    if (s.staState == "connected") {
        const char* q = s.staRssi >= -60 ? "strong" : s.staRssi >= -70 ? "good" : s.staRssi >= -80 ? "fair" : "weak";
        char b[64];
        snprintf(b, sizeof b, ", signal %d dBm (%s)", s.staRssi, q);
        std::string on = s.staSsid.empty() ? std::string() : " to \"" + s.staSsid + "\"";
        if (s.staCount > 1) on += " (network " + std::to_string(s.staIdx) + " of " + std::to_string(s.staCount) + ")";
        return "Home network: connected" + on + ", address " + s.staIp + (s.staRssi ? b : "");
    }
    std::string t = "Home network: " + s.staState;
    if (!s.staSsid.empty()) t += " \"" + s.staSsid + "\"";
    if (s.staCount > 1) t += " (network " + std::to_string(s.staIdx) + " of " + std::to_string(s.staCount) + ")";
    if (!s.staReason.empty()) t += " - " + s.staReason;
    return t;
}
void onSettingsRestart(lv_event_t*) {
    confirm("Restart", "Restart the controller now?\nAny transmission is stopped first.", "Restart", "reboot");
}
// ---- Device tab: brightness, contrast, storage ----
std::string sizeText(uint64_t b) {
    char t[32];
    if (b >= 1000000000ULL) snprintf(t, sizeof t, "%.1f GB", b / 1e9);
    else if (b >= 1000000ULL) snprintf(t, sizeof t, "%.1f MB", b / 1e6);
    else snprintf(t, sizeof t, "%llu kB", (unsigned long long)(b / 1000));
    return t;
}
std::string storText(const App::UiState& s) {
    std::string t = "RigDeck " + g_app->fwVersion + (s.wchipVer.empty() ? "" : ", Wi-Fi chip " + s.wchipVer) + ".  Radio: " +
                    (s.model.empty() ? std::string("none") : s.model + (s.radioFw.empty() ? "" : ", firmware " + s.radioFw)) + "\n";
    t += "Log of station " + s.station + ": " + (s.logSd ? "on the microSD card" : "in the board's own memory") + "\n";
    if (s.intTotal) t += "Board memory: " + sizeText(s.intTotal > s.intUsed ? s.intTotal - s.intUsed : 0) + " free of " + sizeText(s.intTotal) + "\n";
    if (s.sdIn && s.sdTotal) t += "microSD card: " + sizeText(s.sdTotal > s.sdUsed ? s.sdTotal - s.sdUsed : 0) + " free of " + sizeText(s.sdTotal) + "\n";
    else t += "microSD card: " + (s.sdInfo.empty() ? std::string("none") : s.sdInfo) + "\n";
    if (s.left >= 0) t += "Room for about " + std::to_string(s.left) + " more contacts";
    return t;
}
void onBright(lv_event_t* e) {
    int v = lv_slider_get_value(sBright);
    setText(sBrightL, std::to_string(v) + " %");
    if (ui_brightness_fn) ui_brightness_fn(v);
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) cmd("set", {{"bright", std::to_string(v)}});
}
void onContrast(lv_event_t* e) {
    int v = lv_slider_get_value(sContrast);
    setText(sContrastL, std::to_string(v) + " %");
    if (lv_event_get_code(e) == LV_EVENT_RELEASED && cmd("set", {{"contrast", std::to_string(v)}}) && v != gContrast)
        confirm("Contrast", "The new contrast applies after a restart.\nRestart now?", "Restart", "reboot");
}
void onConsoleLog(lv_event_t*) {
    bool on = lv_obj_has_state(sConsole, LV_STATE_CHECKED);
    cmd("set", {{"consoleLog", on ? "1" : "0"}});
}
// Secure login (web page): only turned off here, for a forgotten password; it is turned on (with the password)
// on the web page's secure page.
void onLogin(lv_event_t*) {
    if (lv_obj_has_state(sLogin, LV_STATE_CHECKED)) {
        lv_obj_remove_state(sLogin, LV_STATE_CHECKED);
        setText(sLoginL, "Secure login: turn it on from the web page (Settings, Device)");
        return;
    }
    cmd("set", {{"loginOn", "0"}});
    setText(sLoginL, "Secure login (web page): off");
}
void onBetaNotice(lv_event_t*) {
    bool on = lv_obj_has_state(sBetaN, LV_STATE_CHECKED);
    cmd("set", {{"betaNotice", on ? "1" : "0"}});
}
void onSdFormat(lv_event_t*) {
    confirm("Format microSD card", "Erase EVERYTHING on the microSD card and format it (FAT32, whole card)? This station's "
            "log is kept: it waits in the board's memory and goes back on the card. Other stations' logs and kept "
            "deleted/cleared logs on the card are lost.", "Format", "sdfmt1");
}
void onNuke(lv_event_t*) {
    confirm("Erase all contact logs", "Erase EVERY contact log on this RigDeck: current logs, archives, deleted contacts and cleared logs of all "
            "station callsigns, on the card and in the board's memory? Download anything you want to keep first.", "Erase", "nuke1");
}

void onOpenSettings(lv_event_t*) {
    cmd("ping");
    settingsLoad();
    lv_slider_set_value(sBright, g_app->cfg.bright, LV_ANIM_OFF);
    setText(sBrightL, std::to_string(g_app->cfg.bright) + " %");
    lv_slider_set_value(sContrast, g_app->cfg.contrast, LV_ANIM_OFF);
    if (g_app->consoleLogOn()) lv_obj_add_state(sConsole, LV_STATE_CHECKED); else lv_obj_remove_state(sConsole, LV_STATE_CHECKED);
    if (g_app->betaNoticeOn()) lv_obj_add_state(sBetaN, LV_STATE_CHECKED); else lv_obj_remove_state(sBetaN, LV_STATE_CHECKED);
    if (g_app->cfg.loginOn) lv_obj_add_state(sLogin, LV_STATE_CHECKED); else lv_obj_remove_state(sLogin, LV_STATE_CHECKED);
    setText(sLoginL, g_app->cfg.loginOn ? "Secure login (web page): on; switch off for a forgotten password" : "Secure login (web page)");
    setText(sContrastL, std::to_string(g_app->cfg.contrast) + " %");
    settingsKbHide();
    lv_screen_load(scrSettings);
}
void onCloseSettings(lv_event_t*) {
    settingsKbHide();
    lv_screen_load(scrMain);
}

void buildSettingsScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28;
    scrSettings = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrSettings, C(BG), 0);
    lv_obj_set_style_bg_opa(scrSettings, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrSettings, LV_OBJ_FLAG_SCROLLABLE);

    // Upright (TALL): the status on a second header row; a narrower tab column; each field's name above its box.
    SET_HEAD = TALL ? 112 : 64;
    const int tabW = TALL ? 124 : 170, pw = TALL ? W - tabW - 32 : 800;   // pw: a page's usable width
    const int step = TALL ? 92 : 62;                    // one field
    lv_obj_t* head = box(scrSettings, 0, 0, W, SET_HEAD, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseSettings);
    label(head, 130, 4, f28, TXT, "Settings");
    label(head, 132, 38, &lv_font_montserrat_16, DIM, ("RigDeck " + g_app->fwVersion).c_str());
    sStatus = label(head, TALL ? 14 : 270, TALL ? 76 : 22, f16, DIM);
    lv_obj_set_width(sStatus, TALL ? W - 28 : 440);
    dotsMode(sStatus);
    button(head, W - 300, 8, 140, 48, "Restart", onSettingsRestart);
    lv_obj_t* lSave;
    button(head, W - 150, 8, 140, 48, LV_SYMBOL_SAVE " Save", onSettingsSave, &lSave, 0x1f6b45);

    sTabs = lv_tabview_create(scrSettings);
    lv_obj_set_pos(sTabs, 0, SET_HEAD);
    lv_obj_set_size(sTabs, W, H - SET_HEAD);
    lv_tabview_set_tab_bar_position(sTabs, LV_DIR_LEFT);
    lv_tabview_set_tab_bar_size(sTabs, tabW);
    lv_obj_set_style_bg_color(sTabs, C(BG), 0);
    lv_obj_t* bar = lv_tabview_get_tab_bar(sTabs);
    lv_obj_set_style_bg_color(bar, C(PAN), 0);
    lv_obj_t* content = lv_tabview_get_content(sTabs);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_SCROLLABLE);              // change tabs by tapping only
    lv_obj_t* pages[kSetTabN];
    for (int t = 0; t < kSetTabN; t++) {
        pages[t] = lv_tabview_add_tab(sTabs, kSetTabs[t]);
        lv_obj_set_style_bg_color(pages[t], C(BG), 0);
        lv_obj_set_style_bg_opa(pages[t], LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(pages[t], 16, 0);
        lv_obj_t* tb = lv_obj_get_child(bar, t);
        lv_obj_set_style_text_font(tb, TALL ? f16 : f20, 0);
        lv_obj_set_style_text_color(tb, C(TXT), 0);
        lv_obj_set_style_text_color(tb, C(0x1a1300), LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(tb, C(AMB), LV_STATE_CHECKED);
        lv_obj_set_style_bg_opa(tb, LV_OPA_COVER, LV_STATE_CHECKED);
        lv_obj_set_style_border_width(tb, 0, LV_STATE_CHECKED);
        lv_obj_add_event_cb(tb, onSettingsTab, LV_EVENT_CLICKED, nullptr);
    }
    int row[kSetTabN] = {};
    for (int i = 0; i < kSetN; i++) {
        const SField& f = kSet[i];
        lv_obj_t* pg = pages[f.tab];
        int y = row[f.tab]++ * step;
        lv_obj_t* l = label(pg, 0, TALL ? y : y + 14, f20, DIM, f.label);
        lv_obj_set_width(l, TALL ? pw : 320);
        const int wx = TALL ? 0 : 330, wy = TALL ? y + 28 : y, ww = TALL ? pw : 470;   // the box
        dotsMode(l);
        if (f.kind == SK_DROP) {
            lv_obj_t* dd = lv_dropdown_create(pg);
            lv_obj_set_pos(dd, wx, wy);
            lv_obj_set_size(dd, ww, 52);
            lv_dropdown_set_options(dd, f.opts);
            lv_obj_set_style_text_font(dd, f20, 0);
            lv_obj_set_style_bg_color(dd, C(0x0b1014), 0);
            lv_obj_set_style_text_color(dd, C(TXT), 0);
            lv_obj_set_style_border_color(dd, C(LINE), 0);
            lv_obj_t* list = lv_dropdown_get_list(dd);
            lv_obj_set_style_text_font(list, f20, 0);
            lv_obj_set_style_bg_color(list, C(PAN2), 0);
            lv_obj_set_style_text_color(list, C(TXT), 0);
            lv_obj_set_style_bg_color(list, C(AMB), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
            lv_obj_set_style_text_color(list, C(0x1a1300), (lv_style_selector_t)LV_PART_SELECTED | LV_STATE_CHECKED);
            lv_obj_add_event_cb(dd, onSettingsTab, LV_EVENT_CLICKED, nullptr);
            sWidget[i] = dd;
        } else {
            if (f.kind == SK_MACRO) {                                 // label box, then the text
                if (!TALL) lv_obj_set_width(l, 100);
                for (int part = 0; part < 2; part++) {
                    lv_obj_t* ta = lv_textarea_create(pg);
                    if (TALL) { lv_obj_set_pos(ta, part ? 128 : 0, wy); lv_obj_set_size(ta, part ? pw - 128 : 120, 52); }
                    else { lv_obj_set_pos(ta, part ? 270 : 110, y); lv_obj_set_size(ta, part ? 530 : 150, 52); }
                    lv_textarea_set_one_line(ta, true);
                    lv_textarea_set_max_length(ta, part ? 80 : 10);
                    lv_textarea_set_accepted_chars(ta, part ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 /?.,=+-@{}"
                                                            : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 /?.,=+-@");
                    lv_textarea_set_placeholder_text(ta, part ? "text to send" : "label");
                    lv_obj_set_style_text_font(ta, f20, 0);
                    lv_obj_set_style_pad_ver(ta, 12, 0);
                    lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
                    lv_obj_set_style_text_color(ta, C(TXT), 0);
                    lv_obj_set_style_border_color(ta, C(LINE), 0);
                    lv_obj_set_style_border_color(ta, C(AMB), LV_STATE_FOCUSED);
                    lv_obj_set_style_border_width(ta, 2, 0);
                    lv_obj_set_style_radius(ta, 8, 0);
                    lv_obj_add_event_cb(ta, onSettingsTa, LV_EVENT_CLICKED, (void*)(intptr_t)i);
                    if (part) sWidget[i] = ta; else sMacroLbl[i] = ta;
                }
                continue;
            }
            lv_obj_t* ta = lv_textarea_create(pg);
            lv_obj_set_pos(ta, wx, wy);
            bool parkBtn = !strcmp(f.key, "mySigInfo");      // the POTA parks near here (ui_parks.inc)
            static const char* const kNetKeys[] = {"staSsid", "staSsid2", "staSsid3", "staSsid4"};
            static const lv_event_cb_t kNetJoin[] = {onWifiJoin<1>, onWifiJoin<2>, onWifiJoin<3>, onWifiJoin<4>};
            int netBtn = 0;                                  // a Connect button beside each network's name
            for (int k = 0; k < 4; k++) if (!strcmp(f.key, kNetKeys[k])) netBtn = k + 1;
            bool qrzBtn = !strcmp(f.key, "qrzUser");
            lv_obj_set_size(ta, (parkBtn || netBtn || qrzBtn) && !TALL ? ww - 170 : ww, 52);
            if (qrzBtn) button(pg, TALL ? pw - 170 : wx + ww - 160, TALL ? y - 8 : wy, 160, TALL ? 34 : 52, "Test login", onQrzTest);
            if (parkBtn) button(pg, TALL ? pw - 170 : wx + ww - 160, TALL ? y - 8 : wy, 160, TALL ? 34 : 52, "Parks near", onParksOpen);
            if (netBtn) button(pg, TALL ? pw - 170 : wx + ww - 160, TALL ? y - 8 : wy, 160, TALL ? 34 : 52, LV_SYMBOL_WIFI " Connect",
                               kNetJoin[netBtn - 1], nullptr, 0x1f6b45);
            lv_textarea_set_one_line(ta, true);
            lv_textarea_set_max_length(ta, (uint32_t)f.maxLen);
            if (f.kind == SK_NUM) lv_textarea_set_accepted_chars(ta, "-0123456789");
            if (f.kind == SK_HEX) lv_textarea_set_accepted_chars(ta, "0123456789ABCDEFabcdefxX");
            if (f.kind == SK_MHZ) lv_textarea_set_accepted_chars(ta, "0123456789.");
            if (f.kind == SK_PASS) lv_textarea_set_password_mode(ta, true);
            lv_textarea_set_placeholder_text(ta, f.hint);
            lv_obj_set_style_text_font(ta, f20, 0);
            lv_obj_set_style_pad_ver(ta, 12, 0);
            lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
            lv_obj_set_style_text_color(ta, C(TXT), 0);
            lv_obj_set_style_border_color(ta, C(LINE), 0);
            lv_obj_set_style_border_color(ta, C(AMB), LV_STATE_FOCUSED);
            lv_obj_set_style_border_width(ta, 2, 0);
            lv_obj_set_style_radius(ta, 8, 0);
            lv_obj_add_event_cb(ta, onSettingsTa, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            sWidget[i] = ta;
        }
    }
    auto note = [&](lv_obj_t* pg, int y, const char* t) {   // help text under a page's fields; wraps when upright
        lv_obj_t* l = label(pg, 0, y, f16, DIM, t);
        if (TALL) { lv_obj_set_width(l, pw); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); }
        return l;
    };
    note(pages[2], row[2] * step + 6, "The radio is found automatically on USB; pick one only if the search settles on the wrong one.\nBaud rate changes take effect after a restart.");
    note(pages[7], row[7] * step + 6, "The clock is kept through restarts. A GPS module (e.g. u-blox NEO-6M/M8N) with PPS sets it to\nwithin a few ms anywhere, no internet needed. GPS changes take effect after a restart.");
    note(pages[4], row[4] * step + 6, "For APRS mode, and for APRS on the FTX-1's SUB while FT runs (APRS on 2nd receiver).\nBeacons need the call-SSID and a position: GPS, the fixed position, or else the grid square.");
    note(pages[3], row[3] * step + 6, "Label = button name. In the text: {CALL} callsign box, {RST} Sent box (599 is sent as 5NN), {NAME} Name box,\n{MYCALL}, {GRID}, {REF}. The { } keys are on the 1# keyboard.");
    const int wy0 = row[6] * step;                      // Wi-Fi: the connection, then its buttons
    sWifi = label(pages[6], 0, wy0 + 8, f20, TXT, "");
    lv_obj_set_width(sWifi, pw);
    lv_label_set_long_mode(sWifi, LV_LABEL_LONG_MODE_WRAP);
    const int wb = wy0 + (TALL ? 130 : 64);
    button(pages[6], 0, wb, 230, 52, LV_SYMBOL_WIFI " Save + connect", onWifiConnect, nullptr, 0x1f6b45);
    button(pages[6], TALL ? 0 : 244, TALL ? wb + 62 : wb, 180, 52, "Disconnect", onWifiDisconnect);
    note(pages[6], wb + (TALL ? 128 : 66), "Leave a password box empty to keep the current password. The home network must be 2.4 GHz.\nHotspot name/password changes take effect after a restart; the home network is joined right away.");

    {   // Device
        lv_obj_t* pg = pages[8];
        auto slider = [&](int y, const char* name, int lo, int hi, lv_event_cb_t cb, lv_obj_t** val) {
            label(pg, 0, y + 10, f20, DIM, name);
            lv_obj_t* sl = lv_slider_create(pg);
            if (TALL) { lv_obj_set_pos(sl, 10, y + 44); lv_obj_set_size(sl, pw - 100, 24); }
            else { lv_obj_set_pos(sl, 200, y + 14); lv_obj_set_size(sl, 480, 24); }
            lv_slider_set_range(sl, lo, hi);
            lv_obj_set_style_bg_color(sl, C(LINE), LV_PART_MAIN);
            lv_obj_set_style_bg_color(sl, C(AMB), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(sl, C(TXT), LV_PART_KNOB);
            lv_obj_set_style_pad_all(sl, 8, LV_PART_KNOB);
            lv_obj_add_event_cb(sl, cb, LV_EVENT_VALUE_CHANGED, nullptr);
            lv_obj_add_event_cb(sl, cb, LV_EVENT_RELEASED, nullptr);
            *val = label(pg, TALL ? pw - 70 : 710, TALL ? y + 40 : y + 10, f20, TXT, "");
            return sl;
        };
        // y positions: wide / upright (one column, the page scrolls)
        auto Y = [](int wide, int tall) { return TALL ? tall : wide; };
        sBright = slider(0, "Brightness", 5, 100, onBright, &sBrightL);
        sContrast = slider(Y(62, 84), "Contrast", 50, 150, onContrast, &sContrastL);
        note(pg, Y(116, 172), "Brightness changes at once. Contrast (100 % = normal) applies after a restart.\nColour themes, meter styles and knobs: Display style (below).");
        sStor = label(pg, 0, Y(160, 250), f20, TXT, "");
        lv_obj_set_width(sStor, pw);
        lv_label_set_long_mode(sStor, LV_LABEL_LONG_MODE_WRAP);
        note(pg, Y(300, 440), "Logs go on a microSD card (FAT32) when one is in at start-up; anything logged in the board's\n"
                              "memory moves onto the card then. Files are named after the station callsign.");
        const int bw2 = TALL ? pw : 0;
        button(pg, 0, Y(356, 530), TALL ? bw2 : 260, 52, LV_SYMBOL_TRASH " Erase contact logs", onNuke, nullptr, 0x9a2a2a);
        button(pg, Y(280, 0), Y(356, 592), TALL ? bw2 : 300, 52, LV_SYMBOL_SD_CARD " Format microSD card", onSdFormat, nullptr, 0x9a2a2a);
        button(pg, Y(600, 0), Y(356, 654), TALL ? bw2 : 250, 52, LV_SYMBOL_IMAGE " Display style", onOpenStyle, nullptr);   // themes, meters, knobs
        button(pg, 0, Y(580, 716), TALL ? bw2 : 250, 52, LV_SYMBOL_LOOP " Orientation", onOpenOrient, nullptr);   // which way the board stands
        if (!TALL) button(pg, 270, 580, 290, 52, LV_SYMBOL_REFRESH " Restart the picture", onPicRestart, nullptr);   // upright: on the Orientation page
        auto swLabel = [&](lv_obj_t* l) { if (TALL) { lv_obj_set_width(l, pw - 86); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); } };
        sConsole = lv_switch_create(pg);
        lv_obj_set_pos(sConsole, 0, Y(428, 792));
        lv_obj_set_size(sConsole, 70, 36);
        lv_obj_set_style_bg_color(sConsole, C(LINE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sConsole, C(AMB), (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_event_cb(sConsole, onConsoleLog, LV_EVENT_VALUE_CHANGED, nullptr);
        swLabel(label(pg, 86, Y(434, 792), f20, TXT, "Console log (troubleshooting) to the card, kept 7 days"));
        sBetaN = lv_switch_create(pg);
        lv_obj_set_pos(sBetaN, 0, Y(476, 862));
        lv_obj_set_size(sBetaN, 70, 36);
        lv_obj_set_style_bg_color(sBetaN, C(LINE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sBetaN, C(AMB), (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_event_cb(sBetaN, onBetaNotice, LV_EVENT_VALUE_CHANGED, nullptr);
        swLabel(label(pg, 86, Y(482, 862), f20, TXT, "Beta release notice (new Betas too, not only Stable)"));
        sLogin = lv_switch_create(pg);
        lv_obj_set_pos(sLogin, 0, Y(524, 932));
        lv_obj_set_size(sLogin, 70, 36);
        lv_obj_set_style_bg_color(sLogin, C(LINE), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sLogin, C(AMB), (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_event_cb(sLogin, onLogin, LV_EVENT_VALUE_CHANGED, nullptr);
        sLoginL = label(pg, 86, Y(530, 932), f20, TXT, "Secure login (web page)");
        swLabel(sLoginL);
        button(pg, Y(580, 0), Y(580, 992), TALL ? pw : 220, 52, LV_SYMBOL_DOWNLOAD " Update firmware", onFwMenu, nullptr);
    }

    sKb = lv_keyboard_create(scrSettings);
    lv_keyboard_set_map(sKb, LV_KEYBOARD_MODE_USER_2, kCallKeys, kCallCtrl);
    lv_obj_set_size(sKb, W, SET_KB);
    lv_obj_align(sKb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(sKb, f20, 0);
    lv_obj_set_style_bg_color(sKb, C(PAN), 0);
    lv_obj_set_style_bg_color(sKb, C(PAN2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(sKb, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(sKb, C(LINE), (lv_style_selector_t)LV_PART_ITEMS | LV_STATE_CHECKED);     // control keys: no glaring white
    lv_obj_set_style_text_color(sKb, C(AMB), (lv_style_selector_t)LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sKb, onSettingsKbDone, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(sKb, onSettingsKbDone, LV_EVENT_CANCEL, nullptr);
    lv_obj_add_flag(sKb, LV_OBJ_FLAG_HIDDEN);
}

void refreshSettings(const App::UiState& s) {
    if (lv_screen_active() != scrSettings) return;
    bool noteOn = !noteText.empty() && (int32_t)(noteUntil - lv_tick_get()) > 0;
    setText(sStatus, noteOn ? noteText : s.status);
    setTextColor(sStatus, noteOn ? AMB : DIM);
    setText(sWifi, staText(s) + (s.wchipVer.empty() ? "" : "\nWi-Fi chip firmware: " + s.wchipVer));
    setTextColor(sWifi, s.staState == "connected" ? 0x3fcf8e : s.staState == "retrying" ? 0xff6b6b : TXT);
    setText(sStor, storText(s));
    setTextColor(sStor, s.left >= 0 && s.left < 200 ? 0xff6b6b : TXT);
}

// ---- periodic refresh ---------------------------------------------------------------------------
std::string hhmmss(int64_t ms) {
    long s = (long)((ms / 1000) % 86400);
    char b[12];
    snprintf(b, sizeof b, "%02ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
    return b;
}

void rebuildTable() {
    const size_t maxRows = 80;
    if (rows.size() > maxRows) rows.erase(rows.begin(), rows.begin() + (rows.size() - maxRows));
    lv_table_set_row_count(table, (uint32_t)rows.size());
    for (size_t r = 0; r < rows.size(); r++)
        for (int c = 0; c < 5; c++) {
            lv_table_set_cell_value(table, (uint32_t)r, c, rows[r].c[c].c_str());
            // one line per decode: a message wider than its column is cut, not wrapped onto a second line
            // (Bruce, 2027-01-01: one slot's line took two lines)
            lv_table_set_cell_ctrl(table, (uint32_t)r, c, LV_TABLE_CELL_CTRL_TEXT_CROP);
        }
    // Follow the newest line unless the operator touched the list in the last few seconds.
    if (lv_tick_elaps(lastTouchTick) > 8000) {
        lv_obj_update_layout(table);
        lv_obj_scroll_to_y(table, LV_COORD_MAX, LV_ANIM_OFF);
    }
}

int shownBright = -1;

// ---- APRS screen: map of heard stations (outlines from Natural Earth, built in), station list, messages ----
lv_obj_t *aTrailLbl = nullptr, *aTrailKey = nullptr;
lv_obj_t *aMapNote = nullptr, *aMapBtnLbl = nullptr, *scrAprs, *aCanvas, *aTabs, *aStaTable, *aMsgBox, *aMsgList, *aTo, *aText, *aKb, *aDetail, *aStatus, *aTitle, *aTxLbl, *aTxBtn, *aZoomLbl;
lv_obj_t* aPane[3];
lv_obj_t* aCallLbl[40];
uint16_t* aBuf = nullptr;
std::mutex aMapMtx;                                  // map handed over by mapfile.cpp (from the microSD card)
uint8_t *aMapPend = nullptr, *aMapExt = nullptr;
size_t aMapPendLen = 0, aMapExtLen = 0;
bool aMapPendSet = false;
int A_MAP_X = 0, A_MAP_Y = 112, A_MAP_W = 660, A_MAP_H = 488;   // set in buildAprsScreen (upright: full width)
const int kZoomKm[] = {25, 50, 100, 200, 400, 800, 1600};
int aZoom = 3, aTab = 0;
uint32_t aShownSeq = 0xffffffff;
int aShownZoom = -1;
uint32_t aLastDraw = 0;
std::string aSel;                                   // selected station
struct AprsDot { std::string call; int x, y; };
std::vector<AprsDot> aDots;
App::AprsView aView;
const char* kAprsTabs[] = {"Map", "Stations", "Messages", ""};

void aSetPx(int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < A_MAP_W && y < A_MAP_H) aBuf[y * A_MAP_W + x] = c; }
void aLine(int x0, int y0, int x1, int y1, uint16_t c) {           // Bresenham, clipped point by point
    if ((x0 < -2000 && x1 < -2000) || (x0 > 3000 && x1 > 3000) || (y0 < -2000 && y1 < -2000) || (y0 > 3000 && y1 > 3000)) return;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (int guard = 0; guard < 6000; guard++) {
        aSetPx(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
uint16_t c565(uint32_t rgb) { return (uint16_t)(((rgb >> 19) & 0x1f) << 11 | ((rgb >> 10) & 0x3f) << 5 | ((rgb >> 3) & 0x1f)); }

std::string ageText(int64_t utc) {
    int64_t s = (clk::utcMs() - utc) / 1000;
    char b[24];
    if (s < 60) snprintf(b, sizeof b, "%ds", (int)std::max<int64_t>(0, s));
    else if (s < 3600) snprintf(b, sizeof b, "%dm", (int)(s / 60));
    else snprintf(b, sizeof b, "%dh%02dm", (int)(s / 3600), (int)(s / 60 % 60));
    return b;
}

void aDrawMap() {
    if (!aBuf) return;
    const App::AprsView& v = aView;
    double clat = v.havePos ? v.lat : 39.8, clon = v.havePos ? v.lon : -98.6;     // no position yet: middle of the US
    if (!aSel.empty())
        for (const auto& s : v.st) if (std::string_view(s.call) == aSel && s.pos && !v.havePos) { clat = s.lat; clon = s.lon; }
    double km = kZoomKm[aZoom];
    double pxPerKm = (A_MAP_H / 2.0) / km, kx = 111.32 * cos(clat * M_PI / 180) * pxPerKm, ky = 110.57 * pxPerKm;
    int cx = A_MAP_W / 2, cy = A_MAP_H / 2;
    uint16_t bg = c565(0x0a1218), cCountry = c565(0x6b7f8c), cState = c565(0x3b4c58), cLake = c565(0x3a6f94), cCounty = c565(0x1f2a32), cRoad = c565(0x7a6040), cRoad2 = c565(0x4d4436), cGrid = c565(0x16222b);
    for (int i = 0; i < A_MAP_W * A_MAP_H; i++) aBuf[i] = bg;
    double dLat = (A_MAP_H / 2.0) / ky, dLon = (A_MAP_W / 2.0) / kx;
    // range rings every quarter of the zoom
    for (int r = 1; r <= 4; r++) {
        double rp = km * r / 4 * pxPerKm;
        for (int a = 0; a < 360; a += 2) {
            double t0 = a * M_PI / 180, t1 = (a + 2) * M_PI / 180;
            aLine(cx + (int)(rp * sin(t0)), cy - (int)(rp * cos(t0)), cx + (int)(rp * sin(t1)), cy - (int)(rp * cos(t1)), cGrid);
        }
    }
    auto toXY = [&](double la, double lo, int& x, int& y) {
        double d = lo - clon;
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        x = cx + (int)lround(d * kx);
        y = cy - (int)lround((la - clat) * ky);
    };
    int la0 = (int)((clat - dLat) * 1000) - 10, la1 = (int)((clat + dLat) * 1000) + 10;
    int lo0 = (int)((clon - dLon) * 1000) - 10, lo1 = (int)((clon + dLon) * 1000) + 10;
    // The map lives on the microSD card (RigDeck/map.rdm): fetched over Wi-Fi or copied there. Without it only the
    // rings and stations are drawn.
    for (int pass = 0; aMapExt && pass < 6; pass++)
        {
        // counties, roads, states, then lakes, then countries on top; counties and roads only when zoomed in
        static const int order[] = {mapdata::MC_COUNTY, mapdata::MC_ROAD2, mapdata::MC_ROAD, mapdata::MC_STATE, mapdata::MC_LAKE, mapdata::MC_COUNTRY};
        const uint8_t* md = aMapExt;
        size_t ml = aMapExtLen;
        int cls = order[pass];
        if (cls == mapdata::MC_COUNTY && km > 200) continue;
        if (cls == mapdata::MC_ROAD2 && km > 200) continue;
        if (cls == mapdata::MC_ROAD && km > 800) continue;
        uint16_t c = cls == mapdata::MC_STATE ? cState : cls == mapdata::MC_LAKE ? cLake : cls == mapdata::MC_COUNTY ? cCounty
                   : cls == mapdata::MC_ROAD ? cRoad : cls == mapdata::MC_ROAD2 ? cRoad2 : cCountry;
        mapdata::forEach(md, ml, la0, lo0, la1, lo1, [&](int, const int32_t* la, const int32_t* lo, int n) {
            int px, py;
            toXY(la[0] / 1000.0, lo[0] / 1000.0, px, py);
            for (int i = 1; i < n; i++) {
                int x, y;
                toXY(la[i] / 1000.0, lo[i] / 1000.0, x, y);
                aLine(px, py, x, y, c);
                px = x; py = y;
            }
        }, 1u << cls);
    }
    // our own beacons (Trail): a line along them, each one a dot: green = a digipeater repeated it back to us,
    // red = none was heard repeating it, grey = the newest (it may still be repeated)
    if (!v.trail.empty()) {
        int px = 0, py = 0;
        bool have = false;
        for (const auto& t : v.trail) {
            int x, y;
            toXY(t.lat, t.lon, x, y);
            if (have) aLine(px, py, x, y, c565(0x8a6f2a));
            px = x; py = y; have = true;
        }
        int64_t now = clk::utcMs();
        for (size_t i = 0; i < v.trail.size(); i++) {
            const auto& t = v.trail[i];
            int x, y;
            toXY(t.lat, t.lon, x, y);
            bool last = i + 1 == v.trail.size() && now - t.utc < 120000;
            uint16_t c = t.digi[0] ? c565(0x3fcf8e) : last ? c565(0x9aa5ad) : c565(0xe0503c);
            for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) if (dx * dx + dy * dy <= 5) aSetPx(x + dx, y + dy, c);
        }
    }
    // map tracking: this unit's GPS track (cyan) and the trails of the stations heard (green, to where they are now)
    if (v.tracking && v.track.size() > 1) {
        int px = 0, py = 0;
        for (size_t i = 0; i < v.track.size(); i++) {
            int x, y;
            toXY(v.track[i].lat, v.track[i].lon, x, y);
            if (i) { aLine(px, py, x, y, c565(0x3fb6cf)); aLine(px + 1, py, x + 1, y, c565(0x3fb6cf)); }
            px = x; py = y;
        }
    }
    for (const auto& s : v.st) {                                  // (the view carries trails only where they are wanted)
            if (!s.pos || s.trail.empty()) continue;
            uint16_t tc = s.tracked ? c565(0xe8a838) : c565(0x2f8a62);   // tracked calls: amber
            int px, py;
            toXY(s.trail[0].lat, s.trail[0].lon, px, py);
            for (size_t i = 1; i <= s.trail.size(); i++) {
                int x, y;
                if (i < s.trail.size()) toXY(s.trail[i].lat, s.trail[i].lon, x, y); else toXY(s.lat, s.lon, x, y);
                aLine(px, py, x, y, tc);
                if (s.tracked) aLine(px, py + 1, x, y + 1, tc);
                aSetPx(px, py - 1, tc); aSetPx(px, py + 1, tc);
                px = x; py = y;
            }
        }
    // stations
    aDots.clear();
    int nl = 0;
    for (const auto& s : v.st) {
        if (!s.pos) continue;
        int x, y;
        toXY(s.lat, s.lon, x, y);
        if (x < 3 || y < 3 || x >= A_MAP_W - 3 || y >= A_MAP_H - 3) continue;
        bool sel = std::string_view(s.call) == aSel;
        bool fresh = clk::utcMs() - s.utc < 30 * 60000;
        uint16_t c = sel ? c565(AMB) : fresh ? c565(0x3fcf8e) : c565(0x5d8a72);
        for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) if (dx * dx + dy * dy <= 10) aSetPx(x + dx, y + dy, c);
        aDots.push_back({sstr(s.call), x, y});
        if (nl < 40) {
            lv_obj_t* l = aCallLbl[nl++];
            lv_label_set_text(l, s.call.c_str());
            lv_obj_set_style_text_color(l, C(sel ? AMB : TXT), 0);
            lv_obj_set_pos(l, A_MAP_X + x + 6, A_MAP_Y + y - 9);
            lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int i = nl; i < 40; i++) lv_obj_add_flag(aCallLbl[i], LV_OBJ_FLAG_HIDDEN);
    if (v.havePos) {                                                          // own position: a gold cross
        uint16_t g = c565(AMB);
        aLine(cx - 8, cy, cx + 8, cy, g); aLine(cx, cy - 8, cx, cy + 8, g);
        aLine(cx - 8, cy + 1, cx + 8, cy + 1, g); aLine(cx + 1, cy - 8, cx + 1, cy + 8, g);
    }
    lv_obj_invalidate(aCanvas);
    char b[48];
    snprintf(b, sizeof b, "%d km", kZoomKm[aZoom]);
    setText(aZoomLbl, b);
}

lv_obj_t *aTrackBtn = nullptr, *aTrackLbl = nullptr;
void aShowDetail();
void onAprsTrack(lv_event_t*) {                                     // Track call / Stop tracking (the selected station)
    if (aSel.empty()) return;
    bool tr = false;
    for (const auto& s : aView.st) if (std::string_view(s.call) == aSel) tr = s.tracked;
    cmd("aprstrack", {{"c", aSel}, {"on", tr ? "0" : "1"}});
    aShownSeq = 0xffffffff;                                         // the map and the detail again
}
lv_obj_t *aMsgTable = nullptr, *aMsgDel = nullptr, *aBoxBtn[2] = {}, *aBoxLbl[2] = {};
int aBox = 0;                                                       // 0 inbox, 1 outbox
uint32_t aMsgSel = 0;                                               // the chosen message (its number), 0 none
std::vector<uint32_t> aMsgRows;
void aFillMailbox();
void aShowDetail() {
    std::string t;
    for (const auto& s : aView.st)
        if (std::string_view(s.call) == aSel) {
            char b[160];
            t = sstr(s.call) + (s.tracked ? "  (tracked)\n" : "\n");
            if (s.pos) {
                snprintf(b, sizeof b, "%.4f %c  %.4f %c\n", fabs(s.lat), s.lat >= 0 ? 'N' : 'S', fabs(s.lon), s.lon >= 0 ? 'E' : 'W');
                t += b;
                if (s.km >= 0) { snprintf(b, sizeof b, "%.1f km, %d\xc2\xb0\n", s.km, s.brg); t += b; }
            } else t += "no position\n";
            t += "heard " + ageText(s.utc) + " ago, " + std::to_string(s.heard) + "x\n";
            if (!s.comment.empty()) t += sstr(std::string_view(s.comment).substr(0, 120)) + "\n";
            if (!s.path.empty()) t += "via " + sstr(std::string_view(s.path).substr(0, 80));
        }
    bool sel = !t.empty(), tr = false;
    for (const auto& s : aView.st) if (std::string_view(s.call) == aSel) tr = s.tracked;
    if (t.empty()) t = aView.st.empty() ? "No stations heard yet." : "Tap a station on the map or in the list.";
    setText(aDetail, t);
    if (aTrackBtn) {
        if (sel) lv_obj_remove_flag(aTrackBtn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(aTrackBtn, LV_OBJ_FLAG_HIDDEN);
        setText(aTrackLbl, tr ? "Stop tracking" : "Track call");
    }
}

void aFillLists() {
    const App::AprsView& v = aView;
    int n = (int)std::min<size_t>(v.st.size(), 100);
    lv_table_set_row_count(aStaTable, (uint32_t)n + 1);
    lv_table_set_cell_value(aStaTable, 0, 0, "Call");
    lv_table_set_cell_value(aStaTable, 0, 1, "km");
    lv_table_set_cell_value(aStaTable, 0, 2, "Dir");
    lv_table_set_cell_value(aStaTable, 0, 3, "Heard");
    lv_table_set_cell_value(aStaTable, 0, 4, "Comment");
    for (int i = 0; i < n; i++) {
        const auto& s = v.st[i];
        char k[16] = "", d[8] = "";
        if (s.km >= 0) { snprintf(k, sizeof k, "%.0f", s.km); snprintf(d, sizeof d, "%d", s.brg); }
        lv_table_set_cell_value(aStaTable, i + 1, 0, s.call.c_str());
        lv_table_set_cell_value(aStaTable, i + 1, 1, k);
        lv_table_set_cell_value(aStaTable, i + 1, 2, d);
        lv_table_set_cell_value(aStaTable, i + 1, 3, ageText(s.utc).c_str());
        lv_table_set_cell_value(aStaTable, i + 1, 4, sstr(std::string_view(s.comment).substr(0, 40)).c_str());
    }
    aFillMailbox();
}

// The APRS mailbox (1.1.79-beta): Inbox / Outbox, newest first; tap a message to choose it (and answer it: the
// To field), Delete takes it out of the box, Delete all empties the box, Email sends the box (Settings, Log, Email).
void aFillMailbox() {
    const App::AprsView& v = aView;
    int nIn = 0, nOut = 0;
    for (const auto& m : v.msgs) (m.out ? nOut : nIn)++;
    char b[40];
    snprintf(b, sizeof b, "Inbox (%d)", nIn);
    setText(aBoxLbl[0], b);
    snprintf(b, sizeof b, "Outbox (%d)", nOut);
    setText(aBoxLbl[1], b);
    for (int i = 0; i < 2; i++) lv_obj_set_style_bg_color(aBoxBtn[i], C(i == aBox ? 0x1f6b45 : 0x24323c), 0);
    aMsgRows.clear();
    bool selThere = false;
    for (auto it = v.msgs.rbegin(); it != v.msgs.rend(); ++it) if (it->out == (aBox == 1)) { aMsgRows.push_back(it->n); if (it->n == aMsgSel) selThere = true; }
    if (!selThere) aMsgSel = 0;
    lv_table_set_row_count(aMsgTable, (uint32_t)std::max<size_t>(1, aMsgRows.size()));
    if (aMsgRows.empty()) {
        lv_table_set_cell_value(aMsgTable, 0, 0, "");
        lv_table_set_cell_value(aMsgTable, 0, 1, aBox ? "No messages sent." : "No messages received.");
    }
    size_t r = 0;
    for (auto it = v.msgs.rbegin(); it != v.msgs.rend(); ++it) {
        if (it->out != (aBox == 1)) continue;
        time_t t = (time_t)(it->utc / 1000);
        struct tm tm;
        gmtime_r(&t, &tm);
        char d[24];
        snprintf(d, sizeof d, "%02d/%02d %02d:%02dZ", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        std::string m = (it->n == aMsgSel ? LV_SYMBOL_RIGHT " " : "") + (it->out ? "to " + it->to : it->from) + ": " + it->text;
        if (it->out) m += it->acked ? "  [received]" : it->tries >= 3 ? "  [no answer]" : "  [sent " + std::to_string(it->tries) + "/3]";
        lv_table_set_cell_value(aMsgTable, (uint32_t)r, 0, d);
        lv_table_set_cell_value(aMsgTable, (uint32_t)r, 1, m.c_str());
        r++;
    }
    if (aMsgSel) lv_obj_remove_state(aMsgDel, LV_STATE_DISABLED); else lv_obj_add_state(aMsgDel, LV_STATE_DISABLED);
}
void onAprsBox(lv_event_t* e) {
    aBox = (int)(intptr_t)lv_event_get_user_data(e);
    aMsgSel = 0;
    aFillMailbox();
}
void onAprsMsgTap(lv_event_t* e) {
    uint32_t r, c;
    lv_table_get_selected_cell((lv_obj_t*)lv_event_get_target(e), &r, &c);
    if (r == LV_TABLE_CELL_NONE || r >= aMsgRows.size()) return;
    aMsgSel = aMsgRows[r];
    for (const auto& m : aView.msgs)
        if (m.n == aMsgSel) lv_textarea_set_text(aTo, (m.out ? m.to : m.from).c_str());   // ready to answer
    aFillMailbox();
}
// Share (1.1.79-beta, Wayne): the touch screen cannot open a phone's share menu, so it starts the secure page and
// shows its address as a QR code; the phone opens it (#share;w=...), and one tap there opens the share menu.
struct ShareUi { lv_obj_t* box = nullptr; lv_obj_t* qr = nullptr; lv_obj_t* txt = nullptr; lv_timer_t* t = nullptr; std::string what; int ticks = 0; };
ShareUi g_share;
void shareClose(lv_event_t*) {
    if (g_share.t) lv_timer_delete(g_share.t);
    if (g_share.box) lv_obj_delete(g_share.box);
    g_share = ShareUi();
}
void shareTick(lv_timer_t*) {
    std::string err;
    int st = ui_https_state_fn ? ui_https_state_fn(&err) : -1;
    if (st == 0 && ++g_share.ticks < 40) return;
    lv_timer_delete(g_share.t);
    g_share.t = nullptr;
    if (st != 1) { setText(g_share.txt, "The secure page did not start" + (err.empty() ? std::string(".") : ": " + err)); return; }
    App::StaStatus ss = g_app->staStatus();
    bool home = ss.state == "connected" && !ss.ip.empty();
    std::string ip = home ? ss.ip : "192.168.4.1";
    std::string url = "https://" + ip + "/#share;w=" + g_share.what;
#if LV_USE_QRCODE
    lv_qrcode_update(g_share.qr, url.data(), (uint32_t)url.size());
    lv_obj_remove_flag(g_share.qr, LV_OBJ_FLAG_HIDDEN);
#endif
    setText(g_share.txt, std::string("Scan it with the phone's camera") + (home ? " (on " + ss.ssid + ")" : " (on RigDeck's hotspot)") +
                         ", or open\n" + url.substr(0, url.find('#')) + "\nThe first time, accept the browser's warning about the certificate. "
                         "Then tap Share there. The secure page stops by itself when done.");
}
void shareOpen(const char* what, const char* title) {
    if (g_share.box) return;
    if (!ui_https_start_fn) { note("Share from the web page"); return; }
    ui_https_start_fn();
    g_share.what = what;
    lv_obj_t* b = lv_obj_create(lv_layer_top());
    g_share.box = b;
    lv_obj_set_size(b, TALL ? 560 : 620, TALL ? 660 : 440);   // upright: the text under the QR code
    lv_obj_center(b);
    lv_obj_set_style_bg_color(b, C(PAN), 0);
    lv_obj_set_style_border_color(b, C(LINE), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    label(b, 8, 4, &lv_font_montserrat_20, AMB, (std::string(LV_SYMBOL_UPLOAD "  Share the ") + title).c_str());
#if LV_USE_QRCODE
    g_share.qr = lv_qrcode_create(b);
    lv_qrcode_set_size(g_share.qr, 240);
    lv_qrcode_set_dark_color(g_share.qr, lv_color_black());
    lv_qrcode_set_light_color(g_share.qr, lv_color_white());
    lv_obj_set_style_border_color(g_share.qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(g_share.qr, 8, 0);
    lv_obj_set_pos(g_share.qr, TALL ? 142 : 8, 48);
    lv_obj_add_flag(g_share.qr, LV_OBJ_FLAG_HIDDEN);
#endif
    g_share.txt = label(b, TALL ? 12 : 276, TALL ? 320 : 48, &lv_font_montserrat_16, TXT, "Starting the secure page ...");
    lv_obj_set_width(g_share.txt, TALL ? 520 : 300);
    lv_label_set_long_mode(g_share.txt, LV_LABEL_LONG_MODE_WRAP);
    button(b, TALL ? 360 : 420, TALL ? 570 : 350, 160, 52, "Close", shareClose);
    g_share.t = lv_timer_create(shareTick, 500, nullptr);
}
void onShareLog(lv_event_t*) { shareOpen("log", "current log"); }
void onShareBox(lv_event_t*);
void onShareBox(lv_event_t*) { shareOpen(aBox ? "aprsout" : "aprsin", aBox ? "APRS outbox" : "APRS inbox"); }
void onAprsMsgDel(lv_event_t*) {
    if (!aMsgSel) return;
    if (cmd("aprsdel", {{"n", num((int)aMsgSel)}})) { aMsgSel = 0; aShownSeq = 0xffffffff; }
}
void onAprsMsgDelAll(lv_event_t*) {
    int k = 0;
    for (const auto& m : aView.msgs) if (m.out == (aBox == 1)) k++;
    if (!k) { note(aBox ? "The outbox is empty" : "The inbox is empty"); return; }
    confirm(aBox ? "Delete the outbox" : "Delete the inbox",
            "Take all " + std::to_string(k) + " messages out of the " + (aBox ? "outbox" : "inbox") +
            "?\nThey stay in the APRS log files on the card.", "Delete all", "aprsdel", {{"box", aBox ? "out" : "in"}});
}
lv_timer_t* aMailTimer = nullptr;
int aMailTicks = 0;
void onAprsMsgMail(lv_event_t*) {
    if (!ui_mail_fn) { note("Email it from the web page"); return; }
    ui_mail_fn(aBox ? "aprsout" : "aprsin");
    mailWatch();
}
void mailWatch() {
    aMailTicks = 0;
    if (!aMailTimer)
        aMailTimer = lv_timer_create([](lv_timer_t* t) {             // how the email goes, on the status line
            bool busy = false;
            std::string s = ui_mail_status_fn ? ui_mail_status_fn(&busy) : "";
            if (!s.empty()) note(s);
            if ((!busy && aMailTicks > 0) || ++aMailTicks > 120) { lv_timer_delete(t); aMailTimer = nullptr; }
        }, 1000, nullptr);
}

void aRefresh() {
    {
        std::lock_guard<std::mutex> lk(aMapMtx);
        if (aMapPendSet) {
            free(aMapExt);
            aMapExt = aMapPend; aMapExtLen = aMapPendLen;
            aMapPend = nullptr; aMapPendSet = false;
            aShownSeq = 0xffffffff;
            if (g_app) g_app->logLine(aMapExt ? "APRS map: touch screen now draws the map" : "APRS map: no map (removed)");
            if (aMapNote) setText(aMapNote, aMapExt ? "Rings: quarters of the range. Map: Natural Earth 1:10m." : "No map yet: tap Get map (needs Wi-Fi with internet), or copy rigdeck-map.rdm into the RigDeck folder on the card.");
        }
    }
    if (lv_screen_active() != scrAprs) return;
    {
        std::string ms = ui_map_status_fn ? ui_map_status_fn() : std::string();
        setText(aMapNote, !ms.empty() ? ms : aMapExt ? "Rings: quarters of the range. Map: Natural Earth 1:10m."
                                                    : "No map yet: tap Get map (needs Wi-Fi with internet), or copy rigdeck-map.rdm into the RigDeck folder on the card.");
        setText(aMapBtnLbl, aMapExt ? "Update map" : "Get map");
    }
    App::AprsView st = g_app->aprsView(false);
    char b[200];
    bool onSub = g_app->mode() != DM_APRS;                             // APRS on the second receiver, FT on MAIN
    snprintf(b, sizeof b, "APRS  %s  %u.%03u MHz%s%s", st.me.empty() ? "(set your callsign)" : st.me.c_str(), (unsigned)(st.freq / 1000000),
             (unsigned)(st.freq / 1000 % 1000), onSub ? (g_app->cfg.aprsSub == 2 ? " on SUB" : " on SUB, receive") : "",
             g_app->cfg.rigName.empty() || onSub ? "" : ("   " + g_app->cfg.rigName).c_str());
    if (onSub != lv_obj_has_flag(aTxBtn, LV_OBJ_FLAG_HIDDEN)) {      // Enable TX there is FT's: not on this screen
        if (onSub) lv_obj_add_flag(aTxBtn, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(aTxBtn, LV_OBJ_FLAG_HIDDEN);
    }
    setText(aTitle, b);
    std::string t = st.dcd ? "Channel busy" : "Channel clear";
    if (st.queued) t += ", " + std::to_string(st.queued) + " to send";
    if (!st.havePos) t += ".  No position: set a grid or GPS";
    else if (st.nextS >= 0) { snprintf(b, sizeof b, ".  Next beacon %d:%02d", st.nextS / 60, st.nextS % 60); t += b; }
    else t += ".  Position: " + st.src;
    setText(aStatus, t);
    setText(aTxLbl, st.txEn ? "TX enabled" : "Enable TX");
    lv_obj_set_style_bg_color(aTxBtn, C(st.txEn ? 0x1f6b45 : PAN2), 0);
    bool redraw = st.seq != aShownSeq || aZoom != aShownZoom || lv_tick_elaps(aLastDraw) > 15000;
    if (!redraw) return;
    aView = g_app->aprsView(true);
    aShownSeq = aView.seq;
    aShownZoom = aZoom;
    aLastDraw = lv_tick_get();
    if (aTab == 0) aDrawMap();
    aFillLists();
    aShowDetail();
}

extern lv_obj_t* cnBox;
void aSelectTab(int t) {
    aTab = t;
    matrixCheck(aTabs, 3, t);
    for (int i = 0; i < 3; i++) {
        if (i == t) lv_obj_remove_flag(aPane[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(aPane[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 40; i++) if (t != 0) lv_obj_add_flag(aCallLbl[i], LV_OBJ_FLAG_HIDDEN);
    if (t != 2) lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN);
    if (t != 2 && cnBox) lv_obj_add_flag(cnBox, LV_OBJ_FLAG_HIDDEN);
    aShownSeq = 0xffffffff;
}
void onAprsTab(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < 3) aSelectTab((int)id);
}
void onOpenAprs(lv_event_t*) {
    aShownSeq = 0xffffffff;
    lv_screen_load(scrAprs);
    aSelectTab(aTab);
    aRefresh();
}
void onCloseAprs(lv_event_t*) { lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN); lv_screen_load(scrMain); }
void onAprsZoom(lv_event_t* e) {
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    aZoom = std::max(0, std::min((int)(sizeof kZoomKm / sizeof kZoomKm[0]) - 1, aZoom + d));
    aRefresh();
}
void onAprsMapTap(lv_event_t* e) {
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int x = p.x - A_MAP_X, y = p.y - A_MAP_Y, best = 30 * 30;
    std::string pick;
    for (const auto& d : aDots) { int dd = (d.x - x) * (d.x - x) + (d.y - y) * (d.y - y); if (dd < best) { best = dd; pick = d.call; } }
    aSel = pick;
    aShownSeq = 0xffffffff;
    aRefresh();
    (void)e;
}
void onAprsStaTap(lv_event_t* e) {
    uint32_t r, c;
    lv_table_get_selected_cell((lv_obj_t*)lv_event_get_target(e), &r, &c);
    if (r == LV_TABLE_CELL_NONE || r == 0) return;
    const char* call = lv_table_get_cell_value(aStaTable, r, 0);
    if (call && *call) { aSel = call; lv_textarea_set_text(aTo, call); aShowDetail(); }
}
void aTrailShow() {
    bool on = g_app->cfg.aprsTrail;
    setText(aTrailLbl, on ? "Trail on" : "Trail off");
    if (on) lv_obj_remove_flag(aTrailKey, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(aTrailKey, LV_OBJ_FLAG_HIDDEN);
}
void onAprsTrail(lv_event_t*) {                                   // show / hide the trail of our own beacons
    cmd("set", {{"aprsTrail", g_app->cfg.aprsTrail ? "0" : "1"}});
    aTrailShow();
    aShownSeq = 0xffffffff;
    aRefresh();
}
void onAprsBeacon(lv_event_t*) { if (cmd("aprsbeacon")) note("APRS: position beacon queued"); }
// The last minute of received audio to the card (App::audioSave): downloaded or shared from the web page's file list.
void onAudSave(lv_event_t*) {
    if (!g_app) return;
    std::string r = g_app->command("audsave", {});
    size_t p = r.find("\"file\":\"");
    if (p != std::string::npos) note("Saved " + r.substr(p + 8, r.find('"', p + 8) - p - 8) + ": on the web page, Device, log files");
    else if ((p = r.find("\"err\":\"")) != std::string::npos) note(r.substr(p + 7, r.find('"', p + 7) - p - 7));
}
void onAprsField(lv_event_t* e) {
    lv_obj_t* ta = (lv_obj_t*)lv_event_get_target(e);
    lv_keyboard_set_textarea(aKb, ta);
    lv_keyboard_set_mode(aKb, ta == aTo ? LV_KEYBOARD_MODE_TEXT_UPPER : LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_obj_remove_flag(aKb, LV_OBJ_FLAG_HIDDEN);
}
void onAprsSend(lv_event_t*) {
    std::string to = lv_textarea_get_text(aTo), text = lv_textarea_get_text(aText);
    for (auto& ch : to) ch = (char)toupper((unsigned char)ch);
    if (cmd("aprsmsg", {{"to", to}, {"text", text}})) {
        lv_textarea_set_text(aText, "");
        lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN);
        note("APRS: message to " + to + " queued");
        aShownSeq = 0xffffffff;
    }
}
// Canned messages (Settings aset1..8): groups along the top, a group's messages below; a tap puts it in the text box.
lv_obj_t *cnBox = nullptr, *cnGrp[8], *cnGrpLbl[8], *cnMsg[10], *cnMsgLbl[10], *cnNote;
int cnOn = 1;
void cannedShow() {
    const Settings& c = g_app->cfg;
    if (c.asetName(cnOn).empty()) for (int i = 1; i <= Settings::kAsets; i++) if (!c.asetName(i).empty()) { cnOn = i; break; }
    for (int i = 0; i < 8; i++) {
        std::string n = c.asetName(i + 1);
        if (n.empty()) { lv_obj_add_flag(cnGrp[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(cnGrp[i], LV_OBJ_FLAG_HIDDEN);
        setText(cnGrpLbl[i], n);
        setBg(cnGrp[i], i + 1 == cnOn ? 0x1f6b45 : PAN2);
    }
    std::vector<std::string> m = c.asetMsgs(cnOn);
    for (int i = 0; i < 10; i++) {
        if (i >= (int)m.size()) { lv_obj_add_flag(cnMsg[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(cnMsg[i], LV_OBJ_FLAG_HIDDEN);
        setText(cnMsgLbl[i], m[i]);
    }
    setText(cnNote, m.empty() ? "No messages in this group: add them on the web page, Settings, APRS." : "");
}
void onCannedOpen(lv_event_t*) {
    lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN);
    cnOn = g_app->cfg.asetOn;
    cannedShow();
    lv_obj_move_foreground(cnBox);                              // over the message list (made after it)
    lv_obj_remove_flag(cnBox, LV_OBJ_FLAG_HIDDEN);
}
void onCannedClose(lv_event_t*) { lv_obj_add_flag(cnBox, LV_OBJ_FLAG_HIDDEN); }
void onCannedGrp(lv_event_t* e) {
    cnOn = (int)(intptr_t)lv_event_get_user_data(e);
    if (cnOn != g_app->cfg.asetOn) cmd("set", {{"asetOn", std::to_string(cnOn)}});
    cannedShow();
}
void onCannedMsg(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    std::vector<std::string> m = g_app->cfg.asetMsgs(cnOn);
    if (i < (int)m.size()) lv_textarea_set_text(aText, m[i].c_str());
    lv_obj_add_flag(cnBox, LV_OBJ_FLAG_HIDDEN);
}
void cannedBuild() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    cnBox = box(aPane[2], 0, 0, A_MAP_W, A_MAP_H, BG);
    lv_obj_add_flag(cnBox, LV_OBJ_FLAG_HIDDEN);
    label(cnBox, 10, 16, f20, TXT, "Canned messages");
    button(cnBox, A_MAP_W - 112, 6, 102, 46, "Close", onCannedClose);
    const int gw = (A_MAP_W - 20 - 3 * 6) / 4;
    for (int i = 0; i < 8; i++) {
        cnGrp[i] = button(cnBox, 10 + (i % 4) * (gw + 6), 60 + (i / 4) * 50, gw, 44, "", onCannedGrp, &cnGrpLbl[i]);
        lv_obj_remove_event_cb(cnGrp[i], onCannedGrp);
        lv_obj_add_event_cb(cnGrp[i], onCannedGrp, LV_EVENT_CLICKED, (void*)(intptr_t)(i + 1));
        lv_obj_set_style_text_font(cnGrpLbl[i], f16, 0);
    }
    // two columns of five, as tall as there is room for (finger-sized)
    const int top = 60 + 2 * 50 + 6, mh = std::min(52, (A_MAP_H - top - 6) / 5 - 6), cw = (A_MAP_W - 28) / 2;
    for (int i = 0; i < 10; i++) {
        cnMsg[i] = button(cnBox, 10 + (i / 5) * (cw + 8), top + (i % 5) * (mh + 6), cw, mh, "", onCannedMsg, &cnMsgLbl[i], 0x16222b);
        lv_obj_remove_event_cb(cnMsg[i], onCannedMsg);
        lv_obj_add_event_cb(cnMsg[i], onCannedMsg, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        lv_obj_set_style_text_font(cnMsgLbl[i], f16, 0);
        lv_label_set_long_mode(cnMsgLbl[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_width(cnMsgLbl[i], cw - 16);
        lv_obj_align(cnMsgLbl[i], LV_ALIGN_LEFT_MID, 4, 0);
    }
    cnNote = label(cnBox, 10, top + 8, f16, DIM, "");
}
void onAprsKb(lv_event_t* e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN);
}
void onAprsGetMap(lv_event_t*) {                 // the board downloads the map from the RigDeck site
    if (!ui_map_fetch_fn) { note("Get the map on the web page: Settings, APRS"); return; }
    ui_map_fetch_fn();
    aRefresh();
}
void onAprsMsgTo(lv_event_t*) {                                   // "Message" in the detail panel
    if (aSel.empty()) return;
    lv_textarea_set_text(aTo, aSel.c_str());
    aSelectTab(2);
}

void buildAprsScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrAprs = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrAprs, C(BG), 0);
    lv_obj_set_style_bg_opa(scrAprs, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrAprs, LV_OBJ_FLAG_SCROLLABLE);
    // Upright (TALL): the TX buttons on a second header row; the map across the screen with the details under it.
    const int headH = TALL ? 122 : 64, r2 = TALL ? 66 : 8;
    A_MAP_Y = headH + stripH() + 48;
    A_MAP_W = TALL ? W : 660;
    A_MAP_H = TALL ? 540 : H - A_MAP_Y;
    lv_obj_t* head = box(scrAprs, 0, 0, W, headH, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseAprs);
    aTitle = label(head, 126, 6, f20, AMB, "");
    aStatus = label(head, 126, 36, f16, DIM, "");
    if (TALL) { lv_obj_set_width(aStatus, W - 136); dotsMode(aStatus); }
    aTxBtn = button(head, TALL ? 10 : 616, r2, TALL ? 190 : 150, 48, "Enable TX", onTxEn, &aTxLbl);
    button(head, TALL ? 208 : 774, r2, TALL ? 180 : 110, 48, "HALT TX", onHalt, nullptr, 0x7a2020);
    lv_obj_t* lb;
    button(head, TALL ? 396 : 892, r2, TALL ? W - 406 : 122, 48, "Beacon now", onAprsBeacon, &lb);
    lv_obj_set_style_text_font(lb, f16, 0);
    meterStrip(scrAprs, headH, stripH());
    aTabs = matrix(scrAprs, 10, headH + stripH() + 4, 400, 40, kAprsTabs, onAprsTab);
    button(scrAprs, 418, headH + stripH() + 4, TALL ? W - 428 : 234, 40, "Save last minute of audio", onAudSave, &lb);
    lv_obj_set_style_text_font(lb, f16, 0);
    lv_buttonmatrix_set_button_ctrl_all(aTabs, LV_BUTTONMATRIX_CTRL_CHECKABLE);
    lv_buttonmatrix_set_one_checked(aTabs, true);

    // map pane
    aPane[0] = box(scrAprs, A_MAP_X, A_MAP_Y, A_MAP_W, A_MAP_H, BG);
    aBuf = (uint16_t*)malloc((size_t)A_MAP_W * A_MAP_H * sizeof(uint16_t));
    aCanvas = lv_canvas_create(aPane[0]);
    if (aBuf) {
        for (int i = 0; i < A_MAP_W * A_MAP_H; i++) aBuf[i] = 0;
        lv_canvas_set_buffer(aCanvas, aBuf, A_MAP_W, A_MAP_H, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_set_pos(aCanvas, 0, 0);
    lv_obj_add_flag(aCanvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(aCanvas, onAprsMapTap, LV_EVENT_CLICKED, nullptr);
    for (int i = 0; i < 40; i++) {
        aCallLbl[i] = label(scrAprs, 0, 0, f16, TXT, "");
        lv_obj_add_flag(aCallLbl[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(aCallLbl[i], LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t* b = button(aPane[0], A_MAP_W - 62, 8, 52, 48, LV_SYMBOL_PLUS, onAprsZoom);
    lv_obj_remove_event_cb(b, onAprsZoom);
    lv_obj_add_event_cb(b, onAprsZoom, LV_EVENT_CLICKED, (void*)(intptr_t)-1);
    b = button(aPane[0], A_MAP_W - 62, 62, 52, 48, LV_SYMBOL_MINUS, onAprsZoom);
    lv_obj_remove_event_cb(b, onAprsZoom);
    lv_obj_add_event_cb(b, onAprsZoom, LV_EVENT_CLICKED, (void*)(intptr_t)1);
    aZoomLbl = label(aPane[0], A_MAP_W - 92, 116, f16, DIM, "");
    b = button(aPane[0], A_MAP_W - 122, 142, 112, 44, "Trail", onAprsTrail, &aTrailLbl);
    lv_obj_set_style_text_font(aTrailLbl, f16, 0);
    aTrailKey = label(aPane[0], A_MAP_W - 172, 192, f16, DIM, "own beacons:\ngreen = repeated\nred = not heard");
    lv_obj_set_width(aTrailKey, 162);
    lv_obj_set_style_text_align(aTrailKey, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_bg_color(aTrailKey, C(PAN), 0);                // on a backing, so station names under it stay apart
    lv_obj_set_style_bg_opa(aTrailKey, LV_OPA_80, 0);
    lv_obj_set_style_pad_all(aTrailKey, 4, 0);
    lv_obj_set_style_radius(aTrailKey, 6, 0);
    aTrailShow();
    aMapNote = label(aPane[0], 8, A_MAP_H - 46, f16, DIM, aMapExt ? "Rings: quarters of the range. Map: Natural Earth 1:10m." : "No map yet: tap Get map (needs Wi-Fi with internet), or copy rigdeck-map.rdm into the RigDeck folder on the card.");
    lv_obj_set_width(aMapNote, A_MAP_W - 16);
    lv_label_set_long_mode(aMapNote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(aMapNote, 42);
    lv_obj_set_style_text_align(aMapNote, LV_TEXT_ALIGN_LEFT, 0);

    // stations pane
    aPane[1] = box(scrAprs, 0, A_MAP_Y, A_MAP_W, A_MAP_H, BG);
    aStaTable = lv_table_create(aPane[1]);
    lv_obj_set_pos(aStaTable, 0, 0);
    lv_obj_set_size(aStaTable, A_MAP_W, A_MAP_H);
    lv_table_set_column_count(aStaTable, 5);
    static const int cw[5] = {130, 62, 56, 82, A_MAP_W - 130 - 62 - 56 - 82 - 12};
    for (int c = 0; c < 5; c++) lv_table_set_column_width(aStaTable, c, cw[c]);
    lv_obj_set_style_bg_color(aStaTable, C(0x0b1014), 0);
    lv_obj_set_style_border_width(aStaTable, 0, 0);
    lv_obj_set_style_text_font(aStaTable, f16, LV_PART_ITEMS);
    lv_obj_set_style_text_color(aStaTable, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(aStaTable, C(0x0b1014), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(aStaTable, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(aStaTable, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(aStaTable, 5, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(aStaTable, 6, LV_PART_ITEMS);
    lv_obj_add_event_cb(aStaTable, onAprsStaTap, LV_EVENT_VALUE_CHANGED, nullptr);

    // messages pane
    aPane[2] = box(scrAprs, 0, A_MAP_Y, A_MAP_W, A_MAP_H, BG);
    auto field = [&](int x, int w, const char* hint, int max) {
        lv_obj_t* ta = lv_textarea_create(aPane[2]);
        lv_obj_set_pos(ta, x, 6);
        lv_obj_set_size(ta, w, 52);
        lv_textarea_set_one_line(ta, true);
        lv_textarea_set_max_length(ta, (uint32_t)max);
        lv_textarea_set_placeholder_text(ta, hint);
        lv_obj_set_style_text_font(ta, f20, 0);
        lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
        lv_obj_set_style_text_color(ta, C(TXT), 0);
        lv_obj_set_style_border_color(ta, C(LINE), 0);
        lv_obj_set_style_border_width(ta, 2, 0);
        lv_obj_add_event_cb(ta, onAprsField, LV_EVENT_CLICKED, nullptr);
        return ta;
    };
    aTo = field(10, 160, "To (call-SSID)", 9);
    aText = field(178, A_MAP_W - 298 - 104, "Message (67 characters)", 67);
    {
        lv_obj_t* cl;
        button(aPane[2], A_MAP_W - 112 - 104, 6, 98, 52, "Canned", onCannedOpen, &cl);
        lv_obj_set_style_text_font(cl, f16, 0);
    }
    button(aPane[2], A_MAP_W - 112, 6, 102, 52, "Send", onAprsSend, nullptr, 0x1f6b45);
    // the mailbox
    for (int i = 0; i < 2; i++) {
        aBoxBtn[i] = button(aPane[2], 10 + i * 118, 66, 112, 46, i ? "Outbox" : "Inbox", onAprsBox, &aBoxLbl[i]);
        lv_obj_remove_event_cb(aBoxBtn[i], onAprsBox);
        lv_obj_add_event_cb(aBoxBtn[i], onAprsBox, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        lv_obj_set_style_text_font(aBoxLbl[i], f16, 0);
    }
    lv_obj_t* dl;
    aMsgDel = button(aPane[2], 248, 66, 92, 46, "Delete", onAprsMsgDel, &dl, 0x6b2a24);
    lv_obj_set_style_text_font(dl, f16, 0);
    button(aPane[2], 346, 66, 104, 46, "Delete all", onAprsMsgDelAll, &dl, 0x4a2420);
    lv_obj_set_style_text_font(dl, f16, 0);
    const int ey = TALL ? 118 : 66, ex = TALL ? 10 - 456 : 0;   // upright: Email and Share on a row of their own
    button(aPane[2], ex + 456, ey, TALL ? 140 : 96, 46, LV_SYMBOL_ENVELOPE " Email", onAprsMsgMail, &dl);
    lv_obj_set_style_text_font(dl, f16, 0);
    button(aPane[2], TALL ? 158 : 558, ey, TALL ? 140 : 92, 46, LV_SYMBOL_UPLOAD " Share", onShareBox, &dl);
    lv_obj_set_style_text_font(dl, f16, 0);
    cannedBuild();
    aMsgTable = lv_table_create(aPane[2]);
    lv_obj_set_pos(aMsgTable, 10, ey + 54);
    lv_obj_set_size(aMsgTable, A_MAP_W - 20, A_MAP_H - ey - 62);
    lv_table_set_column_count(aMsgTable, 2);
    lv_table_set_column_width(aMsgTable, 0, 118);
    lv_table_set_column_width(aMsgTable, 1, A_MAP_W - 20 - 118 - 12);
    lv_obj_set_style_bg_color(aMsgTable, C(0x0b1014), 0);
    lv_obj_set_style_border_width(aMsgTable, 0, 0);
    lv_obj_set_style_text_font(aMsgTable, f16, LV_PART_ITEMS);
    lv_obj_set_style_text_color(aMsgTable, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(aMsgTable, C(0x0b1014), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(aMsgTable, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(aMsgTable, 1, LV_PART_ITEMS);
    lv_obj_set_style_border_side(aMsgTable, LV_BORDER_SIDE_BOTTOM, LV_PART_ITEMS);
    lv_obj_set_style_border_color(aMsgTable, C(LINE), LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(aMsgTable, 6, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(aMsgTable, 6, LV_PART_ITEMS);
    lv_obj_add_event_cb(aMsgTable, onAprsMsgTap, LV_EVENT_VALUE_CHANGED, nullptr);

    // details
    // upright: under the map, the station's details on the left and the buttons stacked on the right
    const int sx = TALL ? 8 : A_MAP_W + 8, sy = TALL ? A_MAP_Y + A_MAP_H + 8 : headH + stripH() + 4;
    const int sw = W - sx - 8, sh = H - sy - 8, bw = TALL ? 200 : sw - 24, bx = TALL ? sw - bw - 12 : 12;
    lv_obj_t* side = box(scrAprs, sx, sy, sw, sh, PAN);
    lv_obj_set_style_radius(side, 8, 0);
    aDetail = label(side, 12, 10, f20, TXT, "");
    lv_obj_set_width(aDetail, TALL ? sw - bw - 36 : sw - 24);
    lv_label_set_long_mode(aDetail, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(aDetail, TALL ? sh - 20 : sh - 136);
    aTrackBtn = button(side, bx, TALL ? 12 : sh - 116, bw, 48, "Track call", onAprsTrack, &aTrackLbl, 0x3a2f12);
    lv_obj_set_style_text_color(aTrackLbl, C(AMB), 0);
    lv_obj_add_flag(aTrackBtn, LV_OBJ_FLAG_HIDDEN);
    button(side, bx, TALL ? 68 : sh - 60, TALL ? bw : 150, 48, "Message", onAprsMsgTo);
    lv_obj_t* mb = button(side, TALL ? bx : 170, TALL ? 124 : sh - 60, TALL ? bw : sw - 182, 48, "Get map", onAprsGetMap, &aMapBtnLbl);
    lv_obj_set_style_text_font(aMapBtnLbl, f16, 0);
    (void)mb;

    aKb = lv_keyboard_create(scrAprs);
    lv_obj_set_size(aKb, W, 260);
    lv_obj_align(aKb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(aKb, onAprsKb, LV_EVENT_ALL, nullptr);
    lv_obj_add_flag(aKb, LV_OBJ_FLAG_HIDDEN);
    aSelectTab(0);
}

// "Update available" notice (baby blue, on top of every screen) when the board has seen a newer release.
lv_obj_t *updBox = nullptr, *updLbl = nullptr;
std::string updShown, updChShown, updProg;
// Install latest from the internet (1.1.118): the board downloads the release itself (ota.cpp, command "otanet").
void fwAsk(bool beta) {
    confirm(beta ? "Install latest Beta" : "Install latest Stable",
            std::string("RigDeck downloads the latest ") + (beta ? "Beta" : "Stable") + " from the RigDeck site and installs it.\n"
            "It stops transmitting and restarts when done (about 2 minutes). If the new version does not start, the board goes back to this one.",
            "Install", "otanet", {{"ch", beta ? "beta" : "stable"}});
}
lv_obj_t* fwBox = nullptr;
void onFwPick(lv_event_t* e) {
    intptr_t v = (intptr_t)lv_event_get_user_data(e);
    if (fwBox) lv_msgbox_close(fwBox);
    fwBox = nullptr;
    if (v) fwAsk(v == 2);
}
void onFwMenu(lv_event_t*) {
    if (fwBox) return;
    fwBox = lv_msgbox_create(nullptr);
    lv_obj_set_width(fwBox, TALL ? 560 : 620);
    lv_obj_set_style_text_font(fwBox, &lv_font_montserrat_20, 0);
    lv_msgbox_add_title(fwBox, "Update firmware");
    lv_msgbox_add_text(fwBox, (std::string("This is RigDeck ") + g_app->fwVersion + ". Install the latest release from the RigDeck site "
                               "(needs Wi-Fi with internet). Progress shows on the status line.").c_str());
    const char* names[3] = {"Cancel", "Latest Stable", "Latest Beta"};
    for (intptr_t i = 0; i < 3; i++) {
        lv_obj_t* b = lv_msgbox_add_footer_button(fwBox, names[i]);
        lv_obj_add_event_cb(b, onFwPick, LV_EVENT_CLICKED, (void*)i);
    }
    lv_obj_set_style_min_height(lv_msgbox_get_footer(fwBox), 84, 0);
    lv_obj_center(fwBox);
}
void onUpdInstall(lv_event_t*) { fwAsk(updChShown == "beta"); }
void onUpdOk(lv_event_t*) {
    if (!updShown.empty()) cmd("set", {{"updSeen", updShown}});
    if (updBox) lv_obj_add_flag(updBox, LV_OBJ_FLAG_HIDDEN);
}
void updNotice(const App::UiState& s) {
    if (updBox && updLbl && !lv_obj_has_flag(updBox, LV_OBJ_FLAG_HIDDEN) && s.otaUpd != updProg) {   // install progress in the box
        updProg = s.otaUpd;
        if (!updProg.empty() && (updProg.rfind("Updat", 0) == 0 || updProg.find("installed") != std::string::npos)) lv_label_set_text(updLbl, updProg.c_str());
    }
    if (s.updVer.empty()) {
        if (updBox && !lv_obj_has_flag(updBox, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(updBox, LV_OBJ_FLAG_HIDDEN);
        updShown.clear();
        return;
    }
    if (s.updVer == updShown) return;
    updShown = s.updVer;
    if (!updBox) {
        updBox = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(updBox);
        const int uw = TALL ? 560 : 640, uh = TALL ? 172 : 132;   // upright: narrower, the text on more lines
        lv_obj_set_size(updBox, uw, uh);
        lv_obj_align(updBox, LV_ALIGN_TOP_MID, 0, 70);
        lv_obj_set_style_bg_color(updBox, C(0xBFE6FF), 0);
        lv_obj_set_style_bg_opa(updBox, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(updBox, 12, 0);
        lv_obj_set_style_border_color(updBox, C(0x5AB4F0), 0);
        lv_obj_set_style_border_width(updBox, 3, 0);
        lv_obj_set_style_shadow_width(updBox, 24, 0);
        lv_obj_set_style_shadow_color(updBox, C(0x000000), 0);
        lv_obj_set_style_shadow_opa(updBox, LV_OPA_50, 0);
        lv_obj_remove_flag(updBox, LV_OBJ_FLAG_SCROLLABLE);
        updLbl = lv_label_create(updBox);
        lv_obj_set_style_text_font(updLbl, &lv_font_montserrat_20, 0);
        lv_obj_set_style_text_color(updLbl, C(0x0d1317), 0);
        lv_obj_set_width(updLbl, uw - 170);
        lv_label_set_long_mode(updLbl, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(updLbl, 18, 14);
        lv_obj_t* b = button(updBox, uw - 130, uh - 66, 110, 50, "Later", onUpdOk);
        lv_obj_set_style_bg_color(b, C(0x1f5f8b), 0);
        b = button(updBox, uw - 130, 12, 110, 50, "Install", onUpdInstall);
        lv_obj_set_style_bg_color(b, C(0x1f6b45), 0);
    }
    char t[240];
    updChShown = s.updCh;
    snprintf(t, sizeof t, "Update available: RigDeck %s (%s)\nYou have %s. Install downloads it and restarts (about 2 minutes).",
             s.updVer.c_str(), s.updCh == "beta" ? "Beta" : "Stable", g_app->fwVersion.c_str());
    lv_label_set_text(updLbl, t);
    lv_obj_remove_flag(updBox, LV_OBJ_FLAG_HIDDEN);
}

// Power-up questions (Settings: "At power-up ..."): back from a POTA outing still CQ POTA with the park logged?
// Contacts still in the current log? One box at a time; the web page can answer them too.
lv_obj_t* gAskBox = nullptr;
std::string gAskItem;
void onAsk(lv_event_t* e) {
    bool yes = lv_event_get_user_data(e) != nullptr;
    std::string item = gAskItem;
    if (gAskBox) lv_msgbox_close(gAskBox);
    gAskBox = nullptr;
    gAskItem.clear();
    cmd("bootask", {{"item", item}, {"v", yes ? "yes" : "no"}});
}
void askBox(const char* item, const char* title, const std::string& text, const char* noLbl, const char* yesLbl) {
    lv_obj_t* m = lv_msgbox_create(nullptr);
    gAskBox = m;
    gAskItem = item;
    lv_obj_set_width(m, TALL ? 560 : 620);              // upright: inside the 600 px screen
    lv_obj_set_style_text_font(m, &lv_font_montserrat_20, 0);
    lv_msgbox_add_title(m, title);
    lv_msgbox_add_text(m, text.c_str());
    lv_obj_t* no = lv_msgbox_add_footer_button(m, noLbl);
    lv_obj_t* yes = lv_msgbox_add_footer_button(m, yesLbl);
    lv_obj_set_style_bg_color(yes, C(0x1f6b45), 0);
    lv_obj_set_style_bg_color(no, C(0x34414c), 0);
    lv_obj_set_style_min_height(lv_msgbox_get_footer(m), 84, 0);
    lv_obj_set_size(no, 220, 56);
    lv_obj_set_size(yes, 220, 56);
    lv_obj_add_event_cb(no, onAsk, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(yes, onAsk, LV_EVENT_CLICKED, (void*)1);
}
void parkAskRefresh(const App::UiState& s);          // ui_parks.inc
void askRefresh(const App::UiState& s) {
    if (gAskBox) {                                      // answered on the web page: close it here
        if ((gAskItem == "cq" && !s.askCq) || (gAskItem == "log" && !s.askLog)) {
            lv_msgbox_close(gAskBox); gAskBox = nullptr; gAskItem.clear();
        }
        return;
    }
    if (g_confirm.box || lv_tick_get() < 6000 || lv_screen_active() != scrMain) return;   // after the start screen
    if (s.askCq) {
        std::string what = s.askTag.empty() ? std::string("plain CQ") : "CQ " + s.askTag;
        std::string t = "RigDeck calls " + what;
        if (!s.askRef.empty()) t += ", and logs every contact with the reference " + s.askRef;
        t += ".\nBack to plain CQ, without a reference?";
        askBox("cq", "Still set up for the park?", t, "Keep", "Plain CQ");
    } else if (s.askLog) {
        askBox("log", "Start a new log?", "The current log has " + num(s.logN) + " contact(s) from before.\nStart a new log? They stay in the archive.", "Keep", "New log");
    }
}

void refresh(lv_timer_t*) {
    if (g_app->cfg.bright != shownBright) {             // also when changed from the web page
        shownBright = g_app->cfg.bright;
        if (ui_brightness_fn) ui_brightness_fn(shownBright);
    }
    if (!g_app) return;
    {                                                   // any touch on the screen is operator activity (TX watchdog)
        static uint32_t lastAct = 0;
        if (lv_display_get_inactive_time(nullptr) < 400 && lv_tick_elaps(lastAct) > 2000) {
            lastAct = lv_tick_get();
            g_app->activity();
        }
    }
    App::UiState s;
    g_app->uiState(s);
    char b[96];
    askRefresh(s);
    parkAskRefresh(s);

    if (s.waitNext != gWaitNext) {                       // POTA mode: CQ button <-> Next QSO
        gWaitNext = s.waitNext;
        setText(lCq, gWaitNext ? "Next QSO" : "CQ");
        lv_obj_set_style_bg_color(bCq, C(gWaitNext ? 0xb07800 : PAN2), 0);
    }
    // header
    if (s.freq) {
        snprintf(b, sizeof b, "%u.%03u.%03u", (unsigned)(s.freq / 1000000), (unsigned)(s.freq / 1000 % 1000), (unsigned)(s.freq % 1000));
        setText(lFreq, b);
    } else setText(lFreq, "--.---.---");
    static const char* modeNames[] = {"FT8", "FT4", "PSK31", "FT-CW", "APRS", "FT2", "JTTY"};
    snprintf(b, sizeof b, "%s  %s  %s\n%s", s.band.empty() ? "--" : s.band.c_str(), s.rmode == 1 ? (s.data == 1 ? "USB-D" : "USB") : "",
             modeNames[s.mode < 0 || s.mode > 6 ? 0 : s.mode], s.model == "No CAT" ? (s.rigName.empty() ? "No CAT: tap the frequency" : "No CAT") : s.model.c_str());
    setText(lSub, b);
    {                                                   // the RigDeck name in gold after the model: which unit this is
        static std::string shownRig = "\x01", shownModel;
        static bool shownBadge = false;
        bool badge = s.dxOn && s.dxAct;                 // the DX badge (during a window) takes the end of this line
        std::string model = s.model == "No CAT" ? (s.rigName.empty() ? "No CAT: tap the frequency" : "No CAT") : s.model;
        if (s.rigName != shownRig || model != shownModel || badge != shownBadge) {
            shownRig = s.rigName; shownModel = model; shownBadge = badge;
            lv_point_t sz;
            lv_text_get_size(&sz, model.c_str(), &lv_font_montserrat_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            int x = SUB_X + sz.x + (model.empty() ? 0 : 12);
            lv_obj_set_x(lRig, x);
            lv_obj_set_width(lRig, std::max(0, (badge ? SUB_END - 46 : SUB_END) - x));
            setText(lRig, s.rigName);
        }
    }
    bool tx = s.txOn || s.ptt;
    meterVals(s);
    headMeterRefresh();
    barStripsUpdate();
    if (tx) {
        int po = std::min(100, s.po * 100 / 213);
        lv_bar_set_value(barS, po, LV_ANIM_OFF);
        setBg(barS, TXC, LV_PART_INDICATOR);
        snprintf(b, sizeof b, "Po %d%%", po);
    } else {
        lv_bar_set_value(barS, std::min(100, s.smeter * 100 / 241), LV_ANIM_OFF);
        setBg(barS, RXC, LV_PART_INDICATOR);
        if (s.smeter <= 120) snprintf(b, sizeof b, "S%d", (s.smeter * 9 + 60) / 120);
        else snprintf(b, sizeof b, "S9+%d", (s.smeter - 120) / 2);
    }
    setText(lS, b);
    int lv = std::max(0, std::min(100, (s.lvlDb + 60) * 100 / 60));
    lv_bar_set_value(barLvl, lv, LV_ANIM_OFF);
    setBg(barLvl, s.lvlDb > -3 ? TXC : (s.lvlDb < -45 ? AMB : RXC), LV_PART_INDICATOR);
    if (s.lvlDb <= -99) setText(lLvl, "no audio");
    else { snprintf(b, sizeof b, "%d dB", s.lvlDb); setText(lLvl, b); }
    const bool ok[4] = {s.ser, s.civ, s.aud, s.clkOk};
    for (int i = 0; i < 4; i++) setTextColor(lDot[i], ok[i] ? RXC : TXC);
    setText(lClock, s.clkOk ? hhmmss(s.utc) : std::string("no clock"));
    setText(lCall, s.call.empty() ? std::string("Set callsign on the web page") : s.call + "  " + s.myGrid);

    // slot bar and transmit line
    lv_bar_set_value(barSlot, s.mode == DM_PSK31 || s.mode == DM_JTTY ? (s.txOn ? 1000 : 0) : s.slotT * 1000 / std::max(1, s.slotLen), LV_ANIM_OFF);
    setBg(barSlot, s.txOn ? TXC : RXC, LV_PART_INDICATOR);
    std::string dx;                                      // DX hours, after the transmit line
    if (s.dxOn) {
        auto when = [](int64_t ms) {
            time_t t = (time_t)(ms / 1000);
            struct tm tm;
            gmtime_r(&t, &tm);
            char w[24];
            strftime(w, sizeof w, "%a %H:%M UTC", &tm);
            return std::string(w);
        };
        if (!s.dxMsg.empty()) dx = "   DX hours: " + s.dxMsg;
        else if (s.dxAct) dx = "   DX hours until " + when(s.dxUntil) + ": new entities only";
        else if (s.dxNext) dx = "   DX hours next " + when(s.dxNext);
        gDxDetail = !s.dxMsg.empty() ? "DX hours: " + s.dxMsg
                  : s.dxAct ? "DX hours until " + when(s.dxUntil) + ": Auto hunt answers only new DXCC entities"
                  : s.dxNext ? "DX hours: next window " + when(s.dxNext) : std::string("DX hours: no window ahead");
    }
    {   // the badge, only during a DX hours window (Wayne): green, amber when it cannot work
        static int shown = -1;
        int st = !s.dxOn || !s.dxAct ? 0 : !s.dxMsg.empty() ? 3 : 1;
        if (st != shown) {
            shown = st;
            if (!st) lv_obj_add_flag(gDxBadge, LV_OBJ_FLAG_HIDDEN);
            else {
                lv_obj_remove_flag(gDxBadge, LV_OBJ_FLAG_HIDDEN);
                setBg(gDxBadge, st == 1 ? NXC : st == 3 ? AMB : 0x3b5060);
                setTextColor(gDxBadgeLbl, st == 2 ? TXT : 0x0d1317);
            }
        }
    }
    if (s.txOn) { setText(lTx, "TX   " + s.txText); setTextColor(lTx, TXC); }
    else if (s.txEn && !s.nextText.empty()) { setText(lTx, "Next:  " + s.nextText + (s.txPar ? "   (odd slots)" : "   (even slots)") + dx); setTextColor(lTx, AMB); }
    else { setText(lTx, "Receiving" + dx); setTextColor(lTx, s.dxAct ? NXC : DIM); }
    if (lv_tick_get() < noteUntil && !noteText.empty()) { setText(lStatus, noteText); setTextColor(lStatus, AMB); }
    else if (s.rf) { setText(lStatus, "USB dropped while transmitting (RF?): TX off - touch Enable TX"); setTextColor(lStatus, AMB); }
    else if (s.wd) { setText(lStatus, "TX watchdog stopped auto TX - touch Enable TX"); setTextColor(lStatus, AMB); }
    // APRS runs on FM-D, everything else here on USB-D (a user's IC-7100 in APRS, on FM-D, was told "not in USB-D", 2027-01-01)
    else if (s.civ && s.rmode >= 0 && s.mode == DM_APRS && (s.rmode != 5 || s.data != 1)) { setText(lStatus, "Radio is not in FM-D: tap APRS"); setTextColor(lStatus, AMB); }
    else if (s.civ && s.rmode >= 0 && s.mode != DM_APRS && (s.rmode != 1 || s.data != 1)) { setText(lStatus, "Radio is not in USB-D: tap a band button"); setTextColor(lStatus, AMB); }
    else { setText(lStatus, s.status); setTextColor(lStatus, DIM); }
    {   // the status gives way to the TX / Next text on its left (they shared the line and were drawn over each other)
        lv_point_t sz;
        lv_text_get_size(&sz, lv_label_get_text(lTx), &lv_font_montserrat_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        int room = W - 14 - (14 + sz.x + 24);
        int want = std::max(0, std::min(TALL ? W - 170 : 470, room));
        if (lv_obj_get_width(lStatus) != want) { lv_obj_set_width(lStatus, want); lv_obj_align(lStatus, LV_ALIGN_RIGHT_MID, -14, 0); }
    }

    // controls
    setText(lTxEn, s.txEn ? "TX enabled" : "Enable TX");
    setBg(bTxEn, s.txEn ? TXC : PAN2);
    setTextColor(lTxEn, s.txEn ? 0x2a0000 : TXT);
    setBg(bTune, s.tune ? TXC : PAN2);
    setTextColor(lTune, s.tune ? 0x2a0000 : TXT);
    setText(lPar, s.txPar ? "Odd" : "Even");
    if (s.op != shownOp) { shownOp = s.op; matrixCheck(mxOp, 3, s.op); }
    if (s.mode != shownMode) { shownMode = s.mode; matrixCheck(mxMode, 4, modeIndex(s.mode)); }
    int band = -1;
    for (int i = 0; i < kNumBands; i++) {
        long f = (long)bandFreq(i, s.mode);
        if (f && labs((long)s.freq - f) < 500) band = i;
    }
    if (band != shownBand) { shownBand = band; matrixCheck(mxBand, kNumBands, band); }

    // QSO panel
    if (s.dx.empty()) setText(lQso, "No QSO in progress");
    else {
        char rs[8] = "-", rr[8] = "-";
        if (s.rptSent > -99) snprintf(rs, sizeof rs, "%+03d", s.rptSent);
        if (s.rptRcvd > -99) snprintf(rr, sizeof rr, "%+03d", s.rptRcvd);
        snprintf(b, sizeof b, "%s %s   sent %s  rcvd %s  try %d",
                 s.dx.c_str(), s.grid.c_str(), rs, rr, s.tries);
        setText(lQso, b);
    }
    if (tx) {
        float swr = s.swr <= 48 ? 1 + s.swr / 96.0f : (s.swr <= 80 ? 1.5f + (s.swr - 48) / 64.0f : 2 + (s.swr - 80) / 40.0f);
        snprintf(b, sizeof b, "ALC %d%%   SWR %.1f   TX %d Hz", std::min(100, s.alc * 100 / s.alcFull), swr, s.txFreq);
    } else snprintf(b, sizeof b, "TX audio %d Hz   decode %d ms", s.txFreq, s.decodeMs);
    setText(lMeters, b);
    {   // APRS on the second receiver: the APRS screen while FT runs
        // (and with map tracking on: the map, without APRS)
        bool show = (g_app->cfg.aprsSub > 0 || g_app->cfg.aprsTrack > 0) && s.mode != DM_APRS;
        if (show == lv_obj_has_flag(lAprsGo, LV_OBJ_FLAG_HIDDEN)) {
            if (show) lv_obj_remove_flag(lAprsGo, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(lAprsGo, LV_OBJ_FLAG_HIDDEN);
        }
        if (show) setText(lAprsGo, g_app->cfg.aprsSub > 0 ? "APRS " LV_SYMBOL_RIGHT : "Map " LV_SYMBOL_RIGHT);
    }
    snprintf(b, sizeof b, "Log: %d " LV_SYMBOL_RIGHT, s.logN);
    setText(lLogBtn, b);
    refreshRadioScreen(s);
    aRefresh();
    updNotice(s);
    loggerBandWatch(s);
    refreshLogger(s);
    refreshSpk(s);
    refreshTrainer();
    refreshGps(false);
    refreshProp(false);
    refreshRpt(false);
    refreshSettings(s);
    if (lv_screen_active() == scrLog) {
        if (s.logN != shownLogN || s.logAll != shownLogAll) {       // a contact was logged while the logbook is open
            if (shownLogN >= 0) fillLogTable();
            shownLogN = s.logN;
            shownLogAll = s.logAll;
            snprintf(b, sizeof b, "Current log: %d      Archive: %d", s.logN, s.logAll);
            setText(lLogCounts, b);
        }
        if (s.unsent != shownUnsent) {
            shownUnsent = s.unsent;
            setText(lLogSync, s.unsent ? "Send unsent (" + num(s.unsent) + ")" : std::string("All sent"));
        }
        std::string info = "Tap a contact to edit or delete it. Logs download from the web page.  " + s.net;
        if (s.netOk || s.netFail) { snprintf(b, sizeof b, "\nSent to logger: %d, failed attempts: %d", s.netOk, s.netFail); info += b; }
        setText(lLogInfo, info);
    }

    // band activity
    bool changed = false;
    if (s.txOn && !s.txText.empty() && s.txText != lastTxText && s.txText != "TUNE" && s.txText != "PSK31") {
        Row r{0, 3, (int)((s.utc / std::max(1, s.slotLen)) & 1), {hhmmss(s.utc), "TX", "", num(s.txFreq), s.txText}};
        rows.push_back(r);
        changed = true;
    }
    lastTxText = s.txOn ? s.txText : "";
    if (s.decId < lastDecId) lastDecId = 0;                 // list was cleared (mode change)
    if (s.decId != lastDecId) {
        std::vector<App::UiDecode> d;
        g_app->uiDecodes(lastDecId, d);
        for (auto& x : d) {
            char dt[12];
            if (x.dt > -0.05f && x.dt < 0.05f) snprintf(dt, sizeof dt, "0.0");
            else snprintf(dt, sizeof dt, "%+.1f", x.dt);
            Row r{x.id, x.toMe ? 2 : (x.newEnt ? 4 : (x.cq ? 1 : 0)), (int)((x.slotMs / std::max(1, s.slotLen)) & 1),
                  {hhmmss(x.slotMs), num(x.snr), dt, num(x.freq), x.text}};
            rows.push_back(r);
        }
        lastDecId = s.decId;
        changed = changed || !d.empty();
    }
    if (changed) rebuildTable();
    bool psk = s.mode == DM_PSK31 || s.mode == DM_JTTY || s.mode == DM_APRS;
    static int pskShownFor = -1;
    if (psk && pskShownFor != s.mode) {
        pskShownFor = s.mode;
        setText(lPsk, s.mode == DM_APRS ? "APRS: tap here, or APRS below, for the APRS screen\n(map, stations, messages)."
                                        : s.mode == DM_JTTY ? "JTTY is operated from the web page.\nSelect FT8, FT4 or FT2 below to use this screen."
                                        : "PSK31 is operated from the web page.\nSelect FT8, FT4 or FT2 below to use this screen.");
    }
    if (psk == lv_obj_has_flag(lPsk, LV_OBJ_FLAG_HIDDEN)) {
        if (psk) lv_obj_remove_flag(lPsk, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(lPsk, LV_OBJ_FLAG_HIDDEN);
    }

    // CW decoder strip (FT-CW mode)
    bool cwMode = s.mode == DM_CW;
    if (cwMode != shownCwStrip) {
        shownCwStrip = cwMode;
        lv_obj_set_height(table, cwMode ? MAIN_H - 84 : MAIN_H);
        if (cwMode) lv_obj_remove_flag(cwStrip, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(cwStrip, LV_OBJ_FLAG_HIDDEN);
    }
    if (cwMode) {
        snprintf(b, sizeof b, "CW decoder   %d Hz   %d wpm%s", s.cwDecFreq, s.cwDecWpm, s.cwDecKey ? "   KEY" : "");
        setText(lCwDecInfo, b);
        setTextColor(lCwDecInfo, s.cwDecKey ? AMB : DIM);
        if (s.cwDecText != shownCwDec) {
            shownCwDec = s.cwDecText;
            setText(lCwDec, shownCwDec.size() > 120 ? shownCwDec.substr(shownCwDec.size() - 120) : shownCwDec);
        }
    }

    // transmit-frequency marker on the waterfall
    int mx = s.txFreq * W / 3000, mw = (s.mode == DM_FT4 ? 83 : s.mode == DM_FT2 ? 167 : 50) * W / 3000;
    if (lv_obj_get_x(marker) != mx || lv_obj_get_width(marker) != mw) { lv_obj_set_x(marker, mx); lv_obj_set_width(marker, mw); }
}

void refreshWaterfall(lv_timer_t*) {
    if (!g_app || !wfBuf) return;
    uint8_t bins[Spectrum::BINS];
    uint32_t seq;
    g_app->uiSpectrum(bins, seq);
    if (seq == specSeq) return;
    specSeq = seq;
    // Auto level: the lower quartile of this row is taken as the noise floor.
    uint8_t sorted[Spectrum::BINS];
    memcpy(sorted, bins, sizeof sorted);
    std::nth_element(sorted, sorted + Spectrum::BINS / 4, sorted + Spectrum::BINS);
    int floor = sorted[Spectrum::BINS / 4];
    memmove(wfBuf + W, wfBuf, (size_t)W * (WF_H - 1) * sizeof(uint16_t));
    for (int x = 0; x < W; x++) {
        int v = (bins[x * Spectrum::BINS / W] - floor + 4) * 255 / 70;
        wfBuf[x] = lut[v < 0 ? 0 : (v > 255 ? 255 : v)];
    }
    lv_obj_invalidate(canvas);
}

void buildLut() {                                    // black, blue, cyan, yellow, white
    static const uint8_t stops[5][3] = {{0, 0, 0}, {10, 20, 110}, {20, 150, 190}, {240, 220, 60}, {255, 255, 255}};
    for (int i = 0; i < 256; i++) {
        float x = i / 255.0f * 3.999f;
        int k = (int)x;
        float f = x - k;
        int rgb[3];
        for (int c = 0; c < 3; c++) rgb[c] = (int)(stops[k][c] + (stops[k + 1][c] - stops[k][c]) * f);
        if (themeMono()) {                           // a one-colour theme: the waterfall in that colour too
            uint32_t t = themed((uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | (uint32_t)rgb[2]);
            rgb[0] = (t >> 16) & 255; rgb[1] = (t >> 8) & 255; rgb[2] = t & 255;
        }
        lut[i] = (uint16_t)(((rgb[0] >> 3) << 11) | ((rgb[1] >> 2) << 5) | (rgb[2] >> 3));
    }
}

#include "ui_trainer.inc"
#include "ui_gps.inc"
#include "ui_prop.inc"
#include "ui_logmap.inc"
#include "ui_parks.inc"
#include "ui_style.inc"
#include "ui_rpt.inc"                                 // after ui_style.inc: it uses the meters and knobs

}  // namespace

bool (*ui_map_fetch_fn)() = nullptr;
void (*ui_mail_fn)(const std::string& f) = nullptr;
void (*ui_https_start_fn)() = nullptr;
int (*ui_https_state_fn)(std::string* err) = nullptr;
ParksView (*ui_parks_view_fn)() = nullptr;
void (*ui_parks_get_fn)() = nullptr;
void (*ui_parks_use_fn)(const std::string& ref) = nullptr;
std::string (*ui_mail_status_fn)(bool* busy) = nullptr;
std::string (*ui_map_status_fn)() = nullptr;

void ui_set_map(uint8_t* data, size_t len) {
    std::lock_guard<std::mutex> lk(aMapMtx);
    free(aMapPend);                                   // one not yet taken over is replaced
    aMapPend = data;
    aMapPendLen = data ? len : 0;
    aMapPendSet = true;
    if (g_app) g_app->logLine(data ? "APRS map: map waiting for the touch screen" : "APRS map: map removed, waiting for the touch screen");
}

void ui_bind(App* app) { g_app = app; }
extern "C" int ui_rotation(void) {
    int r = g_app ? g_app->cfg.uiRotate : 0;
    return r == 90 || r == 180 || r == 270 ? r : 0;
}
void ui_open(const char* what) {                       // the simulator's screenshots: open a screen by name
    std::string w = what;
    if (w == "orient") onOpenOrient(nullptr);
    else if (w == "radio") onOpenRadio(nullptr);
    else if (w == "settings") onOpenSettings(nullptr);
    else if (w == "parks") onParksOpen(nullptr);
    else if (w == "device") { onOpenSettings(nullptr); lv_tabview_set_active(sTabs, 8, LV_ANIM_OFF); }
    else if (w == "keyboard") { onOpenSettings(nullptr); lv_obj_send_event(sWidget[1], LV_EVENT_CLICKED, nullptr); }
    else if (w == "aprs") onOpenAprs(nullptr);
    else if (w == "log") onOpenLog(nullptr);
    else if (w == "logger") onOpenLogger(nullptr);
    else if (w == "trainer") onOpenTrainer(nullptr);
    else if (w == "gps") onOpenGps(nullptr);
    else if (w == "prop") onOpenProp(nullptr);
    else if (w == "rpt") onOpenRpt(nullptr);
    else if (w == "rptedit") { onOpenRpt(nullptr); onRptEdit(nullptr); }
    else if (w == "main") lv_screen_load(scrMain);
    else if (w == "style") onOpenStyle(nullptr);
    else if (w == "style_themes" || w == "style_knobs") {
        onOpenStyle(nullptr);
        int t = w == "style_themes" ? 0 : 2;
        for (int i = 0; i < 3; i++) { if (i == t) lv_obj_remove_flag(stPages[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(stPages[i], LV_OBJ_FLAG_HIDDEN); }
        matrixCheck(stTabs, 3, t);
    }
    else if (w.rfind("trainer", 0) == 0 && w.size() == 8) { onOpenTrainer(nullptr); tSelectMode(w[7] - '0'); }   // trainer0..5
    else if (w == "logmap") onOpenLogMap(nullptr);
    else if (w == "logedit") {
        App::UiLogEntry e;
        e.call = "K1ABC"; e.date = "20261221"; e.time = "1745"; e.freq = "14.074"; e.mode = "FT8";
        e.sent = "-12"; e.rcvd = "-08"; e.grid = "FN42"; e.name = "Joe"; e.comment = "Test contact"; e.idx = 0;
        openLogEdit(e);
    }
    else if (w == "share") shareOpen("log", "current log");
    else if (w == "shareclose") shareClose(nullptr);
    else if (w == "confirmno") onConfirmNo(nullptr);   // close a confirmation box
    else lv_screen_load(scrMain);
}
void (*ui_brightness_fn)(int percent) = nullptr;

// Start-up screen: the station's callsign, large, in polished gold (Audiowide font), with
// "RigDeck by AC9HP" under it; over everything for a few seconds while the radio connects. The gold
// is computed here from the letter shapes: a soft bevel lit from the upper left with a highlight,
// metal bands across the letter height, a fine brushed texture, a dark rim and a warm shadow.
extern "C" const uint8_t audiowide_call_ttf[];
extern "C" const size_t audiowide_call_ttf_len;
static lv_obj_t* gSplash;
static lv_draw_buf_t* gLogoBuf;
static void splashGone(lv_anim_t*) {
    if (gSplash) { lv_obj_delete(gSplash); gSplash = nullptr; }
    if (gLogoBuf) { lv_draw_buf_destroy(gLogoBuf); gLogoBuf = nullptr; }
}
static void splashFade(lv_obj_t* o) {
    if (!o || o != gSplash) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_duration(&a, 600);
    lv_anim_set_exec_cb(&a, [](void* v, int32_t x) { lv_obj_set_style_opa((lv_obj_t*)v, (lv_opa_t)x, 0); });
    lv_anim_set_completed_cb(&a, splashGone);
    lv_anim_start(&a);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
}

static void boxBlur(const float* in, float* out, float* tmp, int w, int h, int r) {   // one separable pass
    for (int y = 0; y < h; y++) {
        const float* row = in + y * w;
        float acc = 0;
        for (int x = -r; x <= r; x++) acc += row[x < 0 ? 0 : x >= w ? w - 1 : x];
        for (int x = 0; x < w; x++) {
            tmp[y * w + x] = acc / (2 * r + 1);
            int xa = x + r + 1, xr = x - r;
            acc += row[xa >= w ? w - 1 : xa] - row[xr < 0 ? 0 : xr];
        }
    }
    for (int x = 0; x < w; x++) {
        float acc = 0;
        for (int y = -r; y <= r; y++) acc += tmp[(y < 0 ? 0 : y >= h ? h - 1 : y) * w + x];
        for (int y = 0; y < h; y++) {
            out[y * w + x] = acc / (2 * r + 1);
            int ya = y + r + 1, yr = y - r;
            acc += tmp[(ya >= h ? h - 1 : ya) * w + x] - tmp[(yr < 0 ? 0 : yr) * w + x];
        }
    }
}
static void gauss(const float* in, float* out, float* t1, float* t2, int w, int h, int r) {   // 3 box passes
    boxBlur(in, t1, t2, w, h, r);
    boxBlur(t1, out, t2, w, h, r);
    boxBlur(out, t1, t2, w, h, r);
    memcpy(out, t1, sizeof(float) * w * h);
}

// Gold text into an ARGB8888 draw buffer of w x h (black background). False if out of memory.
static bool goldText(lv_draw_buf_t* buf, const char* text) {
    const int w = buf->header.w, h = buf->header.h;
    // 1. letter shapes: draw the text in white with the largest Audiowide size that fits
    int size = h * 88 / 100;
    lv_font_t* f = nullptr;
    for (int tries = 0; tries < 4; tries++) {
        f = lv_tiny_ttf_create_data(audiowide_call_ttf, audiowide_call_ttf_len, size);
        if (!f) return false;
        lv_point_t sz;
        lv_text_get_size(&sz, text, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= w * 92 / 100 || tries == 3) break;
        int ns = size * (w * 92 / 100) / sz.x;
        lv_tiny_ttf_destroy(f);
        size = ns;
    }
    lv_obj_t* cv = lv_canvas_create(lv_layer_top());
    lv_canvas_set_draw_buf(cv, buf);
    lv_canvas_fill_bg(cv, lv_color_black(), LV_OPA_TRANSP);
    lv_layer_t layer;
    lv_canvas_init_layer(cv, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = lv_color_white();
    d.align = LV_TEXT_ALIGN_CENTER;
    d.text = text;
    int32_t lh = lv_font_get_line_height(f);
    lv_area_t a = {0, (h - lh) / 2, w - 1, (h - lh) / 2 + lh - 1};
    lv_draw_label(&layer, &d, &a);
    lv_canvas_finish_layer(cv, &layer);
    lv_obj_delete(cv);
    lv_tiny_ttf_destroy(f);

    // 2. coverage mask and its extent
    const int n = w * h;
    float* M = (float*)malloc(sizeof(float) * n * 5);
    if (!M) return false;
    float *hg = M + n, *t1 = M + 2 * n, *t2 = M + 3 * n, *sh = M + 4 * n;
    uint8_t* px = (uint8_t*)buf->data;
    const uint32_t stride = buf->header.stride;
    int top = h, bot = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float v = px[y * stride + x * 4 + 3] / 255.0f;
            M[y * w + x] = v;
            if (v > 0.5f) { if (y < top) top = y; if (y > bot) bot = y; }
        }
    if (bot <= top) { free(M); return false; }

    // 3. bevel height field and the shadow
    gauss(M, hg, t1, t2, w, h, 3);
    gauss(M, sh, t1, t2, w, h, 4);
    const float Lx = -0.55f, Ly = -0.75f, Lz = 0.36f, Ln = sqrtf(Lx * Lx + Ly * Ly + Lz * Lz);
    const float lx = Lx / Ln, ly = Ly / Ln, lz = Lz / Ln;
    float hx = lx, hy = ly, hz = lz + 1, hn = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hn; hy /= hn; hz /= hn;
    struct Stop { float t, r, g, b; };
    static const Stop st[] = {{0.00f, 255, 236, 160}, {0.18f, 250, 210, 92}, {0.42f, 184, 128, 26}, {0.50f, 122, 82, 10},
                              {0.58f, 196, 142, 34},  {0.78f, 255, 214, 100}, {1.00f, 150, 100, 18}};
    uint32_t seed = 12345;
    for (int y = 0; y < h; y++) {
        float t = (float)(y - top) / (float)(bot - top);
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        int k = 0;
        while (k < 5 && t > st[k + 1].t) k++;
        float u = (t - st[k].t) / (st[k + 1].t - st[k].t);
        float br = st[k].r + (st[k + 1].r - st[k].r) * u, bg = st[k].g + (st[k + 1].g - st[k].g) * u,
              bb = st[k].b + (st[k + 1].b - st[k].b) * u;
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            float m = M[i];
            float gx = (hg[y * w + (x < w - 1 ? x + 1 : x)] - hg[y * w + (x > 0 ? x - 1 : x)]) * 0.5f;
            float gy = (hg[(y < h - 1 ? y + 1 : y) * w + x] - hg[(y > 0 ? y - 1 : y) * w + x]) * 0.5f;
            float nx = -gx * 22, ny = -gy * 22, nz = 1, nn = sqrtf(nx * nx + ny * ny + nz * nz);
            nx /= nn; ny /= nn; nz /= nn;
            float dif = nx * lx + ny * ly + nz * lz; dif = dif < 0 ? 0 : dif;
            float sp = nx * hx + ny * hy + nz * hz; sp = sp < 0 ? 0 : sp;
            sp = powf(sp, 40);
            seed = seed * 1664525u + 1013904223u;
            float tex = 0.96f + 0.08f * ((seed >> 8) & 0xFFFF) / 65535.0f;
            float shade = (0.55f + 0.65f * dif) * tex;
            float r = br * shade + sp * 230, g = bg * shade + sp * 225, b = bb * shade + sp * 200;
            // outside the letters: warm shadow (offset down-right) and a thin dark rim
            int sx = x - 5, sy = y - 6;
            float s = (sx >= 0 && sy >= 0) ? sh[sy * w + sx] : 0;
            float rim = hg[i] > m ? (hg[i] - m) * 2.2f : 0;
            rim = rim > 1 ? 1 : rim;
            float or_ = 48 * s + 70 * rim, og = 32 * s + 48 * rim, ob = 5 * s + 8 * rim;
            r = r * m + or_ * (1 - m); g = g * m + og * (1 - m); b = b * m + ob * (1 - m);
            uint8_t* p = px + y * stride + x * 4;
            p[0] = (uint8_t)(b > 255 ? 255 : b); p[1] = (uint8_t)(g > 255 ? 255 : g);
            p[2] = (uint8_t)(r > 255 ? 255 : r); p[3] = 255;
        }
    }
    free(M);
    return true;
}

static void showSplash() {
    std::string call = g_app->cfg.call;
    for (char& c : call) c = (char)toupper((unsigned char)c);
    if (call.empty() || call == "N0CALL") call = "RigDeck";      // mixed case: the font subset has a-z too
    gSplash = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(gSplash);
    lv_obj_set_size(gSplash, W, H);
    lv_obj_set_style_bg_color(gSplash, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(gSplash, LV_OPA_COVER, 0);
    lv_obj_add_flag(gSplash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(gSplash, [](lv_event_t* e) { splashFade((lv_obj_t*)lv_event_get_target(e)); }, LV_EVENT_CLICKED, nullptr);
    const int lw = W - 48 < 900 ? W - 48 : 900, lh = lw * 2 / 9;    // upright (600 wide): 552 x 122
    gLogoBuf = lv_draw_buf_create(lw, lh, LV_COLOR_FORMAT_ARGB8888, 0);
    if (gLogoBuf && goldText(gLogoBuf, call.c_str())) {
        lv_obj_t* im = lv_image_create(gSplash);
        lv_image_set_src(im, gLogoBuf);
        lv_obj_align(im, LV_ALIGN_CENTER, 0, -50);
    }
    lv_obj_t* t = lv_label_create(gSplash);
    lv_obj_set_style_text_font(t, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(t, lv_color_hex(0xD4AF5A), 0);
    lv_label_set_text(t, "RigDeck by AC9HP");
    lv_obj_align(t, LV_ALIGN_CENTER, 0, lh / 2 - 15);
    lv_obj_t* v = lv_label_create(gSplash);
    lv_obj_set_style_text_font(v, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(0x8A7A55), 0);
    lv_label_set_text(v, g_app->fwVersion.c_str());
    lv_obj_align(v, LV_ALIGN_CENTER, 0, lh / 2 + 25);
    lv_timer_create([](lv_timer_t* tt) { splashFade(gSplash); lv_timer_delete(tt); }, 3500, nullptr);
}

// Touch through a screen change: a tap that opens a screen could "tap" again on the new one (Wayne, 1.1.87: clock ->
// Propagation -> its GPS button under the same spot; Back -> main -> the header meter). After a screen starts to
// load, the touch reads as released until the finger has been off the glass for 200 ms, so the new screen only
// takes a fresh tap.
static lv_indev_read_cb_t s_touchRead = nullptr;
static bool s_touchHold = false;
static uint32_t s_touchUp = 0;
static void guardedRead(lv_indev_t* in, lv_indev_data_t* d) {
    s_touchRead(in, d);
    if (!s_touchHold) return;
    if (d->state == LV_INDEV_STATE_PRESSED) s_touchUp = lv_tick_get();
    else if (lv_tick_elaps(s_touchUp) >= 200) { s_touchHold = false; return; }
    d->state = LV_INDEV_STATE_RELEASED;
}
static void touchGuardInstall() {
    if (s_touchRead) return;
    lv_indev_t* in = lv_indev_get_next(nullptr);
    while (in && lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) in = lv_indev_get_next(in);
    if (!in || !lv_indev_get_read_cb(in)) return;
    s_touchRead = lv_indev_get_read_cb(in);
    lv_indev_set_read_cb(in, guardedRead);
    lv_display_add_event_cb(lv_display_get_default(), [](lv_event_t*) { s_touchHold = true; s_touchUp = lv_tick_get(); },
                            LV_EVENT_SCREEN_LOAD_START, nullptr);
}

extern "C" void ui_create(void) {
    layoutInit();
    gContrast = g_app->cfg.contrast;
    gTheme = g_app->cfg.uiTheme;
    lv_obj_t* scr = lv_screen_active();
    scrMain = scr;
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, C(BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28, *f36 = &lv_font_montserrat_36;

    // header
    lv_obj_t* head = box(scr, 0, 0, W, HEAD_H, PAN);
    lFreq = label(head, 14, 8, f36, AMB, "--.---.---");
    lv_obj_add_flag(lFreq, LV_OBJ_FLAG_CLICKABLE);                   // the radio screen: bands, modes, typed frequency
    lv_obj_add_event_cb(lFreq, onOpenRadio, LV_EVENT_CLICKED, nullptr);
    lSub = label(head, SUB_X, 9, f16, DIM);
    const int mX = TALL ? 14 : 440, mY = TALL ? 54 : 8, dX = TALL ? 300 : 728;   // upright: meters and dots on row 2
    lv_obj_t* sigL = label(head, mX, mY, f16, DIM, "Sig");
    barS = meter(head, mX + 44, mY + 5, 150);
    lS = label(head, mX + 204, mY, f16, TXT);
    lv_obj_t* audL = label(head, mX, mY + 24, f16, DIM, "Aud");
    barLvl = meter(head, mX + 44, mY + 29, 150);
    headMeterBuild(head, sigL, barS, audL, barLvl);                  // another meter style in their place (Settings, Device)
    lLvl = label(head, mX + 204, mY + 24, f16, TXT);
    static const char* dotNames[4] = {"USB", "CI-V", "Audio", "Clock"};
    for (int i = 0; i < 4; i++) lDot[i] = label(head, dX + (i % 2) * 62, mY + (i < 2 ? 0 : 24), f16, TXC, dotNames[i]);
    lv_obj_add_flag(lDot[3], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(lDot[3], onOpenGps, LV_EVENT_CLICKED, nullptr);
    lClock = label(head, 0, 4, f28, TXT, "--:--:--");
    lv_obj_align(lClock, LV_ALIGN_TOP_RIGHT, -14, 3);
    lv_obj_add_flag(lClock, LV_OBJ_FLAG_CLICKABLE);                  // GPS and clock status
    lv_obj_add_event_cb(lClock, onOpenProp, LV_EVENT_CLICKED, nullptr);   // Propagation (ham clock); GPS from there or the Clock light
    lCall = label(head, 0, 0, f16, DIM);
    lv_obj_align(lCall, LV_ALIGN_BOTTOM_RIGHT, -14, -4);
    lRig = label(head, SUB_X, 32, f16, AMB, "");          // RigDeck name (Settings), in gold after the radio model
    lv_label_set_long_mode(lRig, LV_LABEL_LONG_MODE_CLIP);
    gDxBadge = box(head, SUB_END - 40, 31, 40, 22, NXC);         // DX hours window: green, amber when it cannot work
    lv_obj_set_style_radius(gDxBadge, 11, 0);
    gDxBadgeLbl = label(gDxBadge, 0, 0, f16, 0x0d1317, "DX");
    lv_obj_center(gDxBadgeLbl);
    lv_obj_add_flag(gDxBadge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(gDxBadge, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_ext_click_area(gDxBadge, 8);
    lv_obj_add_event_cb(gDxBadge, onDxBadge, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* lGear;
    button(head, TALL ? 406 : 848, 8, 46, 46, LV_SYMBOL_SETTINGS, onOpenSettings, &lGear);
    lv_obj_center(lGear);

    // slot progress
    barSlot = lv_bar_create(scr);
    lv_obj_set_pos(barSlot, 0, HEAD_H + stripH());
    meterStrip(scr, HEAD_H, stripH());
    lv_obj_set_size(barSlot, W, SLOT_H);
    lv_bar_set_range(barSlot, 0, 1000);
    lv_obj_set_style_radius(barSlot, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(barSlot, 0, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(barSlot, C(0x0b1014), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(barSlot, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(barSlot, C(RXC), LV_PART_INDICATOR);

    // waterfall (tap to set the transmit audio frequency)
    buildLut();
    wfBuf = (uint16_t*)malloc((size_t)W * WF_H * sizeof(uint16_t));
    canvas = lv_canvas_create(scr);
    lv_obj_set_pos(canvas, 0, WF_Y);
    if (wfBuf) {
        memset(wfBuf, 0, (size_t)W * WF_H * sizeof(uint16_t));
        lv_canvas_set_buffer(canvas, wfBuf, W, WF_H, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_add_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(canvas, onWaterfall, LV_EVENT_CLICKED, nullptr);
    marker = box(scr, 0, WF_Y, 16, 4, TXC);

    // transmit / status line
    lv_obj_t* line = box(scr, 0, LINE_Y, W, LINE_H, PAN);
    lTx = label(line, 14, 6, f20, DIM, "Receiving");
    lStatus = label(line, 0, 0, f16, DIM);
    lv_obj_set_size(lStatus, TALL ? W - 170 : 470, lv_font_get_line_height(f16));   // one line: a long note ends in "..."
    dotsMode(lStatus);
    lv_obj_set_style_text_align(lStatus, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(lStatus, LV_ALIGN_RIGHT_MID, -14, 0);

    // band activity
    table = lv_table_create(scr);
    lv_obj_set_pos(table, 0, MAIN_Y);
    lv_obj_set_size(table, TABLE_W, MAIN_H);
    lv_table_set_column_count(table, 5);
    static const int colW[5] = {96, 54, 62, 70, TABLE_W - 96 - 54 - 62 - 70 - 12};
    for (int c = 0; c < 5; c++) lv_table_set_column_width(table, c, colW[c]);
    lv_table_set_row_count(table, 0);
    lv_obj_set_style_bg_color(table, C(0x0b1014), 0);
    lv_obj_set_style_border_width(table, 0, 0);
    lv_obj_set_style_radius(table, 0, 0);
    lv_obj_set_style_pad_all(table, 0, 0);
    lv_obj_set_style_text_font(table, f20, LV_PART_ITEMS);
    lv_obj_set_style_text_color(table, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(table, C(0x0b1014), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(table, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(table, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(table, 4, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(table, 6, LV_PART_ITEMS);
    lv_obj_add_event_cb(table, onTable, LV_EVENT_ALL, nullptr);
    lv_obj_add_event_cb(table, onTableDraw, LV_EVENT_DRAW_TASK_ADDED, nullptr);
    lv_obj_add_flag(table, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lPsk = label(scr, 40, MAIN_Y + 60, f20, DIM, "PSK31 is operated from the web page.\nSelect FT8 or FT4 below to use this screen.");
    lv_obj_add_flag(lPsk, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(lPsk, [](lv_event_t* e) { if (g_app && g_app->mode() == DM_APRS) onOpenAprs(e); }, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(lPsk, LV_OBJ_FLAG_HIDDEN);

    // CW decoder strip: in FT-CW mode the band activity gives up its bottom rows to the plain
    // Morse copy of the tapped tone. Tap the strip to clear it.
    cwStrip = box(scr, 0, MAIN_Y + MAIN_H - 84, TABLE_W, 84, PAN);
    lCwDecInfo = label(cwStrip, 10, 4, f16, DIM, "CW decoder");
    lCwDec = label(cwStrip, 10, 26, f20, TXT, "");
    lv_obj_set_width(lCwDec, TABLE_W - 20);
    lv_obj_set_height(lCwDec, 56);
    lv_label_set_long_mode(lCwDec, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_add_flag(cwStrip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cwStrip, onCwDecClear, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(cwStrip, LV_OBJ_FLAG_HIDDEN);

    // control panel
    const int PW = W - PANEL_X - 10;
    lv_obj_t* pan = box(scr, PANEL_X, PANEL_Y, W - PANEL_X, PANEL_H, BG);
    // The meters are in the strip under the header (Wayne, 2026-12-25); the QSO and the speaker switch under the
    // buttons.
    const int bh = 50, oy = 64, oh = 44, cy = 114, ch = 44;
    bTxEn = button(pan, 0, 8, PW / 2 - 4, bh, "Enable TX", onTxEn, &lTxEn);
    lv_obj_t* lHalt;
    button(pan, PW / 2 + 4, 8, PW / 2 - 4, bh, "HALT TX", onHalt, &lHalt, 0x7a2020);
    mxOp = matrix(pan, 0, oy, PW, oh, kOpMap, onOp);
    int bw = (PW - 18) / 4;
    bCq = button(pan, 0, cy, bw, ch, "CQ", onCq, &lCq);
    bTune = button(pan, bw + 6, cy, bw, ch, "Tune", onTune, &lTune);
    button(pan, 2 * (bw + 6), cy, bw, ch, "Log QSO", onLogDx, nullptr, 0x1f5a3a);   // log now, even unfinished, then CQ
    button(pan, 3 * (bw + 6), cy, PW - 3 * (bw + 6), ch, "Clear", onClear);
    lQso = label(pan, 4, 176, f16, TXT, "No QSO in progress");
    lv_obj_set_width(lQso, PW - (TALL ? 110 : 220));
    dotsMode(lQso);
    spkButton(pan, PW - 128, 166, 128, 42);
    lMeters = label(pan, 0, 0, f16, DIM);
    lv_obj_add_flag(lMeters, LV_OBJ_FLAG_HIDDEN);
    lAprsGo = label(pan, 0, 0, f16, AMB, "APRS " LV_SYMBOL_RIGHT);   // APRS on the second receiver: its screen
    lv_obj_align(lAprsGo, LV_ALIGN_TOP_RIGHT, TALL ? -136 : -140, 176);
    lv_obj_add_flag(lAprsGo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(lAprsGo, 14);
    lv_obj_add_event_cb(lAprsGo, onOpenAprs, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(lAprsGo, LV_OBJ_FLAG_HIDDEN);
    const int qw = (PW - 24) / 5;
    bPar = button(pan, 0, 218, qw, 44, "Even", onParity, &lPar);
    lv_obj_set_style_text_font(lPar, f16, 0);
    button(pan, qw + 6, 218, qw, 44, "Log: 0", onOpenLog, &lLogBtn);
    lv_obj_set_style_text_font(lLogBtn, f16, 0);
    lv_obj_t *lRadioBtn, *lLoggerBtn, *lTrainBtn;
    button(pan, 2 * (qw + 6), 218, qw, 44, "SSB/CW", onOpenLogger, &lLoggerBtn);
    lv_obj_set_style_text_font(lLoggerBtn, f16, 0);
    button(pan, 3 * (qw + 6), 218, qw, 44, "Trainer", onOpenTrainer, &lTrainBtn);
    lv_obj_set_style_text_font(lTrainBtn, f16, 0);
    button(pan, 4 * (qw + 6), 218, PW - 4 * (qw + 6), 44, "Radio " LV_SYMBOL_RIGHT, onOpenRadio, &lRadioBtn);
    lv_obj_set_style_text_font(lRadioBtn, f16, 0);

    // bottom bar: mode and band
    lv_obj_t* bot = box(scr, 0, H - BOT_H, W, BOT_H, PAN);
    if (TALL) {                                         // upright: the modes, then the bands in two rows
        mxMode = matrix(bot, 10, 6, W - 20, 50, kModeMap, onMode);
        int n = 0, half = (kNumBands + 1) / 2;
        for (int i = 0; i < kNumBands; i++) {
            if (i == half) kBandMap[n++] = "\n";
            kBandMap[n++] = kBands[i].name;
        }
        kBandMap[n] = "";
        mxBand = matrix(bot, 10, 60, W - 20, BOT_H - 64, kBandMap, onBand);
    } else {
        mxMode = matrix(bot, 10, 8, 360, BOT_H - 16, kModeMap, onMode);
        for (int i = 0; i < kNumBands; i++) kBandMap[i] = kBands[i].name;
        kBandMap[kNumBands] = "";
        mxBand = matrix(bot, 380, 8, W - 380 - 10, BOT_H - 16, kBandMap, onBand);
    }

    buildLogScreen();
    buildLogEditScreen();
    buildRadioScreen();
    buildLoggerScreen();
    buildAprsScreen();
    buildSettingsScreen();
    buildTrainerScreen();
    buildGpsScreen();
    buildPropScreen();
    buildRptScreen();
    buildRptEditScreen();
    touchGuardInstall();
    buildLogMapScreen();
    lv_timer_create(refresh, 200, nullptr);
    lv_timer_create(refreshWaterfall, 125, nullptr);
    lv_timer_create([](lv_timer_t*) { stallwd_beat(STALL_UI); }, 1000, nullptr);   // the stall detector (stallwd.cpp)
    refresh(nullptr);
    showSplash();
}
