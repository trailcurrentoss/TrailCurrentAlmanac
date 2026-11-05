// Driver for the 7.5" 800x480 four-colour e-paper panel (KEGM075004E05,
// JD79665 controller) on the MaTouch ESP32-S3 board.
//
// Frames are 2 bits per pixel in the panel's native colour codes — the same
// layout gfx.h draws into — so a gfx framebuffer can be passed straight in.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define EPD_WIDTH 800
#define EPD_HEIGHT 480
#define EPD_FRAME_BYTES ((EPD_WIDTH * EPD_HEIGHT) / 4)

// Set up SPI + GPIO (first call only), hardware-reset the controller and load
// the panel settings. Call again after epd_sleep() to wake the panel.
esp_err_t epd_init(void);

// Send a full frame and run a full refresh. Blocks until the panel is done
// (roughly 20 s for a four-colour refresh).
esp_err_t epd_display(const uint8_t *frame, size_t length);

// Power the panel down and put the controller into deep sleep. The image
// stays on screen. epd_init() is needed before the next epd_display().
esp_err_t epd_sleep(void);
