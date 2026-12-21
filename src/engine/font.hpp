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

  // --- UI kit (game-UI pass): text treatments + panels -------------------
  // HUD text over the world must carry its own contrast guarantee (research:
  // local scrim / outline / shadow — "if it does not read on the brightest
  // AND the darkest scene, it does not exist yet"). Two mechanisms:

  // Shadow copy (dark, offset) + main text on top. For transient text over
  // the scene (messages, countdown, banners). Returns main width.
  float textShadow(float x, float y, float scale, Vec4 color,
                   const std::string& s, float dx = 2.f, float dy = 2.f) {
    text(x + dx, y + dy, scale, Vec4{0.04f, 0.04f, 0.06f, 1}, s);
    return text(x, y, scale, color, s);
  }
  float textShadowCentered(float cx, float y, float scale, Vec4 color,
                           const std::string& s, float dx = 2.f, float dy = 2.f) {
    float w = s.size() * 9.0f * scale;
    return textShadow(cx - w / 2, y, scale, color, s, dx, dy);
  }

  // Outline (stroke): dark copies at 8 offsets, fill on top. For big
  // headline text (title screens, RESULTS, countdown) where a shadow alone
  // leaves half the letterform unseparated from the background.
  float strokeText(float x, float y, float scale, Vec4 color,
                   const std::string& s) {
    const Vec4 dark{0.05f, 0.05f, 0.07f, 1};
    const float o = 2.f; // stroke offset in pixel space (not scale-scaled)
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++)
        if (dx || dy) text(x + dx * o, y + dy * o, scale, dark, s);
    return text(x, y, scale, color, s);
  }
  float strokeTextCentered(float cx, float y, float scale, Vec4 color,
                           const std::string& s) {
    float w = s.size() * 9.0f * scale;
    return strokeText(cx - w / 2, y, scale, color, s);
  }

  // Arbitrary 4-corner quad (TL,TR,BR,BL in pixel space, any orientation) —
  // the shape primitive for slanted/tilted UI panels. Same 6-vertex layout
  // as rect(); HUD culling is off so winding doesn't matter.
  void quad4(float x0, float y0, float x1, float y1, float x2, float y2,
             float x3, float y3, Vec4 color) {
    if (!hasRoom()) return;
    float u0, v0, u1, v1;
    FontAtlasData::get().cellUV(128, u0, v0, u1, v1);
    float nx0 = px2nx(x0), ny0 = px2ny(y0);
    float nx1 = px2nx(x1), ny1 = px2ny(y1);
    float nx2 = px2nx(x2), ny2 = px2ny(y2);
    float nx3 = px2nx(x3), ny3 = px2ny(y3);
    push(nx0, ny0, u0, v0, color);
    push(nx1, ny1, u1, v0, color);
    push(nx2, ny2, u1, v1, color);
    push(nx0, ny0, u0, v0, color);
    push(nx2, ny2, u1, v1, color);
    push(nx3, ny3, u0, v1, color);
  }

  // Panel: semi-transparent dark fill + border plate (one border weight
  // everywhere = the shape language). The HUD pipeline blends (alpha from
  // the vertex color), so panels read as scrims over the world instead of
  // solid black boxes; text inside a panel needs no shadow. Corner colors
  // carry their own alpha (fill ~0.6, edge ~0.85 — contrast holds over
  // both the brightest sky and the darkest ground).
  void panel(float x, float y, float w, float h, Vec4 fill, Vec4 edge,
             float bw = 2.f) {
    quad4(x, y, x + w, y, x + w, y + h, x, y + h, edge);       // plate
    quad4(x + bw, y + bw, x + w - bw, y + bw,
          x + w - bw, y + h - bw, x + bw, y + h - bw, fill);   // surface
  }

  // Slanted panel (trapezoid/parallelogram): same plate+surface idea over
  // arbitrary corners (TL,TR,BR,BL). Used for the corner HUD panels that
  // lean toward the screen edges ("trapezoid shapes leaning from outside
  // of the screen") — the slanted edge faces the corner's diagonal. Border
  // width varies slightly on slanted edges; invisible at 2 px.
  void panelQuad(float x0, float y0, float x1, float y1, float x2, float y2,
                 float x3, float y3, Vec4 fill, Vec4 edge, float bw = 2.f) {
    quad4(x0, y0, x1, y1, x2, y2, x3, y3, edge);
    quad4(x0 + bw, y0 + bw, x1 - bw, y1 + bw, x2 - bw, y2 - bw,
          x3 + bw, y3 - bw, fill);
  }

private:
  void push(float nx, float ny, float u, float v, Vec4 c) {
    quads.push_back({{nx, ny}, {u, v}, {c.x, c.y, c.z, c.w}});
  }
};

} // namespace nk