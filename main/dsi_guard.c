// The touch screen's video feed (MIPI DSI, 7B board).
//
// The panel is fed continuously: a DMA channel (DW_GDMA) reads the frame buffer from PSRAM into the DSI bridge, and
// the bridge sends it out line by line at 60 frames a second. When the DMA cannot read PSRAM fast enough (an
// "underrun": other users of PSRAM - the CPUs, the SD card, the LVGL drawing - took the bandwidth), the bridge sends
// lines it did not have, and from then on the DMA's place in the frame and the panel's are out of step: the picture
// stays shifted (rolled up, wrapped round) until a restart. ESP-IDF 6.1 only prints a line on the serial port
// ("can't fetch data from external memory fast enough") and suggests the memory priorities (AXI-ICM).
//
// Here: (1) the DMA's reads get the highest priority on the AXI interconnect, so it is not starved in the first
// place; (2) the bridge's interrupt is watched (esp_intr_alloc is wrapped, -Wl,--wrap, main/CMakeLists.txt) and
// each underrun counted; (3) after an underrun the feed is started again from the top of the frame (dsi_guard_resync).
#include <string.h>
#include <limits.h>
#include <stdio.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_interface.h"
#include "esp_private/dw_gdma.h"
#include "hal/mipi_dsi_brg_ll.h"
#include "hal/axi_icm_ll.h"
#include "soc/dw_gdma_struct.h"
#include "soc/soc_caps.h"
#include "dsi_guard.h"

static const char* TAG = "screen";

// ESP-IDF's DSI bridge interrupt handler (esp_lcd_panel_dpi.c, not static) and its argument, the DPI panel.
extern void mipi_dsi_bridge_isr_handler(void* args);
extern esp_err_t __real_esp_intr_alloc(int source, int flags, intr_handler_t handler, void* arg, intr_handle_t* ret_handle);

// The start of ESP-IDF 6.1's private esp_lcd_dpi_panel_t (esp_lcd_panel_dpi.c), up to the DMA link lists: only
// read here, to restart the DMA. Check it against that file when ESP-IDF is updated.
#define DPI_FB_MAX 3
typedef struct {
    esp_lcd_panel_t base;
    esp_lcd_dsi_bus_handle_t bus;
    uint8_t virtual_channel;
    uint8_t cur_fb_index;
    uint8_t num_fbs;
    uint8_t* fbs[DPI_FB_MAX];
    uint32_t h_pixels;
    uint32_t v_pixels;
    size_t fb_size;
    size_t bits_per_pixel;
    soc_module_clk_t clk_src;
    lcd_color_format_t in_color_format;
    lcd_color_format_t out_color_format;
    dw_gdma_channel_handle_t dma_chan;
    intr_handle_t brg_intr;
    dw_gdma_link_list_handle_t link_lists[DPI_FB_MAX];
} dpi_view_t;

static void* s_dpi;                       // the DPI panel (argument of the bridge interrupt)
static volatile uint32_t s_underruns;     // counted in the interrupt
static volatile bool s_inResync;          // underruns while the feed is being restarted are its own: counted apart
static volatile uint32_t s_resyncUnderruns;
static uint32_t s_handled;
static uint32_t s_resyncs;
static uint32_t s_byHand;
static volatile TickType_t s_quietUntil;   // just restarted: the first frames' offsets are its own
static bool s_qos;
bool s_auto = true;                       // restart the feed by itself after an underrun

// Where the feed is at the start of each frame (2027-01-01, the mobile unit's picture shifted with no underrun
// logged): at the bridge's VSYNC the DMA's read address is taken as an offset into the frame buffer it is reading.
// In step, that offset is about the same at every frame; a picture that slipped shows up as a jump.
static int s_ch = -1;                     // the feed's DMA channel number
static volatile uint32_t s_irqBits[8];    // every bridge interrupt, by bit
static volatile uint32_t s_vsyncs;
static volatile int32_t s_posMin = INT32_MAX, s_posMax = INT32_MIN, s_posLast = -1;   // since the last look (250 ms)
static volatile int32_t s_minMin = INT32_MAX, s_minMax = INT32_MIN;                 // since the last minute line
static volatile uint32_t s_fifoMin = UINT32_MAX, s_fifoMax;
static volatile uint8_t s_posFb;

static void IRAM_ATTR guard_isr(void* arg)
{
    uint32_t st = mipi_dsi_brg_ll_get_interrupt_status(&MIPI_DSI_BRIDGE);
    for (int b = 0; b < 8; b++) if (st & (1u << b)) s_irqBits[b]++;
    if (st & MIPI_DSI_BRG_LL_EVENT_UNDERRUN) {
        if (s_inResync) s_resyncUnderruns++;
        else s_underruns++;
    }
    if ((st & MIPI_DSI_BRG_LL_EVENT_VSYNC) && s_ch >= 0 && s_dpi) {
        s_vsyncs++;
        const dpi_view_t* p = (const dpi_view_t*)s_dpi;
        uint32_t sar = DW_GDMA.ch[s_ch].sar0.val;
        int32_t pos = -1;
        for (int i = 0; i < p->num_fbs && i < DPI_FB_MAX; i++) {
            uint32_t fb = (uint32_t)(uintptr_t)p->fbs[i];
            if (fb && sar >= fb && sar < fb + p->fb_size) { pos = (int32_t)(sar - fb); s_posFb = (uint8_t)i; break; }
        }
        if (pos >= 0) {
            s_posLast = pos;
            if (pos < s_posMin) s_posMin = pos;
            if (pos > s_posMax) s_posMax = pos;
            if (pos < s_minMin) s_minMin = pos;
            if (pos > s_minMax) s_minMax = pos;
        }
        uint32_t f = mipi_dsi_brg_ll_get_fifo_depth(&MIPI_DSI_BRIDGE);
        if (f < s_fifoMin) s_fifoMin = f;
        if (f > s_fifoMax) s_fifoMax = f;
    }
    mipi_dsi_bridge_isr_handler(arg);
}

esp_err_t __wrap_esp_intr_alloc(int source, int flags, intr_handler_t handler, void* arg, intr_handle_t* ret_handle)
{
    if (handler == mipi_dsi_bridge_isr_handler) {
        s_dpi = arg;
        handler = guard_isr;
    }
    return __real_esp_intr_alloc(source, flags, handler, arg, ret_handle);
}

// Highest priority for the DW_GDMA's reads (both of its master ports) on the AXI interconnect; the CPUs, the cache,
// DMA2D and the other DMA keep the default (0).
void dsi_guard_qos(bool on)
{
    uint32_t p = on ? 15 : 0;
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, p);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, p);
    s_qos = on;
}

// Start the feed again from the top of the frame buffer being shown: stop the bridge's output, stop the DMA, empty
// the bridge's buffer, start the DMA at the frame's first byte and the output again. The panel shows a frame or two
// of black.
bool dsi_guard_resync(void)
{
    dpi_view_t* p = (dpi_view_t*)s_dpi;
    if (!p || !p->dma_chan || p->cur_fb_index >= DPI_FB_MAX || !p->link_lists[p->cur_fb_index]) return false;
    dsi_brg_dev_t* brg = &MIPI_DSI_BRIDGE;
    s_inResync = true;
    mipi_dsi_brg_ll_enable_dpi_output(brg, false);
    mipi_dsi_brg_ll_update_dpi_config(brg);
    dw_gdma_channel_abort(p->dma_chan);
    vTaskDelay(pdMS_TO_TICKS(40));                    // more than a frame: the bridge has sent out what it had
    dw_gdma_channel_enable_ctrl(p->dma_chan, false);
    mipi_dsi_brg_ll_enable(brg, false);               // empties the bridge's buffer
    mipi_dsi_brg_ll_credit_reset(brg);
    mipi_dsi_brg_ll_enable(brg, true);
    dw_gdma_link_list_handle_t ll = p->link_lists[p->cur_fb_index];
    dw_gdma_block_markers_t m = {.is_valid = true, .is_last = true};
    dw_gdma_lli_set_block_markers(dw_gdma_link_list_get_item(ll, 0), m);
    dw_gdma_channel_use_link_list(p->dma_chan, ll);
    dw_gdma_channel_enable_ctrl(p->dma_chan, true);
    esp_rom_delay_us(2000);                           // let the DMA fill the bridge's buffer before it sends
    mipi_dsi_brg_ll_enable_dpi_output(brg, true);
    mipi_dsi_brg_ll_update_dpi_config(brg);
    vTaskDelay(pdMS_TO_TICKS(60));
    s_quietUntil = xTaskGetTickCount() + pdMS_TO_TICKS(1000);
    s_inResync = false;
    s_resyncs++;
    return true;
}

uint32_t dsi_guard_underruns(void) { return s_underruns; }
uint32_t dsi_guard_resyncs(void) { return s_resyncs; }
uint32_t dsi_guard_resync_underruns(void) { return s_resyncUnderruns; }
bool dsi_guard_qos_on(void) { return s_qos; }

// Called about every 250 ms from the display's own timer task: after an underrun, wait until the feed has been
// quiet for half a second (they come in bursts), then start it again from the top.
void dsi_guard_poll(void)
{
    static uint32_t seen;
    static int quiet;
    uint32_t n = s_underruns;
    if (n != seen) { seen = n; quiet = 0; return; }
    if (s_handled == n) return;
    if (++quiet < 2) return;
    uint32_t k = n - s_handled;
    s_handled = n;
    bool ok = s_auto && dsi_guard_resync();
    ESP_LOGW(TAG, "the screen's video feed fell behind (%u time(s), %u in all): %s", (unsigned)k, (unsigned)n,
             ok ? "picture started again from the top" : "could not restart it");
}

// One frame-buffer row, for telling a slip from jitter.
static int32_t rowBytes(void)
{
    const dpi_view_t* p = (const dpi_view_t*)s_dpi;
    return p && p->h_pixels ? (int32_t)(p->h_pixels * (p->bits_per_pixel / 8)) : 2048;
}

// Every 250 ms: a jump of the frame-start offset is logged at once (at most once a minute),
// and once a minute a summary line.
static void guard_watch(void)
{
    static int ticks;
    static int64_t lastJump = -60;
    static uint32_t lastBits[8], lastV;
    int32_t lo = s_posMin, hi = s_posMax;
    s_posMin = INT32_MAX; s_posMax = INT32_MIN;
    int64_t now = (int64_t)(xTaskGetTickCount() / configTICK_RATE_HZ);
    int32_t row = rowBytes();
    // in step it wanders 0..4 rows (DMA bursts, the bridge's FIFO; .53, 2027-01-01): a jump is 16 rows or more
    if (hi >= lo && hi - lo >= 16 * row && now >= 15 && now - lastJump >= 60 && !s_inResync &&
        (int32_t)(xTaskGetTickCount() - s_quietUntil) >= 0) {
        lastJump = now;
        ESP_LOGW(TAG, "the screen's feed moved within a quarter second: at frame start it read %ld..%ld (%ld..%ld rows "
                 "into the frame), underruns %u", (long)lo, (long)hi, (long)(lo / row), (long)(hi / row), (unsigned)s_underruns);
    }
    if (++ticks < 240) return;
    ticks = 0;
    char bits[96] = "";
    int n = 0;
    for (int b = 0; b < 8; b++) {
        uint32_t d = s_irqBits[b] - lastBits[b];
        lastBits[b] = s_irqBits[b];
        if (d) n += snprintf(bits + n, sizeof bits - n, "%sbit%d %u", n ? ", " : "", b, (unsigned)d);
        if (n >= (int)sizeof bits) break;
    }
    uint32_t v = s_vsyncs - lastV;
    lastV = s_vsyncs;
    int32_t mlo = s_minMin, mhi = s_minMax;
    s_minMin = INT32_MAX; s_minMax = INT32_MIN;
    uint32_t flo = s_fifoMin, fhi = s_fifoMax;
    s_fifoMin = UINT32_MAX; s_fifoMax = 0;
    if (mhi >= mlo)
        ESP_LOGI(TAG, "screen feed (1 min): %u frames, frame start at %ld..%ld (row %ld..%ld, last %ld, buffer %u), "
                 "bridge FIFO %u..%u, interrupts %s, underruns %u, restarts %u (%u by hand)", (unsigned)v, (long)mlo,
                 (long)mhi, (long)(mlo / row), (long)(mhi / row), (long)s_posLast, (unsigned)s_posFb, (unsigned)flo,
                 (unsigned)fhi, n ? bits : "none", (unsigned)s_underruns, (unsigned)s_resyncs, (unsigned)s_byHand);
    else
        ESP_LOGI(TAG, "screen feed (1 min): %u frames, frame start not seen, interrupts %s, underruns %u, restarts %u",
                 (unsigned)v, n ? bits : "none", (unsigned)s_underruns, (unsigned)s_resyncs);
}

// "Restart the picture" (touch screen Settings, Device, Orientation; web page Settings, Device): the operator saw it
// shifted. Done by the guard's own task (not the touch screen's or the web server's), within 250 ms.
static const char* volatile s_handReq;
bool dsi_guard_resync_by_hand(const char* from)
{
    s_handReq = from;
    return s_dpi != NULL;
}
static void resync_by_hand(void)
{
    const char* from = s_handReq;
    if (!from) return;
    s_handReq = NULL;
    s_byHand++;
    bool ok = dsi_guard_resync();
    ESP_LOGW(TAG, "picture restarted by hand (%s): %s; frame start last at %ld, underruns %u", from,
             ok ? "done" : "could not", (long)s_posLast, (unsigned)s_underruns);
}

static void guard_task(void* arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        dsi_guard_poll();
        guard_watch();
        resync_by_hand();
    }
}

void dsi_guard_start(void)
{
    dsi_guard_qos(true);
    const dpi_view_t* p = (const dpi_view_t*)s_dpi;
    int ch = -1;
    if (p && p->dma_chan && dw_gdma_channel_get_id(p->dma_chan, &ch) == ESP_OK) s_ch = ch;
    mipi_dsi_brg_ll_enable_interrupt(&MIPI_DSI_BRIDGE, MIPI_DSI_BRG_LL_EVENT_VSYNC, true);   // frame starts, for the watch
    // stack in PSRAM: internal memory is short on the 7B boards; this task only reads and writes the display's
    // registers (no flash writes)
    xTaskCreatePinnedToCoreWithCaps(guard_task, "dsiguard", 3072, NULL, 3, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_LOGI(TAG, "video feed watched (%s, DMA channel %d), memory priority for the screen on", s_dpi ? "found" : "NOT found", s_ch);
}

#ifdef RD_DSI_FLOOD
// Test builds only: pause the feed's DMA for a moment, so that the bridge runs dry (an underrun on purpose).
void dsi_guard_starve(int ms)
{
    dpi_view_t* p = (dpi_view_t*)s_dpi;
    if (!p || !p->dma_chan) return;
    dw_gdma_channel_suspend_ctrl(p->dma_chan, true);
    vTaskDelay(pdMS_TO_TICKS(ms));
    dw_gdma_channel_suspend_ctrl(p->dma_chan, false);
}
void dsi_guard_auto(bool on) { extern bool s_auto; s_auto = on; }
#endif
