#pragma once

// RIFT 2 graphics: a small immediate-mode renderer over a raw RGB565 frame buffer.
//
// Why not DisplayDriver. That interface is a 1-bit cell font with integer scaling,
// a fill and an outline. It has no clipping, no blending and no way to measure a
// proportional string, and the classic UI spent real effort working around each of
// those: masks painted over a history because nothing could clip it, a wordmark
// that could not be sheared, a font with fourteen accented letters in it. This
// draws into the same 320x240 buffer the display driver already owns, so the frame
// still leaves the device in one transfer - but text is anti-aliased and
// proportional, everything clips, and nothing here knows there is a panel at all.
// That last property is what lets the same code run on a desk and write PNGs
// (tools/rift2/sim), which is how every screen in design/rift2 was produced.
//
// Nothing allocates and nothing is virtual. A frame is: begin(), draw, and the
// owner flushes the rows that changed (see R2Flush.h).

#include <stdint.h>
#include <string.h>
#include "R2FontData.h"

namespace r2 {

typedef uint16_t Color;

struct Rect {
  int16_t x, y, w, h;
  int right() const { return x + w; }
  int bottom() const { return y + h; }
  bool has(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

static inline Color rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (Color) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// ---- theme -------------------------------------------------------------------
//
// Roles, not colours. Three rules carried over from the classic palette because
// they were measured rather than chosen (design/DESIGN-HANDOFF.md):
//
//   - picked in RGB565, verified after quantisation (tools/rift2/palette.py)
//   - nothing that carries meaning is a grey step; state is shape or fill
//   - a colour that cannot work in one mode is replaced in that mode
//
// The accent is Signal Amber. It is 11.6:1 against black, so at night it may be
// text or a fill; against white it is 1.8:1 and may be neither on its own. So the
// selection has its own pair: amber with black ink at night, black with white ink
// by day - the highest contrast each field allows - and by day the amber only
// ever appears as a fill that black ink sits on. `hi` is "emphasised text": amber
// at night, ink by day.
struct Theme {
  Color bg, panel, ink, ink2, ink3, line;
  Color accent, on_accent;   // amber fill and the ink on it, both modes
  Color hi;                  // emphasised text
  Color sel_bg, sel_ink;     // the focused row
  Color ok, warn, on_warn;
  uint8_t id;
};

enum { THEME_NIGHT = 0, THEME_DAY = 1, THEME_RED = 2, THEME_COUNT = 3 };

static const Theme THEMES[THEME_COUNT] = {
  // night
  { 0x0000, 0x10A3, 0xFFFF, 0xB5D7, 0x8C71, 0x4208,
    0xFD80, 0x0000, 0xFD80, 0xFD80, 0x0000,
    0x3E40, 0xFAC6, 0x0000, THEME_NIGHT },
  // day
  { 0xFFFF, 0xEF7E, 0x0000, 0x3A08, 0x5B0C, 0xAD76,
    0xFD80, 0x0000, 0x0000, 0x0000, 0xFFFF,
    0x2B20, 0xC142, 0xFFFF, THEME_DAY },
  // red: for dark-adapted eyes, with the panel the only light there is. One
  // channel, so there is no hue to tell roles apart and no pairing can pass 5.25:1
  // - that is all pure red is against black. The first version of this theme was
  // the night table through a luminance filter, and tools/rift2/palette.py found
  // it drawing blue names at 1.13:1. So the roles are chosen here, in red, with
  // every text role as bright as the job allows; emphasis and warning are full
  // red and rely on being bold, a block or a word, which they already are.
  // Colours that are not roles - a channel's hue, a packet type - go through
  // Gfx::setRedFilter, which lifts them into the same legible band.
  { 0x0000, 0x1000, 0xF800, 0xD800, 0xB800, 0x4800,
    0xF800, 0x0000, 0xF800, 0xF800, 0x0000,
    0xD800, 0xF800, 0x0000, THEME_RED },
};

// Defined in R2Shell.cpp; every view reads it.
extern Theme theme;

// ---- fonts -------------------------------------------------------------------
#define R2_SM  R2_FONT_SM    // 10px, labels and meta
#define R2_MD  R2_FONT_MD    // 12px, body
#define R2_BD  R2_FONT_BD    // 12px bold, names and emphasis
#define R2_LG  R2_FONT_LG    // 16px bold, headings
#define R2_XL  R2_FONT_XL    // 30px bold, the one large reading on a screen

// Symbols in the control range of the display encoding. See tools/rift2/fontgen.py.
#define R2_S_DOT     "\x01"
#define R2_S_RING    "\x02"
#define R2_S_HEART   "\x03"
#define R2_S_DIAMOND "\x04"
#define R2_S_SQUARE  "\x05"
#define R2_S_STAR    "\x06"
#define R2_S_STAR_O  "\x07"
#define R2_S_UP      "\x08"
#define R2_S_DOWN    "\x0B"
#define R2_S_CROSS   "\x0C"
#define R2_S_NOTE    "\x0E"
#define R2_S_SUN     "\x0F"
#define R2_S_CHECK   "\x10"
#define R2_S_WARN    "\x11"
#define R2_S_BKSP    "\x12"
#define R2_S_ENTER   "\x13"
#define R2_S_SPACE   "\x14"
#define R2_S_ELLIP   "\x15"
#define R2_S_TOFU    "\x16"
#define R2_S_BULLET  "\x17"
#define R2_S_ARR_U   "\x18"
#define R2_S_ARR_D   "\x19"
#define R2_S_ARR_R   "\x1A"
#define R2_S_ARR_L   "\x1B"
#define R2_S_TRI_R   "\x1C"
#define R2_S_TRI_L   "\x1D"
#define R2_S_ARR_LR  "\x1E"
#define R2_S_ARR_UD  "\x1F"
#define R2_C_ELLIP   0x15
#define R2_C_TOFU    0x16
#define R2_C_CHECK   0x10

class Gfx {
  uint16_t* _fb = NULL;
  int _w = 0, _h = 0;
  int _cx0 = 0, _cy0 = 0, _cx1 = 0, _cy1 = 0;   // clip, exclusive right/bottom
  bool _red = false;

  // Everything is drawn through this. In the red theme nothing but the red channel
  // may light. The theme's own roles are already pure red and pass straight
  // through; any other colour - an identity hue, a packet type - keeps its order
  // of lightness but is lifted into the top third of the channel, because a dark
  // blue turned faithfully into red is a red nobody can read.
  inline Color map(Color c) const {
    if (!_red || (c & 0x07FF) == 0) return c;
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    uint32_t lum = (r * 54u * 2u + g * 183u + b * 19u * 2u) >> 8;   // 0..63
    return (Color) ((21u + (lum * 10u) / 63u) << 11);
  }

  static inline Color blend(Color bg, Color fg, uint32_t a) {  // a: 0..15
    int br = (bg >> 11) & 31, bgc = (bg >> 5) & 63, bb = bg & 31;
    int fr = (fg >> 11) & 31, fgc = (fg >> 5) & 63, fb = fg & 31;
    int r = br + ((fr - br) * (int) a + 7) / 15;
    int g = bgc + ((fgc - bgc) * (int) a + 7) / 15;
    int b = bb + ((fb - bb) * (int) a + 7) / 15;
    return (Color) ((r << 11) | (g << 5) | b);
  }

 public:
  void attach(uint16_t* fb, int w, int h) { _fb = fb; _w = w; _h = h; unclip(); }
  bool ready() const { return _fb != NULL; }
  int width() const { return _w; }
  int height() const { return _h; }
  uint16_t* buffer() { return _fb; }
  void setRedFilter(bool on) { _red = on; }

  void clip(int x, int y, int w, int h) {
    _cx0 = x < 0 ? 0 : x; _cy0 = y < 0 ? 0 : y;
    _cx1 = x + w > _w ? _w : x + w; _cy1 = y + h > _h ? _h : y + h;
  }
  void clip(const Rect& r) { clip(r.x, r.y, r.w, r.h); }
  void unclip() { _cx0 = 0; _cy0 = 0; _cx1 = _w; _cy1 = _h; }
  Rect getClip() const { Rect r = { (int16_t) _cx0, (int16_t) _cy0, (int16_t) (_cx1 - _cx0), (int16_t) (_cy1 - _cy0) }; return r; }
  // A clip that can only narrow `outer`, for drawing inside somebody else's clip.
  void clipWithin(const Rect& outer, int x, int y, int w, int h) {
    int x0 = x < outer.x ? outer.x : x, y0 = y < outer.y ? outer.y : y;
    int x1 = x + w > outer.right() ? outer.right() : x + w, y1 = y + h > outer.bottom() ? outer.bottom() : y + h;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    _cx0 = x0; _cy0 = y0; _cx1 = x1; _cy1 = y1;
  }

  // ---- solid shapes
  void fill(int x, int y, int w, int h, Color c) {
    if (_fb == NULL) return;
    int x0 = x < _cx0 ? _cx0 : x, y0 = y < _cy0 ? _cy0 : y;
    int x1 = x + w > _cx1 ? _cx1 : x + w, y1 = y + h > _cy1 ? _cy1 : y + h;
    if (x1 <= x0 || y1 <= y0) return;
    c = map(c);
    for (int yy = y0; yy < y1; yy++) {
      uint16_t* p = _fb + yy * _w + x0;
      for (int n = x1 - x0; n > 0; n--) *p++ = c;
    }
  }
  void fill(const Rect& r, Color c) { fill(r.x, r.y, r.w, r.h, c); }
  void clear(Color c) { unclip(); fill(0, 0, _w, _h, c); }
  void hline(int x, int y, int w, Color c) { fill(x, y, w, 1, c); }
  void vline(int x, int y, int h, Color c) { fill(x, y, 1, h, c); }
  void frame(int x, int y, int w, int h, Color c, int t = 1) {
    fill(x, y, w, t, c); fill(x, y + h - t, w, t, c);
    fill(x, y + t, t, h - 2 * t, c); fill(x + w - t, y + t, t, h - 2 * t, c);
  }

  // One blended pixel. a is coverage 0..15.
  inline void px(int x, int y, Color c, uint32_t a) {
    if (x < _cx0 || x >= _cx1 || y < _cy0 || y >= _cy1 || a == 0) return;
    uint16_t* p = _fb + y * _w + x;
    *p = (a >= 15) ? c : blend(*p, c, a);
  }

  // The faultline: a block whose left and/or right edge leans, one pixel for every
  // two rows. That slope is the design's one piece of ornament - it is the cut in
  // the wordmark, the leading edge of a heading, the end of a selection - and it
  // is exactly the slope a 16-level edge can draw with no stepping: alternate rows
  // put half a pixel on the boundary. lean_l / lean_r: +1 leans like '/', -1 like
  // '\', 0 is vertical.
  void slab(int x, int y, int w, int h, Color c, int lean_l, int lean_r) {
    if (_fb == NULL || w <= 0 || h <= 0) return;
    c = map(c);
    for (int r = 0; r < h; r++) {
      int yy = y + r;
      if (yy < _cy0 || yy >= _cy1) continue;
      // offsets in half pixels: for '/', the top row is furthest right
      int hl = lean_l > 0 ? (h - 1 - r) : (lean_l < 0 ? r : 0);
      int hr = lean_r > 0 ? (h - 1 - r) : (lean_r < 0 ? r : 0);
      int xl2 = x * 2 + hl, xr2 = (x + w) * 2 + (lean_r != 0 ? hr - (h - 1) : 0);
      int xl = (xl2 + 1) / 2, xr = xr2 / 2;          // whole pixels inside
      if (xr > xl) {
        int a = xl < _cx0 ? _cx0 : xl, b = xr > _cx1 ? _cx1 : xr;
        uint16_t* p = _fb + yy * _w + a;
        for (int n = b - a; n > 0; n--) *p++ = c;
      }
      if (xl2 & 1) px(xl - 1, yy, c, 8);
      if (xr2 & 1) px(xr, yy, c, 8);
    }
  }

  // ---- text. Strings are display bytes (R2Text.h translates UTF-8 into them);
  // y is the top of the line box, so a row of text at y occupies y..y+font.line.
  static int glyphAdvance(const R2Font& f, uint8_t ch) {
    if (ch < f.first || ch > f.last) return 0;
    return f.glyphs[ch - f.first].adv;
  }

  static int textWidth(const R2Font& f, const char* s, int n = -1) {
    int w = 0;
    for (int i = 0; s[i] != 0 && (n < 0 || i < n); i++) w += glyphAdvance(f, (uint8_t) s[i]);
    return w;
  }

  int glyph(const R2Font& f, int x, int y, uint8_t ch, Color c) {
    if (ch < f.first || ch > f.last) return 0;
    const R2Glyph& g = f.glyphs[ch - f.first];
    if (g.w != 0 && _fb != NULL) {
      const uint8_t* bits = f.bits + g.off;
      int gx = x + g.ox, gy = y + f.ascent - g.oy;
      if (gx < _cx1 && gx + g.w > _cx0 && gy < _cy1 && gy + g.h > _cy0) {
        int k = 0;
        for (int j = 0; j < g.h; j++) {
          int yy = gy + j;
          bool row_in = (yy >= _cy0 && yy < _cy1);
          uint16_t* row = _fb + yy * _w;
          for (int i = 0; i < g.w; i++, k++) {
            if (!row_in) continue;
            uint8_t v = bits[k >> 1];
            uint32_t a = (k & 1) ? (v & 15) : (v >> 4);
            if (a == 0) continue;
            int xx = gx + i;
            if (xx < _cx0 || xx >= _cx1) continue;
            row[xx] = (a == 15) ? c : blend(row[xx], c, a);
          }
        }
      }
    }
    return g.adv;
  }

  // Returns the x after the last glyph.
  int text(const R2Font& f, int x, int y, const char* s, Color c, int n = -1) {
    c = map(c);
    for (int i = 0; s[i] != 0 && (n < 0 || i < n); i++) x += glyph(f, x, y, (uint8_t) s[i], c);
    return x;
  }

  void textRight(const R2Font& f, int x_right, int y, const char* s, Color c) {
    text(f, x_right - textWidth(f, s), y, s, c);
  }
  void textCentre(const R2Font& f, int x_mid, int y, const char* s, Color c) {
    text(f, x_mid - textWidth(f, s) / 2, y, s, c);
  }

  // Draws s in at most max_w pixels, ending in an ellipsis if it had to be cut.
  // Returns the width drawn.
  int textFit(const R2Font& f, int x, int y, int max_w, const char* s, Color c) {
    int full = textWidth(f, s);
    if (full <= max_w) { text(f, x, y, s, c); return full; }
    int ell = glyphAdvance(f, R2_C_ELLIP);
    int w = 0, n = 0;
    while (s[n] != 0) {
      int a = glyphAdvance(f, (uint8_t) s[n]);
      if (w + a + ell > max_w) break;
      w += a; n++;
    }
    while (n > 0 && s[n - 1] == ' ') { n--; w -= glyphAdvance(f, ' '); }
    int end = text(f, x, y, s, c, n);
    if (ell <= max_w) { c = map(c); end += glyph(f, end, y, R2_C_ELLIP, c); }
    return end - x;
  }
  void textFitRight(const R2Font& f, int x_right, int y, int max_w, const char* s, Color c) {
    int full = textWidth(f, s);
    if (full <= max_w) text(f, x_right - full, y, s, c);
    else textFit(f, x_right - max_w, y, max_w, s, c);
  }

  // ---- icons: 4-bit coverage, tinted
  void icon(const R2Icon& ic, int x, int y, Color c) {
    if (_fb == NULL) return;
    c = map(c);
    int k = 0;
    for (int j = 0; j < ic.h; j++) {
      for (int i = 0; i < ic.w; i++, k++) {
        uint8_t v = ic.bits[k >> 1];
        uint32_t a = (k & 1) ? (v & 15) : (v >> 4);
        if (a) px(x + i, y + j, c, a);
      }
    }
  }

  // ---- small parts shared by every screen

  // A label in a filled block: the chip. Returns its width. lean gives it the
  // faultline's leading edge.
  int chip(const R2Font& f, int x, int y, const char* s, Color bg, Color ink, int pad = 4, int lean = 0) {
    int w = textWidth(f, s) + pad * 2 + (lean ? f.line / 2 : 0);
    slab(x, y, w, f.line, bg, lean, 0);
    text(f, x + pad + (lean ? f.line / 2 : 0), y, s, ink);
    return w;
  }

  // The window pattern: a hairline track and a thumb showing which part of a
  // longer list is on screen. Drawn only when there is more than the window.
  void thumb(int x, int y, int len, long first, long total, long view) {
    if (total <= view || total <= 0 || len <= 0) return;
    vline(x, y, len, theme.line);
    long th = (view * len + total / 2) / total;
    if (th < 8) th = 8;
    if (th > len) th = len;
    long ty = (first * len + total / 2) / total;
    if (ty + th > len) ty = len - th;
    if (ty < 0) ty = 0;
    fill(x - 1, y + (int) ty, 3, (int) th, theme.ink);
  }
};

}  // namespace r2
