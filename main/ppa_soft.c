// Screen rotation without the PPA (picture processing) hardware.
//
// With the screen turned, the LVGL adapter rotates every update with ppa_do_scale_rotate_mirror in blocking
// mode. On the mobile unit (2026-12-21, 90 degrees, right after an FT8 TX end) the PPA's "done" never came:
// the LVGL task waited for ever in xQueueSemaphoreTake under ppa_do_operation and the stall detector
// restarted the board. Blocking mode has no time limit, so this wrapper (-Wl,--wrap, main/CMakeLists.txt)
// does the same copy with the CPU instead. Only what the adapter asks for is handled: no scaling, no
// mirror, no swaps, RGB565 / RGB888; anything else goes to the hardware as before.
#include <string.h>
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_log.h"

esp_err_t __real_ppa_do_scale_rotate_mirror(ppa_client_handle_t c, const ppa_srm_oper_config_t* cfg);

static int bytesFor(ppa_srm_color_mode_t cm)
{
    if (cm == PPA_SRM_COLOR_MODE_RGB565) return 2;
    if (cm == PPA_SRM_COLOR_MODE_RGB888) return 3;
    return 0;
}

esp_err_t __wrap_ppa_do_scale_rotate_mirror(ppa_client_handle_t c, const ppa_srm_oper_config_t* cfg)
{
    const int bpp = cfg ? bytesFor(cfg->in.srm_cm) : 0;
    if (!cfg || !bpp || bytesFor(cfg->out.srm_cm) != bpp || cfg->scale_x != 1.0f || cfg->scale_y != 1.0f ||
        cfg->mirror_x || cfg->mirror_y || cfg->rgb_swap || cfg->byte_swap)
        return __real_ppa_do_scale_rotate_mirror(c, cfg);

    const uint32_t bw = cfg->in.block_w, bh = cfg->in.block_h;
    const uint32_t ow = (cfg->rotation_angle == PPA_SRM_ROTATION_ANGLE_90 ||
                         cfg->rotation_angle == PPA_SRM_ROTATION_ANGLE_270) ? bh : bw;
    const uint32_t oh = ow == bw ? bh : bw;
    if (cfg->out.block_offset_x + ow > cfg->out.pic_w || cfg->out.block_offset_y + oh > cfg->out.pic_h)
        return ESP_ERR_INVALID_ARG;

    const uint8_t* in = (const uint8_t*)cfg->in.buffer;
    uint8_t* out = (uint8_t*)cfg->out.buffer;
    const size_t inStride = (size_t)cfg->in.pic_w * bpp, outStride = (size_t)cfg->out.pic_w * bpp;
    for (uint32_t y = 0; y < bh; y++) {
        const uint8_t* s = in + (cfg->in.block_offset_y + y) * inStride + (size_t)cfg->in.block_offset_x * bpp;
        for (uint32_t x = 0; x < bw; x++, s += bpp) {
            uint32_t dx, dy;  // rotation is counter-clockwise, as the PPA does it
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
    // The panel reads the frame buffer by DMA: write the touched rows out of the cache.
    uint8_t* first = out + (size_t)cfg->out.block_offset_y * outStride;
    esp_cache_msync(first, (size_t)oh * outStride,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    return ESP_OK;
}
