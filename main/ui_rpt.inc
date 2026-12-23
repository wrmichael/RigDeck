// FM repeater screen (RPT in the mode row). Included by ui.cpp inside its namespace.
// The operator's repeaters (App::rptRows: those the radio can receive, closest first when they have a position);
// a tap sets the radio to that repeater (frequency, FM, shift, offset, tone). Hide and Delete work on the one
// tapped last. Adding, editing, positions and CHIRP files: the web page (Repeaters tab).
// Across the top: four "home" repeater buttons (the ones used every day; Home on a selected repeater). Beside the
// list: what the radio was last set to, the signal and SWR meters and the AF / squelch controls, drawn in the
// Display style the operator chose (meter style, sliders or knobs), as on the Radio page.
lv_obj_t *scrRpt, *rTable, *rHead, *rDetail, *rHideBtn, *rHideLbl, *rDelLbl, *rShowLbl, *rHomeBtn, *rHomeLbl;
lv_obj_t *rHomeB[4], *rHomeL[4], *rNow, *rGauge[2], *rCtlL[2], *rSlider[2], *rKnob[2];
int rHomeId[4] = {};
int rCtlShown = -1, rLvlShown[2] = {-2, -2};
const uint8_t kRptLvl[2] = {0x01, 0x03};              // AF gain, squelch
const char* const kRptLvlName[2] = {"AF gain", "Squelch"};
std::vector<App::RptRow> rRows;
int rSel = 0;                                         // id of the repeater tapped last (0 none)
bool rShowHidden = false, rDelArmed = false;
uint32_t rLast = 0;

std::string rMhz(uint64_t hz) { char b[24]; snprintf(b, sizeof b, "%.4f", hz / 1e6); return b; }
std::string rTone(const Repeater& r) {
    if (!r.toneMode) return "";
    if (r.toneMode == 3) return "other";
    int t = r.txTone();
    char b[24];
    snprintf(b, sizeof b, "%s %d.%d", r.toneMode == 2 ? "TSQ" : "T", t / 10, t % 10);
    return b;
}
std::string rShift(const Repeater& r) {
    if (r.dup == '+' || r.dup == '-') { char b[24]; snprintf(b, sizeof b, "%c%.3g", r.dup, r.offHz / 1e6); return b; }
    return r.dup == 's' ? "split" : r.dup == 'o' ? "RX" : "simplex";
}

// Runs a repeater command; on failure shows the error and returns false.
bool rCmd(const char* c, const std::map<std::string, std::string>& a, std::string* noteOut = nullptr) {
    if (!g_app) return false;
    std::string r = g_app->command(c, a);
    auto field = [&](const char* k) {
        std::string key = std::string("\"") + k + "\":\"";
        size_t p = r.find(key);
        return p == std::string::npos ? std::string() : r.substr(p + key.size(), r.find('"', p + key.size()) - p - key.size());
    };
    if (r.find("\"ok\":true") == std::string::npos) { std::string e = field("err"); note(e.empty() ? "Not done" : e); return false; }
    if (noteOut) *noteOut = field("note");
    return true;
}
void rUse(int id) {
    Repeater r;
    std::string n, dummy;
    for (const auto& x : rRows) if (x.r.id == id) r = x.r;
    if (!rCmd("rptuse", {{"id", num(id)}}, &n)) return;
    rSel = id;
    rDelArmed = false;
    g_app->rptCurrent(r, dummy);
    note((r.name.empty() ? std::string("Repeater") : r.name) + " " + rMhz(r.rxHz) + (n.empty() ? "" : ": " + n));
}
std::string rNowText() {
    Repeater r;
    std::string n;
    if (!g_app || !g_app->rptCurrent(r, n)) return "Not set to a repeater yet.\nTap one in the list or a home button.";
    char b[200];
    std::string tx = r.dup == 'o' ? std::string("receive only") : rMhz(r.txHz());
    snprintf(b, sizeof b, "%s\nRX %s   TX %s\nShift %s   %s   %s", r.name.empty() ? "Repeater" : r.name.c_str(),
             rMhz(r.rxHz).c_str(), tx.c_str(), rShift(r).c_str(), r.toneMode ? rTone(r).c_str() : "no tone", r.mode.c_str());
    std::string o = b;
    if (!n.empty()) o += "\n" + n;
    return o;
}
void rFill() {
    if (!g_app) return;
    std::string head;
    int hidden = 0;
    rRows = g_app->rptRows(rShowHidden, head, hidden);
    setText(rHead, head);
    setText(rShowLbl, rShowHidden ? "Hide hidden" : ("Show hidden (" + std::to_string(hidden) + ")").c_str());
    lv_table_set_row_count(rTable, (uint32_t)rRows.size() + 1);
    static const char* hd[6] = {"Name", "MHz", "Shift", "Tone", "km", ""};
    for (int c = 0; c < 6; c++) lv_table_set_cell_value(rTable, 0, c, hd[c]);
    for (size_t i = 0; i < rRows.size(); i++) {
        const auto& x = rRows[i];
        char km[16] = "";
        if (x.v.km >= 0) snprintf(km, sizeof km, x.v.km < 10 ? "%.1f" : "%.0f", x.v.km);
        std::string tag = x.v.rxOnly ? "RX only" : "";
        if (x.r.hidden) tag += tag.empty() ? "hidden" : ", hidden";
        std::string name = (x.r.id == rSel ? LV_SYMBOL_RIGHT " " : "") + (x.r.name.empty() ? std::string("-") : x.r.name);
        lv_table_set_cell_value(rTable, i + 1, 0, name.c_str());
        lv_table_set_cell_value(rTable, i + 1, 1, rMhz(x.r.rxHz).c_str());
        lv_table_set_cell_value(rTable, i + 1, 2, rShift(x.r).c_str());
        lv_table_set_cell_value(rTable, i + 1, 3, rTone(x.r).c_str());
        lv_table_set_cell_value(rTable, i + 1, 4, km);
        lv_table_set_cell_value(rTable, i + 1, 5, tag.c_str());
    }
    const App::RptRow* s = nullptr;
    for (const auto& x : rRows) if (x.r.id == rSel) s = &x;
    std::string d;
    if (s) {
        d = (s->r.name.empty() ? std::string("Repeater") : s->r.name) + "  " + rMhz(s->r.rxHz) + " MHz " + s->r.mode;
        if (s->r.txHz() && s->r.txHz() != s->r.rxHz) d += ", transmit " + rMhz(s->r.txHz());
        if (s->r.toneMode) d += ", tone " + rTone(s->r);
        if (s->v.rxOnly) d += "  (RX only: this radio cannot transmit there)";
        if (!s->r.comment.empty()) d += "  " + s->r.comment.substr(0, 60);
        lv_obj_remove_flag(rHideBtn, LV_OBJ_FLAG_HIDDEN);
        setText(rHideLbl, s->r.hidden ? "Unhide" : "Hide");
    } else {
        d = rRows.empty() ? (hidden ? "Every repeater is hidden: Show hidden lists them."
                                    : "No repeaters yet. On the web page, Repeaters tab: load a CHIRP CSV file (CHIRP, or "
                                      "RepeaterBook's CHIRP export) or add them one by one. Or copy the file onto the card as "
                                      "RigDeck/repeaters_import.csv and restart.")
                          : "Tap a repeater to set the radio to it.";
        lv_obj_add_flag(rHideBtn, LV_OBJ_FLAG_HIDDEN);
    }
    setText(rDetail, d);
    setText(rDelLbl, rDelArmed ? "Delete: sure?" : "Delete");
    if (s) { lv_obj_remove_flag(rHomeBtn, LV_OBJ_FLAG_HIDDEN); setText(rHomeLbl, s->r.home ? "Not home" : LV_SYMBOL_HOME " Home"); }
    else lv_obj_add_flag(rHomeBtn, LV_OBJ_FLAG_HIDDEN);
    // the home buttons, and the one the radio is set to in amber
    Repeater cur;
    std::string cn;
    int curId = g_app->rptCurrent(cur, cn) ? cur.id : 0;
    std::vector<Repeater> homes = g_app->rptHomes();
    for (int i = 0; i < 4; i++) {
        if (i < (int)homes.size()) {
            const Repeater& h = homes[i];
            rHomeId[i] = h.id;
            std::string t = (h.name.empty() ? rMhz(h.rxHz) : h.name) + "\n" + rMhz(h.rxHz);
            if (!TALL) t += " " + rShift(h) + (h.toneMode ? " " + rTone(h) : "");   // upright: too narrow for it
            setText(rHomeL[i], t);
            setBg(rHomeB[i], h.id == curId ? AMB : PAN2);
            lv_obj_set_style_text_color(rHomeL[i], C(h.id == curId ? 0x101010 : TXT), 0);
        } else {
            rHomeId[i] = 0;
            setText(rHomeL[i], "Home " + num(i + 1) + "\nnot set");
            setBg(rHomeB[i], PAN);
            lv_obj_set_style_text_color(rHomeL[i], C(DIM), 0);
        }
    }
    setText(rNow, rNowText());
}
// Meters and level controls: every refresh while the screen is shown, in the chosen Display style.
void rLive() {
    int st = rpStyle();
    for (lv_obj_t* g : rGauge) { gaugeSetStyle(g, st); gaugeUpdate(g); }
    int ctl = g_app->cfg.uiCtl;
    if (ctl != rCtlShown) {
        rCtlShown = ctl;
        for (int i = 0; i < 2; i++) {
            if (ctl > 0) { lv_obj_add_flag(rSlider[i], LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(rKnob[i], LV_OBJ_FLAG_HIDDEN); }
            else { lv_obj_remove_flag(rSlider[i], LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(rKnob[i], LV_OBJ_FLAG_HIDDEN); }
            Knob* k = (Knob*)lv_obj_get_user_data(rKnob[i]);
            if (k && ctl > 0) { k->style = ctl - 1; lv_obj_invalidate(rKnob[i]); }
            rLvlShown[i] = -2;
        }
    }
    for (int i = 0; i < 2; i++) {
        int v = g_app->radio.level[kRptLvl[i]].load();
        if (v == rLvlShown[i] || lv_obj_has_state(rSlider[i], LV_STATE_PRESSED) || lv_obj_has_state(rKnob[i], LV_STATE_PRESSED)) continue;
        rLvlShown[i] = v;
        if (v >= 0) { lv_slider_set_value(rSlider[i], v, LV_ANIM_OFF); knobSet(rKnob[i], v); }
        setText(rCtlL[i], std::string(kRptLvlName[i]) + (v >= 0 ? "  " + num(v) + "%" : std::string("  --")));
    }
}
void rLevelSend(int i, int v) {
    cmd("rlevel", {{"sub", hex(kRptLvl[i])}, {"v", num(v)}});
    rLvlShown[i] = -2;
}
void onRptSlider(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    rLevelSend(i, lv_slider_get_value(rSlider[i]));
}
void (*const kRptKnobCb[2])(int, bool) = {[](int v, bool d) { if (d) rLevelSend(0, v); },
                                          [](int v, bool d) { if (d) rLevelSend(1, v); }};

void refreshRpt(bool force) {
    if (lv_screen_active() != scrRpt) return;
    rLive();
    if (!force && lv_tick_elaps(rLast) < 10000) return;    // the distances follow the GPS
    rLast = lv_tick_get();
    rFill();
}

void onRptTap(lv_event_t* e) {
    uint32_t row = 0, col = 0;
    lv_table_get_selected_cell((lv_obj_t*)lv_event_get_target(e), &row, &col);
    if (row == 0 || row == LV_TABLE_CELL_NONE || row > rRows.size()) return;
    rSel = rRows[row - 1].r.id;
    rDelArmed = false;
    rUse(rSel);
    refreshRpt(true);
}
void onRptHomeUse(lv_event_t* e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (!rHomeId[i]) { note("Tap a repeater in the list, then Home, to put it here"); return; }
    rUse(rHomeId[i]);
    refreshRpt(true);
}
void onRptHome(lv_event_t*) {
    for (const auto& x : rRows)
        if (x.r.id == rSel) rCmd("rpthome", {{"id", num(rSel)}, {"v", x.r.home ? "0" : "1"}});
    refreshRpt(true);
}
void onRptHide(lv_event_t*) {
    for (const auto& x : rRows)
        if (x.r.id == rSel) cmd("rpthide", {{"id", num(rSel)}, {"v", x.r.hidden ? "0" : "1"}});
    if (!rShowHidden) rSel = 0;
    refreshRpt(true);
}
void onRptDel(lv_event_t*) {
    if (!rSel) { note("Tap a repeater first"); return; }
    if (!rDelArmed) { rDelArmed = true; refreshRpt(true); return; }
    cmd("rptdel", {{"id", num(rSel)}});
    rSel = 0; rDelArmed = false;
    refreshRpt(true);
}
void onRptShowHidden(lv_event_t*) { rShowHidden = !rShowHidden; rDelArmed = false; refreshRpt(true); }
void onOpenRpt(lv_event_t*) {
    cmd("txen", {{"v", "0"}});                        // no automatic FT8 transmissions in FM
    rDelArmed = false;
    lv_screen_load(scrRpt);
    refreshRpt(true);
}
void onCloseRpt(lv_event_t*) { lv_screen_load(scrMain); }

void buildRptScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrRpt = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrRpt, C(BG), 0);
    lv_obj_set_style_bg_opa(scrRpt, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrRpt, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* head = box(scrRpt, 0, 0, W, 64, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseRpt);
    label(head, 134, 18, f20, TXT, "FM repeaters");
    lv_obj_t* b = button(head, W - 230, 8, 220, 48, "Show hidden", onRptShowHidden, &rShowLbl);
    (void)b;
    lv_obj_set_style_text_font(rShowLbl, f16, 0);
    // the four home buttons
    const int hy = 70, hh = 62, hw = (W - 20 - 3 * 8) / 4;
    for (int i = 0; i < 4; i++) {
        rHomeB[i] = button(scrRpt, 10 + i * (hw + 8), hy, hw, hh, "", onRptHomeUse, &rHomeL[i]);
        lv_obj_set_user_data(rHomeB[i], nullptr);
        lv_obj_remove_event_cb(rHomeB[i], onRptHomeUse);
        lv_obj_add_event_cb(rHomeB[i], onRptHomeUse, LV_EVENT_CLICKED, (void*)(intptr_t)i);
        lv_obj_set_style_text_font(rHomeL[i], f16, 0);
        lv_obj_set_style_text_align(rHomeL[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    rHead = label(scrRpt, 12, hy + hh + 6, f16, DIM, "");
    lv_obj_set_size(rHead, W - 24, 20);
    lv_label_set_long_mode(rHead, LV_LABEL_LONG_MODE_DOTS);

    // right of the list (under it when upright): what is set, the meters, AF and squelch
    const int barH = 66, pw = 390, ph = 360;
    const int tTop = hy + hh + 30, tW = TALL ? W - 16 : W - pw - 26, tH = TALL ? H - tTop - barH - ph - 14 : H - tTop - barH - 6;
    const int px = TALL ? (W - pw) / 2 : W - pw - 10, py = TALL ? tTop + tH + 6 : tTop;
    lv_obj_t* pan = box(scrRpt, px, py, pw, ph, PAN);
    rNow = label(pan, 10, 6, f16, AMB, "");
    lv_obj_set_width(rNow, pw - 20);
    lv_label_set_long_mode(rNow, LV_LABEL_LONG_MODE_WRAP);
    const int st = rpStyle(), gw = (pw - 30) / 2;
    rGauge[0] = gauge(pan, 10, 112, gw, 110, st, MK_SIG);
    rGauge[1] = gauge(pan, 20 + gw, 112, gw, 110, st, MK_SWR);
    for (int i = 0; i < 2; i++) {
        int x = 10 + i * (gw + 10);
        rCtlL[i] = label(pan, x, 232, f16, DIM, kRptLvlName[i]);
        lv_obj_set_width(rCtlL[i], gw);
        lv_obj_set_style_text_align(rCtlL[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* sl = lv_slider_create(pan);
        rSlider[i] = sl;
        lv_obj_set_pos(sl, x + 14, 280);
        lv_obj_set_size(sl, gw - 28, 18);
        lv_slider_set_range(sl, 0, 100);
        lv_obj_set_style_bg_color(sl, C(PAN2), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C(RXC), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, C(TXT), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sl, 8, LV_PART_KNOB);
        lv_obj_set_ext_click_area(sl, 16);
        lv_obj_add_event_cb(sl, onRptSlider, LV_EVENT_RELEASED, (void*)(intptr_t)i);
        rKnob[i] = knob(pan, x + (gw - 84) / 2, 252, 84, KS_SKIRT, 0, kRptKnobCb[i]);
        lv_obj_add_flag(rKnob[i], LV_OBJ_FLAG_HIDDEN);
    }

    rTable = lv_table_create(scrRpt);
    lv_obj_set_pos(rTable, 8, tTop);
    lv_obj_set_size(rTable, tW, tH);
    lv_table_set_column_count(rTable, 6);
    const int tw = tW - 14;
    const int cw[6] = {TALL ? 150 : 170, 104, 74, 104, 56, 0};
    int rest = tw;
    for (int c = 0; c < 5; c++) { lv_table_set_column_width(rTable, c, cw[c]); rest -= cw[c]; }
    lv_table_set_column_width(rTable, 5, rest > 40 ? rest : 40);
    lv_obj_set_style_bg_color(rTable, C(0x0b1014), 0);
    lv_obj_set_style_border_width(rTable, 0, 0);
    lv_obj_set_style_text_font(rTable, f16, LV_PART_ITEMS);
    lv_obj_set_style_text_color(rTable, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(rTable, C(0x0b1014), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(rTable, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(rTable, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(rTable, 8, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(rTable, 5, LV_PART_ITEMS);
    lv_obj_add_event_cb(rTable, onRptTap, LV_EVENT_VALUE_CHANGED, nullptr);

    // bottom bar: the selected repeater, Home, Hide, Delete
    const int dy = H - barH;
    rDetail = label(scrRpt, 12, dy + 4, f16, DIM, "");
    lv_obj_set_size(rDetail, W - 24 - 3 * 128, barH - 8);
    lv_label_set_long_mode(rDetail, LV_LABEL_LONG_MODE_WRAP);
    rHomeBtn = button(scrRpt, W - 3 * 128 - 2, dy + 8, 120, 50, LV_SYMBOL_HOME " Home", onRptHome, &rHomeLbl);
    lv_obj_set_style_text_font(rHomeLbl, f16, 0);
    rHideBtn = button(scrRpt, W - 2 * 128 - 2, dy + 8, 120, 50, "Hide", onRptHide, &rHideLbl);
    lv_obj_set_style_text_font(rHideLbl, f16, 0);
    button(scrRpt, W - 128 - 2, dy + 8, 120, 50, "Delete", onRptDel, &rDelLbl, 0x5a2020);
    lv_obj_set_style_text_font(rDelLbl, f16, 0);
}
