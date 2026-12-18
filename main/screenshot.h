// Screenshot of the touch screen for the web server (GET /screenshot.bmp). The display code (7B only) sets the
// two functions; on the NANO they stay NULL and the request is answered with 404.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint8_t* data;       // RGB565 pixels, top row first
    int w, h, stride;          // stride in bytes
    void* priv;                // the display code's own handle (freed by screenshot_free_fn)
} screenshot_t;

extern bool (*screenshot_take_fn)(screenshot_t* s);   // renders the screen being shown into PSRAM
extern void (*screenshot_free_fn)(screenshot_t* s);

#ifdef __cplusplus
}
#endif
