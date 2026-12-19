// Crash report kept across the restart: what ESP_ERROR_CHECK, abort() or a CPU exception said is written into
// RAM that a software restart does not clear, and app_main logs it on the next start (so it reaches the console
// log on the microSD card, not only the USB console). Hooked in with the linker's --wrap (main/CMakeLists.txt).
#include <stdint.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_private/panic_internal.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "riscv/rvruntime-frames.h"
#include "crashinfo.h"

#define CRASH_MAGIC 0x52444b43u
typedef struct {
    uint32_t magic;
    char text[2560];                                 // 640 before 1.1.77, 1536 in 1.1.77 (the stall report)
} crash_t;
static __NOINIT_ATTR crash_t s_crash;

// The console's last lines and the count of quick restarts, kept across a restart.
#define TAIL_MAGIC 0x5244544cu
#define TAIL 2048
typedef struct {
    uint32_t magic;
    uint32_t head;                                   // bytes ever written (position mod TAIL)
    int32_t quick;                                   // restarts in a row within a minute of starting
    uint32_t planned;                                // RigDeck asked for this restart
    char buf[TAIL];
} tail_t;
static __NOINIT_ATTR tail_t s_tail;
static char s_saved[TAIL + 1];
static int s_quickAtStart;

static IRAM_ATTR void noteRestart(void) {           // a fault or an unplanned restart: count it if it came early
    if (s_tail.magic != TAIL_MAGIC) return;
    s_tail.quick = esp_timer_get_time() < 60000000LL ? s_tail.quick + 1 : 1;
}

static IRAM_ATTR void put(const char* a) {
    if (!a) return;
    size_t n = strnlen(s_crash.text, sizeof s_crash.text - 1);
    while (*a && n < sizeof s_crash.text - 1) s_crash.text[n++] = *a++;
    s_crash.text[n] = 0;
}
static IRAM_ATTR void putHex(uint32_t v) {
    char b[11] = "0x";
    for (int i = 0; i < 8; i++) { int d = (v >> (28 - 4 * i)) & 15; b[2 + i] = (char)(d < 10 ? '0' + d : 'a' + d - 10); }
    b[10] = 0;
    put(b);
}
static IRAM_ATTR void putDec(int v) {
    char b[12];
    int i = 11;
    b[i] = 0;
    unsigned u = v < 0 ? (unsigned)-v : (unsigned)v;
    do { b[--i] = (char)('0' + u % 10); u /= 10; } while (u && i > 1);
    if (v < 0) b[--i] = '-';
    put(b + i);
}
static IRAM_ATTR void start(void) {
    if (s_crash.magic != CRASH_MAGIC) { s_crash.magic = CRASH_MAGIC; s_crash.text[0] = 0; }
    else put(" | ");
}

void __real__esp_error_check_failed(esp_err_t rc, const char* file, int line, const char* function, const char* expression) __attribute__((__noreturn__));
void __wrap__esp_error_check_failed(esp_err_t rc, const char* file, int line, const char* function, const char* expression) {
    start();
    put("ESP_ERROR_CHECK failed: ");
    put(esp_err_to_name(rc));
    put(" in ");
    put(function);
    put("() at ");
    const char* f = file ? strrchr(file, '/') : NULL;
    put(f ? f + 1 : file);
    put(":");
    putDec(line);
    put(": ");
    put(expression);
    __real__esp_error_check_failed(rc, file, line, function, expression);
}

void __real_esp_panic_handler(panic_info_t* info);
IRAM_ATTR void __wrap_esp_panic_handler(panic_info_t* info) {
    noteRestart();
    start();
    if (g_panic_abort_details) put(g_panic_abort_details);
    else {
        put(info->reason ? info->reason : "panic");
        if (info->description) { put(" ("); put(info->description); put(")"); }
        put(" at PC ");
        putHex((uint32_t)(uintptr_t)info->addr);
        put(" on core ");
        putDec(info->core);
    }
    // Where it happened, for a crash that is not ours to read off the reason (2026-12-11: a heap check failed
    // and a load access fault, both with no caller): the task, the return address and the words on its stack
    // that look like code addresses. Look them up in the build's ELF:
    //   riscv32-esp-elf-addr2line -pfiaC -e build\rigdeck.elf <addresses>
    TaskHandle_t th = xTaskGetCurrentTaskHandleForCore(info->core);
    const char* tn = th ? pcTaskGetName(th) : NULL;
    put(" | task ");
    put(tn ? tn : "?");
    const RvExcFrame* fr = (const RvExcFrame*)info->frame;
    if (fr) {
        put(" | PC ");
        putHex(fr->mepc);
        put(" RA ");
        putHex(fr->ra);
        put(" | stack:");
        const uint32_t* sp = (const uint32_t*)(uintptr_t)fr->sp;
        int found = 0;
        uintptr_t lo = (uintptr_t)sp, end = 0;                     // internal RAM or PSRAM stacks
        if (lo >= 0x4FF00000u && lo < 0x4FFC0000u) end = 0x4FFC0000u;
        else if (lo >= 0x48000000u && lo < 0x4C000000u) end = 0x4C000000u;
        // Only words inside the code (flash text and IRAM text, from the linker), so constants and data addresses
        // do not fill the list: after an assert (2026-12-14: heap poisoning in free()) the caller sits deeper,
        // below assert and abort.
        extern char _text_start[], _text_end[], _iram_text_start[], _iram_text_end[];
        const uint32_t t0 = (uint32_t)(uintptr_t)_text_start, t1 = (uint32_t)(uintptr_t)_text_end;
        const uint32_t i0 = (uint32_t)(uintptr_t)_iram_text_start, i1 = (uint32_t)(uintptr_t)_iram_text_end;
        if (end && (lo & 3) == 0) {
            for (int i = 0; i < 512 && found < 20; i++) {         // 2 kB of stack above SP
                if ((uintptr_t)(sp + i) >= end) break;
                uint32_t v = sp[i];
                bool code = (v >= t0 && v < t1) || (v >= i0 && v < i1);
                if (code && (v & 1) == 0) { put(" "); putHex(v); found++; }
            }
        }
    }
    __real_esp_panic_handler(info);
}

// A software restart that RigDeck did not ask for (a library calling esp_restart(), e.g. after an error with
// the Wi-Fi chip or the USB host): which task asked, and from where (the address can be looked up in the ELF).
void __real_esp_restart(void) __attribute__((__noreturn__));
void __wrap_esp_restart(void) {
    if (s_tail.magic == TAIL_MAGIC && s_tail.planned) s_tail.quick = 0;
    else {
        noteRestart();
        start();
        put("software restart not asked for by RigDeck: task ");
        const char* t = pcTaskGetName(NULL);
        put(t ? t : "?");
        put(", called from ");
        putHex((uint32_t)(uintptr_t)__builtin_return_address(0));
        put(", ");
        putDec((int)(esp_timer_get_time() / 1000000));
        put(" s after start");
    }
    __real_esp_restart();
}

// A report written by RigDeck itself before it restarts (the stall detector, stallwd.cpp).
void crashinfo_note(const char* text) { start(); put(text); }

void crashinfo_planned(void) { if (s_tail.magic == TAIL_MAGIC) s_tail.planned = 1; }

void crashinfo_tail_add(const char* a, size_t n) {
    if (s_tail.magic != TAIL_MAGIC) return;
    for (size_t i = 0; i < n; i++) s_tail.buf[(s_tail.head + i) % TAIL] = a[i];
    s_tail.head += n;
}

void crashinfo_tail_save(bool keep) {
    s_saved[0] = 0;
    s_quickAtStart = 0;
    if (s_tail.magic == TAIL_MAGIC && keep) {
        uint32_t n = s_tail.head < TAIL ? s_tail.head : TAIL, from = s_tail.head - n;
        for (uint32_t i = 0; i < n; i++) s_saved[i] = s_tail.buf[(from + i) % TAIL];
        s_saved[n] = 0;
        char* nl = n == TAIL ? strchr(s_saved, '\n') : NULL;        // start at a whole line
        if (nl) memmove(s_saved, nl + 1, strlen(nl + 1) + 1);
        s_quickAtStart = s_tail.quick;
    }
    if (!keep || s_tail.magic != TAIL_MAGIC) { s_tail.magic = TAIL_MAGIC; s_tail.quick = 0; }
    s_tail.head = 0;
    s_tail.planned = 0;
}
const char* crashinfo_tail_saved(void) { return s_saved; }
int crashinfo_quick_restarts(void) { return s_quickAtStart; }

bool crashinfo_take(char* out, size_t len) {
    if (s_crash.magic != CRASH_MAGIC) return false;
    s_crash.magic = 0;
    s_crash.text[sizeof s_crash.text - 1] = 0;
    strlcpy(out, s_crash.text, len);
    return out[0] != 0;
}
