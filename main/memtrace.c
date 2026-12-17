// Who takes internal RAM at its low points (used by the low-point tracer in app_main.cpp).
// ESP-IDF calls esp_heap_trace_alloc_hook() after every allocation (CONFIG_HEAP_USE_HOOKS). Each
// internal-RAM allocation of 256 bytes or more goes into a small ring: time, size, task. When the
// tracer sees a new low point it sums up the last 150 ms of the ring per task.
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

// Who holds internal DMA-capable RAM, small blocks included (mobile unit, 2026-12-17: about 6 kB went
// in pieces under 512 B). Two parts, no lock and no work on free:
// - here, for each internal DMA-capable allocation of 64 B or more, the task that last asked for that
//   exact size (64 slots by size; 768 B);
// - memtrace_held() walks the internal DMA-capable heap, counts the blocks in use by requested size (from
//   the heap check's block header in Beta builds; the block size otherwise) and names the task per size.
// A size that keeps growing from one line to the next is the one to look at.
#define NAMES 64
typedef struct { uint32_t size; char name[8]; } SizeName;
static DRAM_ATTR SizeName s_names[NAMES];

void IRAM_ATTR esp_heap_trace_alloc_hook(void* ptr, size_t size, uint32_t caps) {
    (void)caps;
    if (!ptr || size < 64 || !esp_ptr_internal(ptr)) return;
    // Early in start-up there is no task yet: pcTaskGetName(NULL) then fails an assert (1.1.67-beta crashed
    // at boot and was rolled back). Ask for the handle and leave those allocations out.
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    if (self && esp_ptr_dma_capable(ptr)) {
        const char* nm = pcTaskGetName(self);
        SizeName* e = &s_names[(size >> 2) % NAMES];  // a race between two tasks can mix a name: a guide only
        e->size = (uint32_t)size;
        for (int c = 0; c < 8; c++) { char ch = nm ? nm[c] : 0; e->name[c] = ch; if (!ch) break; }
    }
    if (size < 256) return;
    uint32_t i = __atomic_fetch_add(&s_next, 1, __ATOMIC_RELAXED) % RING;
    s_ring[i].us = esp_timer_get_time();
    s_ring[i].size = (uint32_t)size;
    s_ring[i].task = self;
}

// The walk runs with the heap locked (interrupts off on this core), so it only notes each used block's size
// in a PSRAM list; counting by size is done afterwards. One row per size in use (PSRAM, allocated once).
#define SIZES 192
#define BLOCKS 4096
typedef struct { uint32_t size, n, prevN; } SizeRow;
static SizeRow* s_rows;
static uint32_t* s_seen;                             // sizes of the used blocks, this walk
static int s_nRows;
static uint32_t s_nSeen, s_other, s_usedBlocks, s_usedBytes;
static bool s_havePrev;

static bool walkCb(walker_heap_into_t heap, walker_block_info_t b, void* user) {
    (void)heap; (void)user;
    if (!b.used) return true;
    uint32_t sz = (uint32_t)b.size;
    s_usedBlocks++;
    s_usedBytes += sz;
#if CONFIG_HEAP_POISONING_LIGHT || CONFIG_HEAP_POISONING_COMPREHENSIVE
    const uint32_t* head = (const uint32_t*)b.ptr;    // poison_head_t: canary, then the size asked for
    if (head[0] == 0xABBA1234 && head[1] < sz) sz = head[1];
#endif
    if (s_nSeen < BLOCKS) s_seen[s_nSeen++] = sz;
    return true;
}

static void countSizes() {
    for (uint32_t i = 0; i < s_nSeen; i++) {
        uint32_t sz = s_seen[i];
        int k = 0;
        while (k < s_nRows && s_rows[k].size != sz) k++;
        if (k < s_nRows) s_rows[k].n++;
        else if (s_nRows < SIZES) { s_rows[s_nRows].size = sz; s_rows[s_nRows].n = 1; s_rows[s_nRows].prevN = 0; s_nRows++; }
        else s_other++;
    }
    if (s_usedBlocks > s_nSeen) s_other += s_usedBlocks - s_nSeen;
}

static const char* nameFor(uint32_t size, char* buf) {
    const SizeName* e = &s_names[(size >> 2) % NAMES];
    if (e->size != size) return "?";
    memcpy(buf, e->name, 8);
    buf[8] = 0;
    return buf[0] ? buf : "?";
}

// "412 blocks = 140.2 kB; most: 4096 B x 6 (usbh), ...; since the last line: 296 B +12 (eh_rpc_rx), 1664 B -2 (tiT)"
void memtrace_held(char* out, size_t cap) {
    out[0] = 0;
    if (!s_rows) s_rows = (SizeRow*)heap_caps_calloc(SIZES, sizeof(SizeRow), MALLOC_CAP_SPIRAM);
    if (!s_seen) s_seen = (uint32_t*)heap_caps_malloc(BLOCKS * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    if (!s_rows || !s_seen) return;
    for (int k = 0; k < s_nRows; k++) { s_rows[k].prevN = s_rows[k].n; s_rows[k].n = 0; }
    s_other = s_usedBlocks = s_usedBytes = s_nSeen = 0;
    heap_caps_walk(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA, walkCb, NULL);
    countSizes();
    size_t len = snprintf(out, cap, "%u blocks in use = %.1f kB", (unsigned)s_usedBlocks, s_usedBytes / 1024.0);
    char nb[9];
    // The 4 sizes taking the most.
    int top[4] = {-1, -1, -1, -1};
    for (int k = 0; k < s_nRows; k++) {
        uint32_t t = s_rows[k].size * s_rows[k].n;
        for (int j = 0; j < 4; j++) {
            if (top[j] < 0 || t > s_rows[top[j]].size * s_rows[top[j]].n) {
                for (int m = 3; m > j; m--) top[m] = top[m - 1];
                top[j] = k;
                break;
            }
        }
    }
    for (int j = 0; j < 4 && top[j] >= 0 && len + 50 < cap; j++) {
        const SizeRow* r = &s_rows[top[j]];
        len += snprintf(out + len, cap - len, "%s%u B x %u (%s)", j ? ", " : "; most: ", (unsigned)r->size, (unsigned)r->n,
                        nameFor(r->size, nb));
    }
    // The 8 biggest changes in bytes since the last line.
    if (s_havePrev) {
        int ch[8];
        int nch = 0;
        for (int k = 0; k < s_nRows; k++) {
            int32_t d = ((int32_t)s_rows[k].n - (int32_t)s_rows[k].prevN) * (int32_t)s_rows[k].size;
            if (!d) continue;
            int32_t ad = d < 0 ? -d : d;
            int j = nch;
            while (j > 0) {
                const SizeRow* o = &s_rows[ch[j - 1]];
                int32_t od = ((int32_t)o->n - (int32_t)o->prevN) * (int32_t)o->size;
                if ((od < 0 ? -od : od) >= ad) break;
                if (j < 8) ch[j] = ch[j - 1];
                j--;
            }
            if (j < 8) { ch[j] = k; if (nch < 8) nch++; }
        }
        for (int j = 0; j < nch && len + 50 < cap; j++) {
            const SizeRow* r = &s_rows[ch[j]];
            len += snprintf(out + len, cap - len, "%s%u B %+d (%s)", j ? ", " : "; since the last line: ", (unsigned)r->size,
                            (int)r->n - (int)r->prevN, nameFor(r->size, nb));
        }
        if (!nch && len + 40 < cap) len += snprintf(out + len, cap - len, "; no change since the last line");
    }
    if (s_other && len + 40 < cap) snprintf(out + len, cap - len, " (%u blocks of other sizes not counted)", (unsigned)s_other);
    int w = 0;                                       // sizes no longer in use make room for new ones
    for (int k = 0; k < s_nRows; k++) if (s_rows[k].n) s_rows[w++] = s_rows[k];
    s_nRows = w;
    s_havePrev = true;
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
