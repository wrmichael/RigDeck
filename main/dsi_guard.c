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
static bool s_qos;
bool s_auto = true;                       // restart the feed by itself after an underrun

static void IRAM_ATTR guard_isr(void* arg)
{
    if (mipi_dsi_brg_ll_get_interrupt_status(&MIPI_DSI_BRIDGE) & MIPI_DSI_BRG_LL_EVENT_UNDERRUN) {
        if (s_inResync) s_resyncUnderruns++;
        else s_underruns++;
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

static void guard_task(void* arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(250));
        dsi_guard_poll();
    }
}

void dsi_guard_start(void)
{
    dsi_guard_qos(true);
    // stack in PSRAM: internal memory is short on the 7B boards; this task only reads and writes the display's
    // registers (no flash writes)
    xTaskCreatePinnedToCoreWithCaps(guard_task, "dsiguard", 3072, NULL, 3, NULL, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_LOGI(TAG, "video feed watched (%s), memory priority for the screen on", s_dpi ? "found" : "NOT found");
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
