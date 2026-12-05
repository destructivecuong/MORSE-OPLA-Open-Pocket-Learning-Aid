
#pragma once
#include <Arduino.h>

// Morse OPLA — Navigation graphics
// 8x8 px, monochrome, MSB first.
// Compatible with Adafruit_GFX drawBitmap().
// Each bitmap uses 1 byte per row = 8 bytes.

#define NAV_ICON_WIDTH  8
#define NAV_ICON_HEIGHT 8

// --------------------------------------------------
// Left arrow
// --------------------------------------------------
static const uint8_t logo_nav_left[NAV_ICON_HEIGHT] PROGMEM = {
  0x10,
  0x30,
  0x70,
  0xFF,
  0xFF,
  0x70,
  0x30,
  0x10
};

// --------------------------------------------------
// Right arrow
// --------------------------------------------------
static const uint8_t logo_nav_right[NAV_ICON_HEIGHT] PROGMEM = {
  0x08,
  0x0C,
  0x0E,
  0xFF,
  0xFF,
  0x0E,
  0x0C,
  0x08
};
