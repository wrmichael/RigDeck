// Screen rotation with a time limit on the PPA (picture processing) hardware.
//
// With the screen turned, the LVGL adapter rotates every update with ppa_do_scale_rotate_mirror in blocking mode,
// which waits for the PPA's "done" with no time limit. On the mobile unit (2026-12-21, 90 degrees, right after an
// FT8 TX end) that "done" never came: the LVGL task waited for ever (ppa_core.c, trans_elm->sem) and the stall
// detector restarted the board. 1.1.86-1.1.88 did every rotation with the CPU instead, but that much more PSRAM
// traffic starved the display feed: the picture slid up and wrapped round (Wayne, 2026-12-22, mobile unit).
//
// Now (-Wl,--wrap, main/CMakeLists.txt): the PPA does the work as before, started in non-blocking mode and waited
// for here for at most 250 ms. If it does not finish in time, this run keeps to the CPU copy from then on (the
// PPA's queue may be stuck), logged once; the screen goes on instead of freezing.
#include <string.h>
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char* TAG = "rotate";
esp_err_t __real_ppa_do_scale_rotate_mirror(ppa_client_handle_t c, const ppa_srm_oper_config_t* cfg);

static SemaphoreHandle_t s_done;
static ppa_client_handle_t s_cbClient;
static bool s_cpuOnly;

static bool IRAM_ATTR onDone(ppa_client_handle_t c, ppa_event_data_t* e, void* user)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)user, &woken);
    return woken == pdTRUE;
}

static int bytesFor(ppa_srm_color_mode_t cm)
{
    if (cm == PPA_SRM_COLOR_MODE_RGB565) return 2;
    if (cm == PPA_SRM_COLOR_MODE_RGB888) return 3;
    return 0;
}

// The same copy with the CPU: no scaling, no mirror, no swaps; rotation counter-clockwise as the PPA does it.
static esp_err_t cpuRotate(const ppa_srm_oper_config_t* cfg, int bpp)
{
    const uint32_t bw = cfg->in.block_w, bh = cfg->in.block_h;
    const bool quarter = cfg->rotation_angle == PPA_SRM_ROTATION_ANGLE_90 || cfg->rotation_angle == PPA_SRM_ROTATION_ANGLE_270;
    const uint32_t ow = quarter ? bh : bw, oh = quarter ? bw : bh;
    if (cfg->out.block_offset_x + ow > cfg->out.pic_w || cfg->out.block_offset_y + oh > cfg->out.pic_h)
        return ESP_ERR_INVALID_ARG;
    const uint8_t* in = (const uint8_t*)cfg->in.buffer;
    uint8_t* out = (uint8_t*)cfg->out.buffer;
    const size_t inStride = (size_t)cfg->in.pic_w * bpp, outStride = (size_t)cfg->out.pic_w * bpp;
    for (uint32_t y = 0; y < bh; y++) {
        const uint8_t* s = in + (cfg->in.block_offset_y + y) * inStride + (size_t)cfg->in.block_offset_x * bpp;
        for (uint32_t x = 0; x < bw; x++, s += bpp) {
            uint32_t dx, dy;
            switch (cfg->rotation_angle) {
            case PPA_SRM_ROTATION_ANGLE_90:  dx = y;          dy = bw - 1 - x; break;
            case PPA_SRM_ROTATION_ANGLE_180: dx = bw - 1 - x; dy = bh - 1 - y; break;
            case PPA_SRM_ROTATION_ANGLE_270: dx = bh - 1 - y; dy = x;          break;
            default:                         dx = x;          dy = y;          break;
            }
            uint8_t* d = out + (cfg->out.block_offset_y + dy) * outStride + (size_t)(cfg->out.block_offset_x + dx) * bpp;
            if (bpp == 2) *(uint16_t*)d = *(const uint16_t*)s;
            else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
        }
    }
    esp_cache_msync(out + (size_t)cfg->out.block_offset_y * outStride, (size_t)oh * outStride,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    return ESP_OK;
}

esp_err_t __wrap_ppa_do_scale_rotate_mirror(ppa_client_handle_t c, const ppa_srm_oper_config_t* cfg)
{
    const int bpp = cfg ? bytesFor(cfg->in.srm_cm) : 0;
    const bool simple = cfg && bpp && bytesFor(cfg->out.srm_cm) == bpp && cfg->scale_x == 1.0f && cfg->scale_y == 1.0f &&
                        !cfg->mirror_x && !cfg->mirror_y && !cfg->rgb_swap && !cfg->byte_swap;
    if (!cfg || cfg->mode != PPA_TRANS_MODE_BLOCKING) return __real_ppa_do_scale_rotate_mirror(c, cfg);
    if (s_cpuOnly && simple) return cpuRotate(cfg, bpp);

    if (!s_done) s_done = xSemaphoreCreateBinary();
    if (s_done && s_cbClient != c) {
        ppa_event_callbacks_t cbs = {.on_trans_done = onDone};
        if (ppa_client_register_event_callbacks(c, &cbs) == ESP_OK) s_cbClient = c;
    }
    if (!s_done || s_cbClient != c) return __real_ppa_do_scale_rotate_mirror(c, cfg);   // as before, no time limit

    ppa_srm_oper_config_t op = *cfg;
    op.mode = PPA_TRANS_MODE_NON_BLOCKING;
    op.user_data = s_done;
    xSemaphoreTake(s_done, 0);                         // nothing left over
    esp_err_t r = __real_ppa_do_scale_rotate_mirror(c, &op);
    if (r != ESP_OK) return r;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(250)) == pdTRUE) return ESP_OK;

    ESP_LOGE(TAG, "the PPA did not finish a screen rotation in 250 ms: rotating with the CPU until the next restart");
    s_cpuOnly = true;
    return simple ? cpuRotate(cfg, bpp) : ESP_ERR_TIMEOUT;
}
