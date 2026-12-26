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
    ui_parks_use_fn(pkRef[i]);
    pkSetField("mySigInfo", pkRef[i]);
    pkSetField("mySig", "POTA");
    note("Reference " + pkRef[i] + " (POTA)");
    lv_obj_add_flag(pkBox, LV_OBJ_FLAG_HIDDEN);
    if (pkTimer) { lv_timer_delete(pkTimer); pkTimer = nullptr; }
}

void pkRefresh(lv_timer_t*) {
    if (!pkBox || !ui_parks_view_fn) return;
    ParksView v = ui_parks_view_fn();
    std::string st;
    if (!v.haveFile) st = "No park list on the card yet: tap Download list (home network), or upload POTA's\n"
                          "all_parks_ext.csv on the web page (Settings, Station).";
    else if (!v.havePos) st = "No position yet: GPS, a fixed position (Settings, APRS) or the grid square.";
    else st = std::to_string(v.total) + " parks on the card. Position: " + v.posSrc + (v.busy ? "  (searching ...)" : "");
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
void onPkGet(lv_event_t*) { if (ui_parks_get_fn) ui_parks_get_fn(); else note("Download the park list from the web page"); }

void onParksOpen(lv_event_t*) {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    if (!pkBox || lv_obj_get_parent(pkBox) != scrSettings) {   // the settings screen is rebuilt on a restyle
        pkBox = box(scrSettings, 0, 0, W, H, BG);
        lv_obj_add_flag(pkBox, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t* hd = box(pkBox, 0, 0, W, 64, PAN);
        button(hd, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onPkClose);
        label(hd, 128, 18, f20, AMB, "Parks near here");
        button(hd, W - 210, 8, 200, 48, LV_SYMBOL_DOWNLOAD " Download list", onPkGet);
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
