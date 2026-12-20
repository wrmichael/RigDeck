#pragma once
#ifdef __cplusplus
extern "C" {
#endif
// Stall detector (1.1.77-beta). The control loop and the touch screen each report that they still run; when one
// of them has not for STALL_S seconds, the board writes which tasks wait where (crash report, kept across the
// restart) and restarts. See stallwd.cpp.
enum { STALL_CONTROL = 0, STALL_UI = 1 };
void stallwd_beat(int which);
void stallwd_start(void);
void stallwd_log_stacks(void);    // each task's least free stack so far, to the console log
#ifdef __cplusplus
}
#endif
