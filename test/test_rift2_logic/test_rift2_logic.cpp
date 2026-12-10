// RIFT 2's pure logic: text translation, line breaking, the menu's matcher, the
// row-diff that decides what reaches the panel, and the line editor.
//
// These are the parts of ui-rift2 with no display and no mesh in them. The screens
// themselves are exercised by tools/rift2/sim (build.sh --selftest), which drives
// the real views with scripted keys.

#include <gtest/gtest.h>
#include <string.h>

#include "../../examples/companion_radio/ui-rift2/R2Core.h"
#include "../../examples/companion_radio/ui-rift2/R2Flush.h"
// The font tables, in this translation unit: the native env links no ui-rift2 source.
#include "../../examples/companion_radio/ui-rift2/R2FontData.cpp"

namespace r2 {
Theme theme = THEMES[THEME_NIGHT];
void* bigAlloc(size_t n) { return calloc(1, n); }
}

using namespace r2;

static std::string tr(const char* utf8, size_t cap = 256) {
  char out[512];
  translate(out, utf8, cap);
  return std::string(out);
}

// ---- translate

TEST(R2Translate, AsciiPassesThrough) {
  EXPECT_EQ(tr("Hello, #mesh @[TJ] 73!"), "Hello, #mesh @[TJ] 73!");
}

TEST(R2Translate, Latin1IsOneByteEach) {
  // The classic translator knew fourteen accented letters. This is the block.
  EXPECT_EQ(tr("\xC3\xA6\xC3\xB8\xC3\xA5"), "\xE6\xF8\xE5");                 // ae o-slash a-ring
  EXPECT_EQ(tr("\xC3\x86\xC3\x98\xC3\x85"), "\xC6\xD8\xC5");
  EXPECT_EQ(tr("Se\xC3\xB1or caf\xC3\xA9 na\xC3\xAFve"), "Se\xF1or caf\xE9 na\xEFve");
  EXPECT_EQ(tr("\xC3\x9F \xC3\xBE \xC3\xB0 \xC3\xBF"), "\xDF \xFE \xF0 \xFF");
  EXPECT_EQ(tr("20\xC2\xB0""C \xC2\xB1""2"), "20\xB0""C \xB1""2");
}

TEST(R2Translate, Windows1252Extras) {
  EXPECT_EQ(tr("\xE2\x82\xAC""5"), "\x80""5");                                // euro
  EXPECT_EQ(tr("\xC5\xA0\xC5\xA1\xC5\xBD\xC5\xBE"), "\x8A\x9A\x8E\x9E");      // S z with caron
  EXPECT_EQ(tr("a\xE2\x80\x94""b"), "a\x97""b");                              // em dash has a glyph now
  EXPECT_EQ(tr("\xE2\x80\x9Cq\xE2\x80\x9D"), "\x93q\x94");
}

TEST(R2Translate, SymbolsAndEmojiFallback) {
  EXPECT_EQ(tr("\xE2\x9D\xA4"), "\x03");                                      // heart
  EXPECT_EQ(tr("\xE2\x9C\x93"), "\x10");                                      // check
  EXPECT_EQ(tr("\xF0\x9F\x91\x8D"), "+1");                                    // thumbs up, as honest text
  EXPECT_EQ(tr("\xF0\x9F\x98\x80"), ":)");
  EXPECT_EQ(tr("\xE2\x9C\x85"), "\x10");                                      // the classic table's CP437 radical is remapped
  EXPECT_EQ(tr("\xE2\x86\x92"), "\x1A");
}

TEST(R2Translate, UnknownIsOneSquarePerRun) {
  // Two undrawable characters in a row are one square, not two: the square says
  // "something here cannot be drawn", and saying it twice says nothing more.
  EXPECT_EQ(tr("a\xE4\xB8\xAD\xE6\x96\x87""b"), std::string("a") + R2_S_TOFU + "b");
  EXPECT_EQ(tr("\xFF\xFE"), std::string(R2_S_TOFU));                          // malformed
}

TEST(R2Translate, ControlsAndInvisibles) {
  EXPECT_EQ(tr("a\nb\tc\r\nd"), "a b c d");
  EXPECT_EQ(tr("x\xE2\x80\x8By"), "xy");                                      // zero width space
  EXPECT_EQ(tr("a\x01\x02\x7F""b"), "ab");                                    // raw control bytes never reach a glyph slot
}

TEST(R2Translate, NeverOverrunsAndNeverSplits) {
  char out[8];
  memset(out, 'Z', sizeof(out));
  translate(out, "abcdefghijkl", 5);
  EXPECT_STREQ(out, "abcd");
  EXPECT_EQ(out[5], 'Z');
  translate(out, "abc\xF0\x9F\x91\x8D", 5);        // "+1" does not fit after "abc": cut before it, not inside it
  EXPECT_STREQ(out, "abc");
  translate(out, NULL, sizeof(out));
  EXPECT_STREQ(out, "");
}

TEST(R2Translate, EveryOutputByteHasAGlyph) {
  // Whatever goes in, nothing comes out that the body font cannot draw.
  char in[8], out[32];
  for (uint32_t cp = 0x20; cp < 0x3000; cp++) {
    int n = 0;
    if (cp < 0x80) in[n++] = (char) cp;
    else if (cp < 0x800) { in[n++] = (char) (0xC0 | (cp >> 6)); in[n++] = (char) (0x80 | (cp & 0x3F)); }
    else { in[n++] = (char) (0xE0 | (cp >> 12)); in[n++] = (char) (0x80 | ((cp >> 6) & 0x3F)); in[n++] = (char) (0x80 | (cp & 0x3F)); }
    in[n] = 0;
    translate(out, in, sizeof(out));
    for (const char* p = out; *p; p++) {
      uint8_t b = (uint8_t) *p;
      ASSERT_GE(b, R2_FONT_MD.first) << "code point " << cp;
      if (b == ' ') continue;
      const R2Glyph& g = R2_FONT_MD.glyphs[b - R2_FONT_MD.first];
      EXPECT_GT(g.adv, 0) << "code point " << cp << " -> byte " << (int) b << " has no glyph";
    }
  }
}

// ---- wrapping

TEST(R2Wrap, BreaksAtSpacesWithinWidth) {
  const char* s = "Sitter pa hassleraasen naa.. skrudd opp i taarn";
  int pos = 0, lines = 0;
  while (s[pos]) {
    int next = 0;
    int take = wrapLine(R2_MD, s + pos, 120, &next);
    ASSERT_GT(next, 0);
    EXPECT_LE(Gfx::textWidth(R2_MD, s + pos, take), 120);
    if (s[pos + next] != 0) EXPECT_NE(s[pos + take - 1], ' ');                // no trailing space on a line
    pos += next;
    lines++;
    ASSERT_LT(lines, 20);
  }
  EXPECT_EQ(lines, wrapCount(R2_MD, s, 120));
  EXPECT_GE(lines, 2);
}

TEST(R2Wrap, LongTokenIsSplitNotLost) {
  const char* s = "q83hT0mVb1yC5sXwLr2JkQq83hT0mVb1yC5sXwLr2JkQ==";
  int pos = 0, total = 0;
  while (s[pos]) {
    int next = 0;
    int take = wrapLine(R2_MD, s + pos, 60, &next);
    ASSERT_GT(next, 0);
    EXPECT_LE(Gfx::textWidth(R2_MD, s + pos, take), 60);
    total += take;
    pos += next;
  }
  EXPECT_EQ(total, (int) strlen(s));                                          // every character on some line
}

TEST(R2Wrap, EmptyAndFits) {
  int next = 99;
  EXPECT_EQ(wrapLine(R2_MD, "", 100, &next), 0);
  EXPECT_EQ(next, 0);
  EXPECT_EQ(wrapCount(R2_MD, "", 100), 1);
  EXPECT_EQ(wrapCount(R2_MD, "kort", 300), 1);
  // a narrower first line pushes text down, never off
  EXPECT_GE(wrapCount(R2_MD, "en to tre fire fem seks", 80, 60), wrapCount(R2_MD, "en to tre fire fem seks", 80, 0));
}

TEST(R2Wrap, TabularDigits) {
  // A column of numbers must not shimmer as its digits change.
  int w = Gfx::glyphAdvance(R2_MD, '0');
  for (char c = '1'; c <= '9'; c++) EXPECT_EQ(Gfx::glyphAdvance(R2_MD, (uint8_t) c), w);
  EXPECT_EQ(Gfx::textWidth(R2_SM, "11:11"), Gfx::textWidth(R2_SM, "08:48"));
}

// ---- the menu's matcher

TEST(R2Fuzzy, EmptyQueryMatchesEverything) {
  EXPECT_GT(fuzzyScore("Advert to neighbours", ""), 0);
}

TEST(R2Fuzzy, InOrderCaseBlind) {
  EXPECT_GT(fuzzyScore("Advert to neighbours", "adv"), 0);
  EXPECT_GT(fuzzyScore("Advert to neighbours", "ANB"), 0);
  EXPECT_EQ(fuzzyScore("Advert to neighbours", "xyz"), 0);
  EXPECT_EQ(fuzzyScore("Advert", "tda"), 0);                                  // order matters
  EXPECT_EQ(fuzzyScore("Home", "homes"), 0);
}

TEST(R2Fuzzy, PrefixBeatsWordStartBeatsScatter) {
  int prefix = fuzzyScore("Theme: night / day / red", "th");
  int word = fuzzyScore("Go to the mesh", "th");
  int scatter = fuzzyScore("Set the clock", "sc");
  int scatter2 = fuzzyScore("Diagnostics", "sc");
  EXPECT_GT(prefix, word);
  EXPECT_GT(scatter, scatter2);
  EXPECT_GT(fuzzyScore("Mesh - nodes and routes", "mesh"), fuzzyScore("Advert to the whole mesh", "mesh"));
}

// ---- the row diff

TEST(R2Flush, UnchangedFrameSendsNothing) {
  static uint16_t f[320 * 240];
  static uint32_t h[240];
  RowSpan sp[12];
  int rows = -1;
  memset(f, 0x55, sizeof(f));
  EXPECT_EQ(flushDiff(f, 320, 240, h, true, 6, sp, 12, &rows), 1);
  EXPECT_EQ(rows, 240);
  EXPECT_EQ(flushDiff(f, 320, 240, h, false, 6, sp, 12, &rows), 0);
  EXPECT_EQ(rows, 0);
}

TEST(R2Flush, OnePixelIsOneRow) {
  static uint16_t f[320 * 240];
  static uint32_t h[240];
  RowSpan sp[12];
  int rows = 0;
  memset(f, 0, sizeof(f));
  flushDiff(f, 320, 240, h, true, 6, sp, 12, &rows);
  for (int x : { 0, 1, 159, 318, 319 }) {
    f[57 * 320 + x] ^= 0x0001;                                                // the smallest change there is
    ASSERT_EQ(flushDiff(f, 320, 240, h, false, 6, sp, 12, &rows), 1) << "x=" << x;
    EXPECT_EQ(sp[0].y0, 57);
    EXPECT_EQ(sp[0].y1, 58);
    EXPECT_EQ(rows, 1);
  }
}

TEST(R2Flush, MovedPixelsWithinARowAreSeen) {
  // A hash that only summed a row would miss two pixels swapping places.
  static uint16_t f[320 * 240];
  static uint32_t h[240];
  RowSpan sp[12];
  int rows = 0;
  memset(f, 0, sizeof(f));
  f[10] = 0xFFFF;
  flushDiff(f, 320, 240, h, true, 6, sp, 12, &rows);
  f[10] = 0; f[11] = 0xFFFF;
  EXPECT_EQ(flushDiff(f, 320, 240, h, false, 6, sp, 12, &rows), 1);
}

TEST(R2Flush, NearRunsMergeFarRunsDoNot) {
  static uint16_t f[320 * 240];
  static uint32_t h[240];
  RowSpan sp[12];
  int rows = 0;
  memset(f, 0, sizeof(f));
  flushDiff(f, 320, 240, h, true, 6, sp, 12, &rows);
  f[20 * 320] = 1; f[24 * 320] = 1;              // three clean rows between: one transfer
  f[40 * 320] = 1;                               // fifteen: its own
  ASSERT_EQ(flushDiff(f, 320, 240, h, false, 6, sp, 12, &rows), 2);
  EXPECT_EQ(sp[0].y0, 20); EXPECT_EQ(sp[0].y1, 25);
  EXPECT_EQ(sp[1].y0, 40); EXPECT_EQ(sp[1].y1, 41);
  EXPECT_EQ(rows, 6);
}

TEST(R2Flush, NeverMoreSpansThanRoom) {
  static uint16_t f[320 * 240];
  static uint32_t h[240];
  RowSpan sp[4];
  int rows = 0;
  memset(f, 0, sizeof(f));
  flushDiff(f, 320, 240, h, true, 6, sp, 4, &rows);
  for (int y = 0; y < 240; y += 12) f[y * 320] = 7;     // twenty separate runs
  int n = flushDiff(f, 320, 240, h, false, 6, sp, 4, &rows);
  EXPECT_LE(n, 4);
  // every changed row is inside some span, even when runs had to be joined
  for (int y = 0; y < 240; y += 12) {
    bool covered = false;
    for (int i = 0; i < n; i++) if (y >= sp[i].y0 && y < sp[i].y1) covered = true;
    EXPECT_TRUE(covered) << "row " << y;
  }
}

// ---- the line editor

TEST(R2Field, TypesDeletesAndReportsEmpty) {
  Field f;
  f.set("", 10);
  EXPECT_TRUE(f.key('a', 1000));
  EXPECT_TRUE(f.key('b', 2000));
  EXPECT_STREQ(f.buf, "ab");
  EXPECT_TRUE(f.key(K_BACK, 3000));
  EXPECT_TRUE(f.key(K_BACK, 3100));
  EXPECT_TRUE(f.empty());
  // nothing left: the caller gives BACKSPACE its other meaning
  EXPECT_FALSE(f.key(K_BACK, 3200));
  // and on an empty line the roll is not an edit either
  EXPECT_FALSE(f.key(K_LEFT, 3300));
  EXPECT_FALSE(f.key(K_RIGHT, 3400));
}

TEST(R2Field, CaretMovesByCharacterNotByte) {
  Field f;
  f.set("a\xC3\xB8""b", 20);                      // a, o-slash, b
  EXPECT_EQ(f.caret, 4);
  f.left();  EXPECT_EQ(f.caret, 3);
  f.left();  EXPECT_EQ(f.caret, 1);               // over both bytes of the o-slash
  f.right(); EXPECT_EQ(f.caret, 3);
  EXPECT_TRUE(f.erase());                         // takes the whole o-slash
  EXPECT_STREQ(f.buf, "ab");
  EXPECT_EQ(f.caret, 1);
  EXPECT_TRUE(f.insert("\xC3\xA5"));
  EXPECT_STREQ(f.buf, "a\xC3\xA5""b");
  f.left(); f.left();
  EXPECT_FALSE(f.erase());                        // nothing before the caret
}

TEST(R2Field, CapacityIsBytesAndNeverSplits) {
  Field f;
  f.set("", 3);
  EXPECT_TRUE(f.insert("ab"));
  EXPECT_FALSE(f.insert("\xC3\xB8"));             // two bytes into one byte of room: refused whole
  EXPECT_STREQ(f.buf, "ab");
  EXPECT_TRUE(f.key('c', 100));
  EXPECT_TRUE(f.key('d', 200));                   // swallowed: an edit key, even though nothing fits
  EXPECT_STREQ(f.buf, "abc");
  f.set("abcdefgh", 4);                           // an initial value longer than the field is cut to it
  EXPECT_EQ(f.len, 4);
}

TEST(R2Field, NordicNeedsTwoQuickTapsAndTwoLetters) {
  Field f;
  f.set("", 20);
  f.nordic = true;
  f.key('a', 1000); f.key('a', 1200);
  EXPECT_EQ(f.nordic_req, 'a');
  f.nordic_req = 0;
  f.key('a', 5000); f.key('a', 5900);             // too slow: two letters
  EXPECT_EQ(f.nordic_req, 0);
  // The classic bug: a, backspace, a opened the picker over a line holding one a,
  // and choosing a form deleted the letter before it.
  f.set("Hei", 20); f.nordic = true;
  f.key('a', 9000); f.key(K_BACK, 9100); f.key('a', 9200);
  EXPECT_EQ(f.nordic_req, 0);
  EXPECT_STREQ(f.buf, "Heia");
  // and with the flag off it never asks
  Field g;
  g.set("", 20);
  g.key('o', 100); g.key('o', 200);
  EXPECT_EQ(g.nordic_req, 0);
}

// ---- a cursor in a list

TEST(R2ListNav, StaysInsideAndFollowsItsWindow) {
  ListNav n;
  for (int i = 0; i < 30; i++) n.key(K_DOWN, 10);
  EXPECT_EQ(n.sel, 9);                            // no wrap: this is a position
  n.window(10, 4);
  EXPECT_EQ(n.top, 6);
  for (int i = 0; i < 30; i++) n.key(K_UP, 10);
  EXPECT_EQ(n.sel, 0);
  n.window(10, 4);
  EXPECT_EQ(n.top, 0);
  // the list shrank under the cursor
  n.sel = 9;
  n.window(3, 4);
  EXPECT_EQ(n.sel, 2);
  EXPECT_EQ(n.top, 0);
  n.window(0, 4);
  EXPECT_EQ(n.sel, 0);
}

TEST(R2ListNav, HitTestsTheRowsThatWereDrawn) {
  ListNav n;
  n.sel = 5; n.window(20, 4);                     // rows 2..5 on screen
  EXPECT_EQ(n.hit(100, 100, 16, 20, 4), n.top);
  EXPECT_EQ(n.hit(100 + 16 * 3 + 15, 100, 16, 20, 4), n.top + 3);
  EXPECT_EQ(n.hit(100 + 16 * 4, 100, 16, 20, 4), -1);      // below the window
  EXPECT_EQ(n.hit(99, 100, 16, 20, 4), -1);                // above it
  EXPECT_EQ(n.hit(100 + 16 * 2, 100, 16, 2, 4), -1);       // past the end of a short list
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
