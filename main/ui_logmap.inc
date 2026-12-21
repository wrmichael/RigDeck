// Contacts map: where the stations in the log are, from their grid squares (FT8 / FT4 and anything else logged with
// a grid). Opened with the Map button on the logbook screen. The newest Settings, Logging, "Contacts on the map"
// contacts are read from the log; each one with a grid is a dot at the centre of its square, coloured by band. The
// outlines are the same map file the APRS screen uses (microSD card, RigDeck/map.rdm, world-wide countries and
// states). Included by ui.cpp inside its namespace, after the APRS screen (aMapExt, c565).
lv_obj_t *scrLogMap, *mCanvas, *mInfo, *mZoomLbl, *mLegend[14], *mCallLbl[40];
uint16_t* mBuf = nullptr;
int M_Y = 64, M_W = 1024, M_H = 600 - 64 - 48, M_BOT = 48;   // set in buildLogMapScreen from the screen size
const int kMapZoomKm[] = {500, 1000, 2000, 4000, 8000, 0};   // half the map's height; 0 = the whole world
int mZoom = 3;
double mClat = 0, mClon = 0;                       // centre of the view
bool mCentred = false;
std::string mSel;
struct MapDot { int i, x, y; };
std::vector<MapDot> mDots;
std::vector<App::MapContact> mList;
int mScanned = 0;

struct BandColor { const char* band; uint32_t rgb; };
const BandColor kBandColors[] = {{"160m", 0x9b59b6}, {"80m", 0x5dade2}, {"60m", 0x48c9b0}, {"40m", 0x3fcf8e}, {"30m", 0xd35cff},
                                 {"20m", 0xf4d03f}, {"17m", 0xf5a742}, {"15m", 0xeb6e4b}, {"12m", 0xe84a8a}, {"10m", 0xc39bd3},
                                 {"6m", 0xf8f8f8}, {"2m", 0x85c1e9}, {"70cm", 0x76d7c4}};
uint32_t bandRgb(const std::string& b) {
    for (const auto& c : kBandColors) if (strcasecmp(b.c_str(), c.band) == 0) return c.rgb;
    return 0xaab7b8;
}

void mSetPx(int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < M_W && y < M_H) mBuf[y * M_W + x] = c; }
void mLine(int x0, int y0, int x1, int y1, uint16_t c) {
    if ((x0 < 0 && x1 < 0) || (x0 >= M_W && x1 >= M_W) || (y0 < 0 && y1 < 0) || (y0 >= M_H && y1 >= M_H)) return;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (int guard = 0; guard < 4000; guard++) {
        mSetPx(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

bool mHome(double& la, double& lo) { return g_app && aprs::gridCentre(g_app->cfg.grid, la, lo); }

void mDraw() {
    if (!mBuf || !g_app) return;
    bool world = kMapZoomKm[mZoom] == 0;
    double clat = world ? 0 : mClat, clon = mClon;
    double ky, kx;                                                   // pixels per degree
    if (world) ky = kx = M_W / 360.0;
    else {
        ky = (M_H / 2.0) / (kMapZoomKm[mZoom] / 110.57);
        kx = ky * std::max(0.15, cos(clat * M_PI / 180));
    }
    int cx = M_W / 2, cy = M_H / 2;
    auto toXY = [&](double la, double lo, int& x, int& y) {
        double d = lo - clon;
        while (d > 180) d -= 360;
        while (d < -180) d += 360;
        x = cx + (int)lround(d * kx);
        y = cy - (int)lround((la - clat) * ky);
    };
    uint16_t bg = c565(0x0a1218), cCountry = c565(0x6b7f8c), cState = c565(0x34444f), cLake = c565(0x2f5c7a), cGrid = c565(0x15212a);
    for (int i = 0; i < M_W * M_H; i++) mBuf[i] = bg;
    // latitude / longitude lines every 10 degrees (30 in the world view)
    int step = world || kMapZoomKm[mZoom] >= 4000 ? 30 : 10;
    for (int la = -90; la <= 90; la += step) { int x, y; toXY(la, clon, x, y); if (y >= 0 && y < M_H) mLine(0, y, M_W - 1, y, cGrid); }
    for (int lo = -180; lo < 180; lo += step) {
        int x, y; toXY(0, lo, x, y);
        if (x >= 0 && x < M_W) mLine(x, 0, x, M_H - 1, cGrid);
    }
    if (aMapExt) {
        double dLat = (M_H / 2.0) / ky, dLon = (M_W / 2.0) / kx;
        int la0 = (int)((clat - dLat) * 1000) - 10, la1 = (int)((clat + dLat) * 1000) + 10;
        int lo0 = (int)((clon - dLon) * 1000) - 10, lo1 = (int)((clon + dLon) * 1000) + 10;
        if (lo0 < -180000 || lo1 > 180000) { lo0 = -180000; lo1 = 180000; }   // the view crosses 180 degrees
        static const int order[] = {mapdata::MC_STATE, mapdata::MC_LAKE, mapdata::MC_COUNTRY};
        for (int cls : order) {
            if (cls == mapdata::MC_STATE && (world || kMapZoomKm[mZoom] > 4000)) continue;
            if (cls == mapdata::MC_LAKE && (world || kMapZoomKm[mZoom] > 1000)) continue;
            uint16_t c = cls == mapdata::MC_STATE ? cState : cls == mapdata::MC_LAKE ? cLake : cCountry;
            mapdata::forEach(aMapExt, aMapExtLen, la0, lo0, la1, lo1, [&](int, const int32_t* la, const int32_t* lo, int n) {
                int px, py;
                toXY(la[0] / 1000.0, lo[0] / 1000.0, px, py);
                for (int i = 1; i < n; i++) {
                    int x, y;
                    toXY(la[i] / 1000.0, lo[i] / 1000.0, x, y);
                    if (abs(x - px) < M_W / 2) mLine(px, py, x, y, c);       // not across the edge of the world
                    px = x; py = y;
                }
            }, 1u << cls);
        }
    }
    // contacts: oldest first, so the newest are drawn on top
    mDots.clear();
    std::vector<std::string> shownCalls;
    for (int i = (int)mList.size() - 1; i >= 0; i--) {
        const auto& q = mList[i];
        int x, y;
        toXY(q.lat, q.lon, x, y);
        if (x < 3 || y < 3 || x >= M_W - 3 || y >= M_H - 3) continue;
        uint16_t c = q.call == mSel ? c565(AMB) : c565(bandRgb(q.band));
        for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) if (dx * dx + dy * dy <= 10) mSetPx(x + dx, y + dy, c);
        mDots.push_back({i, x, y});
    }
    // call labels when there are few enough to read, else only the selected one
    int nl = 0;
    std::vector<std::string> labelled;
    bool few = mDots.size() <= (size_t)(world ? 15 : 40);
    for (auto it = mDots.rbegin(); it != mDots.rend() && nl < 40; ++it) {
        const auto& q = mList[it->i];
        if (!few && q.call != mSel) continue;
        if (std::find(labelled.begin(), labelled.end(), q.call) != labelled.end()) continue;
        labelled.push_back(q.call);
        lv_obj_t* l = mCallLbl[nl++];
        lv_label_set_text(l, q.call.c_str());
        lv_obj_set_style_text_color(l, C(q.call == mSel ? AMB : TXT), 0);
        lv_obj_set_pos(l, it->x + 6, M_Y + it->y - 9);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = nl; i < 40; i++) lv_obj_add_flag(mCallLbl[i], LV_OBJ_FLAG_HIDDEN);
    double hla, hlo;
    if (mHome(hla, hlo)) {                                           // own station: a gold cross
        int x, y;
        toXY(hla, hlo, x, y);
        uint16_t g = c565(AMB);
        mLine(x - 8, y, x + 8, y, g); mLine(x, y - 8, x, y + 8, g);
        mLine(x - 8, y + 1, x + 8, y + 1, g); mLine(x + 1, y - 8, x + 1, y + 8, g);
    }
    lv_obj_invalidate(mCanvas);
    char b[48];
    if (world) snprintf(b, sizeof b, "World");
    else snprintf(b, sizeof b, "%d km", kMapZoomKm[mZoom] * 2);
    setText(mZoomLbl, b);
}

void mShowInfo() {
    std::string t;
    for (const auto& q : mList)
        if (q.call == mSel) {
            int n = 0;
            for (const auto& o : mList) n += o.call == q.call;
            t = q.call + "   " + q.grid + "   " + q.band + " " + q.mode + "   " + q.when;
            double hla, hlo;
            if (mHome(hla, hlo)) {
                char b[48];
                snprintf(b, sizeof b, "   %.0f km, %d\xc2\xb0", aprs::distanceKm(hla, hlo, q.lat, q.lon), aprs::bearingDeg(hla, hlo, q.lat, q.lon));
                t += b;
            }
            if (n > 1) t += "   (" + std::to_string(n) + " contacts)";
            break;
        }
    if (t.empty()) {
        if (!aMapExt) t = "No map yet: Get map on the APRS screen, or on the web page (Settings, APRS). The dots are shown anyway.  ";
        t += std::to_string(mList.size()) + " contacts with a grid in the newest " + std::to_string(mScanned) +
             " of the log (Settings, Logging).  Tap a dot for details, empty map to centre there.";
    }
    setText(mInfo, t);
}

void mLoad() {
    mList.clear();
    g_app->logMapContacts((size_t)std::max(10, g_app->cfg.logMapN), mList, mScanned);
    // legend: the bands present
    std::vector<std::string> bands;
    for (const auto& q : mList) if (std::find(bands.begin(), bands.end(), q.band) == bands.end()) bands.push_back(q.band);
    std::sort(bands.begin(), bands.end(), [](const std::string& a, const std::string& b) {
        auto rank = [](const std::string& s) { int i = 0; for (const auto& c : kBandColors) { if (strcasecmp(s.c_str(), c.band) == 0) return i; i++; } return 99; };
        return rank(a) < rank(b);
    });
    for (int i = 0; i < 14; i++) {                                   // down the right edge of the map, band colours
        lv_obj_t* l = mLegend[i];
        if (i >= (int)bands.size()) { lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_label_set_text(l, bands[i].empty() ? "?" : bands[i].c_str());
        lv_obj_set_style_text_color(l, C(bandRgb(bands[i])), 0);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
    }
}

void onOpenLogMap(lv_event_t*) {
    if (!mCentred) {
        double la, lo;
        if (mHome(la, lo)) { mClat = la; mClon = lo; } else { mClat = 39.8; mClon = -98.6; }
        mCentred = true;
    }
    lv_screen_load(scrLogMap);
    mLoad();
    mDraw();
    mShowInfo();
}
void onCloseLogMap(lv_event_t*) {
    for (int i = 0; i < 40; i++) lv_obj_add_flag(mCallLbl[i], LV_OBJ_FLAG_HIDDEN);
    lv_screen_load(scrLog);
}
void onLogMapZoom(lv_event_t* e) {
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    mZoom = std::max(0, std::min((int)(sizeof kMapZoomKm / sizeof kMapZoomKm[0]) - 1, mZoom + d));
    mDraw();
}
void onLogMapHome(lv_event_t*) {
    double la, lo;
    if (mHome(la, lo)) { mClat = la; mClon = lo; }
    mSel.clear();
    mDraw();
    mShowInfo();
}
void onLogMapTap(lv_event_t*) {
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int x = p.x, y = p.y - M_Y, best = 24 * 24, pick = -1;
    for (const auto& d : mDots) { int dd = (d.x - x) * (d.x - x) + (d.y - y) * (d.y - y); if (dd < best) { best = dd; pick = d.i; } }
    if (pick >= 0) mSel = mList[pick].call;
    else {                                                           // empty map: centre there
        bool world = kMapZoomKm[mZoom] == 0;
        double ky = world ? M_W / 360.0 : (M_H / 2.0) / (kMapZoomKm[mZoom] / 110.57);
        double kx = world ? ky : ky * std::max(0.15, cos(mClat * M_PI / 180));
        if (!world) mClat = std::max(-80.0, std::min(80.0, mClat - (y - M_H / 2) / ky));
        mClon += (x - M_W / 2) / kx;
        while (mClon > 180) mClon -= 360;
        while (mClon < -180) mClon += 360;
        mSel.clear();
    }
    mDraw();
    mShowInfo();
}

void buildLogMapScreen() {
    const lv_font_t *f16 = &lv_font_montserrat_16, *f20 = &lv_font_montserrat_20;
    scrLogMap = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scrLogMap, C(BG), 0);
    lv_obj_set_style_bg_opa(scrLogMap, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scrLogMap, LV_OBJ_FLAG_SCROLLABLE);
    // Upright (TALL): the zoom keys a little to the left, Home as an icon; a taller info line under the map.
    M_BOT = TALL ? 100 : 48;
    M_W = W;
    M_H = H - M_Y - M_BOT;
    const int zx = TALL ? -10 : 0;
    lv_obj_t* head = box(scrLogMap, 0, 0, W, 64, PAN);
    button(head, 10, 8, 104, 48, LV_SYMBOL_LEFT " Back", onCloseLogMap);
    label(head, 128, 18, f20, TXT, "Contacts map");
    lv_obj_t* b = button(head, zx + 300, 8, 56, 48, LV_SYMBOL_MINUS, onLogMapZoom);
    lv_obj_remove_event_cb(b, onLogMapZoom);
    lv_obj_add_event_cb(b, onLogMapZoom, LV_EVENT_CLICKED, (void*)(intptr_t)1);
    mZoomLbl = label(head, zx + 362, 20, f20, AMB, "");
    lv_obj_set_width(mZoomLbl, 96);
    lv_obj_set_style_text_align(mZoomLbl, LV_TEXT_ALIGN_CENTER, 0);
    b = button(head, zx + 464, 8, 56, 48, LV_SYMBOL_PLUS, onLogMapZoom);
    lv_obj_remove_event_cb(b, onLogMapZoom);
    lv_obj_add_event_cb(b, onLogMapZoom, LV_EVENT_CLICKED, (void*)(intptr_t)-1);
    button(head, zx + 530, 8, TALL ? 70 : 100, 48, TALL ? LV_SYMBOL_HOME : LV_SYMBOL_HOME " Home", onLogMapHome);
    mBuf = (uint16_t*)malloc((size_t)M_W * M_H * sizeof(uint16_t));
    mCanvas = lv_canvas_create(scrLogMap);
    if (mBuf) {
        for (int i = 0; i < M_W * M_H; i++) mBuf[i] = 0;
        lv_canvas_set_buffer(mCanvas, mBuf, M_W, M_H, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_set_pos(mCanvas, 0, M_Y);
    lv_obj_add_flag(mCanvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mCanvas, onLogMapTap, LV_EVENT_CLICKED, nullptr);
    for (int i = 0; i < 40; i++) {
        mCallLbl[i] = label(scrLogMap, 0, 0, f16, TXT, "");
        lv_obj_add_flag(mCallLbl[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(mCallLbl[i], LV_OBJ_FLAG_CLICKABLE);
    }
    for (int i = 0; i < 14; i++) {
        mLegend[i] = label(scrLogMap, W - 66, M_Y + 8 + i * 24, f20, TXT, "");
        lv_obj_set_width(mLegend[i], 56);
        lv_obj_set_style_text_align(mLegend[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_bg_color(mLegend[i], C(BG), 0);
        lv_obj_set_style_bg_opa(mLegend[i], LV_OPA_80, 0);
        lv_obj_set_style_pad_hor(mLegend[i], 4, 0);
        lv_obj_remove_flag(mLegend[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(mLegend[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t* bot = box(scrLogMap, 0, H - M_BOT, W, M_BOT, PAN);
    mInfo = label(bot, 12, 6, f16, TXT, "");
    lv_obj_set_width(mInfo, W - 24);
    lv_label_set_long_mode(mInfo, LV_LABEL_LONG_MODE_WRAP);
}
