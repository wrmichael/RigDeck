// Who takes internal RAM at its low points (used by the low-point tracer in app_main.cpp).
// ESP-IDF calls esp_heap_trace_alloc_hook() after every allocation (CONFIG_HEAP_USE_HOOKS). Each
// internal-RAM allocation of 256 bytes or more goes into a small ring: time, size, task. When the
// tracer sees a new low point it sums up the last 100 ms of the ring per task.
#include "sdkconfig.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_HEAP_USE_HOOKS
#define RING 64
typedef struct { int64_t us; uint32_t size; TaskHandle_t task; } Rec;
static DRAM_ATTR Rec s_ring[RING];
static DRAM_ATTR volatile uint32_t s_next;

// Who holds internal DMA-capable RAM: every such allocation of 512 bytes or more made after the first
// 90 s (the start-up ones stay for good and would fill the table) is kept here until it is freed, with
// the first 8 letters of the allocating task's name (a handle could belong to a task that is gone).
// 64 entries (1 kB); what does not fit is counted. A realloc that moves a block inside its heap is not
// seen as a free, so an entry can stay behind: the figures are a guide, not exact.
#define HELD 64
#define HELD_MIN 512
typedef struct { void* p; uint32_t size; char name[8]; } Held;
static DRAM_ATTR Held s_held[HELD];
static DRAM_ATTR volatile uint32_t s_heldOver;
static DRAM_ATTR volatile uint32_t s_heldCount;
static portMUX_TYPE s_heldMux = portMUX_INITIALIZER_UNLOCKED;

void IRAM_ATTR esp_heap_trace_alloc_hook(void* ptr, size_t size, uint32_t caps) {
    (void)caps;
    if (!ptr || size < 256 || !esp_ptr_internal(ptr)) return;
    int64_t now = esp_timer_get_time();
    uint32_t i = __atomic_fetch_add(&s_next, 1, __ATOMIC_RELAXED) % RING;
    s_ring[i].us = now;
    s_ring[i].size = (uint32_t)size;
    s_ring[i].task = xTaskGetCurrentTaskHandle();
    if (size < HELD_MIN || now < 90000000LL || !esp_ptr_dma_capable(ptr)) return;
    const char* nm = pcTaskGetName(NULL);
    portENTER_CRITICAL_SAFE(&s_heldMux);
    int slot = -1;
    for (int k = 0; k < HELD; k++) {
        if (s_held[k].p == ptr) { slot = k; break; }    // realloc in place: the same block again
        if (slot < 0 && !s_held[k].p) slot = k;
    }
    if (slot < 0) s_heldOver++;
    else {
        if (s_held[slot].p != ptr) s_heldCount++;
        s_held[slot].p = ptr;
        s_held[slot].size = (uint32_t)size;
        for (int c = 0; c < 8; c++) { char ch = nm ? nm[c] : 0; s_held[slot].name[c] = ch; if (!ch) break; }
    }
    portEXIT_CRITICAL_SAFE(&s_heldMux);
}

void IRAM_ATTR esp_heap_trace_free_hook(void* ptr) {
    if (!ptr || !s_heldCount || !esp_ptr_internal(ptr)) return;
    portENTER_CRITICAL_SAFE(&s_heldMux);
    for (int k = 0; k < HELD; k++)
        if (s_held[k].p == ptr) { s_held[k].p = NULL; s_heldCount--; break; }
    portEXIT_CRITICAL_SAFE(&s_heldMux);
}

// "tiT 6 = 9.1 kB, sdio_rx 2 = 3.2 kB (64 tracked, 3 more not)" for the blocks still held; empty if none.
void memtrace_held(char* out, size_t cap) {
    Held h[HELD];
    portENTER_CRITICAL_SAFE(&s_heldMux);
    memcpy(h, s_held, sizeof h);
    uint32_t over = s_heldOver;
    portEXIT_CRITICAL_SAFE(&s_heldMux);
    struct { char name[9]; uint32_t n, sum; } agg[10];
    int na = 0;
    uint32_t total = 0, count = 0;
    for (int k = 0; k < HELD; k++) {
        if (!h[k].p) continue;
        char nm[9];
        memcpy(nm, h[k].name, 8);
        nm[8] = 0;
        int a = 0;
        while (a < na && strcmp(agg[a].name, nm)) a++;
        if (a == na && na < 10) { strcpy(agg[na].name, nm); agg[na].n = agg[na].sum = 0; na++; }
        if (a < na) { agg[a].n++; agg[a].sum += h[k].size; }
        total += h[k].size;
        count++;
    }
    out[0] = 0;
    if (!count && !over) return;
    size_t len = snprintf(out, cap, "%u blocks = %.1f kB", (unsigned)count, total / 1024.0);
    for (int a = 0; a < na && len + 40 < cap; a++)
        len += snprintf(out + len, cap - len, "%s%s %u = %.1f kB", a ? ", " : ": ", agg[a].name[0] ? agg[a].name : "?",
                        (unsigned)agg[a].n, agg[a].sum / 1024.0);
    if (over && len + 40 < cap) snprintf(out + len, cap - len, " (%u more not tracked: table full)", (unsigned)over);
}

// "tiT 6x1600=9 kB, httpd 2x4096=8 kB" for the last `ms` milliseconds; empty if nothing.
void memtrace_recent(char* out, size_t cap, int ms) {
    struct { TaskHandle_t t; uint32_t n, sum, max; } agg[8];
    int na = 0;
    int64_t from = esp_timer_get_time() - (int64_t)ms * 1000;
    for (int i = 0; i < RING; i++) {
        Rec r = s_ring[i];
        if (!r.size || r.us < from) continue;
        int k = 0;
        while (k < na && agg[k].t != r.task) k++;
        if (k == na) { if (na == 8) continue; agg[na].t = r.task; agg[na].n = agg[na].sum = agg[na].max = 0; na++; }
        agg[k].n++; agg[k].sum += r.size; if (r.size > agg[k].max) agg[k].max = r.size;
    }
    out[0] = 0;
    size_t len = 0;
    for (int k = 0; k < na && len + 48 < cap; k++) {
        const char* nm = agg[k].t ? pcTaskGetName(agg[k].t) : "?";
        char name[17];
        strncpy(name, nm ? nm : "?", 16);
        name[16] = 0;
        len += snprintf(out + len, cap - len, "%s%s %ux (max %u B) = %u B", len ? ", " : "", name,
                        (unsigned)agg[k].n, (unsigned)agg[k].max, (unsigned)agg[k].sum);
    }
}
#else
void memtrace_recent(char* out, size_t cap, int ms) { (void)ms; if (cap) out[0] = 0; }
void memtrace_held(char* out, size_t cap) { if (cap) out[0] = 0; }
#endif
