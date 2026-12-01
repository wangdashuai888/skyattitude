#pragma once
// Minimal Arduino driver for the CST9217 capacitive touch (I2C). Device-only.
// Protocol ported from Waveshare's esp_lcd_touch_cst9217 component.
#include <stdint.h>

bool touch_begin();                       // I2C + hardware reset; logs comms status
bool touch_read(uint16_t *x, uint16_t *y); // true if currently pressed (x,y in screen px)
// -1 = unavailable (I2C/invalid ACK), 0 = confirmed release, 1 = single contact,
// 2 = multi-contact report (never suitable for a calibration gesture).
int  touch_read_points(uint16_t x[2], uint16_t y[2]);
