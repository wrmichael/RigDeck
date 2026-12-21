// GPS and clock status on the touch screen: tap the clock (or the Clock light) in the header. Included by ui.cpp
// inside its namespace. One block per source RigDeck can take a position or the time from, with what it reports;
// on top, what the clock and APRS use now. Refreshed once a second; while it is open the radio's GPS port is kept
// open (App::gpsLive) so its details stay current.
lv_obj_t *scrGps, *gSum, *gSrc;
uint32_t gLast = 0;

std::string gAge(int64_t ms) {
    if (ms < 0) return "never";
    char b[32];
    if (ms < 10000) snprintf(b, sizeof b, "%.1f s ago", ms / 1000.0);
    else if (ms < 120000) snprintf(b, sizeof b, "%d s ago", (int)(ms / 1000));
    else if (ms < 7200000) snprintf(b, sizeof b, "%d min ago", (int)(ms / 60000));
    else snprintf(b, sizeof b, "%d h ago", (int)(ms / 3600000));
    return b;
}
std::string gLatLon(double la, double lo) {
    char b[64];
    snprintf(b, sizeof b, "%.5f %c   %.5f %c", fabs(la), la >= 0 ? 'N' : 'S', fabs(lo), lo >= 0 ? 'E' : 'W');
    return b;
}
std::string gSystems(const char* t) {
    std::string o;
    for (const char* p = t; *p; p++) {
        const char* n = *p == 'P' ? "GPS" : *p == 'L' ? "GLONASS" : *p == 'A' ? "Galileo" : (*p == 'B' || *p == 'D') ? "BeiDou" : *p == 'Q' ? "QZSS" : nullptr;
        if (n && o.find(n) == std::string::npos) o += (o.empty() ? "" : ", ") + std::string(n);
    }
    return o;
}

void refreshGps(bool force) {
    if (lv_screen_active() != scrGps || !g_app) return;
    if (!force && lv_tick_elaps(gLast) < 1000) return;
    gLast = lv_tick_get();
    App::GpsView v = g_app->gpsView();
    std::string s = "Clock: ";
    s += v.clockOk ? v.clockSrc + ", set " + gAge(v.clockAgeMs) : std::string("not set yet");
    s += "\nPosition (APRS): ";
    s += v.havePos ? v.posSrc + "   " + gLatLon(v.lat, v.lon) : std::string("none");
    s += "\nGrid: " + (v.grid.empty() ? std::string("not set") : v.grid) + (v.gridGps ? "   (Grid from GPS: on)" : "   (Grid from GPS: off, Settings, Station)");
    setText(gSum, s);
    std::string o;
    for (const App::GpsSrcView& x : v.src) {
        o += x.name + ":  ";
        if (!x.seen) o += "nothing received";
        else if (x.nmea) {
            const NmeaInfo& n = x.info;
            if (x.fix) o += n.fixType == 3 ? "fix 3D" : n.fixType == 2 ? "fix 2D" : "fix";
            else o += "no fix";
            if (n.satsUsed >= 0) o += ",  " + std::to_string(n.satsUsed) + " satellites used";
            if (n.satsView >= 0) o += ",  " + std::to_string(n.satsView) + " in view";
            std::string sys = gSystems(n.talkers);
            if (!sys.empty()) o += "  (" + sys + ")";
            if (n.hdop >= 0) { char b[24]; snprintf(b, sizeof b, ",  HDOP %.1f", n.hdop); o += b; }
            o += ",  data " + gAge(x.ageMs);
        } else o += (x.fix ? "answering" : "last ") + std::string(x.fix ? ", " : "") + gAge(x.ageMs);
        o += "\n      ";
        if (x.hasPos) o += gLatLon(x.lat, x.lon) + "   " + x.grid;
        if (x.nmea && x.info.alt > -9000) { char b[32]; snprintf(b, sizeof b, "   altitude %.0f m", x.info.alt); o += b; }
        if (x.nmea && x.info.speedKn >= 0) { char b[32]; snprintf(b, sizeof b, "   %.0f km/h", x.info.speedKn * 1.852); o += b; }
        if (x.utc) {
            time_t t = (time_t)(x.utc / 1000);
            struct tm tm;
            gmtime_r(&t, &tm);
            char b[32];
            snprintf(b, sizeof b, "   %02d:%02d:%02d UTC", tm.tm_hour, tm.tm_min, tm.tm_sec);
            o += b;
        }
        if (!x.note.empty()) o += (x.hasPos || x.utc ? "   " : "") + x.note;
        o += "\n\n";
    }
    if (v.src.empty()) o = "No GPS source: plug in a USB GPS, wire a GPS module (Settings, Clock), or use a radio with GPS.";
    setText(gSrc, o);
}
void onOpenGps(lv_event_t*) {
    lv_screen_load(scrGps);
    refreshGps(true);
}
void onCloseGps(lv_event_t*) { lv_screen_load(scrMain); }

void buildGpsScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrGps = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrGps, C(BG), 0);
    lv_obj_set_style_bg_opa(scrGps, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrGps, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = box(scrGps, 0, 0, W, 64, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseGps);
    label(head, 134, 18, f20, TXT, "GPS and clock");
    gSum = label(scrGps, 16, 76, f20, AMB, "");
    lv_obj_set_width(gSum, W - 32);
    lv_label_set_long_mode(gSum, LV_LABEL_LONG_MODE_WRAP);
    gSrc = label(scrGps, 16, TALL ? 200 : 176, f20, TXT, "");     // upright the summary can wrap to more lines
    lv_obj_set_width(gSrc, W - 32);
    lv_label_set_long_mode(gSrc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t* hint = label(scrGps, 16, H - (TALL ? 58 : 34), f16, DIM,
                           "Sources: GPS module on the pins and Clock from radio's GPS in Settings, Clock; a u-blox USB GPS needs no setting.");
    lv_obj_set_width(hint, W - 32);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
}
