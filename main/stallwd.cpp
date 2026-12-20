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
#include "esp_memory_utils.h"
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
#include "sdkconfig.h"
#if CONFIG_IC7100_DISPLAY
#include "lvgl.h"
#endif

static const char* TAG = "stall";
static const int STALL_S = 30;              // App::tick and the screen refresh never take this long (DX hours set-up: 9 s)
static const int GRACE_S = 120;             // start-up: map, cty.dat, worked list
static std::atomic<int64_t> s_beat[2];      // esp_timer microseconds of the last report, 0 = never (NANO: no screen)

extern "C" void stallwd_beat(int which) {
    if (which >= 0 && which < 2) s_beat[which] = esp_timer_get_time();
}

#if CONFIG_IC7100_DISPLAY
// What each LVGL draw thread is drawing (1.1.78-beta). The 2026-12-19 18:45 stall: a draw thread ("swdraw") kept
// running inside lv_draw_label_iterate_characters, with the text-selection path on its stack, after the macro set
// button was tapped on the SSB/CW screen. LVGL's own loops there step at least one character, so the text it was
// given is the question: every label draw notes its text (first bytes), length, selection and place here, and the
// stall report shows the ones still running (linker --wrap, main/CMakeLists.txt).
struct DrawNote {
    std::atomic<int64_t> startUs{0};
    TaskHandle_t owner = nullptr;
    const char* text = nullptr;
    uint32_t len = 0, selS = 0, selE = 0;
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    char head[41] = {};
};
static DrawNote s_draw[3];
extern "C" void __real_lv_draw_label_iterate_characters(lv_draw_task_t* t, const lv_draw_label_dsc_t* dsc,
                                                        const lv_area_t* coords, lv_draw_glyph_cb_t cb);
extern "C" void __wrap_lv_draw_label_iterate_characters(lv_draw_task_t* t, const lv_draw_label_dsc_t* dsc,
                                                        const lv_area_t* coords, lv_draw_glyph_cb_t cb) {
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    DrawNote* n = nullptr;
    for (auto& d : s_draw) if (d.owner == me) { n = &d; break; }
    if (!n) for (auto& d : s_draw) if (!d.owner) { d.owner = me; n = &d; break; }   // (draw threads never end)
    if (n && dsc && coords) {
        n->text = dsc->text;
        n->len = dsc->text_length;
        n->selS = dsc->sel_start; n->selE = dsc->sel_end;
        n->x1 = coords->x1; n->y1 = coords->y1; n->x2 = coords->x2; n->y2 = coords->y2;
        size_t k = 0;
        if (dsc->text)
            for (; k < 40 && dsc->text[k]; k++) { unsigned char c = (unsigned char)dsc->text[k]; n->head[k] = c >= 0x20 && c < 0x7f ? (char)c : '?'; }
        n->head[k] = 0;
        n->startUs = esp_timer_get_time();
    }
    __real_lv_draw_label_iterate_characters(t, dsc, coords, cb);
    if (n) n->startUs = 0;
}
static void drawNotes(std::string& o) {
    int64_t now = esp_timer_get_time();
    char b[160];
    for (auto& d : s_draw) {
        int64_t s = d.startUs;
        if (!s || !d.owner) continue;
        snprintf(b, sizeof b, " | %s drawing text for %d ms: len %lu sel %lu-%lu at %d,%d-%d,%d ptr %p \"%s\"",
                 pcTaskGetName(d.owner), (int)((now - s) / 1000), (unsigned long)d.len, (unsigned long)d.selS,
                 (unsigned long)d.selE, d.x1, d.y1, d.x2, d.y2, d.text, d.head);
        o += b;
    }
}
#else
static void drawNotes(std::string&) {}
#endif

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
                    " ms ago)";
    drawNotes(o);                            // what the screen's draw threads were drawing (display boards)
    o += "; tasks:";
    static TaskSnapshot_t snap[48];
    UBaseType_t tcbSize = 0;
    o.reserve(2048);
    vTaskSuspendAll();                       // a still picture of every task's state
    UBaseType_t n = uxTaskGetSnapshotAll(snap, 48, &tcbSize);
    std::string running, blocked, rest;      // running ones first: a busy loop is the likely one
    running.reserve(600);
    blocked.reserve(1600);                   // (no growing while the scheduler is held)
    rest.reserve(400);
    for (UBaseType_t i = 0; i < n; i++) {
        const char* nm = pcTaskGetName((TaskHandle_t)snap[i].pxTCB);
        // Details for RigDeck's and the drivers' tasks; the system's own (idle, timers, ipc) by name only.
        bool sys = nm && (!strncmp(nm, "IDLE", 4) || !strncmp(nm, "ipc", 3) || !strcmp(nm, "Tmr Svc") ||
                          !strcmp(nm, "esp_timer") || !strcmp(nm, "stallwd"));
        eTaskState st = eTaskGetState((TaskHandle_t)snap[i].pxTCB);
        describe(snap[i], sys ? rest : (st == eRunning || st == eReady) ? running : blocked, !sys);
    }
    xTaskResumeAll();
    o += running + blocked + rest;
    ESP_LOGE(TAG, "%.240s", o.c_str());
    crashinfo_note(o.c_str());
}

// Each task's stack: the least it has had free since it started (the high-water mark), and whether the stack is
// in internal RAM or PSRAM (1.1.82-beta: to size the stacks in internal RAM, which is short on the 7B boards).
void stallwd_log_stacks(void) {
    static TaskSnapshot_t snap[48];
    static struct { char name[16]; unsigned freeB; bool ps; } t[48];
    UBaseType_t tcbSize = 0;
    vTaskSuspendAll();                       // no task deleted while its stack is looked at
    UBaseType_t n = uxTaskGetSnapshotAll(snap, 48, &tcbSize);
    for (UBaseType_t i = 0; i < n; i++) {
        TaskHandle_t h = (TaskHandle_t)snap[i].pxTCB;
        const char* nm = pcTaskGetName(h);
        snprintf(t[i].name, sizeof t[i].name, "%s", nm ? nm : "?");
        t[i].freeB = (unsigned)uxTaskGetStackHighWaterMark(h);
        t[i].ps = esp_ptr_external_ram(snap[i].pxTopOfStack);
    }
    xTaskResumeAll();
    char line[200];                          // the console log keeps lines up to about 250 characters
    int len = 0;
    for (UBaseType_t i = 0; i < n; i++) {
        if (len == 0) len = snprintf(line, sizeof line, "stacks (least free so far, B; ps = in PSRAM):");
        len += snprintf(line + len, sizeof line - len, " %s %u%s", t[i].name, t[i].freeB, t[i].ps ? " ps" : "");
        if (len > 160 || i + 1 == n) { ESP_LOGI(TAG, "%s", line); len = 0; }
    }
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
