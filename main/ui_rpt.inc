// FM repeater screen (RPT in the mode row). Included by ui.cpp inside its namespace.
// The operator's repeaters (App::rptRows: those the radio can receive, closest first when they have a position);
// a tap sets the radio to that repeater (frequency, FM, shift, offset, tone). Hide and Delete work on the one
// tapped last. Adding, editing, positions and CHIRP files: the web page (Repeaters tab).
lv_obj_t *scrRpt, *rTable, *rHead, *rDetail, *rHideBtn, *rHideLbl, *rDelLbl, *rShowLbl;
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
        if (!s->r.comment.empty()) d += "\n" + s->r.comment.substr(0, 100);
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
}

void refreshRpt(bool force) {
    if (lv_screen_active() != scrRpt) return;
    if (!force && lv_tick_elaps(rLast) < 10000) return;    // the distances follow the GPS
    rLast = lv_tick_get();
    rFill();
}

void onRptTap(lv_event_t* e) {
    uint32_t row = 0, col = 0;
    lv_table_get_selected_cell((lv_obj_t*)lv_event_get_target(e), &row, &col);
    if (row == 0 || row == LV_TABLE_CELL_NONE || row > rRows.size()) return;
    const auto& x = rRows[row - 1];
    rSel = x.r.id;
    rDelArmed = false;
    if (g_app) {
        std::string r = g_app->command("rptuse", {{"id", num(rSel)}});
        size_t p = r.find("\"note\":\"");
        std::string n = p == std::string::npos ? "" : r.substr(p + 8, r.find('"', p + 8) - p - 8);
        if (r.find("\"ok\":true") == std::string::npos) {
            p = r.find("\"err\":\"");
            note(p == std::string::npos ? "Not set" : r.substr(p + 7, r.find('"', p + 7) - p - 7));
        } else note(x.r.name + " " + rMhz(x.r.rxHz) + (n.empty() ? "" : ": " + n));
    }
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
    rHead = label(scrRpt, 12, 70, f16, DIM, "");
    lv_obj_set_size(rHead, W - 24, 20);
    lv_label_set_long_mode(rHead, LV_LABEL_LONG_MODE_DOTS);

    const int detailH = TALL ? 150 : 104, tTop = 96, tH = H - tTop - detailH - 8;
    rTable = lv_table_create(scrRpt);
    lv_obj_set_pos(rTable, 8, tTop);
    lv_obj_set_size(rTable, W - 16, tH);
    lv_table_set_column_count(rTable, 6);
    const int tw = W - 16 - 14;
    const int cw[6] = {TALL ? 150 : 260, 110, 90, TALL ? 90 : 110, 60, 0};
    int rest = tw;
    for (int c = 0; c < 5; c++) { lv_table_set_column_width(rTable, c, cw[c]); rest -= cw[c]; }
    lv_table_set_column_width(rTable, 5, rest > 60 ? rest : 60);
    lv_obj_set_style_bg_color(rTable, C(0x0b1014), 0);
    lv_obj_set_style_border_width(rTable, 0, 0);
    lv_obj_set_style_text_font(rTable, TALL ? f16 : f20, LV_PART_ITEMS);
    lv_obj_set_style_text_color(rTable, C(TXT), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(rTable, C(0x0b1014), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(rTable, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_border_width(rTable, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_ver(rTable, 8, LV_PART_ITEMS);
    lv_obj_set_style_pad_hor(rTable, 6, LV_PART_ITEMS);
    lv_obj_add_event_cb(rTable, onRptTap, LV_EVENT_VALUE_CHANGED, nullptr);

    const int dy = H - detailH;
    rDetail = label(scrRpt, 12, dy + 4, f16, AMB, "");
    lv_obj_set_width(rDetail, TALL ? W - 24 : W - 300);
    lv_label_set_long_mode(rDetail, LV_LABEL_LONG_MODE_WRAP);
    const int by = TALL ? H - 58 : dy + 22;
    rHideBtn = button(scrRpt, W - 280, by, 130, 50, "Hide", onRptHide, &rHideLbl);
    button(scrRpt, W - 142, by, 130, 50, "Delete", onRptDel, &rDelLbl, 0x5a2020);
    lv_obj_set_style_text_font(rDelLbl, f16, 0);
}
