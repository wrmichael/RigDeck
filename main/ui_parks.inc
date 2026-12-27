// ---- POTA parks near here (Settings, Station: "Parks near") ---------------------------------------------------------
// The closest parks to our position (GPS, else the fixed APRS position, else the grid's centre), from POTA's park list
// on the microSD card (parks_srv.cpp). Tap one: it becomes the Reference (MY_SIG_INFO) with Programme POTA (MY_SIG).
// "Download list" gets POTA's list over the home network; the web page can upload it too (Settings, Station).
lv_obj_t *pkBox = nullptr, *pkStatus = nullptr, *pkRow[8] = {}, *pkRowL[8] = {};
lv_timer_t* pkTimer = nullptr;
uint32_t pkShownSeq = 0xFFFFFFFF;
std::string pkRef[8];

const char* compass8(int brg) {
    static const char* d[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return d[((brg % 360 + 360) % 360 + 22) / 45 % 8];
}

void pkSetField(const char* key, const std::string& v) {     // the open settings page shows what was just set
    for (int i = 0; i < kSetN; i++)
        if (!strcmp(kSet[i].key, key) && sWidget[i]) { lv_textarea_set_text(sWidget[i], v.c_str()); sLoaded[key] = v; }
}

void onPkUse(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= 8 || pkRef[i].empty() || !ui_parks_use_fn) return;
    const char* pn = ui_parks_view_fn ? parks::progName(ui_parks_view_fn().prog) : "POTA";
    ui_parks_use_fn(pkRef[i]);
    pkSetField("mySigInfo", pkRef[i]);
    pkSetField("mySig", pn);
    note("Reference " + pkRef[i] + " (" + pn + ")");
    lv_obj_add_flag(pkBox, LV_OBJ_FLAG_HIDDEN);
    if (pkTimer) { lv_timer_delete(pkTimer); pkTimer = nullptr; }
}

void pkRefresh(lv_timer_t*) {
    if (!pkBox || !ui_parks_view_fn) return;
    ParksView v = ui_parks_view_fn();
    std::string st;
    if (!v.haveFile) st = v.prog == parks::WWFF ? "No WWFF list on the card yet: tap Download list (home network), or upload WWFF's\n"
                                                  "wwff_directory.csv on the web page (Settings, Station)."
                                                : "No park list on the card yet: tap Download list (home network), or upload POTA's\n"
                                                  "all_parks_ext.csv on the web page (Settings, Station).";
    else if (!v.havePos) st = "No position yet: GPS, a fixed position (Settings, APRS) or the grid square.";
    else st = std::to_string(v.total) + " " + parks::progName(v.prog) + " parks on the card. Position: " + v.posSrc + (v.busy ? "  (searching ...)" : "");
    if (!v.status.empty()) st += "\n" + v.status;
    setText(pkStatus, st);
    if (v.seq == pkShownSeq) return;
    pkShownSeq = v.seq;
    for (int i = 0; i < 8; i++) {
        bool on = i < (int)v.near.size();
        pkRef[i] = on ? v.near[i].p.ref : "";
        if (!on) { lv_obj_add_flag(pkRow[i], LV_OBJ_FLAG_HIDDEN); continue; }
        const parks::Hit& h = v.near[i];
        char d[48];
        snprintf(d, sizeof d, h.km < 10 ? "%.1f km %s" : "%.0f km %s", h.km, compass8(h.brg));
        std::string name = h.p.name.size() > (TALL ? 30u : 52u) ? h.p.name.substr(0, TALL ? 29 : 51) + "..." : h.p.name;
        setText(pkRowL[i], h.p.ref + "   " + d + "   " + h.p.loc + "\n" + name);
        lv_obj_remove_flag(pkRow[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void onPkClose(lv_event_t*) {
    lv_obj_add_flag(pkBox, LV_OBJ_FLAG_HIDDEN);
    if (pkTimer) { lv_timer_delete(pkTimer); pkTimer = nullptr; }
}
void onPkFind(lv_event_t*) {                               // the park question, now (also with plain CQ)
    int prog = ui_parks_view_fn ? ui_parks_view_fn().prog : parks::POTA;
    if (cmd("parklook", {{"prog", prog == parks::WWFF ? "wwff" : "pota"}})) note("Looking for the park you are in ...");
}
void onPkGet(lv_event_t*) { if (ui_parks_get_fn) ui_parks_get_fn(); else note("Download the park list from the web page"); }

void onParksOpen(lv_event_t*) {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    if (!pkBox || lv_obj_get_parent(pkBox) != scrSettings) {   // the settings screen is rebuilt on a restyle
        pkBox = box(scrSettings, 0, 0, W, H, BG);
        lv_obj_add_flag(pkBox, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* hd = box(pkBox, 0, 0, W, 64, PAN);
        button(hd, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onPkClose);
        label(hd, 128, 18, f20, AMB, TALL ? "Parks" : "Parks near here");
        button(hd, W - (TALL ? 160 : 210), 8, TALL ? 150 : 200, 48, TALL ? LV_SYMBOL_DOWNLOAD " Download" : LV_SYMBOL_DOWNLOAD " Download list", onPkGet);
        button(hd, W - (TALL ? 330 : 430), 8, TALL ? 160 : 210, 48, LV_SYMBOL_GPS " Find my park", onPkFind);
        pkStatus = label(pkBox, 14, 72, f16, DIM, "");
        lv_obj_set_width(pkStatus, W - 28);
        lv_label_set_long_mode(pkStatus, LV_LABEL_LONG_MODE_WRAP);
        const int cols = TALL ? 1 : 2, top = 132, rh = TALL ? 96 : 110, cw = (W - 20 - 10 * (cols - 1)) / cols;
        for (int i = 0; i < 8; i++) {
            int x = 10 + (i % cols) * (cw + 10), y = top + (i / cols) * rh;
            pkRow[i] = button(pkBox, x, y, cw, rh - 10, "", onPkUse, &pkRowL[i]);
            lv_obj_set_user_data(pkRow[i], nullptr);
            lv_obj_remove_event_cb(pkRow[i], onPkUse);
            lv_obj_add_event_cb(pkRow[i], onPkUse, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            lv_obj_set_style_text_font(pkRowL[i], f16, 0);
            lv_obj_set_width(pkRowL[i], cw - 20);
            lv_label_set_long_mode(pkRowL[i], LV_LABEL_LONG_MODE_CLIP);
            lv_obj_add_flag(pkRow[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_remove_flag(pkBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(pkBox);
    pkShownSeq = 0xFFFFFFFF;
    if (!pkTimer) pkTimer = lv_timer_create(pkRefresh, 500, nullptr);
    pkRefresh(nullptr);
}

// ---- Which park are we in? (CQ POTA / WWFF set, or a new log; Wayne, 2026-12-27) ---------------------------------------
// App looks up the closest parks; with exactly one within Settings "parkNear" it sets it without asking. Otherwise this
// box: several within reach (a two-fer) all ticked, untick the ones we are not in; none within reach: the 10 closest,
// tick the one(s) we are in. OK sets the Reference (MY_SIG_INFO, comma separated) and the Programme. On the top layer:
// CQ is often changed on the Settings screen. The web page answers the same question (closes this one).
lv_obj_t *paBox = nullptr, *paText = nullptr, *paRow[10] = {}, *paRowL[10] = {};
bool paOn[10] = {};
std::string paRef[10], paLine[10];
uint32_t paSeq = 0;
int paProg = -1;

void paPaint(int i) {
    lv_obj_set_style_bg_color(paRow[i], C(paOn[i] ? 0x1f6b45 : PAN2), 0);
    setText(paRowL[i], std::string(paOn[i] ? LV_SYMBOL_OK "  " : "      ") + paLine[i]);
}
void onPaRow(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= 10 || paRef[i].empty()) return;
    paOn[i] = !paOn[i];
    paPaint(i);
}
void paAnswer(bool use) {
    std::string j;
    if (use)
        for (int i = 0; i < 10; i++) if (paOn[i] && !paRef[i].empty()) j += (j.empty() ? "" : ",") + paRef[i];
    if (paBox) lv_obj_add_flag(paBox, LV_OBJ_FLAG_HIDDEN);
    if (cmd("parkset", {{"refs", j}}) && !j.empty()) {
        pkSetField("mySigInfo", j);
        pkSetField("mySig", paProg == 1 ? "WWFF" : "POTA");
    }
}
void onPaOk(lv_event_t*) { paAnswer(true); }
void onPaKeep(lv_event_t*) { paAnswer(false); }

void parkAskRefresh(const App::UiState& s) {
    if (s.parkAsk < 0) {                                // answered (here or on the web page)
        if (paBox && !lv_obj_has_flag(paBox, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(paBox, LV_OBJ_FLAG_HIDDEN);
        paSeq = s.parkSeq;
        return;
    }
    if (s.parkSeq == paSeq) return;
    paSeq = s.parkSeq;
    paProg = s.parkAsk;
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    if (!paBox) {
        paBox = box(lv_layer_top(), 0, 0, W, H, BG);
        lv_obj_add_flag(paBox, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* hd = box(paBox, 0, 0, W, 64, PAN);
        label(hd, 14, 18, f20, AMB, "Which park are you in?");
        button(hd, W - 330, 8, 150, 48, "Keep", onPaKeep);
        button(hd, W - 170, 8, 160, 48, LV_SYMBOL_OK " Use", onPaOk, nullptr, 0x1f6b45);
        paText = label(paBox, 14, 72, f16, DIM, "");
        lv_obj_set_width(paText, W - 28);
        lv_label_set_long_mode(paText, LV_LABEL_LONG_MODE_WRAP);
        const int cols = TALL ? 1 : 2, top = 124, rh = (H - top - 6) / (10 / cols), cw = (W - 20 - 10 * (cols - 1)) / cols;
        for (int i = 0; i < 10; i++) {
            int x = 10 + (i % cols) * (cw + 10), y = top + (i / cols) * rh;
            paRow[i] = button(paBox, x, y, cw, rh - 8, "", onPaRow, &paRowL[i]);
            lv_obj_remove_event_cb(paRow[i], onPaRow);
            lv_obj_add_event_cb(paRow[i], onPaRow, LV_EVENT_CLICKED, (void*)(intptr_t)i);
            lv_obj_set_style_text_font(paRowL[i], f16, 0);
            lv_obj_set_width(paRowL[i], cw - 20);
            lv_label_set_long_mode(paRowL[i], LV_LABEL_LONG_MODE_CLIP);
            lv_obj_align(paRowL[i], LV_ALIGN_LEFT_MID, 0, 0);
        }
    }
    int within = 0;
    for (const auto& c : s.parkList) within += c.on;
    char near[32];
    int m = g_app->cfg.parkNear;
    snprintf(near, sizeof near, m >= 1000 ? "%.1f km" : "%.0f m", m >= 1000 ? m / 1000.0 : (double)m);
    const char* pn = s.parkAsk == 1 ? "WWFF" : "POTA";
    if (!s.parkExact) setText(paText, std::string("CQ ") + pn + ": no GPS fix, so these are the parks closest to the " + s.parkWhere +
                                          ". Tick the one(s) you are in, then Use. Keep leaves the Reference as it is.");
    else setText(paText, within > 1 ? std::string("CQ ") + pn + ": " + num(within) + " parks within " + near +
                                     " (a two-fer?). All are ticked: untick the ones you are not in, then Use."
                               : std::string("CQ ") + pn + ": no park within " + near +
                                     ". The closest are below: tick the one(s) you are in, then Use. Keep leaves the Reference as it is.");
    for (int i = 0; i < 10; i++) {
        bool show = i < (int)s.parkList.size();
        paRef[i] = show ? s.parkList[i].ref : "";
        if (!show) { lv_obj_add_flag(paRow[i], LV_OBJ_FLAG_HIDDEN); continue; }
        const auto& c = s.parkList[i];
        char d[24];
        snprintf(d, sizeof d, c.km < 10 ? "%.1f km" : "%.0f km", c.km);
        std::string name = c.name.size() > (TALL ? 34u : 30u) ? c.name.substr(0, TALL ? 33 : 29) + "..." : c.name;
        paLine[i] = c.ref + "   " + d + "   " + c.loc + "\n      " + name;
        paOn[i] = c.on;
        paPaint(i);
        lv_obj_remove_flag(paRow[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_remove_flag(paBox, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(paBox);
}
