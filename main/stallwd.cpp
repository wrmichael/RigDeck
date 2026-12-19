// Stall detector (1.1.77-beta).
// The mobile unit froze on 2026-12-19, three times or more: the touch screen kept its last picture and took no
// touches, the console log stopped (no minute line from the control loop, no APRS lines), nothing crashed, and the
// only way out was pulling the power, which also lost the crash record. Once right after the radio dropped off
// USB. Tasks waiting on each other do not trip the task watchdog (it watches busy loops), so this does:
//   - the control loop (app_main.cpp controlTask, App::tick) and the touch screen (an LVGL timer, ui.cpp) report
//     that they still run (stallwd_beat);
//   - a task of its own looks every second; when one has not reported for STALL_S seconds (after the start-up
//     grace), it writes for every task its state and where it waits (the resume address and the code addresses
//     on its stack, to look up in the ELF with addr2line) into the crash report, and restarts the board.
// After the restart the console log has "last crash: stall: ..." and the previous run's last lines (crashinfo.c),
// including what never reached the card.
#include "stallwd.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include "crashinfo.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/freertos_debug.h"

static const char* TAG = "stall";
static const int STALL_S = 30;              // App::tick and the screen refresh never take this long (DX hours set-up: 9 s)
static const int GRACE_S = 120;             // start-up: map, cty.dat, worked list
static std::atomic<int64_t> s_beat[2];      // esp_timer microseconds of the last report, 0 = never (NANO: no screen)

extern "C" void stallwd_beat(int which) {
    if (which >= 0 && which < 2) s_beat[which] = esp_timer_get_time();
}

extern "C" char _text_start[], _text_end[], _iram_text_start[], _iram_text_end[];
static bool isCode(uint32_t v) {
    return (v & 1) == 0 && ((v >= (uint32_t)(uintptr_t)_text_start && v < (uint32_t)(uintptr_t)_text_end) ||
                            (v >= (uint32_t)(uintptr_t)_iram_text_start && v < (uint32_t)(uintptr_t)_iram_text_end));
}

// One task: "name S pc ra / a b c ..." (S: R running/ready, B blocked, S suspended, D deleted). For a task that is
// not running, its saved context sits at the top of its stack: the resume address first, then the return address
// (RISC-V frame, RV_STK_MEPC 0, RV_STK_RA 4), and the calls it is in further up.
static void describe(const TaskSnapshot_t& t, std::string& o, bool details) {
    TaskHandle_t h = (TaskHandle_t)t.pxTCB;
    const char* name = pcTaskGetName(h);
    eTaskState st = eTaskGetState(h);
    char c = st == eRunning || st == eReady ? 'R' : st == eBlocked ? 'B' : st == eSuspended ? 'S' : 'D';
    char b[24];
    o += " | ";
    o += name ? name : "?";
    o += ' ';
    o += c;
    if (!details || st == eRunning) return;   // (a running task's stack top is not a saved frame)
    const uint32_t* sp = (const uint32_t*)t.pxTopOfStack;
    const uint32_t* end = (const uint32_t*)t.pxEndOfStack;
    if (!sp || (uintptr_t)sp & 3) return;
    if (end <= sp) end = sp + 256;
    snprintf(b, sizeof b, " %lx %lx /", (unsigned long)sp[0], (unsigned long)sp[1]);
    o += b;
    int found = 0;
    for (const uint32_t* p = sp + 2; p < end && p < sp + 400 && found < 6; p++)
        if (isCode(*p)) { snprintf(b, sizeof b, " %lx", (unsigned long)*p); o += b; found++; }
}

static void report(int which, int64_t ageUs) {
    std::string o = std::string("stall: ") + (which == STALL_CONTROL ? "the control loop" : "the touch screen") +
                    " did not run for " + std::to_string((int)(ageUs / 1000000)) + " s (other: " +
                    std::to_string(s_beat[1 - which] ? (int)((esp_timer_get_time() - s_beat[1 - which]) / 1000) : -1) +
                    " ms ago); tasks:";
    static TaskSnapshot_t snap[48];
    UBaseType_t tcbSize = 0;
    o.reserve(2048);
    vTaskSuspendAll();                       // a still picture of every task's state
    UBaseType_t n = uxTaskGetSnapshotAll(snap, 48, &tcbSize);
    std::string blocked, rest;
    blocked.reserve(1600);                   // (no growing while the scheduler is held)
    rest.reserve(400);
    for (UBaseType_t i = 0; i < n; i++) {
        const char* nm = pcTaskGetName((TaskHandle_t)snap[i].pxTCB);
        // Details for RigDeck's and the drivers' tasks; the system's own (idle, timers, ipc) by name only.
        bool sys = nm && (!strncmp(nm, "IDLE", 4) || !strncmp(nm, "ipc", 3) || !strcmp(nm, "Tmr Svc") ||
                          !strcmp(nm, "esp_timer") || !strcmp(nm, "stallwd"));
        describe(snap[i], sys ? rest : blocked, !sys);
    }
    xTaskResumeAll();
    o += blocked + rest;
    ESP_LOGE(TAG, "%.240s", o.c_str());
    crashinfo_note(o.c_str());
}

static void task(void*) {
    vTaskDelay(pdMS_TO_TICKS(GRACE_S * 1000));
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        int64_t now = esp_timer_get_time();
        for (int w = 0; w < 2; w++) {
            int64_t b = s_beat[w];
            if (!b || now - b < (int64_t)STALL_S * 1000000) continue;
            report(w, now - b);
            vTaskDelay(pdMS_TO_TICKS(200));  // the log line out to the console
            esp_restart();                   // (crashinfo.c adds "software restart not asked for ... stallwd")
        }
    }
}

extern "C" void stallwd_start(void) {
    // Above every RigDeck and driver task (USB host 10, audio 9, control 8), below the system's timer and IPC.
    xTaskCreate(task, "stallwd", 4096, nullptr, 15, nullptr);
}
