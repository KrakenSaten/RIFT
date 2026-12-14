#pragma once

// RIFT 2 shell: the things every screen is made of.
//
// One grammar, everywhere (design/rift2/INTERACTION.md has the reasoning):
//
//   roll up / down     move through what is in front of you
//   roll left / right  the sibling of where you are - the next space at the top
//                      level, the next conversation inside one - or the caret
//                      while a line holds text
//   click / ENTER      act on the focused thing; send, when a line holds text
//   BACKSPACE          delete; with nothing to delete, one level back
//   SPACE              with nothing typed: the menu - this screen's actions first,
//                      then everything else on the device, filtered as you type
//   any other key      goes where text goes: the compose line, or the list's filter
//
// The legend along the bottom edge names the keys that do something right now, and
// each entry is also a touch target. A screen never explains its keys in prose.
//
// A View is a destination. A Sheet is a View drawn over one that owns input until
// it closes. Neither allocates: every instance exists for the life of the device.

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <new>
#include "R2Gfx.h"
#include "R2Text.h"
#include "R2Model.h"

namespace r2 {

// One instance of T for the life of the device, built in bigAlloc() memory.
template <class T> static inline T* makeBig() { return new (bigAlloc(sizeof(T))) T(); }

// ---- keys: the codes the input drivers already produce, named once
enum : uint8_t {
  K_BACK  = 8,
  K_ENTER = 13,
  K_ESC   = 27,
  K_SPACE = 32,
  K_LEFT  = 0xB4,
  K_UP    = 0xB5,
  K_DOWN  = 0xB6,
  K_RIGHT = 0xB7,
  K_MENU  = 0xF3,   // long press on the trackball: the menu without the keyboard
  K_HOME  = 0xF0,   // double click: back to HOME from anywhere
};

static inline bool isPrintable(uint8_t k) { return k >= 32 && k < 127; }

// ---- layout: the three bands
enum {
  SCREEN_W  = 320,
  SCREEN_H  = 240,
  STRIP_H   = 18,                         // status strip, top
  LEGEND_H  = 16,                         // key legend, bottom
  BODY_Y    = STRIP_H,
  BODY_H    = SCREEN_H - STRIP_H - LEGEND_H,
  ROW_H     = 16,                         // a list row
  LINE_H    = 15,                         // a line of running text
  PAD       = 6,                          // left and right margin of body text
};

// ---- the legend
struct LegendItem {
  uint8_t key;          // the key this stands for and injects when tapped
  const char* cap;      // what is drawn in the keycap
  const char* label;
};

struct Legend {
  LegendItem item[5];
  int n = 0;
  void add(uint8_t key, const char* cap, const char* label) {
    if (n < 5) { item[n].key = key; item[n].cap = cap; item[n].label = label; n++; }
  }
  void enter(const char* label) { add(K_ENTER, R2_S_ENTER, label); }
  void back(const char* label = "Back") { add(K_BACK, R2_S_BKSP, label); }
  void menu(const char* label = "Menu") { add(K_SPACE, R2_S_SPACE, label); }
  void letter(char c, const char* cap, const char* label) { add((uint8_t) c, cap, label); }
};

// ---- commands a view offers to the menu
struct CmdSink {
  struct Cmd { char label[40]; char hint[14]; int id; bool danger; };
  Cmd cmd[14];
  int n = 0;
  void add(int id, const char* label, const char* hint = "", bool danger = false) {
    if (n >= 14) return;
    snprintf(cmd[n].label, sizeof(cmd[n].label), "%s", label);
    snprintf(cmd[n].hint, sizeof(cmd[n].hint), "%s", hint);
    cmd[n].id = id; cmd[n].danger = danger; n++;
  }
};

struct Field;

class View {
 public:
  virtual ~View() { }
  virtual const char* title() { return ""; }
  // Real navigation only - a sheet opening over a view is not leaving it. That
  // rule cost the classic UI two shipped bugs before it was written down; here it
  // is structural, because a sheet is never the current view.
  virtual void onEnter() { }
  virtual void onLeave() { }
  // Draw into r. Returns milliseconds until this wants drawing again.
  virtual int render(Gfx& g, const Rect& r) = 0;
  // false hands the key to the shell: left/right change space, BACKSPACE goes
  // back, SPACE opens the menu.
  virtual bool key(uint8_t k) { (void) k; return false; }
  virtual bool tap(int x, int y) { (void) x; (void) y; return false; }
  virtual bool drag(int dy) { (void) dy; return false; }
  virtual void legend(Legend& l) { (void) l; }
  virtual void commands(CmdSink& s) { (void) s; }
  virtual void command(int id) { (void) id; }
  // The line being typed into, if there is one: SPACE is then a character, and
  // the Nordic picker knows where to put what it is given.
  virtual Field* field() { return NULL; }
  virtual void tick() { }
};

class Sheet : public View {
 public:
  // Where the sheet wants to sit. The shell clears it, frames it and titles it.
  virtual Rect bounds() { Rect r = { 10, BODY_Y + 10, SCREEN_W - 20, BODY_H - 20 }; return r; }
  virtual void onClose() { }
  // A tap beside a sheet puts it away - unless it holds something that cannot be
  // got back: text being typed, or a key that is shown once.
  virtual bool tapOutsideCloses() { return true; }
};

// ---- a line of text being edited
//
// One editor for every field on the device: the compose line, a node name, a key
// being pasted, a password. It holds UTF-8, because that is what goes on the air,
// and it has a caret, which the classic compose line did not - a typo forty
// characters back cost forty backspaces.
#define R2_FIELD_MAX 160

struct Field {
  char buf[R2_FIELD_MAX + 1];
  int len = 0;
  int caret = 0;
  int cap = R2_FIELD_MAX;
  bool mask = false;        // drawn as dots: a password, on the most public part of the device
  bool nordic = false;      // a double-tapped vowel offers its Nordic forms
  char nordic_req = 0;      // set by key(): the shell opens the picker and clears it
  char last_key = 0;
  uint32_t last_ms = 0;

  void set(const char* s, int capacity) {
    cap = capacity < R2_FIELD_MAX ? capacity : R2_FIELD_MAX;
    snprintf(buf, sizeof(buf), "%s", s ? s : "");
    len = (int) strlen(buf);
    if (len > cap) { len = cap; buf[len] = 0; }
    caret = len;
    last_key = 0; last_ms = 0; nordic_req = 0;
  }
  void clear() { memset(buf, 0, sizeof(buf)); len = 0; caret = 0; last_key = 0; last_ms = 0; nordic_req = 0; }
  bool empty() const { return len == 0; }

  // Insert UTF-8 at the caret. False if it does not fit - the caller says so
  // rather than dropping a character somebody chose deliberately.
  bool insert(const char* s) {
    int n = (int) strlen(s);
    if (n <= 0 || len + n > cap) return false;
    memmove(buf + caret + n, buf + caret, (size_t) (len - caret + 1));
    memcpy(buf + caret, s, (size_t) n);
    len += n; caret += n;
    return true;
  }
  // Remove the whole code point before the caret, never half of one: a dangling
  // lead byte is not valid UTF-8 and would go on the air.
  bool erase() {
    if (caret <= 0) return false;
    int p = caret - 1;
    while (p > 0 && ((unsigned char) buf[p] & 0xC0) == 0x80) p--;
    memmove(buf + p, buf + caret, (size_t) (len - caret + 1));
    len -= caret - p; caret = p;
    return true;
  }
  void left()  { if (caret > 0) { caret--; while (caret > 0 && ((unsigned char) buf[caret] & 0xC0) == 0x80) caret--; } }
  void right() { if (caret < len) { caret++; while (caret < len && ((unsigned char) buf[caret] & 0xC0) == 0x80) caret++; } }

  // True if the key was an edit. BACKSPACE on an empty line and left/right on an
  // empty line are not, so the caller can give them their other meaning.
  bool key(uint8_t k, uint32_t now_ms) {
    if (k == K_BACK) { last_key = 0; return erase(); }
    if (k == K_LEFT)  { if (len == 0) return false; left(); return true; }
    if (k == K_RIGHT) { if (len == 0) return false; right(); return true; }
    if (!isPrintable(k)) return false;
    char s[2] = { (char) k, 0 };
    if (!insert(s)) return true;      // full: swallowed, the counter shows why
    // Two presses of one vowel inside the window. This keyboard reports a press
    // once and nothing while it is held, so a long press cannot exist; the pair
    // is checked in the buffer too, so the picker never replaces a letter that
    // is not there (classic: "Hei" + a, backspace, a produced "Heae").
    if (nordic && k == (uint8_t) last_key && last_ms != 0 && now_ms - last_ms <= 400
        && caret >= 2 && buf[caret - 2] == (char) k) {
      nordic_req = (char) k;
      last_key = 0; last_ms = 0;
    } else {
      last_key = (char) k; last_ms = now_ms ? now_ms : 1;
    }
    return true;
  }
};

// Draws a field on one line, scrolled so the caret is in view. Returns nothing;
// the caller owns the box around it.
void drawFieldLine(Gfx& g, const R2Font& f, int x, int y, int w, const Field& fld, Color ink, bool focus);

// ---- a cursor in a list
struct ListNav {
  int sel = 0;
  int top = 0;
  int residual = 0;      // finger travel not yet worth a row

  void reset() { sel = 0; top = 0; residual = 0; }
  // Not wrapped: this is a position, and jumping from the last row to the first
  // reads as the list having moved rather than the cursor.
  bool key(uint8_t k, int count) {
    if (k == K_UP)   { if (sel > 0) sel--; return true; }
    if (k == K_DOWN) { if (sel + 1 < count) sel++; return true; }
    return false;
  }
  // Keep the selection inside a window of `rows`; call before drawing.
  void window(int count, int rows) {
    if (sel >= count) sel = count > 0 ? count - 1 : 0;
    if (sel < 0) sel = 0;
    if (sel < top) top = sel;
    if (sel >= top + rows) top = sel - rows + 1;
    if (top > count - rows) top = count - rows;
    if (top < 0) top = 0;
  }
  bool drag(int dy, int count) {
    int steps = riftDragSteps(&residual, dy, RIFT_DRAG_PITCH);
    if (steps == 0 || count <= 0) return false;
    int n = sel + steps;
    if (n < 0) n = 0;
    if (n >= count) n = count - 1;
    if (n == sel) return false;
    sel = n;
    return true;
  }
  // Which row a tap at y landed on, or -1.
  int hit(int y, int y0, int pitch, int count, int rows) const {
    if (y < y0) return -1;
    int i = top + (y - y0) / pitch;
    if (i >= count || i >= top + rows) return -1;
    return i;
  }
};

// The focused row: the one fill on the screen that means "this one".
void drawSelection(Gfx& g, int x, int y, int w, int h);
// A heading inside a body: small caps on a rule.
void drawSection(Gfx& g, int x, int y, int w, const char* label);
// "label ......... value" on one row. tone: 0 plain, 1 ok, 2 warn.
void drawPair(Gfx& g, int x, int y, int w, const char* label, const char* value, bool selected, int tone = 0);
// An empty state: what is empty, and what to do about it.
void drawEmpty(Gfx& g, const Rect& r, const char* what, const char* then);

// ---- toasts
enum { TOAST_INFO = 0, TOAST_OK = 1, TOAST_WARN = 2 };

// ---- the four spaces
enum { SPACE_HOME = 0, SPACE_MESH = 1, SPACE_SCAN = 2, SPACE_SYSTEM = 3, SPACE_COUNT = 4 };

// ---- generic sheets
typedef void (*MenuFn)(void* ctx, int id);
typedef void (*ConfirmFn)(void* ctx, bool yes);
// Return true to close the field; false keeps it open (and should say why).
typedef bool (*InputFn)(void* ctx, const char* text);

struct MenuItem { const char* label; int id; const char* hint; bool danger; };

class Shell {
 public:
  void begin(Gfx* g);
  Gfx& gfx() { return *_g; }

  // navigation
  void go(int space);
  void push(View* v);
  void pop();
  void home();
  int space() const { return _space; }
  View* current() { return _depth > 0 ? _stack[_depth - 1] : _root[_space]; }
  int depth() const { return _depth; }
  void setRoot(int space, View* v) { _root[space] = v; }

  // sheets: one at a time, with one more allowed on top (a confirm over a menu)
  void open(Sheet* s);
  void close();
  // Take one particular sheet away wherever it sits: a field that has opened
  // something over itself is no longer the top of the stack when it is done.
  void remove(Sheet* s);
  Sheet* sheet() { return _sheets > 0 ? _sheet[_sheets - 1] : NULL; }
  bool sheetUp() const { return _sheets > 0; }

  void menu(const char* title, const MenuItem* items, int n, MenuFn fn, void* ctx);
  // `lead` replaces the loss warning for a confirmation that loses nothing - a
  // restart into the other network - so CANNOT BE UNDONE keeps meaning exactly that.
  void confirm(const char* title, const char* const* lines, int n_lines,
               const char* safe, const char* danger, ConfirmFn fn, void* ctx, const char* lead = NULL);
  void input(const char* title, const char* hint, const char* initial, int cap, bool mask,
             InputFn fn, void* ctx, bool nordic = false);
  void info(const char* title, const char* const* lines, int n_lines);
  void palette();

  // feedback. A toast takes the status strip for a moment and never takes input.
  void toast(const char* text, int ms = 1500, int kind = TOAST_INFO);
  void banner(const char* who, const char* text, Color who_col);

  // input, from the task
  void key(uint8_t k);
  void tap(int x, int y);
  bool drag(int dy);
  void tick();

  // drawing. Returns milliseconds until the next frame is wanted.
  int render();
  void invalidate() { _dirty = true; }
  bool takeDirty() { bool d = _dirty; _dirty = false; return d; }

  // global commands, shared by the menu and anything else that wants one
  void run(int cmd);
  void applyTheme(int id);

  // the nordic picker asks for the field under the current view
  Field* activeField();

 private:
  Gfx* _g = NULL;
  View* _root[SPACE_COUNT] = { NULL, NULL, NULL, NULL };
  View* _stack[6];
  int _depth = 0;
  int _space = SPACE_HOME;
  Sheet* _sheet[3];
  int _sheets = 0;
  bool _dirty = true;

  char _toast[72] = "";
  char _toast_who[28] = "";
  Color _toast_who_col = 0;
  int _toast_kind = TOAST_INFO;
  uint32_t _toast_until = 0;

  Legend _legend;
  int _legend_x0[5], _legend_x1[5];
  int _tab_x0[SPACE_COUNT], _tab_x1[SPACE_COUNT];

  void drawStrip(Gfx& g);
  void drawLegend(Gfx& g);
  void drawSheetFrame(Gfx& g, Sheet* s, const Rect& r);
  void leaveTo(View* next);
};

Shell& shell();

// Global command ids. The menu lists them; the palette filters them.
enum {
  CMD_NONE = 0,
  CMD_GO_HOME = 1000, CMD_GO_MESH, CMD_GO_SCAN, CMD_GO_SYSTEM,
  CMD_GO_UNREAD,
  CMD_ADVERT_NEAR, CMD_ADVERT_MESH, CMD_DISCOVER,
  CMD_NEW_CHANNEL, CMD_AIR_LOG, CMD_EVENT_LOG, CMD_DIAGNOSTICS,
  CMD_THEME_NEXT, CMD_SOUND_TOGGLE, CMD_KEYS_HELP, CMD_SHARE_POSITION,
  CMD_SCREEN_OFF,
  CMD_ANNOUNCE_NEAR, CMD_ANNOUNCE_MESH, CMD_ADD_CONTACT,
};

}  // namespace r2
