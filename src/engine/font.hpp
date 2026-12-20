// font.hpp — 8x8 bitmap font atlas data + HUD quad batcher (pure CPU).
#pragma once

#include <vector>
#include <cstdint>
#include <string>
#include <cstdarg>
#include <cstdio>
#include "../math/math.hpp"
#include "mesh.hpp"

namespace nk {

// Font atlas: 16x16 cells of 8x8 pixels = 128x128, R8 (1 byte/pixel).
// Cells 0..127 = ASCII glyphs from the public-domain font8x8 table,
// cell 128 = solid block (bars/lines/minimap), rest empty.
struct FontAtlasData {
  static constexpr int kW = 128, kH = 128, kCell = 8, kCols = 16;
  std::vector<uint8_t> pixels; // kW*kH

  static const FontAtlasData& get(); // built once from engine_font8x8.h

  // UV rect for a cell (tiny inset avoids bleed at cell edges).
  void cellUV(int cell, float& u0, float& v0, float& u1, float& v1) const {
    float inset = 0.02f / kW;
    int col = cell % kCols, row = cell / kCols;
    u0 = (col * kCell) / float(kW) + inset;
    v0 = (row * kCell) / float(kH) + inset;
    u1 = ((col + 1) * kCell) / float(kW) - inset;
    v1 = ((row + 1) * kCell) / float(kH) - inset;
  }
};

// Accumulates HUD quads (text, bars) in pixel space; converts to NDC.
// One GPU upload + draw per frame.
class HudBatcher {
public:
  std::vector<HudVertex> quads; // 6 vertices per quad
  int screenW = 1280, screenH = 720;
  static constexpr size_t kMaxQuads = 4096;

  void begin(int w, int h) {
    screenW = w > 0 ? w : 1;
    screenH = h > 0 ? h : 1;
    quads.clear();
  }

  bool hasRoom() const { return quads.size() / 6 < kMaxQuads; }

  // Vulkan clip space: y = -1 is the TOP of the framebuffer (y grows down),
  // so pixel-space y must map straight onto clip y (no inversion).
  float px2nx(float x) const { return x / float(screenW) * 2.0f - 1.0f; }
  float px2ny(float y) const { return y / float(screenH) * 2.0f - 1.0f; }

  // Pixel-space rect (x,y = top-left) filled with the solid atlas cell.
  void rect(float x, float y, float w, float h, Vec4 color) {
    if (!hasRoom()) return;
    float u0, v0, u1, v1;
    FontAtlasData::get().cellUV(128, u0, v0, u1, v1);
    float nx0 = px2nx(x), ny0 = px2ny(y);
    float nx1 = px2nx(x + w), ny1 = px2ny(y + h);
    push(nx0, ny0, u0, v0, color);
    push(nx1, ny0, u1, v0, color);
    push(nx1, ny1, u1, v1, color);
    push(nx0, ny0, u0, v0, color);
    push(nx1, ny1, u1, v1, color);
    push(nx0, ny1, u0, v1, color);
  }

  // One text glyph cell as a quad (for custom glyph placement).
  void glyphCell(float x, float y, float scale, int cell, Vec4 color) {
    if (!hasRoom()) return;
    float u0, v0, u1, v1;
    FontAtlasData::get().cellUV(cell, u0, v0, u1, v1);
    float s = 8.0f * scale;
    float nx0 = px2nx(x), ny0 = px2ny(y);
    float nx1 = px2nx(x + s), ny1 = px2ny(y + s);
    push(nx0, ny0, u0, v0, color);
    push(nx1, ny0, u1, v0, color);
    push(nx1, ny1, u1, v1, color);
    push(nx0, ny0, u0, v0, color);
    push(nx1, ny1, u1, v1, color);
    push(nx0, ny1, u0, v1, color);
  }

  // Monospace text at (x,y) top-left, glyph size 8*scale, advance 9*scale.
  // Unsupported chars render as space. Returns the width in pixels.
  float text(float x, float y, float scale, Vec4 color, const std::string& s) {
    float adv = 9.0f * scale;
    float u0, v0, u1, v1;
    for (size_t i = 0; i < s.size(); i++) {
      unsigned char c = (unsigned char)s[i];
      int cell = c < 128 ? c : 32; // fallback to space
      if (c != ' ' && c != '\t') glyphCell(x + float(i) * adv, y, scale, cell, color);
    }
    return float(s.size()) * adv;
  }

  // printf-style text.
  float textf(float x, float y, float scale, Vec4 color, const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return text(x, y, scale, color, buf);
  }

  // Centered text; returns width.
  float textCentered(float cx, float y, float scale, Vec4 color, const std::string& s) {
    float w = s.size() * 9.0f * scale;
    return text(cx - w / 2, y, scale, color, s);
  }

private:
  void push(float nx, float ny, float u, float v, Vec4 c) {
    quads.push_back({{nx, ny}, {u, v}, {c.x, c.y, c.z, c.w}});
  }
};

} // namespace nk