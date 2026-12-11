#pragma once

// Text for RIFT 2: UTF-8 in, display bytes out, and line breaking by measured width.
//
// The display encoding is one byte a glyph: ASCII, Windows-1252 in 0x80-0x9F,
// Latin-1 in 0xA0-0xFF, and symbols in the control range (R2Gfx.h names them).
// The classic UI drew a CP437 cell font and could show fourteen accented letters;
// anything else became a block. Here the whole Latin-1 block is real, so Spanish,
// French, German, Icelandic and Portuguese names read as themselves.
//
// What still cannot be drawn is drawn as R2_C_TOFU, a hollow square, once per run:
// a block that admits it cannot draw the thing beats a shape that looks like it
// means something. Emoji go through riftEmojiToText() first, which is the tested
// table the classic UI built ("+1", ":)", a heart) - its CP437 codes are remapped
// here rather than the table being copied.
//
// Pure functions, no display: test/test_rift2_logic covers them.

#include <stdint.h>
#include <string.h>
#include "../ui-rift/RiftLogic.h"
#include "R2Gfx.h"

namespace r2 {

// Windows-1252's 0x80-0x9F, by code point. Zero where 1252 has no character.
static inline uint8_t cp1252High(uint32_t cp) {
  switch (cp) {
    case 0x20AC: return 0x80; case 0x201A: return 0x82; case 0x0192: return 0x83;
    case 0x201E: return 0x84; case 0x2026: return 0x85; case 0x2020: return 0x86;
    case 0x2021: return 0x87; case 0x02C6: return 0x88; case 0x2030: return 0x89;
    case 0x0160: return 0x8A; case 0x2039: return 0x8B; case 0x0152: return 0x8C;
    case 0x017D: return 0x8E; case 0x2018: return 0x91; case 0x2019: return 0x92;
    case 0x201C: return 0x93; case 0x201D: return 0x94; case 0x2022: return 0x95;
    case 0x2013: return 0x96; case 0x2014: return 0x97; case 0x02DC: return 0x98;
    case 0x2122: return 0x99; case 0x0161: return 0x9A; case 0x203A: return 0x9B;
    case 0x0153: return 0x9C; case 0x017E: return 0x9E; case 0x0178: return 0x9F;
  }
  return 0;
}

// Symbols with a glyph of their own in the control range.
static inline uint8_t symbolByte(uint32_t cp) {
  switch (cp) {
    case 0x25CF: return 0x01; case 0x25CB: return 0x02;
    case 0x2665: case 0x2764: return 0x03;
    case 0x2666: case 0x25C6: return 0x04;
    case 0x25A0: return 0x05; case 0x2605: return 0x06; case 0x2606: return 0x07;
    case 0x25B2: return 0x08; case 0x25BC: return 0x0B;
    case 0x266A: case 0x266B: return 0x0E;
    case 0x2600: case 0x263C: return 0x0F;
    case 0x2713: case 0x2714: case 0x2705: return 0x10;
    case 0x26A0: return 0x11;
    case 0x2191: case 0x2B06: return 0x18; case 0x2193: case 0x2B07: return 0x19;
    case 0x2192: case 0x27A1: return 0x1A; case 0x2190: case 0x2B05: return 0x1B;
    case 0x2194: return 0x1E; case 0x2195: return 0x1F;
  }
  if (cp >= 0x1F493 && cp <= 0x1F49F) return 0x03;   // the coloured hearts
  if (cp == 0x1F3B5 || cp == 0x1F3B6) return 0x0E;   // musical notes
  if (cp == 0x1F31E) return 0x0F;                    // sun with face
  return 0;
}

// UTF-8 to display bytes. dest always ends up terminated; text that does not fit
// is cut at a glyph boundary, never inside one.
static inline void translate(char* dest, const char* src, size_t dest_size) {
  if (dest == NULL || dest_size == 0) return;
  size_t j = 0;
  bool last_tofu = false;
  if (src == NULL) { dest[0] = 0; return; }

  for (size_t i = 0; src[i] != 0; ) {
    unsigned char c = (unsigned char) src[i];
    if (c >= 32 && c <= 126) {
      if (j + 1 >= dest_size) break;
      dest[j++] = (char) c; last_tofu = false; i++;
      continue;
    }
    uint32_t cp = 0;
    int used = riftUtf8Decode(&src[i], &cp);
    if (used == 0) {                       // malformed: one square, one byte
      if (j + 1 >= dest_size) break;
      if (!last_tofu) { dest[j++] = (char) R2_C_TOFU; last_tofu = true; }
      i++;
      continue;
    }
    i += (size_t) used;

    if (cp == '\n' || cp == '\r' || cp == '\t') {
      if (j > 0 && dest[j - 1] != ' ') {
        if (j + 1 >= dest_size) break;
        dest[j++] = ' '; last_tofu = false;
      }
      continue;
    }
    if (cp < 32 || cp == 127) continue;
    if (riftIsInvisibleCodePoint(cp)) continue;

    uint8_t b = 0;
    if (cp == 0x00A0) b = ' ';
    else if (cp >= 0x00A1 && cp <= 0x00FF) b = (uint8_t) cp;
    else if ((b = symbolByte(cp)) != 0) { }
    else b = cp1252High(cp);
    if (b != 0) {
      if (j + 1 >= dest_size) break;
      dest[j++] = (char) b; last_tofu = false;
      continue;
    }

    // The classic table: emoji as short honest text. Its outputs are CP437 for a
    // CP437 font, so the few non-ASCII codes it emits are moved to this encoding.
    const char* t = riftEmojiToText(cp);
    if (t != NULL) {
      size_t n = strlen(t);
      if (j + n >= dest_size) break;
      for (size_t k = 0; k < n; k++) {
        unsigned char e = (unsigned char) t[k];
        if (e == 0xFB) e = R2_C_CHECK;     // CP437 radical used as a check mark
        else if (e == 0x05 || e == 0x06) e = 0x04;   // club, spade: no glyph, a diamond
        dest[j++] = (char) e;
      }
      last_tofu = false;
      continue;
    }

    if (j + 1 >= dest_size) break;
    if (!last_tofu) { dest[j++] = (char) R2_C_TOFU; last_tofu = true; }
  }
  dest[j] = 0;
}

// How many bytes of s make the next line at most max_w pixels wide. Breaks after
// the last space that fits; a single token wider than the line is split where it
// has to be. *next is where the following line starts (past the break space).
// Returns 0 only for an empty string.
static inline int wrapLine(const R2Font& f, const char* s, int max_w, int* next) {
  int w = 0, i = 0, last_space = -1;
  while (s[i] != 0) {
    int a = Gfx::glyphAdvance(f, (uint8_t) s[i]);
    if (w + a > max_w && i > 0) break;
    if (s[i] == ' ') last_space = i;
    w += a; i++;
  }
  if (s[i] == 0) { if (next) *next = i; return i; }
  int take = i;
  if (s[i] == ' ') take = i;                         // the break lands on a space
  else if (last_space > 0) take = last_space;        // back to the last word end
  int n = take;
  while (s[n] == ' ') n++;                           // swallow the break space(s)
  if (n == 0) n = take = (i > 0 ? i : 1);
  if (next) *next = n;
  return take;
}

// Number of lines s needs at max_w, where the first line is narrower by
// first_indent (something else is drawn at the start of it).
static inline int wrapCount(const R2Font& f, const char* s, int max_w, int first_indent = 0) {
  int lines = 0, pos = 0;
  while (s[pos] != 0) {
    int next = 0;
    wrapLine(f, s + pos, lines == 0 ? max_w - first_indent : max_w, &next);
    if (next <= 0) break;
    pos += next;
    lines++;
  }
  return lines == 0 ? 1 : lines;
}

// Draws s wrapped; returns the number of lines drawn. max_lines 0 = all.
static inline int wrapDraw(Gfx& g, const R2Font& f, int x, int y, int max_w, const char* s,
                           Color c, int pitch, int first_indent = 0, int max_lines = 0) {
  int lines = 0, pos = 0;
  while (s[pos] != 0 && (max_lines <= 0 || lines < max_lines)) {
    int next = 0;
    int ind = lines == 0 ? first_indent : 0;
    int take = wrapLine(f, s + pos, max_w - ind, &next);
    if (next <= 0) break;
    g.text(f, x + ind, y + lines * pitch, s + pos, c, take);
    pos += next;
    lines++;
  }
  return lines;
}

// The palette's matcher: every character of q appears in hay, in order, ignoring
// case. Returns 0 for no match, otherwise a score where a higher number is a
// better match - a prefix beats a word start, which beats a scattered match.
static inline int fuzzyScore(const char* hay, const char* q) {
  if (q == NULL || q[0] == 0) return 1;
  if (hay == NULL) return 0;
  int score = 0, hi = 0, run = 0;
  bool first = true;
  for (int qi = 0; q[qi] != 0; qi++) {
    char want = riftFoldAscii(q[qi]);
    if (want == ' ') continue;
    bool found = false;
    for (; hay[hi] != 0; hi++) {
      if (riftFoldAscii(hay[hi]) != want) { run = 0; continue; }
      int s = 1;
      if (hi == 0) s += 8;                                   // start of the label
      else if (hay[hi - 1] == ' ' || hay[hi - 1] == '#' || hay[hi - 1] == '-') s += 4;   // start of a word
      if (run > 0) s += 3;                                   // continues a run
      if (first && hi == 0) s += 4;
      score += s;
      run++; hi++; found = true;
      break;
    }
    if (!found) return 0;
    first = false;
  }
  return score;
}

}  // namespace r2
