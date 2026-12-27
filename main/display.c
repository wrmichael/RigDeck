// Starts the LCD, touch panel and LVGL through Waveshare's board support package, then builds the
// operating screen. Kept in C and close to Waveshare's own LVGL example for this board.
#include "sdkconfig.h"
#include "esp_log.h"
#include "lvgl.h"
#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "ui.h"
#include "screenshot.h"
#include "dsi_guard.h"

static const char *TAG = "display";

static void set_brightness(int percent) { bsp_display_brightness_set(percent); }

// Screenshot: LVGL draws the screen being shown (and anything on its top layer, such as a message box) once more
// into a new buffer. LVGL's memory is in PSRAM (lv_mem_psram.c), so the 1.2 MB picture takes no internal RAM.
static bool take_screenshot(screenshot_t* s)
{
    if (!bsp_display_lock(2000)) return false;
    lv_draw_buf_t* b = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    lv_obj_t* top = lv_layer_top();
    if (b && top && lv_obj_get_child_count(top) > 0) {   // a message box or menu over the screen: draw it on top
        lv_draw_buf_t* t = lv_snapshot_take(top, LV_COLOR_FORMAT_ARGB8888);
        if (t) {
            for (uint32_t y = 0; y < t->header.h && y < b->header.h; y++) {
                const uint8_t* src = t->data + y * t->header.stride;
                uint16_t* dst = (uint16_t*)(b->data + y * b->header.stride);
                for (uint32_t x = 0; x < t->header.w && x < b->header.w; x++, src += 4) {
                    uint32_t a = src[3];
                    if (!a) continue;
                    uint16_t d = dst[x];
                    uint32_t r = ((d >> 11) & 31) << 3, g = ((d >> 5) & 63) << 2, bl = (d & 31) << 3;
                    r = (src[2] * a + r * (255 - a)) / 255;
                    g = (src[1] * a + g * (255 - a)) / 255;
                    bl = (src[0] * a + bl * (255 - a)) / 255;
                    dst[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3));
                }
            }
            lv_draw_buf_destroy(t);
        }
    }
    bsp_display_unlock();
    if (!b) return false;
    s->data = b->data;
    s->w = b->header.w;
    s->h = b->header.h;
    s->stride = b->header.stride;
    s->priv = b;
    return true;
}

static void free_screenshot(screenshot_t* s)
{
    if (s->priv) lv_draw_buf_destroy((lv_draw_buf_t*)s->priv);
    s->priv = NULL;
    s->data = NULL;
}

void display_start(void)
{
    // 0 / 180: wide (cables at the bottom / top); 90 / 270: upright, 600 x 1024 (90: the panel's left edge, the cables, at the top).
    // Touch: the panel reports its own corner as 0,0 (mirror x and y at 0 degrees); turned a quarter, x and y swap.
    const int rot = ui_rotation();
    bsp_display_cfg_t cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = rot == 90 ? ESP_LV_ADAPTER_ROTATE_90 : rot == 180 ? ESP_LV_ADAPTER_ROTATE_180
                  : rot == 270 ? ESP_LV_ADAPTER_ROTATE_270 : ESP_LV_ADAPTER_ROTATE_0,
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_TRIPLE_PARTIAL,
        .touch_flags = {
            .swap_xy = rot == 90 || rot == 270,
            .mirror_x = rot == 0 || rot == 270,
            .mirror_y = rot == 0 || rot == 90,
        },
    };
    lv_display_t *display = bsp_display_start_with_config(&cfg);
    if (display == NULL) {
        ESP_LOGE(TAG, "display did not start; continuing with the web interface only");
        return;
    }
    dsi_guard_start();
    bsp_display_backlight_on();
    ui_brightness_fn = set_brightness;               // the saved brightness is applied on the first refresh
    screenshot_take_fn = take_screenshot;
    screenshot_free_fn = free_screenshot;
    if (!bsp_display_lock(-1)) {
        ESP_LOGE(TAG, "could not take the LVGL lock");
        return;
    }
    ui_create();
    bsp_display_unlock();
    ESP_LOGI(TAG, "touch interface started (%dx%d, turned %d degrees)", BSP_LCD_H_RES, BSP_LCD_V_RES, rot);
}
