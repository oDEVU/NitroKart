// font.cpp — builds the 8x8 font atlas from the public-domain table.
#include "font.hpp"
#include "../engine_font8x8.h"

namespace nk {

const FontAtlasData& FontAtlasData::get() {
  static FontAtlasData data = [] {
    FontAtlasData d;
    d.pixels.assign(kW * kH, 0);
    // Glyphs 0..127 from font8x8_basic (row-major, LSB = leftmost pixel).
    for (int code = 0; code < 128; code++) {
      int col = code % kCols, row = code / kCols;
      for (int y = 0; y < kCell; y++) {
        uint8_t bits = (uint8_t)font8x8_basic[code][y];
        for (int x = 0; x < kCell; x++) {
          bool on = (bits >> x) & 1;
          d.pixels[(row * kCell + y) * kW + col * kCell + x] = on ? 255 : 0;
        }
      }
    }
    // Cell 128: solid block (all pixels on) for bars/lines/minimap.
    int col = 128 % kCols, row = 128 / kCols;
    for (int y = 0; y < kCell; y++) {
      for (int x = 0; x < kCell; x++) {
        d.pixels[(row * kCell + y) * kW + col * kCell + x] = 255;
      }
    }
    return d;
  }();
  return data;
}

} // namespace nk