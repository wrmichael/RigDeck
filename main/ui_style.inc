// Display style (touch screen): colour themes, meter styles, knobs, and the "Display style" screen that shows them
// off. All of it is optional: theme 0 and meter style 0 are the original look, unchanged.
//   uiTheme: every colour goes through C() -> themed(); applies after a restart (like Contrast).
//   uiMeter: the header's Sig / Aud bars are replaced by one drawn meter (S, Po on TX; a thin audio / ALC bar).

// ---- colour themes ----------------------------------------------------------------------------------------------
// Each theme gives its own value for the original named colours (BG, PAN, ... NXC); any other colour in the code
// goes through the theme's transform: 0 keep, 1 one-colour tint by brightness, 2 light (lightness turned over),
// 3 stronger contrast.
struct Theme {
    const char* name;
    const char* about;
    uint32_t c[12];                                   // BG PAN PAN2 LINE TXC RXC AMB TXT DIM CQC MEC NXC
    int xf;
    uint32_t tint;
};
const Theme kThemes[] = {
    {"Original", "RigDeck's own dark slate", {BG, PAN, PAN2, LINE, TXC, RXC, AMB, TXT, DIM, CQC, MEC, NXC}, 0, 0},
    {"Night red", "Red only: keeps your night vision", {0x0a0000, 0x160404, 0x210707, 0x3f0f0f, 0xff6a4a, 0xc23b2c, 0xff8a3a, 0xe0523e, 0x8f2c22, 0xff7a62, 0xff9a86, 0xffb49a}, 1, 0xff3b2a},
    {"Amber terminal", "Glowing amber, like an old terminal", {0x0b0700, 0x171002, 0x221906, 0x40300a, 0xff5a1f, 0xffc84a, 0xffd88a, 0xffb84d, 0x9e7024, 0xffe2a6, 0xff8f5e, 0xfff0c8}, 1, 0xffb000},
    {"Green phosphor", "P1 green screen", {0x020a04, 0x06150b, 0x0b1f11, 0x163a21, 0xe8ff7a, 0x36ff7a, 0xb8ff5c, 0x5dff8c, 0x2b8c4a, 0x9cffc2, 0xd8ff8a, 0xc8ffd8}, 1, 0x33ff66},
    {"Ocean", "Deep blue and teal", {0x061521, 0x0b2233, 0x112e43, 0x1d4560, 0xff6b6b, 0x36d6c3, 0xffc857, 0xe3f2fb, 0x7fa6bf, 0x7ad7ff, 0xffa3a3, 0x7dffb0}, 0, 0},
    {"Walnut & brass", "A wooden cabinet with brass and cream", {0x1a120c, 0x2a1c12, 0x36251a, 0x523b28, 0xe0533c, 0x9fcf6a, 0xe8b04a, 0xf1e4c8, 0xb29a78, 0xf3c98b, 0xf0a08c, 0xd6f0a0}, 0, 0},
    {"High contrast", "Black and white, strong colours", {0x000000, 0x000000, 0x141414, 0x9a9a9a, 0xff3030, 0x00ff66, 0xffff00, 0xffffff, 0xd8d8d8, 0x00e5ff, 0xff9090, 0x80ff80}, 3, 0},
    {"Daylight", "Light panels for bright sun", {0xe9eef2, 0xffffff, 0xdde6ec, 0xb4c3ce, 0xc62828, 0x1b8a4c, 0xa86400, 0x15212a, 0x56656f, 0x0b6fa8, 0xb33a3a, 0x1c7a1c}, 2, 0},
    {"Colour-blind safe", "Blue / orange in place of green / red (Okabe-Ito)", {BG, PAN, PAN2, LINE, 0xd55e00, 0x56b4e9, 0xe69f00, TXT, DIM, 0xf0e442, 0xcc79a7, 0x009e73}, 0, 0},
    // Claude's Choice (a whole look: with its own meter and knobs, kClaudeMeter / kClaudeCtl): warm graphite panels,
    // copper for the frequency and highlights, cream text, sage for receive, coral for transmit.
    {"Claude's Choice", "Graphite and copper, amber meter, silver knobs", {0x121110, 0x1c1a17, 0x27231f, 0x3b352f, 0xee6b55, 0x74c69d, 0xe5965f, 0xf2ece4, 0x9c9288, 0x8ec8e8, 0xf5ab93, 0xa5e07e}, 0, 0},
};
const int kNumThemes = sizeof kThemes / sizeof kThemes[0];
// Claude's Choice is a whole look: picking it also sets this header meter (MS_VINTAGE, in the meter list below) and
// the Radio page's level controls as Aluminium skirt knobs (uiCtl 1).
const int kClaudeTheme = 9, kClaudeMeter = 2, kClaudeCtl = 1;
const uint32_t kNamed[12] = {BG, PAN, PAN2, LINE, TXC, RXC, AMB, TXT, DIM, CQC, MEC, NXC};

uint32_t themed(uint32_t rgb) {
    if (gTheme <= 0 || gTheme >= kNumThemes) return rgb;
    const Theme& t = kThemes[gTheme];
    for (int i = 0; i < 12; i++) if (rgb == kNamed[i]) return t.c[i];
    int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    auto clamp = [](float v) { return v < 0 ? 0 : v > 255 ? 255 : (int)v; };
    if (t.xf == 1) {                                  // one colour: brightness -> the tint
        float l = (0.3f * r + 0.59f * g + 0.11f * b) / 255.0f;
        l = l < 0.05f ? l : 0.05f + (l - 0.05f) * 1.08f;
        return (uint32_t)clamp(((t.tint >> 16) & 255) * l) << 16 | (uint32_t)clamp(((t.tint >> 8) & 255) * l) << 8 | (uint32_t)clamp((t.tint & 255) * l);
    }
    if (t.xf == 2) {                                  // light: turn the lightness over, keep the hue
        float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
        float mx = std::max(rf, std::max(gf, bf)), mn = std::min(rf, std::min(gf, bf)), l = (mx + mn) / 2;
        float nl = 0.97f - l * 0.85f, k = (nl - l);
        return (uint32_t)clamp((rf + k) * 255) << 16 | (uint32_t)clamp((gf + k) * 255) << 8 | (uint32_t)clamp((bf + k) * 255);
    }
    if (t.xf == 3) {                                  // stronger contrast around a dark grey
        auto f = [&](int v) { return clamp(30 + (v - 30) * 1.5f); };
        return (uint32_t)f(r) << 16 | (uint32_t)f(g) << 8 | (uint32_t)f(b);
    }
    return rgb;
}

bool themeMono() { return gTheme > 0 && gTheme < kNumThemes && kThemes[gTheme].xf == 1; }
// A meter face's own colour (amber face, LCD green ...), turned to the theme's one colour in a one-colour theme so
// a night-red screen stays red.
lv_color_t faceC(uint32_t rgb) { return lv_color_hex(themeMono() ? themed(rgb) : rgb); }

// ---- meters -------------------------------------------------------------------------------------------------------
enum { MS_ORIGINAL, MS_LED, MS_VINTAGE, MS_BLACKFACE, MS_ARC, MS_LCD, MS_NIXIE, MS_COUNT };
const char* kMeterNames[MS_COUNT] = {"Original bars", "LED bargraph", "Vintage amber", "Black-face", "Arc dial", "LCD segments", "Nixie readout"};
enum { MK_SIG, MK_PO, MK_SWR, MK_ALC, MK_AUD, MK_S, MK_COMP, MK_ID, MK_VD };   // what a meter shows (MK_SIG: S, or Po while
                                                       // transmitting; MK_S: S only; COMP / Id / Vd: the Radio page)

struct MeterVals {                                     // the radio's readings, as the meters use them
    bool tx = false;
    float s = 0, po = 0, swr = 1, alc = 0, aud = 0;    // s: raw 0..241 (S9 = 120); po, alc, aud: 0..1; swr: ratio
    float comp = 0, id = 0, vd = 0;                    // fractions of the radio's own full scale (raw 0..241)
    int lvlDb = -99;
};
MeterVals gMv;                                         // live, from refresh()
bool gMvDemo = false;                                  // the Display style screen's demo sweep

float swrOf(int raw) { return raw <= 48 ? 1 + raw / 96.0f : (raw <= 80 ? 1.5f + (raw - 48) / 64.0f : 2 + (raw - 80) / 40.0f); }
void meterVals(const App::UiState& s) {
    if (gMvDemo) return;                               // the Display style screen's demo has the meters
    gMv.tx = s.txOn || s.ptt;
    gMv.s = (float)std::max(0, std::min(241, s.smeter));
    gMv.po = std::min(1.0f, s.po / 213.0f);
    gMv.swr = gMv.tx ? swrOf(s.swr) : 1.0f;
    gMv.alc = std::min(1.0f, s.alc / (float)s.alcFull);
    gMv.aud = std::max(0.0f, std::min(1.0f, (s.lvlDb + 60) / 60.0f));
    gMv.lvlDb = s.lvlDb;
    gMv.comp = std::min(1.0f, s.comp / 241.0f);
    gMv.id = std::min(1.0f, s.idd / 241.0f);
    gMv.vd = std::min(1.0f, s.vd / 241.0f);
    if (!gMv.tx) gMv.po = gMv.alc = gMv.comp = gMv.id = 0;   // the radio's last TX readings are held: not live while receiving
}

struct Scale { float at; const char* txt; };
// Fraction of full scale, the ticks, where the red part starts (> 1: none) and the reading as text.
// zone: the backlight colour by value (1 green, 2 amber, 3 red): every meter is green at rest and turns amber near
// danger, red for too much (Wayne, 2027-01-02), e.g. SWR under 2 green, 2-3 amber, 3 and over red.
struct Reading { float frac; const Scale* ticks; int nt; float red; char text[24]; bool tx; int zone; };
int zoneBy(float v, float amber, float red) { return v >= red ? 3 : (v >= amber ? 2 : 1); }
const Scale kSTicks[] = {{6.7f / 241, "1"}, {33.3f / 241, "3"}, {60.0f / 241, "5"}, {86.7f / 241, "7"}, {113.3f / 241, "9"}, {160.0f / 241, "+20"}, {200.0f / 241, "+40"}, {240.0f / 241, "+60"}};
const Scale kPctTicks[] = {{0, "0"}, {0.25f, "25"}, {0.5f, "50"}, {0.75f, "75"}, {1, "100"}};
const Scale kSwrTicks[] = {{0, "1"}, {0.333f, "2"}, {0.667f, "3"}, {1, "4"}};   // 1 to 4, even steps (Wayne)
const Scale kAudTicks[] = {{0, "-60"}, {0.333f, "-40"}, {0.667f, "-20"}, {0.95f, "-3"}};
float swrFrac(float swr) { return std::min(1.0f, std::max(0.0f, (swr - 1) / 3)); }

Reading reading(const MeterVals& v, int kind) {
    Reading r{};
    r.tx = v.tx;
    r.zone = 1;                                         // green unless the value says otherwise
    if (kind == MK_SIG && v.tx) kind = MK_PO;
    switch (kind) {
    case MK_SIG:
        r.frac = v.s / 241.0f; r.ticks = kSTicks; r.nt = 8; r.red = 2;
        if (v.s <= 120) snprintf(r.text, sizeof r.text, "S%d", ((int)v.s * 9 + 60) / 120);
        else snprintf(r.text, sizeof r.text, "S9+%d", ((int)v.s - 120) / 2);
        break;
    case MK_PO:
        r.frac = v.po; r.ticks = kPctTicks; r.nt = 5; r.red = 2; r.tx = true;
        snprintf(r.text, sizeof r.text, "Po %d%%", (int)(v.po * 100 + 0.5f));
        break;
    case MK_SWR:
        r.frac = swrFrac(v.swr); r.ticks = kSwrTicks; r.nt = 4; r.red = 0.667f;
        snprintf(r.text, sizeof r.text, "SWR %.1f", v.swr);
        r.zone = zoneBy(v.swr, 2.0f, 3.0f);
        break;
    case MK_ALC:
        r.frac = v.alc; r.ticks = kPctTicks; r.nt = 5; r.red = 0.75f;
        snprintf(r.text, sizeof r.text, "ALC %d%%", (int)(v.alc * 100 + 0.5f));
        r.zone = zoneBy(v.alc, 0.6f, 0.75f);
        break;
    case MK_S:
        r.frac = v.s / 241.0f; r.ticks = kSTicks; r.nt = 8; r.red = 2;
        if (v.s <= 120) snprintf(r.text, sizeof r.text, "S%d", ((int)v.s * 9 + 60) / 120);
        else snprintf(r.text, sizeof r.text, "S9+%d", ((int)v.s - 120) / 2);
        break;
    case MK_COMP:                                       // the radio's COMP scale; over two thirds: compressing hard
        r.frac = v.comp; r.ticks = kPctTicks; r.nt = 5; r.red = 0.85f; r.tx = true;
        snprintf(r.text, sizeof r.text, "COMP %d%%", (int)(v.comp * 100 + 0.5f));
        r.zone = zoneBy(v.comp, 0.67f, 0.85f);
        break;
    case MK_ID:
        r.frac = v.id; r.ticks = kPctTicks; r.nt = 5; r.red = 0.9f; r.tx = true;
        snprintf(r.text, sizeof r.text, "Id %d%%", (int)(v.id * 100 + 0.5f));
        r.zone = zoneBy(v.id, 0.75f, 0.9f);
        break;
    case MK_VD:
        r.frac = v.vd; r.ticks = kPctTicks; r.nt = 5; r.red = 2;
        snprintf(r.text, sizeof r.text, "Vd %d%%", (int)(v.vd * 100 + 0.5f));
        break;
    default:
        r.frac = v.aud; r.ticks = kAudTicks; r.nt = 4; r.red = 0.95f;
        if (v.lvlDb <= -99 && !gMvDemo) snprintf(r.text, sizeof r.text, "no audio");
        else snprintf(r.text, sizeof r.text, "%d dB", (int)(v.aud * 60 - 60));
        r.zone = zoneBy(v.aud, 0.9f, 0.95f);            // -6 dB amber, -3 dB red: near clipping
        break;
    }
    r.frac = std::max(0.0f, std::min(1.0f, r.frac));
    return r;
}

struct Gauge {
    int style, kind;
    bool sub;                                          // a thin second bar at the bottom: audio (RX) / ALC (TX)
    bool mark = false;                                 // the meter's name drawn faintly across its face (Wayne)
    float shown = 0, peak = 0;                         // the needle's position (eased), the LED peak hold
    uint32_t peakAt = 0;
};

// drawing helpers (they all draw into the object's layer during LV_EVENT_DRAW_MAIN)
void dRect(lv_layer_t* L, int x1, int y1, int x2, int y2, uint32_t col, int radius = 0, lv_opa_t opa = LV_OPA_COVER,
           int border = 0, uint32_t bcol = 0) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = C(col);
    d.bg_opa = opa;
    d.radius = radius;
    if (border) { d.border_width = border; d.border_color = C(bcol); d.border_opa = LV_OPA_COVER; }
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(L, &d, &a);
}
void dRectRaw(lv_layer_t* L, int x1, int y1, int x2, int y2, uint32_t col, int radius = 0) {   // a fixed colour (meter faces)
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = faceC(col);
    d.bg_opa = LV_OPA_COVER;
    d.radius = radius;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_rect(L, &d, &a);
}
void dLine(lv_layer_t* L, float x1, float y1, float x2, float y2, lv_color_t col, int w, lv_opa_t opa = LV_OPA_COVER) {
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = col;
    d.width = w;
    d.opa = opa;
    d.round_start = d.round_end = 1;
    d.p1.x = x1; d.p1.y = y1; d.p2.x = x2; d.p2.y = y2;
    lv_draw_line(L, &d);
}
void dArc(lv_layer_t* L, int cx, int cy, int r, float a1, float a2, lv_color_t col, int w, bool round = false) {
    if (a2 <= a1 + 0.2f || r <= 0) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx; d.center.y = cy;
    d.radius = (uint16_t)r;
    d.start_angle = a1; d.end_angle = a2;
    d.width = w;
    d.color = col;
    d.rounded = round;
    lv_draw_arc(L, &d);
}
void dText(lv_layer_t* L, int x1, int y1, int x2, int y2, const char* txt, const lv_font_t* f, lv_color_t col,
           lv_text_align_t al = LV_TEXT_ALIGN_CENTER, lv_opa_t opa = LV_OPA_COVER) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = txt;
    d.text_local = 1;                                  // copied: the text is gone when the layer is drawn
    d.font = f;
    d.color = col;
    d.opa = opa;
    d.align = al;
    lv_area_t a = {x1, y1, x2, y2};
    lv_draw_label(L, &d, &a);
}
uint32_t zoneRgb(int zone) { return zone == 3 ? 0xff3a30 : zone == 2 ? 0xffb020 : 0x30d070; }   // lit colours
uint32_t zoneCol(float frac, float red, bool tx) {     // green / amber / red for bars
    if (frac >= red) return TXC;
    if (red < 1.5f && frac >= red * 0.8f) return AMB;
    return tx ? AMB : RXC;
}

// A big, flat arc as short lines (the arc drawing's radius mask does not handle a radius of a thousand pixels).
void dArcLines(lv_layer_t* L, float cx, float cy, float r, float a1, float a2, lv_color_t col, int w) {
    if (a2 <= a1) return;
    int n = std::max(2, (int)((a2 - a1) / 2.5f));
    float px = 0, py = 0;
    for (int i = 0; i <= n; i++) {
        float t = (a1 + (a2 - a1) * i / n) * 3.14159f / 180;
        float x = cx + cosf(t) * r, y = cy + sinf(t) * r;
        if (i) dLine(L, px, py, x, y, col, w);
        px = x; py = y;
    }
}

// Needle meters: an arc around a pivot below the face. Angles in LVGL's sense (0 = right, clockwise).
void drawNeedle(lv_layer_t* L, const lv_area_t& a, const Reading& r, float pos, bool vintage) {
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    uint32_t face = vintage ? 0xf1c46a : 0x101214, ink = vintage ? 0x2a1a08 : 0xe8e8e8, needle = vintage ? 0x1a0d04 : 0xff7a1a;
    // The backlight by value: the amber face turns green / red (amber stays amber); the black face gets a lit bezel.
    if (vintage && r.zone == 1) face = 0xa6dc9a;
    if (vintage && r.zone == 3) face = 0xf2917c;
    uint32_t redc = vintage ? 0xb0201a : 0xff4040;
    dRectRaw(L, a.x1, a.y1, a.x2, a.y2, !vintage && r.zone ? zoneRgb(r.zone) : (vintage ? 0x6b4a1e : 0x2a2a2a), 6);   // bezel
    dRectRaw(L, a.x1 + 3, a.y1 + 3, a.x2 - 3, a.y2 - 3, face, 4);
    if (vintage) dRectRaw(L, a.x1 + 3, a.y1 + 3, a.x2 - 3, a.y1 + 3 + (h - 6) / 3,
                          r.zone == 1 ? 0xc4ecb8 : r.zone == 3 ? 0xf8b6a6 : 0xf7d690, 4);   // the backlight's glow at the top
    // A flat arc, like an edgewise meter: its ends stay inside the face, with room for the numbers above them.
    bool big = h >= 66;
    float c = w * 0.40f;                                // half the arc's width
    float sag = std::max(8.0f, big ? h - 26.0f - 34.0f : h - 9.0f - 14.0f);
    float halfRad = 2 * atanf(sag / c);
    float half = halfRad * 180 / 3.14159f;
    float R = c / sinf(halfRad);
    int cx = a.x1 + w / 2;
    float topY = a.y1 + (big ? 26 : 9);                 // where the scale arc's middle sits
    int cy = (int)(topY + R);
    lv_color_t ci = faceC(ink);
    dArcLines(L, cx, cy, R, 270 - half, 270 + half, ci, 2);
    if (r.red <= 1) dArcLines(L, cx, cy, R + 2, 270 - half + 2 * half * r.red, 270 + half, faceC(redc), 5);
    for (int i = 0; i < r.nt; i++) {
        float ang = (270 - half + 2 * half * r.ticks[i].at) * 3.14159f / 180;
        float ca = cosf(ang), sa = sinf(ang);
        dLine(L, cx + ca * R, cy + sa * R, cx + ca * (R - (big ? 9 : 6)), cy + sa * (R - (big ? 9 : 6)), ci, 2);
        if (big) {
            int tx = (int)(cx + ca * (R + 14)), ty = (int)(cy + sa * (R + 14));
            int x1 = tx - 24, x2 = tx + 24;              // kept inside the face: "100" was cut to "10" on a narrow meter
            if (x2 > a.x2 - 3) { x1 -= x2 - (a.x2 - 3); x2 = a.x2 - 3; }
            if (x1 < a.x1 + 3) { x2 += a.x1 + 3 - x1; x1 = a.x1 + 3; }
            lv_text_align_t al = tx + 24 > a.x2 - 3 ? LV_TEXT_ALIGN_RIGHT : tx - 24 < a.x1 + 3 ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER;
            dText(L, x1, ty - 10, x2, ty + 10, r.ticks[i].txt, &lv_font_montserrat_16, ci, al);
        }
    }
    if (big) dText(L, a.x1 + 8, a.y2 - 26, a.x1 + 120, a.y2 - 6, r.tx ? "TX" : "RX", &lv_font_montserrat_16, ci, LV_TEXT_ALIGN_LEFT);
    if (big) dText(L, a.x2 - 140, a.y2 - 26, a.x2 - 8, a.y2 - 6, r.text, &lv_font_montserrat_16, ci, LV_TEXT_ALIGN_RIGHT);
    float ang = (270 - half + 2 * half * pos) * 3.14159f / 180;
    float ca = cosf(ang), sa = sinf(ang);
    float r1 = (cy - (a.y2 - 4)) / std::max(0.2f, -sa);   // from the face's bottom edge
    dLine(L, cx + ca * r1, cy + sa * r1, cx + ca * (R + 4), cy + sa * (R + 4), faceC(needle), big ? 3 : 2);
    dRectRaw(L, cx - 10, a.y2 - 8, cx + 10, a.y2 - 3, vintage ? 0x3a2410 : 0x404040, 3);   // the needle's cover
}

void drawLed(lv_layer_t* L, const lv_area_t& a, const Reading& r, float peak) {
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    bool big = h >= 60;
    int barH = big ? h - 30 : h - 2, y1 = a.y1 + 1;
    int n = std::max(10, std::min(40, w / 9)), gap = 2;
    float sw = (w - (n - 1) * gap) / (float)n;
    int lit = (int)(r.frac * n + 0.5f), pk = (int)(peak * n + 0.5f) - 1;
    for (int i = 0; i < n; i++) {
        float f = (i + 0.5f) / n;
        uint32_t col = r.zone ? zoneRgb(r.zone) : f >= r.red ? 0xff3030 : (r.red < 1.5f && f >= r.red * 0.8f) ? 0xffc020 : (r.tx ? 0xffa020 : 0x30e070);
        int x1 = a.x1 + (int)(i * (sw + gap));
        bool on = i < lit || i == pk;
        dRect(L, x1, y1, x1 + (int)sw - 1, y1 + barH - 1, col, 2, on ? LV_OPA_COVER : LV_OPA_20);
    }
    if (big) {
        for (int i = 0; i < r.nt; i++) {
            int x = a.x1 + (int)(r.ticks[i].at * (w - 1));
            x = std::max((int)a.x1 + 14, std::min((int)a.x2 - 14, x));          // the end numbers stay inside
            dText(L, x - 24, y1 + barH + 4, x + 24, y1 + barH + 24, r.ticks[i].txt, &lv_font_montserrat_16, C(DIM));
        }
    }
}

void drawArcDial(lv_layer_t* L, const lv_area_t& a, const Reading& r, float pos) {
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    bool semi = h < w * 0.6f;
    int rad = semi ? std::min(w / 2 - 4, h - 6) : std::min(w, h) / 2 - 6;
    int cx = a.x1 + w / 2, cy = semi ? a.y2 - 3 : a.y1 + h / 2 + rad / 6;
    float a1 = semi ? 180 : 150, a2 = semi ? 360 : 390, span = a2 - a1;
    int tw = std::max(4, rad / 6);
    dArc(L, cx, cy, rad, a1, a2, C(LINE), tw, true);
    uint32_t col = zoneCol(pos, r.red, r.tx);
    if (r.zone) dArc(L, cx, cy, rad, a1, a1 + span * pos, lv_color_hex(zoneRgb(r.zone)), tw, true);
    else dArc(L, cx, cy, rad, a1, a1 + span * pos, C(col), tw, true);
    if (r.red <= 1) dArc(L, cx, cy, rad + tw / 2 + 3, a1 + span * r.red, a2, C(TXC), 2);
    const lv_font_t* f = rad > 70 ? &lv_font_montserrat_28 : (rad > 34 ? &lv_font_montserrat_20 : &lv_font_montserrat_16);
    int fh = lv_font_get_line_height(f);
    int ty = semi ? cy - fh - 2 : cy - fh / 2;
    dText(L, cx - rad, ty, cx + rad, ty + fh, r.text, f, C(TXT));
    if (!semi && rad > 60)
        for (int i = 0; i < r.nt; i++) {
            float ang = (a1 + span * r.ticks[i].at) * 3.14159f / 180;
            int tx = (int)(cx + cosf(ang) * (rad - tw - 16)), ty2 = (int)(cy + sinf(ang) * (rad - tw - 16));
            dText(L, tx - 22, ty2 - 9, tx + 22, ty2 + 9, r.ticks[i].txt, &lv_font_montserrat_16, C(DIM));
        }
}

void drawLcd(lv_layer_t* L, const lv_area_t& a, const Reading& r) {
    int h = lv_area_get_height(&a);
    // The LCD's backlight by value: green-grey as usual, amber or red when the reading calls for it.
    const uint32_t bg = r.zone == 2 ? 0xd9c27e : r.zone == 3 ? 0xe39a86 : 0xa9b99b, seg = 0x1b2618,
                   off = r.zone == 2 ? 0xc9b06c : r.zone == 3 ? 0xd38876 : 0x9aab8c;
    dRectRaw(L, a.x1, a.y1, a.x2, a.y2, 0x3a4436, 6);
    dRectRaw(L, a.x1 + 3, a.y1 + 3, a.x2 - 3, a.y2 - 3, bg, 4);
    bool big = h >= 60;
    int tx1 = a.x1 + 8, tx2 = a.x2 - 8, top = a.y1 + (big ? 26 : 6), bot = a.y2 - (big ? 10 : 6);
    if (big) {
        dText(L, tx1, a.y1 + 5, tx1 + 60, a.y1 + 23, r.tx ? "TX" : "RX", &lv_font_montserrat_16, faceC(seg), LV_TEXT_ALIGN_LEFT);
        dText(L, tx2 - 150, a.y1 + 5, tx2, a.y1 + 23, r.text, &lv_font_montserrat_16, faceC(seg), LV_TEXT_ALIGN_RIGHT);
    }
    int n = std::max(12, std::min(36, (tx2 - tx1) / 7));
    float sw = (tx2 - tx1) / (float)n;
    int lit = (int)(r.frac * n + 0.5f);
    for (int i = 0; i < n; i++) {
        int x = tx1 + (int)(i * sw);
        int segTop = top + (int)((bot - top) * 0.45f * (1 - (float)i / n));   // rising bars, like a radio's LCD
        dRectRaw(L, x, segTop, x + (int)sw - 3, bot, i < lit ? seg : off, 1);
    }
}

void drawNixie(lv_layer_t* L, const lv_area_t& a, const Reading& r) {
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    dRectRaw(L, a.x1, a.y1, a.x2, a.y2, 0x0c0806, 8);
    int n = (int)strlen(r.text);
    if (n < 1) return;
    const lv_font_t* f = h >= 70 ? &lv_font_montserrat_36 : (h >= 46 ? &lv_font_montserrat_28 : &lv_font_montserrat_20);
    int bar = h >= 46 ? 6 : 4;
    int cw = std::min((w - 12) / n, (int)(lv_font_get_line_height(f) * 0.75f));
    int x0 = a.x1 + (w - cw * n) / 2, fh = lv_font_get_line_height(f), y0 = a.y1 + (h - bar - 4 - fh) / 2;
    char one[2] = {0, 0};
    for (int i = 0; i < n; i++) {
        int x = x0 + i * cw;
        dRectRaw(L, x + 1, y0 - 2, x + cw - 2, y0 + fh + 1, 0x1c1410, 6);                 // the tube
        one[0] = r.text[i];
        dText(L, x - 2, y0 + 1, x + cw + 2, y0 + fh + 1, one, f, faceC(0x7a2a00), LV_TEXT_ALIGN_CENTER, LV_OPA_70);   // glow
        dText(L, x, y0, x + cw, y0 + fh, one, f, faceC(0xffa040));
    }
    int bw = (int)((w - 16) * r.frac);
    dRectRaw(L, a.x1 + 8, a.y2 - bar - 3, a.x2 - 8, a.y2 - 3, 0x2a1a10, 2);
    if (bw > 0) dRectRaw(L, a.x1 + 8, a.y2 - bar - 3, a.x1 + 8 + bw, a.y2 - 3, r.zone ? zoneRgb(r.zone) : (r.frac >= r.red ? 0xff4020 : 0xff9030), 2);
}

void gaugeDraw(lv_event_t* e) {
    lv_obj_t* o = lv_event_get_target_obj(e);
    Gauge* g = (Gauge*)lv_obj_get_user_data(o);
    if (!g) return;
    lv_layer_t* L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    if (g->sub) a.y2 -= 7;                              // room for the thin bar
    Reading r = reading(gMv, g->kind);
    switch (g->style) {
    case MS_LED: drawLed(L, a, r, g->peak); break;
    case MS_VINTAGE: drawNeedle(L, a, r, g->shown, true); break;
    case MS_BLACKFACE: drawNeedle(L, a, r, g->shown, false); break;
    case MS_ARC: drawArcDial(L, a, r, g->shown); break;
    case MS_LCD: drawLcd(L, a, r); break;
    case MS_NIXIE: drawNixie(L, a, r); break;
    default: {                                          // the original bar, larger
        if (lv_area_get_height(&a) > 50 && r.ticks) {    // a tall cell (Radio page): a bar with its scale under it
            int w = lv_area_get_width(&a) - 24, ty = a.y1 + lv_area_get_height(&a) / 2 + 8;
            for (int i = 0; i < r.nt; i++) {
                int tx = a.x1 + 12 + (int)(w * r.ticks[i].at);
                dRectRaw(L, tx, ty - 6, tx + 1, ty - 1, 0x6a7780, 0);
                dText(L, tx - 20, ty, tx + 20, ty + 18, r.ticks[i].txt, &lv_font_montserrat_14, lv_color_hex(0x8a98a2), LV_TEXT_ALIGN_CENTER);
            }
            a.y2 = ty - 8;
            a.y1 = a.y2 - 22;
            a.x1 += 12 - 2;
            a.x2 -= 12 - 2;
        }
        dRect(L, a.x1, a.y1, a.x2, a.y2, 0x0b1014, 3);
        int x2 = a.x1 + (int)((lv_area_get_width(&a) - 1) * r.frac);
        if (x2 > a.x1) {
            if (r.zone) dRectRaw(L, a.x1, a.y1, x2, a.y2, zoneRgb(r.zone), 3);
            else dRect(L, a.x1, a.y1, x2, a.y2, r.tx ? TXC : RXC, 3);
        }
        break;
    }
    }
    if (g->mark) {                                      // a watermark: what the meter shows, faint, across the middle
        int kind = g->kind == MK_SIG && gMv.tx ? MK_PO : g->kind;
        const char* nm = kind == MK_SIG || kind == MK_S ? "S" : kind == MK_PO ? "Po" : kind == MK_SWR ? "SWR" : kind == MK_ALC ? "ALC" : "";
        lv_area_t b;
        lv_obj_get_coords(o, &b);
        // Centred on the face, a little larger (Wayne); dark ink on the light faces (vintage, LCD), white on the dark.
        bool light = g->style == MS_VINTAGE || g->style == MS_LCD;
        int cy = b.y1 + (b.y2 - b.y1) * 62 / 100;           // below the arc (Wayne), above the TX / reading row
        dText(L, b.x1, cy - 16, b.x2, cy + 16, nm, &lv_font_montserrat_28, lv_color_hex(light ? 0x2a1a08 : 0xffffff),
              LV_TEXT_ALIGN_CENTER, light ? 70 : 60);
    }
    if (g->sub) {                                       // audio level (RX) / ALC (TX)
        float f = gMv.tx ? gMv.alc : gMv.aud;
        float red = gMv.tx ? 0.75f : 0.95f;
        lv_area_t b;
        lv_obj_get_coords(o, &b);
        dRect(L, b.x1, b.y2 - 4, b.x2, b.y2, 0x0b1014, 2);
        int x2 = b.x1 + (int)((lv_area_get_width(&b) - 1) * f);
        if (x2 > b.x1) dRect(L, b.x1, b.y2 - 4, x2, b.y2, f >= red ? TXC : (gMv.tx ? AMB : RXC), 2);
    }
}
void gaugeDel(lv_event_t* e) { delete (Gauge*)lv_obj_get_user_data(lv_event_get_target_obj(e)); }

lv_obj_t* gauge(lv_obj_t* parent, int x, int y, int w, int h, int style, int kind, bool sub = false) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    Gauge* g = new Gauge{style, kind, sub};
    lv_obj_set_user_data(o, g);
    lv_obj_add_event_cb(o, gaugeDraw, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, gaugeDel, LV_EVENT_DELETE, nullptr);
    return o;
}
// New readings: ease the needle, hold the LED peak, redraw only when something moved.
void gaugeUpdate(lv_obj_t* o) {
    Gauge* g = (Gauge*)lv_obj_get_user_data(o);
    if (!g) return;
    float t = reading(gMv, g->kind).frac;
    float was = g->shown, pk = g->peak;
    g->shown += (t - g->shown) * 0.45f;                 // a little inertia, like a real movement
    if (fabsf(t - g->shown) < 0.004f) g->shown = t;
    if (t >= g->peak) { g->peak = t; g->peakAt = lv_tick_get(); }
    else if (lv_tick_elaps(g->peakAt) > 1200) g->peak = std::max(t, g->peak - 0.04f);
    if (was != g->shown || pk != g->peak || g->style == MS_LCD || g->style == MS_NIXIE || g->style == MS_ORIGINAL || g->sub)
        lv_obj_invalidate(o);
}
// Three meters in a row, S (Po while transmitting), SWR and ALC, their names as watermarks, in the chosen style:
// the upright main screen and the SSB/CW screen's Meter view (Wayne, 2026-12-24).
void meterRow(lv_obj_t* parent, int x, int y, int w, int h, lv_obj_t** out) {
    const int kinds[3] = {MK_SIG, MK_SWR, MK_ALC}, gw = (w - 12) / 3;
    for (int i = 0; i < 3; i++) {
        out[i] = gauge(parent, x + i * (gw + 6), y, gw, h, rpStyle(), kinds[i]);
        ((Gauge*)lv_obj_get_user_data(out[i]))->mark = true;
    }
}
void gaugeSetStyle(lv_obj_t* o, int style);
void meterRowUpdate(lv_obj_t** g) { for (int i = 0; i < 3; i++) { gaugeSetStyle(g[i], rpStyle()); gaugeUpdate(g[i]); } }
// The meter strip: S (Po while transmitting), SWR and ALC in the same place on every screen that transmits, right
// under its header (Wayne, 2026-12-25: "you always know where to find them"), in the meter style chosen on the
// Display style screen; the Original style is three thin bars.
struct BarStrip { lv_obj_t* box; lv_obj_t* bar[3]; lv_obj_t* val[3]; lv_obj_t* g[3]; };
std::vector<BarStrip> gStrips;
void meterStrip(lv_obj_t* parent, int y, int h) {
    BarStrip s{};
    s.box = box(parent, 0, y, W, h, PAN);               // the header's colour: it reads as the header's last row
    lv_obj_set_style_border_side(s.box, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(s.box, 1, 0);
    lv_obj_set_style_border_color(s.box, C(LINE), 0);
    if (NEEDLES) meterRow(s.box, 8, 2, W - 16, h - 5, s.g);
    else {
        const int tw = W / 3, lw = TALL ? 80 : 104;
        for (int i = 0; i < 3; i++) {
            int x = i * tw + 10;
            s.val[i] = label(s.box, x, (h - 18) / 2 - 1, &lv_font_montserrat_16, DIM, "");
            lv_obj_set_width(s.val[i], lw);
            lv_label_set_long_mode(s.val[i], LV_LABEL_LONG_MODE_CLIP);
            s.bar[i] = meter(s.box, x + lw, (h - 10) / 2, tw - lw - 22);
            lv_obj_set_style_bg_color(s.bar[i], C(LINE), LV_PART_MAIN);   // the track shows when the reading is 0
        }
    }
    lv_obj_add_flag(s.box, LV_OBJ_FLAG_CLICKABLE);      // a tap: the Display style screen (as the header meter was)
    lv_obj_add_event_cb(s.box, onOpenStyle, LV_EVENT_CLICKED, nullptr);
    for (uint32_t i = 0; i < lv_obj_get_child_count(s.box); i++) {
        lv_obj_t* c = lv_obj_get_child(s.box, i);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_event_cb(s.box, [](lv_event_t* e) {          // a screen built again: forget the old strip
        lv_obj_t* o = lv_event_get_target_obj(e);
        for (size_t i = 0; i < gStrips.size(); i++) if (gStrips[i].box == o) { gStrips.erase(gStrips.begin() + i); break; }
    }, LV_EVENT_DELETE, nullptr);
    gStrips.push_back(s);
}
void barStripsUpdate() {
    lv_obj_t* scr = lv_screen_active();
    const int kinds[3] = {MK_SIG, MK_SWR, MK_ALC};
    for (BarStrip& s : gStrips) {
        if (lv_obj_get_screen(s.box) != scr) continue;     // only the one in view
        if (s.g[0]) { meterRowUpdate(s.g); continue; }
        for (int i = 0; i < 3; i++) {
            Reading r = reading(gMv, kinds[i]);
            int v = (int)(r.frac * 100 + 0.5f);
            if (lv_bar_get_value(s.bar[i]) != v) lv_bar_set_value(s.bar[i], v, LV_ANIM_OFF);
            uint32_t c = r.zone == 3 ? TXC : r.zone == 2 ? AMB : RXC;   // green until near danger (Wayne)
            setBg(s.bar[i], c, LV_PART_INDICATOR);
            setText(s.val[i], r.text);
        }
    }
}

void gaugeSetStyle(lv_obj_t* o, int style) {
    Gauge* g = (Gauge*)lv_obj_get_user_data(o);
    if (g && g->style != style) { g->style = style; lv_obj_invalidate(o); }
}

// ---- knobs ----------------------------------------------------------------------------------------------------------
enum { KS_SKIRT, KS_CHICKEN, KS_LEDRING, KS_COUNT };
const char* kKnobNames[KS_COUNT] = {"Aluminium skirt", "Chicken-head", "LED-ring encoder"};
struct Knob {
    int style;
    int value;                                          // 0..100
    void (*changed)(int v, bool done);
    int dragFrom = 0, valFrom = 0;
};
void knobDraw(lv_event_t* e) {
    lv_obj_t* o = lv_event_get_target_obj(e);
    Knob* k = (Knob*)lv_obj_get_user_data(o);
    if (!k) return;
    lv_layer_t* L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    int cx = a.x1 + w / 2, cy = a.y1 + h / 2, R = std::min(w, h) / 2 - 4;
    float ang = (135 + 270 * k->value / 100.0f) * 3.14159f / 180;   // 7 o'clock to 5 o'clock
    float ca = cosf(ang), sa = sinf(ang);
    // the scale around it
    for (int i = 0; i <= 10; i++) {
        float t = (135 + 27 * i) * 3.14159f / 180;
        dLine(L, cx + cosf(t) * (R - 2), cy + sinf(t) * (R - 2), cx + cosf(t) * (R - (i % 5 ? 8 : 13)), cy + sinf(t) * (R - (i % 5 ? 8 : 13)), C(DIM), 2);
    }
    int kr = R - 18;
    if (k->style == KS_SKIRT) {
        dRectRaw(L, cx - kr, cy - kr, cx + kr, cy + kr, 0x9aa3aa, LV_RADIUS_CIRCLE);            // the skirt
        dRectRaw(L, cx - kr + 4, cy - kr + 4, cx + kr - 4, cy + kr - 4, 0xc8cfd4, LV_RADIUS_CIRCLE);
        int cap = kr * 2 / 3;
        dRectRaw(L, cx - cap, cy - cap, cx + cap, cy + cap, 0x7d868d, LV_RADIUS_CIRCLE);           // the knurled cap
        for (int i = 0; i < 24; i++) {
            float t = i * 3.14159f / 12;
            dLine(L, cx + cosf(t) * (cap - 5), cy + sinf(t) * (cap - 5), cx + cosf(t) * cap, cy + sinf(t) * cap, faceC(0x5a6268), 1);
        }
        dLine(L, cx + ca * (kr - 14), cy + sa * (kr - 14), cx + ca * (kr - 2), cy + sa * (kr - 2), faceC(0x1b1b1b), 4);
    } else if (k->style == KS_CHICKEN) {
        dRectRaw(L, cx - kr / 2, cy - kr / 2, cx + kr / 2, cy + kr / 2, 0x1a1a1a, LV_RADIUS_CIRCLE);
        dLine(L, cx - ca * kr * 0.55f, cy - sa * kr * 0.55f, cx + ca * kr, cy + sa * kr, faceC(0x1a1a1a), std::max(10, kr / 3));   // the head
        dLine(L, cx + ca * kr * 0.35f, cy + sa * kr * 0.35f, cx + ca * (kr - 4), cy + sa * (kr - 4), faceC(0xf2f2f2), 3);          // white line
    } else {
        dRectRaw(L, cx - kr, cy - kr, cx + kr, cy + kr, 0x22272b, LV_RADIUS_CIRCLE);
        dRectRaw(L, cx - kr + 6, cy - kr + 6, cx + kr - 6, cy + kr - 6, 0x2e3439, LV_RADIUS_CIRCLE);
        int lit = k->value * 15 / 100;
        for (int i = 0; i < 15; i++) {
            float t = (135 + 270 * i / 14.0f) * 3.14159f / 180;
            int x = (int)(cx + cosf(t) * (R - 9)), y = (int)(cy + sinf(t) * (R - 9));
            dRect(L, x - 4, y - 4, x + 4, y + 4, i < lit ? CQC : LINE, LV_RADIUS_CIRCLE);
        }
        dRectRaw(L, (int)(cx + ca * (kr - 14)) - 4, (int)(cy + sa * (kr - 14)) - 4, (int)(cx + ca * (kr - 14)) + 4, (int)(cy + sa * (kr - 14)) + 4, 0x7fd0ff, LV_RADIUS_CIRCLE);
    }
    char b[8];
    snprintf(b, sizeof b, "%d", k->value);
    dText(L, a.x1, a.y2 - 22, a.x2, a.y2, b, &lv_font_montserrat_20, C(TXT));
}
void knobInput(lv_event_t* e) {                       // drag up / right to turn it up
    lv_obj_t* o = lv_event_get_target_obj(e);
    Knob* k = (Knob*)lv_obj_get_user_data(o);
    lv_indev_t* in = lv_indev_active();
    if (!k || !in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) { k->dragFrom = p.x - p.y; k->valFrom = k->value; return; }
    int v = std::max(0, std::min(100, k->valFrom + (int)(p.x - p.y - k->dragFrom) / 2));
    if (c == LV_EVENT_PRESSING && v != k->value) {
        k->value = v;
        lv_obj_invalidate(o);
        if (k->changed) k->changed(v, false);
    } else if (c == LV_EVENT_RELEASED && k->changed) k->changed(k->value, true);
}
void knobDel(lv_event_t* e) { delete (Knob*)lv_obj_get_user_data(lv_event_get_target_obj(e)); }
lv_obj_t* knob(lv_obj_t* parent, int x, int y, int size, int style, int value, void (*changed)(int, bool)) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, size, size + 24);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(o, new Knob{style, value, changed});
    lv_obj_add_event_cb(o, knobDraw, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, knobInput, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(o, knobInput, LV_EVENT_PRESSING, nullptr);
    lv_obj_add_event_cb(o, knobInput, LV_EVENT_RELEASED, nullptr);
    lv_obj_add_event_cb(o, knobDel, LV_EVENT_DELETE, nullptr);
    return o;
}
void knobSet(lv_obj_t* o, int v) {
    Knob* k = (Knob*)lv_obj_get_user_data(o);
    if (k && k->value != v && !lv_obj_has_state(o, LV_STATE_PRESSED)) { k->value = v; lv_obj_invalidate(o); }
}

// ---- the header meter (main screen) ------------------------------------------------------------------------------
lv_obj_t* gHeadGauge = nullptr;                        // shown instead of the Sig / Aud bars when uiMeter > 0
int gHeadTxShown = -1;
lv_obj_t* gHeadOrig[4] = {};                           // "Sig", its bar, "Aud", its bar
int gHeadStyle = -1;
void onOpenStyle(lv_event_t*);
void headMeterBuild(lv_obj_t* head, lv_obj_t* sigLbl, lv_obj_t* sigBar, lv_obj_t* audLbl, lv_obj_t* audBar) {
    gHeadTxShown = -1;
    gHeadOrig[0] = sigLbl; gHeadOrig[1] = sigBar; gHeadOrig[2] = audLbl; gHeadOrig[3] = audBar;
    gHeadGauge = gauge(head, lv_obj_get_style_x(sigLbl, LV_PART_MAIN) - 4, lv_obj_get_style_y(sigLbl, LV_PART_MAIN) - 5, 202, TALL ? 46 : 52, MS_LED, MK_SIG, true);
    lv_obj_add_flag(gHeadGauge, LV_OBJ_FLAG_CLICKABLE);                      // a tap: the Display style screen
    lv_obj_add_event_cb(gHeadGauge, onOpenStyle, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(gHeadGauge, LV_OBJ_FLAG_HIDDEN);
}
void headMeterRefresh() {
    int st = 0;                                        // 1.1.98: the chosen style is in the meter strip; the header keeps
                                                       // Sig / Aud (the audio level) for every style (Wayne, 2026-12-25)
    if (st != gHeadStyle) {
        gHeadStyle = st;
        bool orig = st <= 0 || st >= MS_COUNT;
        for (lv_obj_t* o : gHeadOrig) if (o) { if (orig) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
        if (orig) lv_obj_add_flag(gHeadGauge, LV_OBJ_FLAG_HIDDEN);
        else { gaugeSetStyle(gHeadGauge, st); lv_obj_remove_flag(gHeadGauge, LV_OBJ_FLAG_HIDDEN); }
    }
    if (st > 0 && !gMvDemo) gaugeUpdate(gHeadGauge);
    // the bar shows power out while transmitting: its name says so (gHeadTxShown: -1 after a rebuild)
    if (gHeadOrig[0] && (int)gMv.tx != gHeadTxShown) { gHeadTxShown = gMv.tx; setText(gHeadOrig[0], gMv.tx ? "Po" : "Sig"); }
}

// ---- the Display style screen: themes, meters, knobs ------------------------------------------------------------
lv_obj_t *scrStyle = nullptr, *stTabs, *stPages[3], *stDemoL;
std::vector<lv_obj_t*> stGauges;                       // every meter on the Meters page
std::vector<lv_obj_t*> stUseBtns, stThemeBtns;
lv_obj_t* stVolKnob = nullptr;
lv_timer_t* stTimer = nullptr;
bool stDemo = true;
const char* kStTabs[] = {"Themes", "Meters", "Knobs", ""};

std::vector<lv_obj_t*> stCtlBtns;                      // Knobs page: the Radio page's level controls
void stMarkUse() {
    for (size_t i = 0; i < stCtlBtns.size(); i++)
        setBg(stCtlBtns[i], (int)i == g_app->cfg.uiCtl ? 0x1f6b45 : PAN2);
    for (size_t i = 0; i < stUseBtns.size(); i++)
        setBg(stUseBtns[i], (int)i == g_app->cfg.uiMeter ? 0x1f6b45 : PAN2);
    for (size_t i = 0; i < stThemeBtns.size(); i++)
        lv_obj_set_style_border_width(stThemeBtns[i], (int)i == g_app->cfg.uiTheme ? 4 : 1, 0);
}
void onStCtl(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (cmd("set", {{"uiCtl", num(i)}})) note(i == 0 ? std::string("Radio page: sliders") : std::string("Radio page: knobs, ") + kKnobNames[i - 1]);
    stMarkUse();
}
void onStUse(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (cmd("set", {{"uiMeter", num(i)}})) note(std::string("Meters: ") + kMeterNames[i]);
    stMarkUse();
    if ((i > 0) != NEEDLES)                             // the screens are laid out for bars or for drawn meters
        confirm("Meters", "The screens make room for the meters at the next start.\nRestart now?", "Restart", "reboot");
}
void onStTheme(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i == kClaudeTheme) {                            // the whole look: colours, header meter and knobs together
        if (!cmd("set", {{"uiTheme", num(i)}, {"uiMeter", num(kClaudeMeter)}, {"uiCtl", num(kClaudeCtl)}})) return;
        stMarkUse();
        if (i != gTheme) confirm("Claude's Choice", "Warm graphite and copper, the Vintage amber meter and Aluminium skirt knobs.\n"
                                 "The meter and knobs are set now; the colours apply after a restart.\nRestart now?", "Restart", "reboot");
        return;
    }
    if (!cmd("set", {{"uiTheme", num(i)}})) return;
    stMarkUse();
    if (i != gTheme) confirm("Theme", std::string("The ") + kThemes[i].name + " theme applies after a restart.\nRestart now?", "Restart", "reboot");
}
void onStTab(lv_event_t* e) {
    int t = (int)lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    for (int i = 0; i < 3; i++) { if (i == t) lv_obj_remove_flag(stPages[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(stPages[i], LV_OBJ_FLAG_HIDDEN); }
}
void onStDemo(lv_event_t*) {
    stDemo = !stDemo;
    setText(stDemoL, stDemo ? "Demo: on" : "Demo: off (radio)");
}
void stTick(lv_timer_t*) {
    if (lv_screen_active() != scrStyle) return;
    if (stDemo) {                                       // sweep the readings so every meter moves
        float t = lv_tick_get() / 1000.0f;
        gMvDemo = true;
        gMv.tx = fmodf(t, 12) > 7;
        gMv.s = 120 + 110 * sinf(t * 0.9f) * (0.6f + 0.4f * sinf(t * 2.3f));
        gMv.s = std::max(0.0f, std::min(241.0f, gMv.s));
        gMv.po = 0.55f + 0.4f * sinf(t * 1.7f);
        gMv.swr = 1.3f + 0.9f * (0.5f + 0.5f * sinf(t * 0.6f));
        gMv.alc = 0.4f + 0.35f * sinf(t * 2.1f);
        gMv.aud = 0.55f + 0.35f * sinf(t * 1.3f);
        gMv.lvlDb = (int)(gMv.aud * 60 - 60);
    } else gMvDemo = false;
    for (lv_obj_t* g : stGauges) gaugeUpdate(g);
    if (stVolKnob) knobSet(stVolKnob, g_app->cfg.spkVol);
}
void stVolChanged(int v, bool done) {                 // the first knob is the real speaker volume
    spk_config(g_app->cfg.spkRadio != 0, v, false);
    if (done) cmd("set", {{"spkVol", num(v)}});
}
void onCloseStyle(lv_event_t*) {
    gMvDemo = false;
    lv_screen_load(scrSettings ? scrSettings : scrMain);
}

void buildStyleScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrStyle = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrStyle, C(BG), 0);
    lv_obj_set_style_bg_opa(scrStyle, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrStyle, LV_OBJ_FLAG_SCROLLABLE);
    // Upright (TALL): the tabs on a second header row; themes two by four; each meter style on two lines (the
    // signal meter beside Use, SWR and ALC under it); the knobs smaller, the level-control choices two by two.
    const int headH = TALL ? 124 : 64;
    lv_obj_t* head = box(scrStyle, 0, 0, W, headH, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseStyle);
    label(head, 128, 18, f20, AMB, "Display style");
    stTabs = matrix(head, TALL ? 10 : 300, TALL ? 68 : 8, TALL ? W - 20 : 480, 48, kStTabs, onStTab);
    lv_buttonmatrix_set_button_ctrl_all(stTabs, LV_BUTTONMATRIX_CTRL_CHECKABLE);
    lv_buttonmatrix_set_one_checked(stTabs, true);
    lv_buttonmatrix_set_button_ctrl(stTabs, 1, LV_BUTTONMATRIX_CTRL_CHECKED);
    button(head, TALL ? W - 230 : 794, 8, 220, 48, "Demo: on", onStDemo, &stDemoL);
    for (int i = 0; i < 3; i++) {
        stPages[i] = box(scrStyle, 0, headH, W, H - headH, BG);
        if (i != 1) lv_obj_add_flag(stPages[i], LV_OBJ_FLAG_HIDDEN);
    }

    {   // Themes: a swatch per theme, drawn in that theme's own colours (whatever theme is in use)
        lv_obj_t* pg = stPages[0];
        const int cols = TALL ? 2 : 4, cw = TALL ? (W - 32) / 2 : 245, ch = 142;
        stThemeBtns.assign(kNumThemes, nullptr);          // by theme number; shown Original, Claude's Choice, the rest
        for (int pos = 0; pos < kNumThemes; pos++) {
            const int i = pos == 0 ? 0 : pos == 1 ? kClaudeTheme : pos - 1;
            const Theme& t = kThemes[i];
            int x = 12 + (pos % cols) * (cw + 8), y = 10 + (pos / cols) * (ch + 8);
            lv_obj_t* b = lv_button_create(pg);
            lv_obj_set_pos(b, x, y);
            lv_obj_set_size(b, cw, ch);
            lv_obj_set_style_bg_color(b, lv_color_hex(t.c[0]), 0);
            lv_obj_set_style_radius(b, 10, 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_set_style_border_color(b, lv_color_hex(t.c[6]), 0);
            lv_obj_set_style_border_width(b, 1, 0);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_add_event_cb(b, onStTheme, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            stThemeBtns[i] = b;
            auto raw = [&](int bx, int by, int bw, int bh, uint32_t col) {
                lv_obj_t* o = lv_obj_create(b);
                lv_obj_remove_style_all(o);
                lv_obj_set_pos(o, bx, by);
                lv_obj_set_size(o, bw, bh);
                lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
                lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(o, 4, 0);
                lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
                return o;
            };
            raw(8, 8, cw - 16, 30, t.c[1]);                                    // a header panel
            lv_obj_t* fq = lv_label_create(b);
            lv_obj_set_pos(fq, 14, 12);
            lv_obj_set_style_text_font(fq, f16, 0);
            lv_obj_set_style_text_color(fq, lv_color_hex(t.c[6]), 0);
            lv_label_set_text(fq, "14.074.000");
            raw(130, 18, 50, 8, t.c[5]);                                       // RX bar
            raw(184, 18, 46, 8, t.c[4]);                                       // TX bar
            lv_obj_t* nm = lv_label_create(b);
            lv_obj_set_pos(nm, 12, 46);
            lv_obj_set_style_text_font(nm, f20, 0);
            lv_obj_set_style_text_color(nm, lv_color_hex(t.c[7]), 0);
            lv_label_set_text(nm, t.name);
            lv_obj_t* ab = lv_label_create(b);
            lv_obj_set_pos(ab, 12, 74);
            lv_obj_set_width(ab, cw - 24);
            lv_label_set_long_mode(ab, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_style_text_font(ab, f16, 0);
            lv_obj_set_style_text_color(ab, lv_color_hex(t.c[8]), 0);
            lv_label_set_text(ab, t.about);
            uint32_t dots[] = {t.c[9], t.c[10], t.c[11], t.c[6]};
            for (int k = 0; k < 4; k++) raw(cw - 20 - k * 18, ch - 20, 12, 12, dots[k]);
            if (i == kClaudeTheme) {                    // it sets the meter and knobs too
                lv_obj_t* tag = lv_label_create(b);
                lv_obj_set_pos(tag, 12, ch - 26);
                lv_obj_set_style_text_font(tag, f16, 0);
                lv_obj_set_style_text_color(tag, lv_color_hex(t.c[6]), 0);
                lv_label_set_text(tag, "WHOLE LOOK");
            }
        }
        lv_obj_t* tl = label(pg, 12, 10 + (kNumThemes + cols - 1) / cols * (ch + 8) + 2, f16, DIM, "Tap a theme to use it; it applies after a restart. Original is RigDeck's own look; Claude's Choice also sets the\nmeters and the knobs. Contrast (Settings, Device) works with every theme.");
        lv_obj_set_width(tl, W - 24);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);
    }

    {   // Meters: every style, live (or the demo sweep); "Use" puts it in the main screen's header
        lv_obj_t* pg = stPages[1];
        const int rh = TALL ? 130 : 78, gh = TALL ? 58 : rh - 10;
        for (int i = 1; i < MS_COUNT; i++) {
            int y = 6 + (i - 1) * rh;
            label(pg, 12, y + 4, f16, TXT, kMeterNames[i]);
            lv_obj_t* lb;
            lv_obj_t* ub = button(pg, 12, y + (TALL ? 28 : 30), 150, TALL ? 34 : 44, "Use", onStUse, &lb);   // upright: clear of SWR / ALC
            lv_obj_set_style_text_font(lb, f16, 0);
            lv_obj_remove_event_cb(ub, onStUse);
            lv_obj_add_event_cb(ub, onStUse, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            stUseBtns.resize(MS_COUNT, nullptr);
            stUseBtns[i] = ub;
            stGauges.push_back(gauge(pg, 176, y + 4, TALL ? W - 186 : 360, gh, i, MK_SIG));
            stGauges.push_back(gauge(pg, TALL ? 12 : 546, TALL ? y + 66 : y + 4, TALL ? (W - 32) / 2 : 230, gh, i, MK_SWR));
            stGauges.push_back(gauge(pg, TALL ? 20 + (W - 32) / 2 : 786, TALL ? y + 66 : y + 4, TALL ? (W - 32) / 2 : 226, gh, i, MK_ALC));
        }
        lv_obj_t* lb;
        lv_obj_t* ob = button(pg, 12, 6 + 6 * rh, 300, 44, "Use the original bars", onStUse, &lb);
        lv_obj_set_style_text_font(lb, f16, 0);
        lv_obj_remove_event_cb(ob, onStUse);
        lv_obj_add_event_cb(ob, onStUse, LV_EVENT_CLICKED, (void*)(intptr_t)0);
        stUseBtns[0] = ob;
        lv_obj_t* ml = label(pg, TALL ? 12 : 330, TALL ? 6 + 6 * rh + 50 : 6 + 6 * rh + 2, f16, DIM, TALL
            ? "Signal (S, Po while transmitting), SWR and ALC, in the meter strip under each header. Tap the strip to come here."
            : "Signal (S, Po while transmitting), SWR and ALC, in the meter strip\nunder each header. Tap the strip to come here.");
        if (TALL) { lv_obj_set_width(ml, W - 24); lv_label_set_long_mode(ml, LV_LABEL_LONG_MODE_WRAP); }
    }

    {   // Knobs
        lv_obj_t* pg = stPages[2];
        const int ks = TALL ? 160 : 220, lx = TALL ? 14 : 40, cy = TALL ? 470 : 430;
        auto wrap = [&](lv_obj_t* l, int w) { if (TALL) { lv_obj_set_width(l, w); lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP); } };
        for (int i = 0; i < KS_COUNT; i++) {
            int x = TALL ? 14 + i * 196 : 40 + i * 330;
            lv_obj_t* k = knob(pg, x, 60, ks, i, i == 0 ? g_app->cfg.spkVol : 40 + i * 15, i == 0 ? stVolChanged : nullptr);
            if (i == 0) stVolKnob = k;
            label(pg, x, 20, TALL ? f16 : f20, TXT, kKnobNames[i]);
            wrap(label(pg, x, 60 + ks + 30, f16, DIM, i == 0 ? "Speaker volume (real)" : "Demo: turns, does nothing"), 186);
        }
        wrap(label(pg, lx, TALL ? 310 : 340, f16, DIM, "Drag up or to the right to turn a knob up, down or to the left to turn it down."), W - 28);
        wrap(label(pg, lx, TALL ? 380 : 392, f20, TXT, "Radio page level controls (AF gain, RF gain, squelch, RF power, mic gain, NR):"), W - 28);
        static const char* ctl[4] = {"Sliders", kKnobNames[0], kKnobNames[1], kKnobNames[2]};
        for (int i = 0; i < 4; i++) {
            lv_obj_t* b = TALL ? button(pg, 10 + (i % 2) * 294, cy + (i / 2) * 62, 286, 52, ctl[i], onStCtl, nullptr)
                               : button(pg, 40 + i * 240, cy, 224, 52, ctl[i], onStCtl, nullptr);
            lv_obj_set_user_data(b, nullptr);
            lv_obj_remove_event_cb(b, onStCtl);
            lv_obj_add_event_cb(b, onStCtl, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            stCtlBtns.push_back(b);
        }
    }
    stMarkUse();
    stTimer = lv_timer_create(stTick, 100, nullptr);
}
void onOpenStyle(lv_event_t*) {
    if (!scrStyle) buildStyleScreen();
    stMarkUse();
    lv_screen_load(scrStyle);
}

// ---- Orientation (Settings, Device): which way the board stands -----------------------------------------------------
// The board's USB cables leave from one short edge (the panel's left edge as delivered). Four choices: wide with the
// cables on the left (as delivered) or the right (turned over), upright with the cables at the top or the bottom. The
// picture is turned in software at start-up (display.c); upright, the screens use their tall layout (600 x 1024).
lv_obj_t *scrOrient = nullptr, *orDot[4] = {};
const int kOrRot[4] = {0, 180, 90, 270};
const char* kOrName[4] = {"Wide, cables left", "Wide, cables right", "Upright, cables up", "Upright, cables down"};
const char* kOrSub[4] = {"as delivered", "turned over", "standing, cables at the top", "standing, cables at the bottom"};
void orMark() {
    for (int i = 0; i < 4; i++)
        if (orDot[i]) { if (kOrRot[i] == g_app->cfg.uiRotate) lv_obj_remove_flag(orDot[i], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(orDot[i], LV_OBJ_FLAG_HIDDEN); }
}
void onOrPick(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    int want = kOrRot[i];
    if (want == g_app->cfg.uiRotate) return;
    if (!cmd("set", {{"uiRotate", num(want)}})) return;
    orMark();
    confirm("Orientation", (std::string(kOrName[i]) + ": the picture turns after a restart.\nRestart now?").c_str(), "Restart", "reboot");
}
// The picture slipped (rolled up, wrapped round): start the screen's feed again from the top (dsi_guard.c), logged.
// A tap lands where the button really is, whatever the picture shows.
void onPicRestart(lv_event_t*) { dsi_guard_resync_by_hand("touch screen"); }
void onCloseOrient(lv_event_t*) { lv_screen_load(scrSettings ? scrSettings : scrMain); }
// The board as it stands: bezel, the screen with RigDeck on it (always upright: that is the point), and the two USB
// cables leaving from one edge (side: 0 left, 1 right, 2 top, 3 bottom). x, y, w, h: the bezel.
void orBoard(lv_obj_t* p, int x, int y, int w, int h, int side) {
    for (int c = 0; c < 2; c++) {                       // cables first: the bezel covers their ends
        bool vert = side >= 2;                          // cables leave upwards / downwards
        int along = vert ? x + w * (c == 0 ? 35 : 65) / 100 : y + h * (c == 0 ? 35 : 65) / 100;
        lv_obj_t *cable, *plug;
        if (vert) {
            cable = box(p, along - 4, side == 2 ? y - 44 : y + h - 4, 8, 48, 0x2b2f33);
            plug = box(p, along - 10, side == 2 ? y - 16 : y + h - 2, 20, 18, 0x8d969c);
        } else {
            cable = box(p, side == 0 ? x - 44 : x + w - 4, along - 4, 48, 8, 0x2b2f33);
            plug = box(p, side == 0 ? x - 16 : x + w - 2, along - 10, 18, 20, 0x8d969c);
        }
        lv_obj_set_style_radius(cable, 4, 0);
        lv_obj_set_style_radius(plug, 3, 0);
    }
    lv_obj_t* bez = box(p, x, y, w, h, 0x101315);
    lv_obj_set_style_radius(bez, 8, 0);
    lv_obj_set_style_border_width(bez, 2, 0);
    lv_obj_set_style_border_color(bez, lv_color_hex(0x3a4247), 0);
    const int sw = w - 16, sh = h - 16;
    lv_obj_t* scr = box(bez, 6, 6, sw, sh, BG);
    lv_obj_set_style_radius(scr, 2, 0);
    lv_obj_t* hd = box(scr, 0, 0, sw, 18, PAN);
    label(hd, 4, 1, &lv_font_montserrat_14, AMB, "14.074");
    lv_obj_t* wf = box(scr, 0, 20, sw, sh > sw ? 34 : 22, 0x10304a);
    for (int i = 0; i < 5; i++) box(wf, 8 + i * (sw - 16) / 5, 0, 3, sh > sw ? 34 : 22, i % 2 ? 0xd8c25a : 0x5fb7d8);
    int ly = (sh > sw ? 60 : 48), rows = (sh - ly - 6) / 14;
    for (int i = 0; i < rows && i < 12; i++) box(scr, 6, ly + i * 14, (sw - 12) * (90 - (i % 4) * 15) / 100, 8, LINE);
}
void orPassTaps(lv_obj_t* o) {                         // the drawing's parts let a tap through to the card
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t* c = lv_obj_get_child(o, i);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        orPassTaps(c);
    }
}
void buildOrientScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrOrient = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrOrient, C(BG), 0);
    lv_obj_set_style_bg_opa(scrOrient, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrOrient, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = box(scrOrient, 0, 0, W, 64, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseOrient);
    label(head, 128, 18, f20, AMB, "Orientation");
    if (TALL) button(head, W - 250, 8, 240, 48, LV_SYMBOL_REFRESH " Restart picture", onPicRestart, nullptr);
    if (!TALL) label(head, 300, 20, f16, DIM, "Which way the board stands: tap the picture that matches.");
    // four cards: in a row when wide, two by two when upright
    const int cols = TALL ? 2 : 4, gap = 12, cw = (W - 20 - gap * (cols - 1)) / cols, ch = TALL ? 400 : 430;
    for (int i = 0; i < 4; i++) {
        int cx = 10 + (i % cols) * (cw + gap), cy = 76 + (i / cols) * (ch + gap);
        lv_obj_t* card = box(scrOrient, cx, cy, cw, ch, PAN);
        lv_obj_set_style_radius(card, 12, 0);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, onOrPick, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        bool up = i >= 2;
        int bw = up ? 130 : 190, bh = up ? 200 : 118;  // the board drawn wide or standing
        int side = i == 0 ? 0 : i == 1 ? 1 : i == 2 ? 2 : 3;
        int bx = (cw - bw) / 2, by = up ? (i == 2 ? 70 : 30) : 90;
        orBoard(card, bx, by, bw, bh, side);
        lv_obj_t* ring = box(card, 14, ch - 96, 34, 34, PAN);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 3, 0);
        lv_obj_set_style_border_color(ring, C(AMB), 0);
        orDot[i] = box(ring, 6, 6, 16, 16, AMB);
        lv_obj_set_style_radius(orDot[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_t* n = label(card, 56, ch - 100, f16, TXT, kOrName[i]);
        lv_obj_set_width(n, cw - 62);
        lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_t* sub = label(card, 14, ch - 52, f16, DIM, kOrSub[i]);
        lv_obj_set_width(sub, cw - 24);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_WRAP);
        orPassTaps(card);
    }
    lv_obj_t* note = label(scrOrient, 14, TALL ? 76 + 2 * (ch + gap) + 4 : 520, f16, DIM,
                           "Applies after a restart; touch follows the picture.\nUpright, the screens are laid out tall.");
    lv_obj_set_width(note, W - 28);
    orMark();
}
void onOpenOrient(lv_event_t*) {
    if (!scrOrient) buildOrientScreen();
    orMark();
    lv_screen_load(scrOrient);
}

// ---- Radio page: the level controls (sliders or knobs, Display style) and the radio's front-panel meters ------------
// Meters shown: what the radio gives (Radio::metersShown); up to six on the page, all of them on the "All meters" page.
// Each meter's backlight follows its value (SWR green under 2, amber 2-3, red above; ALC, COMP and Id likewise).
struct RpMeter { int bit, kind; const char* name; };
const RpMeter kRpMeters[] = {{1, MK_S, "S"}, {2, MK_PO, "Po"}, {4, MK_SWR, "SWR"}, {8, MK_ALC, "ALC"},
                             {16, MK_COMP, "COMP"}, {64, MK_ID, "Id"}, {32, MK_VD, "Vd"}};
const int kRpN = sizeof kRpMeters / sizeof kRpMeters[0];
struct RpCell { lv_obj_t *box = nullptr, *cap = nullptr, *g = nullptr; int m = -1; };
RpCell rpCell[6], rpAll[8];
lv_obj_t *rpMore = nullptr, *rpMoreL = nullptr, *rpNone = nullptr, *rpAllBox = nullptr, *rpAllNone = nullptr;
lv_obj_t *rpKnob[6] = {}, *rpKnobL[6] = {};
uint32_t rpShownMask = 0xFFFFFFFF;
int rpShownStyle = -1, rpShownCtl = -1;

int rpStyle() { int st = g_app->cfg.uiMeter; return st > 0 && st < MS_COUNT ? st : MS_ORIGINAL; }
void rpLevelSet(int i, int v, bool done) {
    if (!done) { setText(rpKnobL[i], std::string(rLevel[i].name)); return; }
    cmd("rlevel", {{"sub", hex(rLevel[i].sub)}, {"v", num(v)}});
    rLevel[i].shown = -2;
}
void (*const kRpKnobCb[6])(int, bool) = {
    [](int v, bool d) { rpLevelSet(0, v, d); }, [](int v, bool d) { rpLevelSet(1, v, d); }, [](int v, bool d) { rpLevelSet(2, v, d); },
    [](int v, bool d) { rpLevelSet(3, v, d); }, [](int v, bool d) { rpLevelSet(4, v, d); }, [](int v, bool d) { rpLevelSet(5, v, d); }};

void onRpAllClose(lv_event_t*) { lv_obj_add_flag(rpAllBox, LV_OBJ_FLAG_HIDDEN); }
void onRpAllOpen(lv_event_t*) {
    lv_obj_remove_flag(rpAllBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(rpAllBox);
    rpShownMask = 0xFFFFFFFF;                           // lay it out again with the current meters
}
// One meter: a caption (name and reading) over the meter itself, in the chosen meter style.
void rpCellBuild(RpCell& c, lv_obj_t* parent, int x, int y, int w, int h, const lv_font_t* f, bool tap) {
    c.box = box(parent, x, y, w, h, BG);
    c.cap = label(c.box, 2, 0, f, DIM, "");
    int ch = lv_font_get_line_height(f) + 4;
    c.g = gauge(c.box, 0, ch, w, h - ch, rpStyle(), MK_S, false);
    if (tap) {                                          // a tap on a meter: all of them, large
        lv_obj_add_flag(c.box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c.box, onRpAllOpen, LV_EVENT_CLICKED, nullptr);
        lv_obj_remove_flag(c.g, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_flag(c.box, LV_OBJ_FLAG_HIDDEN);
}
void rpCellSet(RpCell& c, int m) {
    c.m = m;
    if (m < 0) { lv_obj_add_flag(c.box, LV_OBJ_FLAG_HIDDEN); return; }
    Gauge* g = (Gauge*)lv_obj_get_user_data(c.g);
    if (g) { g->kind = kRpMeters[m].kind; g->shown = g->peak = 0; }
    lv_obj_remove_flag(c.box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(c.g);
}
void radioPanelBuild(lv_obj_t* scr, int y) {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    // levels, left: sliders (two columns of three) and knobs (three columns of two); one set is shown
    const int lw = TALL ? W - 20 : 500, sw = lw / 2;   // upright: the levels across the page, the meters below
    const int kp = std::min(154, (H - y) / 2), kd = std::min(104, kp - 50);   // knob rows fit what the meter strip leaves
    for (int i = 0; i < 6; i++) {
        int x = 10 + (i % 2) * sw, yy = y + (i / 2) * 102;
        rLevel[i].lbl = label(scr, x + 6, yy, f20, DIM, rLevel[i].name);
        lv_obj_t* sl = lv_slider_create(scr);
        rLevel[i].slider = sl;
        lv_obj_set_pos(sl, x + 16, yy + 40);
        lv_obj_set_size(sl, sw - 44, 18);
        lv_slider_set_range(sl, 0, 100);
        lv_obj_set_style_bg_color(sl, C(PAN2), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C(RXC), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, C(TXT), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sl, 8, LV_PART_KNOB);
        lv_obj_set_ext_click_area(sl, 16);
        lv_obj_add_event_cb(sl, onLevel, LV_EVENT_RELEASED, &rLevel[i]);
        int kx = 10 + (i % 3) * (lw / 3), ky = y + (i / 3) * kp;
        rpKnobL[i] = label(scr, kx, ky, f16, DIM, rLevel[i].name);
        lv_obj_set_width(rpKnobL[i], lw / 3 - 6);
        lv_obj_set_style_text_align(rpKnobL[i], LV_TEXT_ALIGN_CENTER, 0);
        rpKnob[i] = knob(scr, kx + (lw / 3 - 6 - kd) / 2, ky + 22, kd, KS_SKIRT, 0, kRpKnobCb[i]);
    }
    // meters, right: three rows of two
    const int cols = TALL ? 3 : 2, rows = 6 / cols, my = TALL ? y + 312 : y, mx = TALL ? 10 : 524;
    const int mw = (W - 10 - mx - 10 * (cols - 1)) / cols, mh = (H - 4 - my) / rows;
    for (int i = 0; i < 6; i++)
        rpCellBuild(rpCell[i], scr, mx + (i % cols) * (mw + 10), my + (i / cols) * mh, mw, mh - 8, f16, true);
    rpMore = button(scr, mx + (cols - 1) * (mw + 10), my + (rows - 1) * mh + 12, mw, mh - 24, "All meters", onRpAllOpen, &rpMoreL);
    lv_obj_add_flag(rpMore, LV_OBJ_FLAG_HIDDEN);
    rpNone = label(scr, mx, my + 10, f16, DIM, "This radio gives no meter readings over its\nconnection (or none has come in yet).");
    lv_obj_add_flag(rpNone, LV_OBJ_FLAG_HIDDEN);
    // all meters, large, over the whole page
    rpAllBox = box(scr, 0, 0, W, H, BG);
    lv_obj_add_flag(rpAllBox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* hd = box(rpAllBox, 0, 0, W, 64, PAN);
    button(hd, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onRpAllClose);
    label(hd, 128, 18, f20, AMB, "Meters");
    if (!TALL) label(hd, 300, 20, f16, DIM, "Backlight: green good, amber getting high, red too high.");
    const int ac = TALL ? 2 : 4, ar = 8 / ac, aw = (W - 20 - 10 * (ac - 1)) / ac, ah = (H - 64 - 14 - 10 * ar) / ar;
    for (int i = 0; i < 8; i++) rpCellBuild(rpAll[i], rpAllBox, 10 + (i % ac) * (aw + 10), 78 + (i / ac) * (ah + 10), aw, ah, f20, false);
    rpAllNone = label(rpAllBox, 24, 90, f20, DIM, "No meter readings from this radio.");
    lv_obj_add_flag(rpAllNone, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rpAllBox, LV_OBJ_FLAG_HIDDEN);
}
void radioPanelRefresh(const App::UiState& s) {
    Radio& r = g_app->radio;
    // level controls: sliders, or knobs in the chosen style (Display style, Knobs)
    int ctl = g_app->cfg.uiCtl;
    if (ctl != rpShownCtl) {
        rpShownCtl = ctl;
        for (int i = 0; i < 6; i++) {
            bool k = ctl > 0;
            lv_obj_t* sl[] = {rLevel[i].slider, rLevel[i].lbl};
            for (lv_obj_t* o : sl) { if (k) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); }
            lv_obj_t* kn[] = {rpKnob[i], rpKnobL[i]};
            for (lv_obj_t* o : kn) { if (k) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
            Knob* kb = (Knob*)lv_obj_get_user_data(rpKnob[i]);
            if (kb && k) { kb->style = ctl - 1; lv_obj_invalidate(rpKnob[i]); }
            rLevel[i].shown = -2;
        }
    }
    for (int i = 0; i < 6; i++) {
        LevelCtl& l = rLevel[i];
        int v = r.level[l.sub].load();
        if (v == l.shown || lv_obj_has_state(l.slider, LV_STATE_PRESSED) || lv_obj_has_state(rpKnob[i], LV_STATE_PRESSED)) continue;
        l.shown = v;
        if (v >= 0) { lv_slider_set_value(l.slider, v, LV_ANIM_OFF); knobSet(rpKnob[i], v); }
        setText(l.lbl, v >= 0 ? std::string(l.name) + "  " + num(v) + "%" : std::string(l.name) + "  --");
        setText(rpKnobL[i], v >= 0 ? std::string(l.name) : std::string(l.name) + "  --");
    }
    if (lv_screen_active() != scrRadio) return;           // the meters only while the page is in view
    // meters: lay out again when the radio's meters or the style change
    int st = rpStyle();
    uint32_t mask = s.civ ? s.meters : 0;
    bool all = !lv_obj_has_flag(rpAllBox, LV_OBJ_FLAG_HIDDEN);
    if (mask != rpShownMask || st != rpShownStyle) {
        rpShownMask = mask;
        rpShownStyle = st;
        int list[kRpN], n = 0;
        for (int m = 0; m < kRpN; m++) if (mask & kRpMeters[m].bit) list[n++] = m;
        int onPage = n > 6 ? 5 : n;                     // seven: five here and the "All meters" button
        for (int i = 0; i < 6; i++) { gaugeSetStyle(rpCell[i].g, st); rpCellSet(rpCell[i], i < onPage ? list[i] : -1); }
        for (int i = 0; i < 8; i++) { gaugeSetStyle(rpAll[i].g, st); rpCellSet(rpAll[i], i < n ? list[i] : -1); }
        if (n > 6) { setText(rpMoreL, "All meters (" + num(n) + ")"); lv_obj_remove_flag(rpMore, LV_OBJ_FLAG_HIDDEN); }
        else lv_obj_add_flag(rpMore, LV_OBJ_FLAG_HIDDEN);
        if (n == 0) { lv_obj_remove_flag(rpNone, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(rpAllNone, LV_OBJ_FLAG_HIDDEN); }
        else { lv_obj_add_flag(rpNone, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(rpAllNone, LV_OBJ_FLAG_HIDDEN); }
    }
    RpCell* cells = all ? rpAll : rpCell;
    int nc = all ? 8 : 6;
    for (int i = 0; i < nc; i++) {
        RpCell& c = cells[i];
        if (c.m < 0) continue;
        Reading rd = reading(gMv, kRpMeters[c.m].kind);
        setText(c.cap, rd.text);                        // the reading, e.g. "SWR 1.4" (its name is in it)
        setTextColor(c.cap, rd.zone == 3 ? 0xff5a4a : rd.zone == 2 ? AMB : DIM);
        gaugeUpdate(c.g);
    }
}
