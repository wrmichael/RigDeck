// On-device touch interface. ui_bind() first, then ui_create() with the LVGL lock held.
#pragma once
#ifdef __cplusplus
class App;
void ui_bind(App* app);
#include <cstddef>
#include <cstdint>
// Detailed APRS map (mapfile.cpp): the screen takes over the malloc'd buffer; nullptr = built-in outlines again.
// Any thread; the swap happens on the LVGL thread.
void ui_set_map(uint8_t* data, size_t len);
#include <string>
// Set by mapfile.cpp: the board downloads the detailed map itself (true = started), and its progress or result
// for the screen ("" = nothing to show).
extern bool (*ui_map_fetch_fn)();
// Email from the touch screen (mailer.cpp; null in the simulator): start one (f as mailer_start), and how it goes.
extern void (*ui_mail_fn)(const std::string& f);
// Share from the touch screen (web.cpp; null in the simulator): start the secure page (in a task of its own), and
// whether it runs (1), failed (-1, err says why) or is still starting (0).
extern void (*ui_https_start_fn)();
extern int (*ui_https_state_fn)(std::string* err);
extern std::string (*ui_mail_status_fn)(bool* busy);
// POTA parks near here (parks_srv.cpp; the simulator sets its own): the list, download it, use one.
#include "parks.h"
extern ParksView (*ui_parks_view_fn)();
extern void (*ui_parks_get_fn)();
extern void (*ui_parks_use_fn)(const std::string& ref);
extern std::string (*ui_map_status_fn)();
void ui_open(const char* what);                 // open a screen by name ("radio", "settings", "orient" ...; simulator)
extern "C" {
#endif
void ui_create(void);
int ui_rotation(void);                       // 0 or 180 (Settings, Device, Orientation; read at start-up)
extern void (*ui_brightness_fn)(int percent);   // set by the display code: backlight, %
#ifdef __cplusplus
}
#endif
