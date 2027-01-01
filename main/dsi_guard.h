// The touch screen's video feed: memory priority, underrun count, restart from the top (dsi_guard.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void dsi_guard_start(void);
void dsi_guard_qos(bool on);
bool dsi_guard_qos_on(void);
bool dsi_guard_resync(void);
bool dsi_guard_resync_by_hand(const char* from);   // logged: the operator saw the picture shifted
uint32_t dsi_guard_underruns(void);
uint32_t dsi_guard_resyncs(void);
uint32_t dsi_guard_resync_underruns(void);
#ifdef RD_DSI_FLOOD
void dsi_guard_starve(int ms);
void dsi_guard_auto(bool on);
#endif
#ifdef __cplusplus
}
#endif
