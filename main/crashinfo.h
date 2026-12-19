#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// The last crash's report (ESP_ERROR_CHECK, abort or exception), once, after a crash restart; false if none.
bool crashinfo_take(char* out, size_t len);
// RigDeck's own restarts (update, settings, restart button) call this first: they are not reported as a fault.
void crashinfo_planned(void);
// RigDeck's own report of a fault it found (the stall detector), shown as "last crash" after the restart.
void crashinfo_note(const char* text);
// The console's last lines, kept in RAM that a restart does not clear (2 KB). The log tee adds each line;
// crashinfo_tail_save() takes what the previous run left (first thing at start-up, before new lines come in),
// crashinfo_tail_saved() then gives it once (empty after a power-on or when nothing was kept).
void crashinfo_tail_add(const char* s, size_t n);
void crashinfo_tail_save(bool keep);
const char* crashinfo_tail_saved(void);
// How many times in a row the board restarted within a minute of starting (by a fault or an unplanned restart).
int crashinfo_quick_restarts(void);
#ifdef __cplusplus
}
#endif
