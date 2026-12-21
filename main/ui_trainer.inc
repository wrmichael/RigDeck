// CW trainer on the touch screen, and the speaker switch shown on several screens. Included by ui.cpp inside its
// namespace (uses its helpers: box, label, button, matrix, cmd, note, setText, setBg, C). Same practice modes as
// the web page (Characters, Groups, Words, Callsigns, QSO, Send); the logic is in components/core/cwtrain, the
// sound on the board's speaker (speaker.cpp). Settings and character statistics are kept on the board.

// ---- the speaker switch (radio audio on the board's speaker)
std::vector<lv_obj_t*> spkLbls;
int spkShown = -1;

// Speaker volume pop-up: shown when the speaker is switched on (and on a long press of a speaker button), on the
// top layer so it works on every screen; it hides itself after 3 s without a touch. The level is heard at once
// while the slider moves and saved (spkVol) when it is let go.
lv_obj_t *spkPop = nullptr, *spkPopSl = nullptr, *spkPopL = nullptr;
lv_timer_t* spkPopT = nullptr;
void spkPopText() {
    char b[32];
    snprintf(b, sizeof b, LV_SYMBOL_VOLUME_MAX "  Speaker volume  %d", (int)lv_slider_get_value(spkPopSl));
    setText(spkPopL, b);
}
void spkPopHide(lv_timer_t*) {
    if (spkPop) lv_obj_add_flag(spkPop, LV_OBJ_FLAG_HIDDEN);
    if (spkPopT) lv_timer_pause(spkPopT);
}
void spkPopTouched() {                                              // any use: 3 s more
    if (spkPopT) { lv_timer_reset(spkPopT); lv_timer_resume(spkPopT); }
}
void onSpkPopSl(lv_event_t* e) {
    lv_event_code_t c = lv_event_get_code(e);
    int v = (int)lv_slider_get_value(spkPopSl);
    if (c == LV_EVENT_VALUE_CHANGED) {
        spk_config(g_app->cfg.spkRadio != 0, v, false);              // heard right away (refreshSpk mutes it again while transmitting)
        spkPopText();
    } else if (c == LV_EVENT_RELEASED) cmd("set", {{"spkVol", num(v)}});
    spkPopTouched();
}
void spkPopShow() {
    if (!spkPop) {
        spkPop = box(lv_layer_top(), (W - 520) / 2, 70, 520, 100, PAN);
        lv_obj_set_style_border_width(spkPop, 2, 0);
        lv_obj_set_style_border_color(spkPop, C(LINE), 0);
        lv_obj_set_style_radius(spkPop, 10, 0);
        lv_obj_add_flag(spkPop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(spkPop, [](lv_event_t*) { spkPopTouched(); }, LV_EVENT_PRESSED, nullptr);
        spkPopL = label(spkPop, 20, 12, &lv_font_montserrat_20, TXT, "");
        spkPopSl = lv_slider_create(spkPop);
        lv_obj_set_pos(spkPopSl, 30, 60);
        lv_obj_set_size(spkPopSl, 460, 18);
        lv_slider_set_range(spkPopSl, 0, 100);
        lv_obj_set_ext_click_area(spkPopSl, 20);
        lv_obj_add_event_cb(spkPopSl, onSpkPopSl, LV_EVENT_VALUE_CHANGED, nullptr);
        lv_obj_add_event_cb(spkPopSl, onSpkPopSl, LV_EVENT_PRESSING, nullptr);
        lv_obj_add_event_cb(spkPopSl, onSpkPopSl, LV_EVENT_RELEASED, nullptr);
        spkPopT = lv_timer_create(spkPopHide, 3000, nullptr);
    }
    lv_slider_set_value(spkPopSl, g_app->cfg.spkVol, LV_ANIM_OFF);
    spkPopText();
    lv_obj_remove_flag(spkPop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(spkPop);
    spkPopTouched();
}

bool spkLong = false;                                               // the long press already handled this touch
void onSpk(lv_event_t* e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) { spkLong = false; return; }
    if (!spk_present()) { if (c == LV_EVENT_CLICKED) note("No speaker codec found on this board"); return; }
    if (c == LV_EVENT_LONG_PRESSED) { spkLong = true; spkPopShow(); return; }   // volume without switching
    if (c != LV_EVENT_CLICKED || spkLong) return;
    bool on = !g_app->cfg.spkRadio;
    cmd("set", {{"spkRadio", on ? "1" : "0"}});
    spkShown = -1;
    if (on) spkPopShow();
    else spkPopHide(nullptr);
}
lv_obj_t* spkButton(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* l;
    lv_obj_t* b = button(parent, x, y, w, h, "", onSpk, &l);
    lv_obj_add_event_cb(b, onSpk, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(b, onSpk, LV_EVENT_LONG_PRESSED, nullptr);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    spkLbls.push_back(l);
    return b;
}
void refreshSpk(const App::UiState& s) {
    bool pop = spkPop && !lv_obj_has_flag(spkPop, LV_OBJ_FLAG_HIDDEN);   // the pop-up's slider leads while it is up
    spk_config(g_app->cfg.spkRadio != 0, pop ? (int)lv_slider_get_value(spkPopSl) : g_app->cfg.spkVol, s.txOn);
    int on = g_app->cfg.spkRadio ? 1 : 0;
    if (on == spkShown) return;
    spkShown = on;
    for (lv_obj_t* l : spkLbls) {
        setText(l, on ? LV_SYMBOL_VOLUME_MAX " Spkr on" : LV_SYMBOL_MUTE " Spkr off");
        setBg(lv_obj_get_parent(l), on ? 0x1f5a3a : PAN2);
    }
}

// ---- trainer state
lv_obj_t *scrTrainer, *tModeMx, *tPanel[6], *tKb, *tVol, *tVolL;
lv_obj_t *tStartL, *tNL, *tAutoL, *tOrderL, *tResetL, *tMsg, *tKeys, *tStats;          // Characters
lv_obj_t *tGrpTa, *tGrpRes, *tGrpNL, *tGrpLL;                                          // Groups
lv_obj_t *tItemTa[2], *tItemMsg[2], *tItemProg[2], *tListL, *tOnceL;                    // Words, Callsigns
lv_obj_t *tQsoTa, *tQsoRes, *tQstyleL;                                                  // QSO
lv_obj_t *tKeyL, *tSendOut, *tSendWpm, *tPad, *tDit, *tDah;                             // Send
struct TStep { const char* key; const char* fmt; int step, lo, hi; lv_obj_t* lbl; };
TStep tSteps[3] = {{"ctWpm", "%d wpm", 1, 5, 50, nullptr}, {"ctEff", "spacing %d", 1, 3, 50, nullptr}, {"ctTone", "%d Hz", 10, 300, 1000, nullptr}};
const char* kTModes[] = {"Characters", "Groups", "Words", "Callsigns", "QSO", "Send", ""};
int tMode = 0;
bool tOn = false;
lv_timer_t* tTimer = nullptr;
std::mt19937 tRng(12345);
cwt::Icr tIcr;
char tCur = 0;
uint32_t tShownAt = 0;
int tAnswers = 0, tResetAsk = 0;
std::string tText;                                     // what was played (groups, QSO)
std::vector<std::string> tList;                        // words / callsigns
size_t tLi = 0;
int tRight = 0, tItemKind = 0;                         // 0 words, 1 callsigns
bool tFirst = true;
std::vector<std::string> tKeyTxt;                      // the Characters key pad
std::vector<const char*> tKeyMap;
std::string tKeysFor;
cwt::KeyDecoder tDec;
cwt::Iambic tIam;
bool tToneOn = false, tStraightDown = false;
std::string tSendShown;

int cfgInt(const char* k) {
    const Settings& c = g_app->cfg;
    if (!strcmp(k, "ctWpm")) return c.ctWpm;
    if (!strcmp(k, "ctEff")) return c.ctEff;
    if (!strcmp(k, "ctTone")) return c.ctTone;
    if (!strcmp(k, "ctGroups")) return c.ctGroups;
    if (!strcmp(k, "ctGlen")) return c.ctGlen;
    return 0;
}
int tPlay(const std::string& text) {
    const Settings& c = g_app->cfg;
    std::vector<int> segs = cwt::play(text, c.ctWpm, c.ctEff);
    spk_morse(segs, c.ctTone, c.ctVol);
    return cwt::totalMs(segs);
}
void tCancel() { if (tTimer) { lv_timer_delete(tTimer); tTimer = nullptr; } }
void tStop() {
    tOn = false;
    tCancel();
    spk_morse_stop();
    if (tStartL) setText(tStartL, "Start");
}
void tAfter(int ms, void (*fn)()) {
    tCancel();
    tTimer = lv_timer_create([](lv_timer_t* t) {
        auto f = (void (*)())lv_timer_get_user_data(t);
        lv_timer_delete(t);
        tTimer = nullptr;
        f();
    }, (uint32_t)(ms < 1 ? 1 : ms), (void*)fn);
}
void tSaveStats() {
    std::string s = tIcr.save();
    if (s != g_app->cfg.ctStats || tIcr.n != g_app->cfg.ctN) cmd("set", {{"ctStats", s}, {"ctN", num(tIcr.n)}});
}
std::string tTrim(const char* t) {
    std::string s = cwt::upper(t ? t : "");
    while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    while (!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
    return s;
}
std::string tCompareText(const std::string& sent, const std::string& copy) {
    cwt::Cmp c = cwt::compare(sent, copy);
    std::string o = std::to_string(c.ok) + " of " + std::to_string(c.total) + " right\n";
    for (auto& it : c.items) {
        if (it.ok) o += it.sent + " ";
        else o += "[" + it.sent + (it.copy.empty() ? "" : " <- " + it.copy) + "] ";
    }
    return o;
}

// ---- Characters (instant character recognition)
void tShowKeys() {
    std::string set = tIcr.set();
    if (set == tKeysFor) return;
    tKeysFor = set;
    tKeyTxt.clear();
    for (char c : set) tKeyTxt.push_back(std::string(1, c));
    tKeyMap.clear();
    for (size_t i = 0; i < tKeyTxt.size(); i++) {
        if (i && i % (TALL ? 6 : 11) == 0) tKeyMap.push_back("\n");   // upright: 6 keys a row
        tKeyMap.push_back(tKeyTxt[i].c_str());
    }
    tKeyMap.push_back("");
    lv_buttonmatrix_set_map(tKeys, tKeyMap.data());
}
void tShowStats() {
    std::string o;
    for (char c : tIcr.set()) {
        const cwt::CharStat* s = tIcr.stat(c);
        char b[48];
        if (!s || s->h.empty()) snprintf(b, sizeof b, "%c new    ", c);
        else {
            int ok = 0, ms = 0;
            for (bool x : s->h) ok += x;
            for (int m : s->ms) ms += m;
            snprintf(b, sizeof b, "%c %d/%d %d ms    ", c, ok, (int)s->h.size(), ms / (int)s->ms.size());
        }
        o += b;
    }
    setText(tStats, o);
    setText(tNL, std::to_string(tIcr.set().size()));
    tShowKeys();
}
void tIcrNext();
void tIcrReplay() {
    if (!tOn || tMode != 0) return;
    int d = tPlay(std::string(1, tCur));
    tAfter(d + 1400, tIcrNext);
}
void tIcrAnswer(char v) {
    if (!tOn || tMode != 0 || !tCur) return;
    tCancel();
    bool ok = toupper((unsigned char)v) == tCur;
    int32_t ms = (int32_t)(lv_tick_get() - tShownAt);
    if (ms < 0) ms = 0;
    char added = tIcr.answer(tCur, ok, ms);
    char b[96];
    if (ok) snprintf(b, sizeof b, "%c   %d ms", tCur, (int)ms);
    else if (v) snprintf(b, sizeof b, "%c   (you: %c)", tCur, v);
    else snprintf(b, sizeof b, "%c   (no answer)", tCur);
    std::string m = b;
    if (added) m += std::string("   New: ") + added;
    setText(tMsg, m);
    setTextColor(tMsg, ok ? RXC : TXC);
    tShowStats();
    if (++tAnswers % 10 == 0 || added) tSaveStats();
    if (ok) tAfter(600, tIcrNext);
    else tAfter(400, tIcrReplay);
}
void tIcrNext() {
    if (!tOn || tMode != 0) return;
    tCur = tIcr.pick(tRng, tCur);
    setText(tMsg, "");
    int d = tPlay(std::string(1, tCur));
    tShownAt = lv_tick_get() + (uint32_t)d;
    tAfter(d + 5000, [] { tIcrAnswer(0); });
}
void onTStart(lv_event_t*) {
    if (tOn) { tStop(); tSaveStats(); return; }
    if (!spk_present()) note("No speaker codec found: the trainer needs the board's speaker");
    tOn = true;
    setText(tStartL, "Stop");
    tIcrNext();
}
void onTKey(lv_event_t* e) {
    lv_obj_t* m = (lv_obj_t*)lv_event_get_target(e);
    const char* t = lv_buttonmatrix_get_button_text(m, lv_buttonmatrix_get_selected_button(m));
    if (t && *t) tIcrAnswer(t[0]);
}
void onTN(lv_event_t* e) {
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    tIcr.n = std::max(2, std::min((int)tIcr.order.size(), (int)tIcr.set().size() + d));
    tSaveStats();
    tShowStats();
}
void onTAuto(lv_event_t*) {
    tIcr.autoAdd = !tIcr.autoAdd;
    cmd("set", {{"ctAuto", tIcr.autoAdd ? "1" : "0"}});
    setText(tAutoL, tIcr.autoAdd ? "Auto add: on" : "Auto add: off");
}
void onTOrder(lv_event_t*) {
    int o = g_app->cfg.ctOrder ? 0 : 1;
    cmd("set", {{"ctOrder", num(o)}});
    tIcr.order = o ? cwt::kOrderAbc : cwt::kOrderKoch;
    setText(tOrderL, o ? "Order: A-Z, 0-9" : "Order: Koch");
    tShowStats();
}
void onTReset(lv_event_t*) {
    if (!tResetAsk) { tResetAsk = 1; setText(tResetL, "Press again"); return; }
    tResetAsk = 0;
    tIcr.reset();
    tSaveStats();
    setText(tResetL, "Reset statistics");
    tShowStats();
}

// ---- Groups and QSO: play, copy on the keyboard, check
void onTGrpPlay(lv_event_t*) {
    tStop();
    tText = cwt::groups(tIcr.set(), g_app->cfg.ctGroups, g_app->cfg.ctGlen, tRng);
    lv_textarea_set_text(tGrpTa, "");
    setText(tGrpRes, "");
    tPlay(tText);
}
void onTGrpCheck(lv_event_t*) { if (!tText.empty()) setText(tGrpRes, tCompareText(tText, lv_textarea_get_text(tGrpTa))); }
void onTQsoPlay(lv_event_t*) {
    tStop();
    tText = cwt::qso(g_app->cfg.ctQstyle, tRng);
    lv_textarea_set_text(tQsoTa, "");
    setText(tQsoRes, "");
    tPlay(tText);
}
void onTQsoShow(lv_event_t*) {
    if (tText.empty()) return;
    std::string sent = tText;
    for (size_t p; (p = sent.find("<SK>")) != std::string::npos;) sent.replace(p, 4, "SK");
    setText(tQsoRes, tCompareText(sent, lv_textarea_get_text(tQsoTa)));
}
void onTQstyle(lv_event_t*) {
    int s = (g_app->cfg.ctQstyle + 1) % 3;
    cmd("set", {{"ctQstyle", num(s)}});
    static const char* n[] = {"Style: ragchew", "Style: POTA", "Style: contest"};
    setText(tQstyleL, n[s]);
}
void onTStopPlay(lv_event_t*) { tStop(); }

// ---- Words and callsigns: one at a time, type it, Enter
void tItemNext() {
    if (!tOn) return;
    int k = tItemKind;
    if (tLi >= tList.size()) {
        setText(tItemMsg[k], "Done: " + std::to_string(tRight) + " of " + std::to_string(tList.size()) + " right first time");
        setTextColor(tItemMsg[k], RXC);
        tOn = false;
        return;
    }
    tFirst = true;
    lv_textarea_set_text(tItemTa[k], "");
    setText(tItemMsg[k], "");
    tPlay(tList[tLi]);
    setText(tItemProg[k], std::to_string(tLi + 1) + " of " + std::to_string(tList.size()) + ", " + std::to_string(tRight) + " right first time");
}
void tItemStart(int kind) {
    tStop();
    tItemKind = kind;
    tList.clear();
    if (kind == 1) for (int i = 0; i < 50; i++) tList.push_back(cwt::callsign(tRng));
    else tList = cwt::words(g_app->cfg.ctList, g_app->cfg.ctOnce != 0, tRng);
    tLi = 0;
    tRight = 0;
    tOn = true;
    tItemNext();
    lv_keyboard_set_textarea(tKb, tItemTa[kind]);
    lv_obj_remove_flag(tKb, LV_OBJ_FLAG_HIDDEN);
}
void tItemCheck() {
    if (!tOn || tLi >= tList.size()) return;
    int k = tItemKind;
    std::string v = tTrim(lv_textarea_get_text(tItemTa[k]));
    if (v == tList[tLi]) {
        if (tFirst) tRight++;
        setText(tItemMsg[k], tList[tLi]);
        setTextColor(tItemMsg[k], RXC);
        tLi++;
        tAfter(700, tItemNext);
    } else {
        tFirst = false;
        setText(tItemMsg[k], "Not quite: listen again");
        setTextColor(tItemMsg[k], TXC);
        lv_textarea_set_text(tItemTa[k], "");
        tPlay(tList[tLi]);
    }
}
void onTItemStart(lv_event_t* e) { tItemStart((int)(intptr_t)lv_event_get_user_data(e)); }
void onTItemRepeat(lv_event_t*) { if (tOn && tLi < tList.size()) tPlay(tList[tLi]); }
void onTItemSkip(lv_event_t*) {
    if (!tOn || tLi >= tList.size()) return;
    int k = tItemKind;
    setText(tItemMsg[k], tList[tLi]);
    setTextColor(tItemMsg[k], TXC);
    tLi++;
    tAfter(1500, tItemNext);
}
void onTList(lv_event_t*) {
    int l = g_app->cfg.ctList ? 0 : 1;
    cmd("set", {{"ctList", num(l)}});
    setText(tListL, l ? "List: ham words" : "List: common words");
}
void onTOnce(lv_event_t*) {
    int o = g_app->cfg.ctOnce ? 0 : 1;
    cmd("set", {{"ctOnce", num(o)}});
    setText(tOnceL, o ? "Each once" : "Random 50");
}

// ---- Send: straight key or iambic paddles on the screen, decoded
void tTone(bool on) {
    if (on == tToneOn) return;
    tToneOn = on;
    spk_key(on, g_app->cfg.ctTone, g_app->cfg.ctVol);
}
void onTPad(lv_event_t* e) {
    lv_event_code_t c = lv_event_get_code(e);
    int which = (int)(intptr_t)lv_event_get_user_data(e);           // 0 straight, 1 dit, 2 dah
    bool down = c == LV_EVENT_PRESSED;
    if (!down && c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) return;
    int64_t now = lv_tick_get();
    tDec.setWpm(g_app->cfg.ctWpm);
    tIam.setWpm(g_app->cfg.ctWpm);
    if (which == 0) {
        if (down == tStraightDown) return;
        tStraightDown = down;
        if (down) tDec.down(now); else tDec.up(now);
        tTone(down);
    } else {
        tIam.paddle(which == 2, down);
        char e2 = 0;
        bool on = tIam.tick(now, &e2);
        if (e2) tDec.element(e2, now);
        tTone(on);
    }
}
void tKeyerTick(lv_timer_t*) {                                     // every 5 ms while the trainer is open
    if (lv_screen_active() != scrTrainer || tMode != 5) return;
    int64_t now = lv_tick_get();
    if (g_app->cfg.ctKey) {
        char e = 0;
        bool on = tIam.tick(now, &e);
        if (e) tDec.element(e, now);
        if (tToneOn && !on) tDec.idle(now);
        tTone(on);
        if (!tIam.busy()) tDec.tick(now);
    } else tDec.tick(now);
    if (tDec.text() != tSendShown) {
        tSendShown = tDec.text();
        setText(tSendOut, tSendShown);
        int w = tDec.wpm();
        setText(tSendWpm, w ? "You send at about " + std::to_string(w) + " wpm" : "");
    }
}
void tShowKeyKind() {
    bool iam = g_app->cfg.ctKey != 0;
    setText(tKeyL, iam ? "Key: paddles" : "Key: straight");
    if (iam) { lv_obj_add_flag(tPad, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(tDit, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(tDah, LV_OBJ_FLAG_HIDDEN); }
    else { lv_obj_remove_flag(tPad, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(tDit, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(tDah, LV_OBJ_FLAG_HIDDEN); }
}
void onTKeyKind(lv_event_t*) { cmd("set", {{"ctKey", g_app->cfg.ctKey ? "0" : "1"}}); tShowKeyKind(); }
void onTSendClear(lv_event_t*) { tDec.clear(); }

// ---- screen
void tSelectMode(int m) {
    if (m != tMode) tStop();
    tMode = m;
    for (int i = 0; i < 6; i++) {
        if (i == m) lv_obj_remove_flag(tPanel[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(tPanel[i], LV_OBJ_FLAG_HIDDEN);
    }
    matrixCheck(tModeMx, 6, m);
    lv_obj_add_flag(tKb, LV_OBJ_FLAG_HIDDEN);
}
void onTMode(lv_event_t* e) {
    uint32_t id = lv_buttonmatrix_get_selected_button((lv_obj_t*)lv_event_get_target(e));
    if (id < 6) tSelectMode((int)id);
}
void onTStep(lv_event_t* e) {
    int v = (int)(intptr_t)lv_event_get_user_data(e);                // index * 2 + (1 = plus)
    TStep& s = tSteps[v / 2];
    int n = cfgInt(s.key) + (v % 2 ? s.step : -s.step);
    n = std::max(s.lo, std::min(s.hi, n));
    cmd("set", {{s.key, num(n)}});
}
struct TStep2 { const char* key; int lo, hi; lv_obj_t** lbl; };
TStep2 tSteps2[2] = {{"ctGroups", 1, 50, &tGrpNL}, {"ctGlen", 1, 10, &tGrpLL}};
void onTStep2(lv_event_t* e) {
    int v = (int)(intptr_t)lv_event_get_user_data(e);
    TStep2& s = tSteps2[v / 2];
    int n = std::max(s.lo, std::min(s.hi, cfgInt(s.key) + (v % 2 ? 1 : -1)));
    cmd("set", {{s.key, num(n)}});
}
void onTVol(lv_event_t* e) {
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) cmd("set", {{"ctVol", num(lv_slider_get_value(tVol))}});
}
void onTField(lv_event_t* e) {
    lv_obj_t* ta = (lv_obj_t*)lv_event_get_target(e);
    lv_keyboard_set_textarea(tKb, ta);
    lv_obj_remove_flag(tKb, LV_OBJ_FLAG_HIDDEN);
}
void onTKb(lv_event_t* e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) {
        if (tMode == 2 || tMode == 3) { tItemCheck(); return; }       // Enter: check the word / callsign
        lv_obj_add_flag(tKb, LV_OBJ_FLAG_HIDDEN);
    } else if (c == LV_EVENT_CANCEL) lv_obj_add_flag(tKb, LV_OBJ_FLAG_HIDDEN);
}
void onOpenTrainer(lv_event_t*) {
    const Settings& c = g_app->cfg;
    tIcr.order = c.ctOrder ? cwt::kOrderAbc : cwt::kOrderKoch;
    tIcr.n = c.ctN;
    tIcr.autoAdd = c.ctAuto != 0;
    tIcr.load(c.ctStats);
    tRng.seed((uint32_t)lv_tick_get() ^ 0x5eed);
    setText(tAutoL, tIcr.autoAdd ? "Auto add: on" : "Auto add: off");
    setText(tOrderL, c.ctOrder ? "Order: A-Z, 0-9" : "Order: Koch");
    static const char* qn[] = {"Style: ragchew", "Style: POTA", "Style: contest"};
    setText(tQstyleL, qn[c.ctQstyle % 3]);
    setText(tListL, c.ctList ? "List: ham words" : "List: common words");
    setText(tOnceL, c.ctOnce ? "Each once" : "Random 50");
    lv_slider_set_value(tVol, c.ctVol, LV_ANIM_OFF);
    tShowKeyKind();
    tShowStats();
    tSelectMode(tMode);
    if (!spk_present()) note("No speaker codec found: the trainer needs the board's speaker");
    lv_screen_load(scrTrainer);
}
void onCloseTrainer(lv_event_t*) {
    tStop();
    tTone(false);
    tSaveStats();
    lv_screen_load(scrMain);
}
void refreshTrainer() {
    if (lv_screen_active() != scrTrainer) return;
    char b[32];
    for (TStep& s : tSteps) { snprintf(b, sizeof b, s.fmt, cfgInt(s.key)); setText(s.lbl, b); }
    for (TStep2& s : tSteps2) setText(*s.lbl, std::to_string(cfgInt(s.key)));
    snprintf(b, sizeof b, "Vol %d", (int)lv_slider_get_value(tVol));
    setText(tVolL, b);
    if (tResetAsk && ++tResetAsk > 20) { tResetAsk = 0; setText(tResetL, "Reset statistics"); }   // 4 s
}

lv_obj_t* tTextArea(lv_obj_t* p, int x, int y, int w, int h, bool oneLine) {
    lv_obj_t* ta = lv_textarea_create(p);
    lv_obj_set_pos(ta, x, y);
    lv_obj_set_size(ta, w, h);
    lv_textarea_set_one_line(ta, oneLine);
    lv_obj_set_style_text_font(ta, oneLine ? &lv_font_montserrat_28 : &lv_font_montserrat_20, 0);
    lv_obj_set_style_bg_color(ta, C(0x0b1014), 0);
    lv_obj_set_style_text_color(ta, C(TXT), 0);
    lv_obj_set_style_border_color(ta, C(LINE), 0);
    lv_obj_set_style_border_width(ta, 2, 0);
    lv_obj_set_style_radius(ta, 8, 0);
    lv_obj_add_event_cb(ta, onTField, LV_EVENT_CLICKED, nullptr);
    return ta;
}
lv_obj_t* tSmallBtn(lv_obj_t* p, int x, int y, int w, int h, const char* t, lv_event_cb_t cb, void* ud = nullptr, lv_obj_t** lbl = nullptr, uint32_t bg = PAN2) {
    lv_obj_t* l;
    lv_obj_t* b = button(p, x, y, w, h, t, cb, &l, bg);
    if (ud) { lv_obj_remove_event_cb(b, cb); lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud); }
    if (lbl) *lbl = l;
    return b;
}

void buildTrainerScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20, *f28 = &lv_font_montserrat_28, *f36 = &lv_font_montserrat_36;
    scrTrainer = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrTrainer, C(BG), 0);
    lv_obj_set_style_bg_opa(scrTrainer, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrTrainer, LV_OBJ_FLAG_SCROLLABLE);

    // Upright (TALL): the six modes in two rows under Back and the speaker; speed / spacing / tone / volume in two
    // rows; on each page the buttons that do not fit go to a second row (dy), the character keys 6 a row.
    const int headH = TALL ? 172 : 64, rowH = TALL ? 120 : 60, top = headH + rowH + 4, dy = TALL ? 62 : 0;
    lv_obj_t* head = box(scrTrainer, 0, 0, W, headH, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseTrainer);
    static const char* kTModesTall[] = {"Characters", "Groups", "Words", "\n", "Callsigns", "QSO", "Send", ""};
    tModeMx = TALL ? matrix(head, 10, 64, W - 20, 100, kTModesTall, onTMode) : matrix(head, 124, 8, 760, 48, kTModes, onTMode);
    spkButton(head, TALL ? W - 130 : 894, 8, 120, 48);

    // speed, spacing, tone, volume
    lv_obj_t* row = box(scrTrainer, 0, headH, W, rowH, BG);
    for (int i = 0; i < 3; i++) {
        int x = TALL ? 10 + (i % 2) * 300 : 10 + i * 250, y = TALL ? 6 + (i / 2) * 60 : 6;
        tSmallBtn(row, x, y, 52, 48, LV_SYMBOL_MINUS, onTStep, (void*)(intptr_t)(i * 2));
        tSteps[i].lbl = label(row, x + 58, y + 12, f20, TXT, "");
        lv_obj_set_width(tSteps[i].lbl, 122);
        lv_obj_set_style_text_align(tSteps[i].lbl, LV_TEXT_ALIGN_CENTER, 0);
        tSmallBtn(row, x + 184, y, 52, 48, LV_SYMBOL_PLUS, onTStep, (void*)(intptr_t)(i * 2 + 1));
    }
    tVolL = label(row, TALL ? 310 : 762, TALL ? 78 : 18, f16, DIM, "Vol");
    tVol = lv_slider_create(row);
    lv_obj_set_pos(tVol, TALL ? 360 : 830, TALL ? 82 : 22);
    lv_obj_set_size(tVol, TALL ? 210 : 170, 16);
    lv_slider_set_range(tVol, 0, 100);
    lv_obj_add_event_cb(tVol, onTVol, LV_EVENT_RELEASED, nullptr);

    for (int i = 0; i < 6; i++) {
        tPanel[i] = box(scrTrainer, 0, top, W, H - top, BG);
        lv_obj_add_flag(tPanel[i], LV_OBJ_FLAG_HIDDEN);
    }
    // Characters
    lv_obj_t* p = tPanel[0];
    tSmallBtn(p, 10, 4, 150, 56, "Start", onTStart, nullptr, &tStartL, 0x1f5a3a);
    label(p, 176, 20, f16, DIM, "In play");
    tSmallBtn(p, 240, 4, 52, 56, LV_SYMBOL_MINUS, onTN, (void*)(intptr_t)-1);
    tNL = label(p, 296, 18, f20, TXT, "2");
    lv_obj_set_width(tNL, 44);
    lv_obj_set_style_text_align(tNL, LV_TEXT_ALIGN_CENTER, 0);
    tSmallBtn(p, 344, 4, 52, 56, LV_SYMBOL_PLUS, onTN, (void*)(intptr_t)1);
    tSmallBtn(p, 410, 4, 180, 56, "Auto add: on", onTAuto, nullptr, &tAutoL);
    tSmallBtn(p, TALL ? 10 : 600, 4 + dy, TALL ? 280 : 200, 56, "Order: Koch", onTOrder, nullptr, &tOrderL);
    tSmallBtn(p, TALL ? 300 : 810, 4 + dy, TALL ? 290 : 204, 56, "Reset statistics", onTReset, nullptr, &tResetL, 0x5a2020);
    tMsg = label(p, 14, 70 + dy, f36, TXT, "Start, listen, tap the character");
    if (TALL) { lv_obj_set_width(tMsg, W - 28); lv_label_set_long_mode(tMsg, LV_LABEL_LONG_MODE_WRAP); }
    tKeys = matrix(p, 10, TALL ? 240 : 124, W - 20, TALL ? 400 : 200, kTModes, onTKey);   // map replaced in tShowKeys
    lv_obj_set_style_text_font(tKeys, f28, 0);
    tStats = label(p, 14, TALL ? 650 : 334, f16, DIM, "");
    lv_obj_set_width(tStats, W - 28);
    lv_label_set_long_mode(tStats, LV_LABEL_LONG_MODE_WRAP);
    tKeysFor.clear();

    // Groups
    p = tPanel[1];
    tSmallBtn(p, 10, 4, 130, 56, "Play", onTGrpPlay, nullptr, nullptr, 0x1f5a3a);
    tSmallBtn(p, 148, 4, 110, 56, "Stop", onTStopPlay);
    tSmallBtn(p, 266, 4, 130, 56, "Check", onTGrpCheck);
    const int gx = TALL ? -406 : 0;                     // upright: the two counts on the second row
    label(p, gx + 420, 20 + dy, f16, DIM, "Groups");
    tSmallBtn(p, gx + 486, 4 + dy, 52, 56, LV_SYMBOL_MINUS, onTStep2, (void*)(intptr_t)0);
    tGrpNL = label(p, gx + 542, 18 + dy, f20, TXT, "");
    tSmallBtn(p, gx + 590, 4 + dy, 52, 56, LV_SYMBOL_PLUS, onTStep2, (void*)(intptr_t)1);
    label(p, gx + 664, 20 + dy, f16, DIM, "Letters");
    tSmallBtn(p, gx + 730, 4 + dy, 52, 56, LV_SYMBOL_MINUS, onTStep2, (void*)(intptr_t)2);
    tGrpLL = label(p, gx + 788, 18 + dy, f20, TXT, "");
    tSmallBtn(p, gx + 830, 4 + dy, 52, 56, LV_SYMBOL_PLUS, onTStep2, (void*)(intptr_t)3);
    tGrpTa = tTextArea(p, 10, 68 + dy, W - 20, 92, false);
    lv_textarea_set_placeholder_text(tGrpTa, "Your copy (groups from the characters in play)");
    tGrpRes = label(p, 14, 166 + dy, f20, TXT, "");
    lv_obj_set_width(tGrpRes, W - 28);
    lv_label_set_long_mode(tGrpRes, LV_LABEL_LONG_MODE_WRAP);

    // Words (kind 0) and Callsigns (kind 1)
    for (int k = 0; k < 2; k++) {
        p = tPanel[2 + k];
        tSmallBtn(p, 10, 4, 130, 56, "Start", onTItemStart, (void*)(intptr_t)k, nullptr, 0x1f5a3a);
        tSmallBtn(p, 148, 4, 110, 56, "Stop", onTStopPlay);
        tSmallBtn(p, 266, 4, 130, 56, "Repeat", onTItemRepeat);
        tSmallBtn(p, 404, 4, 170, 56, "Show and skip", onTItemSkip);
        if (k == 0) {
            tSmallBtn(p, TALL ? 10 : 590, 4 + dy, TALL ? 290 : 240, 56, "List: common words", onTList, nullptr, &tListL);
            tSmallBtn(p, TALL ? 310 : 840, 4 + dy, TALL ? 280 : 174, 56, "Each once", onTOnce, nullptr, &tOnceL);
        }
        tItemTa[k] = tTextArea(p, 10, 68 + dy, TALL ? W - 20 : 400, 60, true);   // upright: the answer under the box
        lv_textarea_set_placeholder_text(tItemTa[k], k ? "Callsign, then Enter" : "Word, then Enter");
        tItemMsg[k] = label(p, TALL ? 14 : 430, TALL ? 140 + dy : 80, f28, TXT, "");
        tItemProg[k] = label(p, 14, TALL ? 186 + dy : 138, f16, DIM, "");
    }

    // QSO
    p = tPanel[4];
    tSmallBtn(p, 10, 4, 130, 56, "Play", onTQsoPlay, nullptr, nullptr, 0x1f5a3a);
    tSmallBtn(p, 148, 4, 110, 56, "Stop", onTStopPlay);
    tSmallBtn(p, 266, 4, 130, 56, "Show", onTQsoShow);
    tSmallBtn(p, 410, 4, TALL ? 180 : 220, 56, "Style: ragchew", onTQstyle, nullptr, &tQstyleL);
    tQsoTa = tTextArea(p, 10, 68, W - 20, 92, false);
    lv_textarea_set_placeholder_text(tQsoTa, "Your copy (or head copy, then Show)");
    tQsoRes = label(p, 14, 166, f20, TXT, "");
    lv_obj_set_width(tQsoRes, W - 28);
    lv_label_set_long_mode(tQsoRes, LV_LABEL_LONG_MODE_WRAP);

    // Send
    p = tPanel[5];
    tSmallBtn(p, 10, 4, 200, 56, "Key: straight", onTKeyKind, nullptr, &tKeyL);
    tSmallBtn(p, 220, 4, 120, 56, "Clear", onTSendClear);
    tSendWpm = label(p, 360, 22, f16, DIM, "");
    tSendOut = label(p, 14, 70, f28, TXT, "");
    lv_obj_set_width(tSendOut, W - 28);
    lv_obj_set_height(tSendOut, 110);
    lv_label_set_long_mode(tSendOut, LV_LABEL_LONG_MODE_WRAP);
    auto pad = [&](int x, int w, const char* t, int which) {
        lv_obj_t* l;
        lv_obj_t* b = button(p, x, 190, w, H - top - 200, t, onTPad, &l, 0x23313b);
        lv_obj_remove_event_cb(b, onTPad);
        lv_obj_add_event_cb(b, onTPad, LV_EVENT_ALL, (void*)(intptr_t)which);
        lv_obj_set_style_text_font(l, f36, 0);
        return b;
    };
    tPad = pad(10, W - 20, "KEY", 0);
    tDit = pad(10, (W - 30) / 2, "DIT", 1);
    tDah = pad(20 + (W - 30) / 2, (W - 30) / 2, "DAH", 2);

    // One page: digits, capitals and the CW punctuation; no shift (copy is upper case anyway).
    static const char* kTrainKeys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
                                       "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
                                       "A", "S", "D", "F", "G", "H", "J", "K", "L", "?", ".", "\n",
                                       "Z", "X", "C", "V", "B", "N", "M", ",", "=", "\n",
                                       LV_SYMBOL_KEYBOARD, " ", LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""};
    static const lv_buttonmatrix_ctrl_t kTrainCtrl[] = {
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)2,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1,
        (lv_buttonmatrix_ctrl_t)2, (lv_buttonmatrix_ctrl_t)5, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)1, (lv_buttonmatrix_ctrl_t)2};
    tKb = lv_keyboard_create(scrTrainer);
    lv_keyboard_set_map(tKb, LV_KEYBOARD_MODE_USER_1, kTrainKeys, kTrainCtrl);
    lv_keyboard_set_mode(tKb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(tKb, W, 250);
    lv_obj_align(tKb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_text_font(tKb, f20, 0);
    lv_obj_set_style_bg_color(tKb, C(PAN), 0);
    lv_obj_set_style_bg_color(tKb, C(PAN2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(tKb, C(TXT), LV_PART_ITEMS);
    lv_obj_add_event_cb(tKb, onTKb, LV_EVENT_ALL, nullptr);
    lv_obj_add_flag(tKb, LV_OBJ_FLAG_HIDDEN);
    lv_timer_create(tKeyerTick, 5, nullptr);
    (void)f28;
}
