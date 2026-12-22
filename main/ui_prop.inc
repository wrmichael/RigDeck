// Propagation screen (a "ham clock"): tap the clock in the header. Included by ui.cpp inside its namespace.
// The time (UTC), sunrise and sunset at the station's grid, NOAA SWPC's solar flux and K index
// (spacewx.cpp), and a band outlook from 80 m to 6 m. The outlook is an estimate from those numbers and day or night
// here (propRate), not a prediction from a propagation model, and says so on the screen.
lv_obj_t *scrProp, *pClock, *pSun, *pWx, *pNote;
lv_obj_t *pTile[10], *pTileName[10], *pTileVal[10];
uint32_t pLast = 0;

struct PropBand { const char* name; double mhz; };
const PropBand kPropBands[10] = {{"80m", 3.6}, {"60m", 5.36}, {"40m", 7.1}, {"30m", 10.12}, {"20m", 14.1},
                                 {"17m", 18.1}, {"15m", 21.1}, {"12m", 24.9}, {"10m", 28.3}, {"6m", 50.3}};

// 0 poor, 1 fair, 2 good, 3 excellent. Rough rules: the highest usable frequency (MUF) is taken as about
// 13 + 0.11 x flux MHz by day and 7 + 0.05 x flux MHz at night; a band well below it is excellent, close to it fair,
// above it poor. 80 m and 60 m lose to daytime absorption and are best at night. A K index of 4 takes one step off
// every band, 5 or more two. 6 m sporadic E is not foreseen by any of this.
int propRate(double mhz, int sfi, float kp, bool day) {
    int r;
    if (mhz < 6) r = day ? (mhz < 4 ? 1 : 2) : 3;
    else if (mhz < 8) r = day ? 2 : 3;
    else {
        double muf = day ? 13 + 0.11 * sfi : 7 + 0.05 * sfi;
        double q = mhz / muf;
        r = q <= 0.6 ? 3 : q <= 0.8 ? 2 : q <= 1.0 ? 1 : 0;
    }
    if (kp >= 5) r -= 2;
    else if (kp >= 4) r -= 1;
    return r < 0 ? 0 : r;
}

std::string propHm(int64_t ms) {
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    gmtime_r(&t, &tm);
    char b[8];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
    return b;
}

void refreshProp(bool force) {
    if (lv_screen_active() != scrProp || !g_app) return;
    if (!force && lv_tick_elaps(pLast) < 1000) return;
    pLast = lv_tick_get();
    const bool clkOk = clk::valid();
    const int64_t now = clkOk ? clk::utcMs() : 0;
    std::string s;
    if (clkOk) {
        time_t t = (time_t)(now / 1000);
        struct tm u;
        gmtime_r(&t, &u);
        static const char* kDay[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        char b[64];
        snprintf(b, sizeof b, "%02d:%02d:%02d UTC   %s %04d-%02d-%02d", u.tm_hour, u.tm_min, u.tm_sec, kDay[u.tm_wday],
                 u.tm_year + 1900, u.tm_mon + 1, u.tm_mday);
        s = b;
    } else s = "Clock not set yet";
    setText(pClock, s);

    // Day or night here: sunrise and sunset at the grid (or GPS position) for today, UTC.
    App::GpsView v = g_app->gpsView();
    double lat = 0, lon = 0;
    bool here = v.havePos ? (lat = v.lat, lon = v.lon, true) : gridLL(v.grid, lat, lon);
    bool day = true, known = false;
    std::string sun;
    if (clkOk && here) {
        int64_t day0 = now - now % 86400000LL, rise = 0, set = 0;
        bool hasRise = false, hasSet = false;
        sunTimes(day0, lat, lon, rise, hasRise, set, hasSet);
        if (hasRise && hasSet) {
            day = rise < set ? (now >= rise && now < set) : (now >= rise || now < set);
            sun = "Sunrise " + propHm(rise) + "   Sunset " + propHm(set) + " UTC";
        } else sun = "No sunrise or sunset here today";
        known = hasRise && hasSet;
        if (known) sun += std::string("   (") + (day ? "daytime" : "night") + " at " + (v.grid.empty() ? std::string("the GPS position") : v.grid) + ")";
    } else sun = here ? "" : "Set the grid (Settings, Station) for sunrise, sunset and day or night";
    setText(pSun, sun);

    SpaceWx w = spacewx_get();
    std::string x;
    if (w.ok) {
        char b[128];
        const char* kw = w.kp >= 5 ? "storm" : w.kp >= 4 ? "active" : w.kp >= 3 ? "unsettled" : "quiet";
        snprintf(b, sizeof b, "Solar flux %d    K index %.1f (%s)", w.sfi, w.kp, kw);
        x = b;
        if (w.gotUtc) x += "    updated " + propHm(w.gotUtc) + " UTC";
        if (!w.err.empty()) x += "\nLast refresh failed: " + w.err + " (showing the last good values)";
    } else x = w.busy ? "Asking NOAA ..." : w.err.empty() ? "Waiting for NOAA ..." : "NOAA not reached: " + w.err;
    if (w.ok && w.busy) x += "    refreshing ...";
    setText(pWx, x);

    static const char* kWord[4] = {"Poor", "Fair", "Good", "Excellent"};
    static const uint32_t kBg[4] = {0xb83232, 0xc99a1e, 0x2f8f46, 0x27a84a};
    for (int i = 0; i < 10; i++) {
        if (!w.ok) {
            lv_obj_set_style_bg_color(pTile[i], C(PAN2), 0);
            setText(pTileVal[i], "-");
            continue;
        }
        int r = propRate(kPropBands[i].mhz, w.sfi, w.kp, day);
        lv_obj_set_style_bg_color(pTile[i], C(kBg[r]), 0);
        setText(pTileVal[i], kWord[r]);
    }
    setText(pNote, std::string("Band outlook: an estimate from the solar flux, the K index and ") +
                       (known ? (day ? "daytime" : "night") : "daytime (assumed)") +
                       " here, not a forecast. 6 m openings (sporadic E) are not foreseen. Data: NOAA SWPC.");
}

void onOpenProp(lv_event_t*) {
    if (g_app) spacewx_refresh(*g_app);            // first time: starts the fetching
    lv_screen_load(scrProp);
    refreshProp(true);
}
void onCloseProp(lv_event_t*) { lv_screen_load(scrMain); }
void onPropRefresh(lv_event_t*) {
    if (g_app) spacewx_refresh(*g_app);
    refreshProp(true);
}

void buildPropScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28,
                    *f36 = &lv_font_montserrat_36;
    scrProp = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrProp, C(BG), 0);
    lv_obj_set_style_bg_opa(scrProp, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrProp, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = box(scrProp, 0, 0, W, 64, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseProp);
    label(head, 134, 18, f20, TXT, "Propagation");
    button(head, TALL ? 300 : 330, 8, 140, 48, "GPS " LV_SYMBOL_RIGHT, onOpenGps);   // not under the clock that opened this
    pClock = label(scrProp, 16, 76, f36, TXT, "");
    pSun = label(scrProp, 16, 124, f20, DIM, "");
    lv_obj_set_width(pSun, W - 32);
    lv_label_set_long_mode(pSun, LV_LABEL_LONG_MODE_WRAP);
    const int wxY = TALL ? 184 : 156;
    pWx = label(scrProp, 16, wxY, f20, AMB, "");
    lv_obj_set_width(pWx, W - 32);
    lv_label_set_long_mode(pWx, LV_LABEL_LONG_MODE_WRAP);

    // Tiles: 5 x 2 wide, 2 x 5 upright.
    const int cols = TALL ? 2 : 5, rows = 10 / cols, gap = 8;
    const int top = wxY + (TALL ? 84 : 60), bottom = H - (TALL ? 150 : 104);
    const int tw = (W - 32 - gap * (cols - 1)) / cols, th = (bottom - top - gap * (rows - 1)) / rows;
    for (int i = 0; i < 10; i++) {
        int c = i % cols, r = i / cols;
        pTile[i] = box(scrProp, 16 + c * (tw + gap), top + r * (th + gap), tw, th, PAN2);
        lv_obj_set_style_radius(pTile[i], 8, 0);
        pTileName[i] = label(pTile[i], 12, 8, f28, 0x10161a, kPropBands[i].name);
        pTileVal[i] = label(pTile[i], 12, th - 34, f20, 0x10161a, "-");
    }
    pNote = label(scrProp, 16, bottom + 10, f16, DIM, "");
    lv_obj_set_width(pNote, W - 200);
    lv_label_set_long_mode(pNote, LV_LABEL_LONG_MODE_WRAP);
    button(scrProp, W - 166, H - 64, 150, 52, LV_SYMBOL_REFRESH " Refresh", onPropRefresh);
}
