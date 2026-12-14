#include "R2App.h"

// The shell: the two bands of chrome, navigation, sheets, the menu, and feedback.

namespace r2 {

Theme theme = THEMES[THEME_NIGHT];

Shell& shell() { static Shell s; return s; }

static const char* SPACE_NAME[SPACE_COUNT] = { "HOME", "MESH", "SCAN", "SYSTEM" };

// ---- shared drawing ------------------------------------------------------------
void drawSelection(Gfx& g, int x, int y, int w, int h) {
  g.slab(x, y, w, h, theme.sel_bg, 0, 1);
  // By day the selection is ink, which is the strongest thing the field allows but
  // says nothing about being RIFT's. The amber goes on its leading edge.
  if (theme.id == THEME_DAY) g.fill(x, y, 3, h, theme.accent);
}

void drawSection(Gfx& g, int x, int y, int w, const char* label) {
  int end = g.text(R2_SM, x, y + 2, label, theme.ink3);
  g.hline(end + 5, y + 8, x + w - end - 5, theme.line);
}

void drawPair(Gfx& g, int x, int y, int w, const char* label, const char* value, bool selected, int tone) {
  Color li = selected ? theme.sel_ink : theme.ink;
  Color vi = selected ? theme.sel_ink : (tone == 1 ? theme.ok : (tone == 2 ? theme.warn : theme.ink2));
  int lw = g.textFit(R2_MD, x, y, w * 3 / 5, label, li);
  int room = w - lw - 10;
  if (room > 12) g.textFitRight(R2_MD, x + w, y, room, value, vi);
}

void drawEmpty(Gfx& g, const Rect& r, const char* what, const char* then) {
  int y = r.y + r.h / 2 - 22;
  g.textCentre(R2_BD, r.x + r.w / 2, y, what, theme.ink);
  // the second line wraps: it is the one that says what to do
  int w = r.w - 40, pos = 0, line = 0;
  while (then[pos] != 0 && line < 3) {
    int next = 0;
    int take = wrapLine(R2_MD, then + pos, w, &next);
    if (next <= 0) break;
    int tw = Gfx::textWidth(R2_MD, then + pos, take);
    g.text(R2_MD, r.x + (r.w - tw) / 2, y + 20 + line * LINE_H, then + pos, theme.ink2, take);
    pos += next; line++;
  }
}

void drawFieldLine(Gfx& g, const R2Font& f, int x, int y, int w, const Field& fld, Color ink, bool focus) {
  char shown[R2_FIELD_MAX * 2 + 2];
  int caret_px = 0, total_px = 0;
  if (fld.mask) {
    // One dot per character held, never the characters: the screen is the most
    // public part of the device.
    int n = 0;
    for (int i = 0; i < fld.len && n < (int) sizeof(shown) - 1; i++) {
      if (((unsigned char) fld.buf[i] & 0xC0) == 0x80) continue;
      if (i < fld.caret) caret_px += Gfx::glyphAdvance(f, 0x17);
      shown[n++] = 0x17;
    }
    shown[n] = 0;
  } else {
    char head[R2_FIELD_MAX + 1];
    memcpy(head, fld.buf, (size_t) fld.caret);
    head[fld.caret] = 0;
    translate(shown, head, sizeof(shown));
    caret_px = Gfx::textWidth(f, shown);
    translate(shown, fld.buf, sizeof(shown));
  }
  total_px = Gfx::textWidth(f, shown);
  // Scroll so the caret is in view with a little of what follows it.
  int scroll = 0;
  if (total_px > w - 2) {
    scroll = caret_px - (w - 2) * 3 / 4;
    if (scroll > total_px - (w - 2)) scroll = total_px - (w - 2);
    if (scroll < 0) scroll = 0;
  }
  g.clip(x, y, w, f.line);
  g.text(f, x - scroll, y, shown, ink);
  if (focus) g.fill(x - scroll + caret_px, y + 1, 2, f.line - 3, theme.hi);
  g.unclip();
}

// The wordmark: RIFT, cut along a shallow diagonal with the two halves slipped
// past each other and the amber lying in the gap - a fault line, drawn as one.
// The classic mark wanted this shear and could not have it: its driver had no
// clipping, so the halves could not be drawn separately. Here each column is
// clipped above and below the cut, which costs nothing on a screen drawn once.
static void drawWordmark(Gfx& g, int x, int y, Color ink, int seam_from) {
  const Rect outer = g.getClip();
  const int w = Gfx::textWidth(R2_XL, "RIFT");
  const int slip = 3, run = 9, y0 = y + 21;      // one pixel up for every nine across
  for (int px = x - 2; px < x + w + slip + 2; px++) {
    int seam = y0 - (px - x) / run;
    g.clipWithin(outer, px, y, 1, seam - 1 - y);
    g.text(R2_XL, x + slip, y, "RIFT", ink);
    g.clipWithin(outer, px, seam + 3, 1, y + 40 - (seam + 3));
    g.text(R2_XL, x, y, "RIFT", ink);
  }
  g.clip(outer);
  for (int px = seam_from; px < x + w + 26; px++) g.fill(px, y0 - (px - x) / run, 1, 2, theme.accent);
}

void drawBoot(Gfx& g, const char* status, const char* version_line) {
  g.clear(theme.bg);
  drawWordmark(g, 28, 66, theme.ink, 0);
  // what the name stands for, in the two lines it has always been set in
  g.text(R2_SM, 30, 112, "R A D I O   I N T E L L I G E N C E", theme.ink2);
  g.text(R2_SM, 30, 126, "&   F I E L D   T E R M I N A L", theme.ink2);
  if (status != NULL) {
    g.chip(R2_BD, 28, 168, status, theme.accent, theme.on_accent, 6, 1);
    g.text(R2_SM, 30, 188, "This can take a minute or two. It is not a hang.", theme.ink2);
  }
  if (version_line != NULL) g.text(R2_SM, 30, 214, version_line, theme.ink3);
}

// ---- Shell: navigation ---------------------------------------------------------
void Shell::begin(Gfx* g) { _g = g; _depth = 0; _sheets = 0; _space = SPACE_HOME; _dirty = true; }

void Shell::applyTheme(int id) {
  if (id < 0 || id >= THEME_COUNT) id = THEME_NIGHT;
  theme = THEMES[id];
  if (_g != NULL) _g->setRedFilter(id == THEME_RED);
  _dirty = true;
}

void Shell::leaveTo(View* next) {
  View* cur = current();
  if (cur != NULL && cur != next) cur->onLeave();
}

void Shell::go(int space) {
  if (space < 0 || space >= SPACE_COUNT || _root[space] == NULL) return;
  View* was = current();
  while (_sheets > 0) close();
  if (was != NULL && was != _root[space]) was->onLeave();
  // every pushed view below the top was left when the one above it was pushed
  _depth = 0;
  _space = space;
  if (was != _root[space]) _root[space]->onEnter();
  _dirty = true;
}

void Shell::home() { go(SPACE_HOME); }

void Shell::push(View* v) {
  if (v == NULL || _depth >= 6) return;
  if (current() == v) { _dirty = true; return; }
  View* was = current();
  if (was != NULL) was->onLeave();
  _stack[_depth++] = v;
  v->onEnter();
  _dirty = true;
}

void Shell::pop() {
  if (_depth == 0) return;
  View* was = current();
  was->onLeave();
  _depth--;
  current()->onEnter();
  _dirty = true;
}

void Shell::open(Sheet* s) {
  if (s == NULL || _sheets >= 3) return;
  _sheet[_sheets++] = s;
  _dirty = true;
}

void Shell::close() {
  if (_sheets == 0) return;
  Sheet* s = _sheet[--_sheets];
  s->onClose();
  _dirty = true;
}

void Shell::remove(Sheet* s) {
  for (int i = 0; i < _sheets; i++) {
    if (_sheet[i] != s) continue;
    s->onClose();
    for (int j = i; j < _sheets - 1; j++) _sheet[j] = _sheet[j + 1];
    _sheets--;
    _dirty = true;
    return;
  }
}

Field* Shell::activeField() {
  if (_sheets > 0) return _sheet[_sheets - 1]->field();
  View* v = current();
  return v ? v->field() : NULL;
}

// ---- Shell: feedback -----------------------------------------------------------
void Shell::toast(const char* text, int ms, int kind) {
  snprintf(_toast, sizeof(_toast), "%s", text);
  _toast_who[0] = 0;
  _toast_kind = kind;
  _toast_until = nowMs() + (uint32_t) ms;
  _dirty = true;
}

void Shell::banner(const char* who, const char* text, Color who_col) {
  snprintf(_toast_who, sizeof(_toast_who), "%s", who);
  snprintf(_toast, sizeof(_toast), "%s", text);
  _toast_who_col = who_col;
  _toast_kind = TOAST_INFO;
  _toast_until = nowMs() + 4000;
  _dirty = true;
}

// ---- Shell: input --------------------------------------------------------------
void Shell::key(uint8_t k) {
  _dirty = true;
  if (_sheets > 0) {
    Sheet* s = _sheet[_sheets - 1];
    if (!s->key(k) && (k == K_BACK || k == K_ESC)) close();
    Field* f = activeField();
    if (f != NULL && f->nordic_req) { char b = f->nordic_req; f->nordic_req = 0; openNordic(f, b); }
    return;
  }
  View* v = current();
  if (v == NULL) return;
  Field* f = v->field();
  // SPACE with nothing typed is the menu. A message never starts with a space,
  // and a filter never does either, so the largest key on the board is free
  // exactly when a menu is wanted.
  if (k == K_MENU || (k == K_SPACE && (f == NULL || f->empty()))) { palette(); return; }
  // Leaving never loses a line: a conversation stashes its draft on the way out.
  if (k == K_HOME) { home(); return; }

  if (v->key(k)) {
    f = v->field();
    if (f != NULL && f->nordic_req) { char b = f->nordic_req; f->nordic_req = 0; openNordic(f, b); }
    return;
  }
  if (k == K_BACK || k == K_ESC) {
    if (_depth > 0) pop();
    else if (_space != SPACE_HOME) go(SPACE_HOME);
  } else if (_depth == 0 && k == K_LEFT) {
    go((_space + SPACE_COUNT - 1) % SPACE_COUNT);
  } else if (_depth == 0 && k == K_RIGHT) {
    go((_space + 1) % SPACE_COUNT);
  }
}

void Shell::tap(int x, int y) {
  _dirty = true;
  const int legend_y = SCREEN_H - LEGEND_H;
  if (cfg.legend_on && y >= legend_y) {
    for (int i = 0; i < _legend.n; i++) {
      if (x >= _legend_x0[i] && x < _legend_x1[i]) { key(_legend.item[i].key); return; }
    }
    return;
  }
  if (_sheets > 0) {
    Sheet* s = _sheet[_sheets - 1];
    Rect r = s->bounds();
    if (!r.has(x, y)) { if (s->tapOutsideCloses()) close(); return; }
    s->tap(x, y);
    return;
  }
  if (y < STRIP_H) {
    if (_depth > 0) { if (x < 200) pop(); else palette(); return; }
    for (int i = 0; i < SPACE_COUNT; i++) {
      if (x >= _tab_x0[i] && x < _tab_x1[i]) { go(i); return; }
    }
    palette();
    return;
  }
  View* v = current();
  if (v != NULL) v->tap(x, y);
}

bool Shell::drag(int dy) {
  View* t = _sheets > 0 ? (View*) _sheet[_sheets - 1] : current();
  if (t != NULL && t->drag(dy)) { _dirty = true; return true; }
  return false;
}

void Shell::tick() {
  View* v = current();
  if (v != NULL) v->tick();
  if (_sheets > 0) _sheet[_sheets - 1]->tick();
  if (_toast[0] != 0 && riftDue(nowMs(), _toast_until)) { _toast[0] = 0; _dirty = true; }
}

// ---- Shell: drawing ------------------------------------------------------------
static void drawBattery(Gfx& g, int x_right, int y) {
  int pct = battPercent();
  bool chg = battCharging();
  bool low = pct <= 15 && !chg;
  Color c = low ? theme.warn : theme.ink2;
  const int bw = 18, bh = 9, bx = x_right - bw - 2, by = y + 5;
  g.frame(bx, by, bw, bh, c);
  g.fill(bx + bw, by + 3, 2, 3, c);
  int fillw = (bw - 4) * (pct < 0 ? 0 : (pct > 100 ? 100 : pct)) / 100;
  if (fillw < 1 && pct > 0) fillw = 1;
  g.fill(bx + 2, by + 2, fillw, bh - 4, low ? theme.warn : theme.ink);
  char t[8];
  // While charging the figure is the last one read on the cell, not a live one,
  // and the bolt says so: a number that silently stops tracking is worse than none.
  if (chg && pct <= 0) t[0] = 0;
  else snprintf(t, sizeof(t), "%d", pct);
  int tx = bx - 3 - Gfx::textWidth(R2_SM, t);
  g.text(R2_SM, tx, y + 3, t, c);
  if (chg) g.icon(R2_IC_BOLT, tx - 8, y + 4, theme.hi);
}

void Shell::drawStrip(Gfx& g) {
  g.fill(0, 0, SCREEN_W, STRIP_H, theme.bg);
  g.hline(0, STRIP_H - 1, SCREEN_W, theme.line);

  // A toast or a banner takes the strip whole, and takes nothing else: no input,
  // no part of the screen being read.
  if (_toast[0] != 0 && !riftDue(nowMs(), _toast_until)) {
    Color bg = theme.ink, ink = theme.bg;
    if (_toast_kind == TOAST_OK) { bg = theme.ok; ink = theme.bg; }
    if (_toast_kind == TOAST_WARN) { bg = theme.warn; ink = theme.on_warn; }
    g.slab(0, 0, SCREEN_W, STRIP_H - 1, bg, 0, 0);
    int x = 6;
    if (_toast_who[0] != 0) {
      g.slab(0, 0, 6 + Gfx::textWidth(R2_BD, _toast_who) + 14, STRIP_H - 1, theme.accent, 0, 1);
      x = g.text(R2_BD, 6, 1, _toast_who, theme.on_accent) + 16;
    }
    g.textFit(R2_MD, x, 1, SCREEN_W - x - 6, _toast, ink);
    return;
  }

  // Right cluster, laid out from the edge inward.
  int rx = SCREEN_W - 2;
  drawBattery(g, rx, 0);
  rx -= 48;
  char clk[8];
  clockText(nowUtc(), clk, sizeof(clk));
  rx -= Gfx::textWidth(R2_SM, clk);
  g.text(R2_SM, rx, 3, clk, riftClockPlausible(nowUtc()) ? theme.ink : theme.ink3);
  rx -= 6;
  if (riftTropoState().active) { rx -= 10; g.text(R2_SM, rx, 3, R2_S_UP, theme.warn); rx -= 4; }
  int sats = 0;
  if (gpsPresent() && gpsEnabled() && gpsFix(NULL, NULL, &sats)) { rx -= 12; g.icon(R2_IC_GPS, rx, 3, theme.ink2); rx -= 4; }
  // Unread belongs to HOME. At the top level it rides on that tab; a level down
  // there are no tabs, so it comes over to this side.
  int un = (int) unread().total();
  char unt[8];
  snprintf(unt, sizeof(unt), un > 99 ? "99+" : "%d", un);
  if (un > 0 && _depth > 0) {
    int w = Gfx::textWidth(R2_SM, unt) + 10;
    rx -= w;
    g.slab(rx, 3, w, 12, theme.accent, 1, 1);
    g.text(R2_SM, rx + 5, 3, unt, theme.on_accent);
    rx -= 4;
  }

  // Left: where you are. At the top level, the four spaces; a level down, the
  // way back and what this is.
  if (_depth == 0) {
    int x = 2;
    for (int i = 0; i < SPACE_COUNT; i++) {
      int w = Gfx::textWidth(R2_SM, SPACE_NAME[i]) + 16;
      _tab_x0[i] = x; _tab_x1[i] = x + w;
      int uw = (i == SPACE_HOME && un > 0) ? Gfx::textWidth(R2_SM, unt) + 9 : 0;
      w += uw;
      _tab_x1[i] = x + w;
      if (i == _space) {
        g.slab(x, 2, w, 14, theme.accent, 1, 1);
        g.text(R2_SM, x + 8, 3, SPACE_NAME[i], theme.on_accent);
      } else {
        g.text(R2_SM, x + 8, 3, SPACE_NAME[i], theme.ink2);
      }
      if (uw) {
        // ink on the field's opposite, so it reads on the amber tab and off it
        int ux = x + w - uw - 5;
        g.slab(ux, 3, uw, 12, i == _space ? theme.on_accent : theme.accent, 1, 1);
        g.text(R2_SM, ux + 5, 3, unt, i == _space ? theme.accent : theme.on_accent);
      }
      x += w + 1;
    }
  } else {
    g.slab(0, 2, 20, 14, theme.accent, 0, 1);
    g.text(R2_SM, 3, 3, R2_S_TRI_L, theme.on_accent);
    g.textFit(R2_BD, 24, 1, rx - 28, current()->title(), theme.ink);
  }
}

void Shell::drawLegend(Gfx& g) {
  const int y = SCREEN_H - LEGEND_H;
  g.fill(0, y, SCREEN_W, LEGEND_H, theme.bg);
  g.hline(0, y, SCREEN_W, theme.line);
  int x = 4;
  for (int i = 0; i < _legend.n; i++) {
    const LegendItem& it = _legend.item[i];
    int cw = Gfx::textWidth(R2_SM, it.cap) + 6;
    if (cw < 14) cw = 14;
    int lw = Gfx::textWidth(R2_SM, it.label);
    if (x + cw + 4 + lw > SCREEN_W - 2) { _legend.n = i; break; }
    _legend_x0[i] = x - 3;
    // the keycap: an outline, so it reads as a key and not as a selection
    g.frame(x, y + 3, cw, 11, theme.ink3);
    g.textCentre(R2_SM, x + cw / 2, y + 2, it.cap, theme.ink);
    g.text(R2_SM, x + cw + 4, y + 2, it.label, theme.ink2);
    x += cw + 4 + lw + 10;
    _legend_x1[i] = x - 4;
  }
}

void Shell::drawSheetFrame(Gfx& g, Sheet* s, const Rect& r) {
  g.fill(r.x, r.y, r.w, r.h, theme.bg);
  g.frame(r.x, r.y, r.w, r.h, theme.ink, 2);
  const char* t = s->title();
  if (t != NULL && t[0] != 0) {
    int w = Gfx::textWidth(R2_SM, t) + 22;
    g.slab(r.x, r.y, w, 15, theme.accent, 0, 1);
    g.text(R2_SM, r.x + 7, r.y + 2, t, theme.on_accent);
  }
}

int Shell::render() {
  Gfx& g = *_g;
  g.unclip();
  g.fill(0, 0, SCREEN_W, SCREEN_H, theme.bg);

  Rect body = { 0, BODY_Y, SCREEN_W, (int16_t) (SCREEN_H - STRIP_H - (cfg.legend_on ? LEGEND_H : 0)) };
  int next = 1000;
  View* v = current();
  if (v != NULL) {
    g.clip(body);
    next = v->render(g, body);
    g.unclip();
  }
  for (int i = 0; i < _sheets; i++) {
    Sheet* s = _sheet[i];
    Rect r = s->bounds();
    drawSheetFrame(g, s, r);
    // a sheet with no title has no title band to stay clear of
    const char* st = s->title();
    int top = (st != NULL && st[0] != 0) ? 20 : 6;
    Rect inner = { (int16_t) (r.x + 8), (int16_t) (r.y + top), (int16_t) (r.w - 16), (int16_t) (r.h - top - 6) };
    g.clip(inner);
    int d = s->render(g, inner);
    g.unclip();
    if (d > 0 && d < next) next = d;
  }

  _legend.n = 0;
  if (_sheets > 0) _sheet[_sheets - 1]->legend(_legend);
  else if (v != NULL) v->legend(_legend);
  if (cfg.legend_on) drawLegend(g);
  drawStrip(g);

  if (_toast[0] != 0) {
    uint32_t left = _toast_until - nowMs();
    if (left < 0x80000000u && (int) left < next) next = (int) left + 20;
  }
  if (next < 40) next = 40;
  return next;
}

// ---- generic sheets ------------------------------------------------------------
class MenuSheet : public Sheet {
 public:
  char _title[28];
  MenuItem _items[12];
  int _n = 0;
  ListNav _nav;
  MenuFn _fn = NULL;
  void* _ctx = NULL;

  const char* title() override { return _title; }
  Rect bounds() override {
    int h = 26 + _n * ROW_H + 4;
    if (h > BODY_H - 8) h = BODY_H - 8;
    Rect r = { 40, (int16_t) (BODY_Y + (BODY_H - h) / 2), 240, (int16_t) h };
    return r;
  }
  int render(Gfx& g, const Rect& r) override {
    int rows = r.h / ROW_H;
    _nav.window(_n, rows);
    for (int i = _nav.top; i < _n && i < _nav.top + rows; i++) {
      int y = r.y + (i - _nav.top) * ROW_H;
      bool sel = (i == _nav.sel);
      if (sel) drawSelection(g, r.x - 4, y, r.w + 8, ROW_H);
      Color ink = sel ? theme.sel_ink : (_items[i].danger ? theme.warn : theme.ink);
      int hw = 0;
      if (_items[i].hint != NULL && _items[i].hint[0]) {
        hw = Gfx::textWidth(R2_SM, _items[i].hint) + 12;
        g.textRight(R2_SM, r.x + r.w - 6, y + 2, _items[i].hint, sel ? theme.sel_ink : theme.ink3);
      }
      g.textFit(R2_MD, r.x, y, r.w - hw - 4, _items[i].label, ink);
    }
    g.thumb(r.x + r.w + 4, r.y, rows * ROW_H, _nav.top, _n, rows);
    return 1000;
  }
  void pick() {
    if (_n == 0) return;
    MenuFn fn = _fn; void* ctx = _ctx; int id = _items[_nav.sel].id;
    shell().close();              // first, so the handler can open something of its own
    if (fn != NULL) fn(ctx, id);
  }
  bool key(uint8_t k) override {
    if (_nav.key(k, _n)) return true;
    if (k == K_ENTER) { pick(); return true; }
    if (k == K_BACK || k == K_ESC) return false;
    return true;                  // the menu owns the keyboard while it is up
  }
  bool tap(int x, int y) override {
    (void) x;
    Rect r = bounds();
    int i = _nav.hit(y, r.y + 20, ROW_H, _n, (r.h - 26) / ROW_H);
    if (i < 0) return false;
    _nav.sel = i; pick();
    return true;
  }
  bool drag(int dy) override { return _nav.drag(dy, _n); }
  void legend(Legend& l) override { l.enter("Choose"); l.back("Close"); }
};

class ConfirmSheet : public Sheet {
 public:
  char _title[28];
  char _line[6][54];
  int _n = 0;
  char _safe[12], _danger[12];
  char _lead[40];                 // empty: the loss warning
  int _sel = 0;                   // 0 is the safe button, every time this opens
  ConfirmFn _fn = NULL;
  void* _ctx = NULL;

  const char* title() override { return _title; }
  Rect bounds() override {
    int h = 26 + 18 + _n * LINE_H + 30;
    Rect r = { 14, (int16_t) (BODY_Y + (BODY_H - h) / 2), 292, (int16_t) h };
    return r;
  }
  int render(Gfx& g, const Rect& r) override {
    // The one form a loss warning takes on this device: the words CANNOT BE
    // UNDONE, what exactly is lost in numbers, and the safe button selected.
    if (_lead[0] != 0) g.text(R2_BD, r.x, r.y, _lead, theme.hi);
    else g.text(R2_BD, r.x, r.y, R2_S_WARN "  CANNOT BE UNDONE", theme.warn);
    for (int i = 0; i < _n; i++) g.textFit(R2_MD, r.x, r.y + 18 + i * LINE_H, r.w, _line[i], theme.ink);
    int by = r.y + r.h - 20, bx = r.x;
    for (int b = 0; b < 2; b++) {
      const char* label = b == 0 ? _safe : _danger;
      int w = Gfx::textWidth(R2_BD, label) + 20;
      if (_sel == b) {
        g.slab(bx, by, w, 17, b == 1 ? theme.warn : theme.sel_bg, 1, 1);
        g.text(R2_BD, bx + 10, by + 1, label, b == 1 ? theme.on_warn : theme.sel_ink);
      } else {
        g.frame(bx + 4, by, w - 8, 17, theme.ink3);
        g.text(R2_BD, bx + 10, by + 1, label, theme.ink);
      }
      bx += w + 8;
    }
    return 1000;
  }
  void done(bool yes) {
    ConfirmFn fn = _fn; void* ctx = _ctx;
    shell().close();
    if (fn != NULL) fn(ctx, yes);
  }
  bool key(uint8_t k) override {
    if (k == K_LEFT)  { _sel = 0; return true; }
    if (k == K_RIGHT) { _sel = 1; return true; }
    if (k == K_ENTER) { done(_sel == 1); return true; }
    done(false);                  // BACKSPACE, or anything else: nothing is lost
    return true;
  }
  bool tap(int x, int y) override {
    Rect r = bounds();
    if (y < r.y + r.h - 28) return false;
    // A tap chooses; it does not fire. ENTER fires, so a finger cannot erase.
    _sel = (x > r.x + 8 + Gfx::textWidth(R2_BD, _safe) + 24) ? 1 : 0;
    return true;
  }
  void legend(Legend& l) override {
    l.add(K_RIGHT, R2_S_ARR_LR, "Choose");
    l.enter(_sel == 1 ? _danger : _safe);
    l.back("Cancel");
  }
};

class InputSheet : public Sheet {
 public:
  char _title[28];
  char _hint[4][54];
  int _hints = 0;
  Field _f;
  InputFn _fn = NULL;
  void* _ctx = NULL;

  const char* title() override { return _title; }
  Field* field() override { return &_f; }
  Rect bounds() override {
    int h = 26 + _hints * 13 + 34;
    Rect r = { 14, (int16_t) (BODY_Y + 16), 292, (int16_t) h };
    return r;
  }
  int render(Gfx& g, const Rect& r) override {
    for (int i = 0; i < _hints; i++) g.textFit(R2_SM, r.x, r.y + i * 13, r.w, _hint[i], theme.ink2);
    int fy = r.y + _hints * 13 + 4;
    g.fill(r.x - 2, fy, r.w + 4, 20, theme.panel);
    g.hline(r.x - 2, fy + 20, r.w + 4, theme.hi);
    drawFieldLine(g, R2_MD, r.x + 2, fy + 3, r.w - 44, _f, theme.ink, true);
    char cnt[12];
    snprintf(cnt, sizeof(cnt), "%d/%d", _f.len, _f.cap);
    g.textRight(R2_SM, r.x + r.w, fy + 5, cnt, _f.len >= _f.cap ? theme.warn : theme.ink3);
    return 500;
  }
  bool key(uint8_t k) override {
    if (k == K_ENTER) {
      InputFn fn = _fn; void* ctx = _ctx;
      // Removed by identity, not by "close the top one": the handler may have
      // opened a sheet over this, and this is the one that must go.
      if (fn == NULL || fn(ctx, _f.buf)) shell().remove(this);
      return true;
    }
    if (_f.key(k, nowMs())) return true;
    if (k == K_BACK || k == K_ESC) return false;      // nothing left to delete: cancel
    return true;                                      // no stray key leaves mid-entry
  }
  // Wiped on the way out, whatever it held. A password left in the buffer would
  // be one field away from being drawn unmasked.
  void onClose() override { _f.clear(); _f.mask = false; }
  bool tapOutsideCloses() override { return _f.empty(); }
  void legend(Legend& l) override { l.enter("OK"); l.back(_f.empty() ? "Cancel" : "Delete"); }
};

class InfoSheet : public Sheet {
 public:
  char _title[28];
  char _line[8][56];
  int _n = 0;
  const char* title() override { return _title; }
  Rect bounds() override {
    int h = 26 + _n * LINE_H + 6;
    Rect r = { 14, (int16_t) (BODY_Y + (BODY_H - h) / 2), 292, (int16_t) h };
    return r;
  }
  int render(Gfx& g, const Rect& r) override {
    for (int i = 0; i < _n; i++) {
      // a line starting with '!' is the one that must not be missed
      bool warn = _line[i][0] == '!';
      g.textFit(warn ? R2_BD : R2_MD, r.x, r.y + i * LINE_H, r.w, _line[i] + (warn ? 1 : 0),
                warn ? theme.warn : theme.ink);
    }
    return 1000;
  }
  bool key(uint8_t k) override {
    if (k == K_ENTER || k == K_BACK || k == K_ESC) { shell().close(); return true; }
    return true;                  // stays until acknowledged
  }
  // It may have been showing a key that is never shown again.
  void onClose() override { memset(_line, 0, sizeof(_line)); _n = 0; }
  bool tapOutsideCloses() override { return false; }
  void legend(Legend& l) override { l.enter("Done"); }
};

// Built on first use, in bigAlloc() memory like every other part of the UI.
static MenuSheet& menuSheet() { static MenuSheet* s = makeBig<MenuSheet>(); return *s; }
static ConfirmSheet& confirmSheet() { static ConfirmSheet* s = makeBig<ConfirmSheet>(); return *s; }
static InputSheet& inputSheet() { static InputSheet* s = makeBig<InputSheet>(); return *s; }
static InfoSheet& infoSheet() { static InfoSheet* s = makeBig<InfoSheet>(); return *s; }

void Shell::menu(const char* title, const MenuItem* items, int n, MenuFn fn, void* ctx) {
  MenuSheet& sh = menuSheet();
  snprintf(sh._title, sizeof(sh._title), "%s", title);
  if (n > 12) n = 12;
  for (int i = 0; i < n; i++) sh._items[i] = items[i];
  sh._n = n; sh._fn = fn; sh._ctx = ctx;
  sh._nav.reset();
  open(&sh);
}

void Shell::confirm(const char* title, const char* const* lines, int n_lines,
                    const char* safe, const char* danger, ConfirmFn fn, void* ctx, const char* lead) {
  ConfirmSheet& sh = confirmSheet();
  snprintf(sh._title, sizeof(sh._title), "%s", title);
  snprintf(sh._lead, sizeof(sh._lead), "%s", lead ? lead : "");
  if (n_lines > 6) n_lines = 6;
  for (int i = 0; i < n_lines; i++) snprintf(sh._line[i], sizeof(sh._line[i]), "%s", lines[i]);
  sh._n = n_lines;
  snprintf(sh._safe, sizeof(sh._safe), "%s", safe);
  snprintf(sh._danger, sizeof(sh._danger), "%s", danger);
  sh._sel = 0;
  sh._fn = fn; sh._ctx = ctx;
  open(&sh);
}

void Shell::input(const char* title, const char* hint, const char* initial, int cap, bool mask,
                  InputFn fn, void* ctx, bool nordic) {
  InputSheet& sh = inputSheet();
  snprintf(sh._title, sizeof(sh._title), "%s", title);
  sh._hints = 0;
  // hint lines are separated by '\n'
  const char* p = hint ? hint : "";
  while (*p != 0 && sh._hints < 4) {
    const char* e = strchr(p, '\n');
    int n = e ? (int) (e - p) : (int) strlen(p);
    if (n > 53) n = 53;
    memcpy(sh._hint[sh._hints], p, (size_t) n);
    sh._hint[sh._hints][n] = 0;
    sh._hints++;
    p += e ? n + 1 : n;
    if (e == NULL) break;
  }
  sh._f.set(initial, cap);
  sh._f.mask = mask;
  sh._f.nordic = nordic;
  sh._fn = fn; sh._ctx = ctx;
  open(&sh);
}

void Shell::info(const char* title, const char* const* lines, int n_lines) {
  InfoSheet& sh = infoSheet();
  snprintf(sh._title, sizeof(sh._title), "%s", title);
  if (n_lines > 8) n_lines = 8;
  for (int i = 0; i < n_lines; i++) snprintf(sh._line[i], sizeof(sh._line[i]), "%s", lines[i]);
  sh._n = n_lines;
  open(&sh);
}

// ---- the menu ------------------------------------------------------------------
//
// SPACE, from anywhere. With nothing typed it lists what this screen can do and
// then where else you can go; typing narrows it across every action, setting and
// conversation on the device. It is the one place a new capability has to be put
// to be findable, and the reason no screen needs a hidden letter key.
struct GlobalCmd { const char* label; const char* hint; int id; };
static const GlobalCmd GLOBAL_CMDS[] = {
  { "Go to newest unread",        "GO",    CMD_GO_UNREAD },
  { "Advert to neighbours",       "SEND",  CMD_ADVERT_NEAR },
  { "Advert to the whole mesh",   "SEND",  CMD_ADVERT_MESH },
  // UMSH's own two: its advertisement to the nodes in range, and its introduction
  // (five flood hops, with a trace). Not MeshCore's scopes renamed.
  { "Advert to nodes in range",   "SEND",  CMD_ANNOUNCE_NEAR },
  { "Advert across 5 hops",       "SEND",  CMD_ANNOUNCE_MESH },
  { "Add a contact by address",   "ADD",   CMD_ADD_CONTACT },
  { "Discover repeaters in range","ASK",   CMD_DISCOVER },
  { "New channel",                "ADD",   CMD_NEW_CHANNEL },
  { "Home",                       "GO",    CMD_GO_HOME },
  { "Mesh - nodes and routes",    "GO",    CMD_GO_MESH },
  { "Scan - Wi-Fi and Bluetooth", "GO",    CMD_GO_SCAN },
  { "System - settings",          "GO",    CMD_GO_SYSTEM },
  { "Air log - every packet",     "VIEW",  CMD_AIR_LOG },
  { "Event log",                  "VIEW",  CMD_EVENT_LOG },
  { "Diagnostics",                "VIEW",  CMD_DIAGNOSTICS },
  { "Theme: night / day / red",   "SET",   CMD_THEME_NEXT },
  { "Sound on / off",             "SET",   CMD_SOUND_TOGGLE },
  { "Keys - how to drive this",   "HELP",  CMD_KEYS_HELP },
};
#define GLOBAL_CMD_COUNT ((int) (sizeof(GLOBAL_CMDS) / sizeof(GLOBAL_CMDS[0])))

// A command whose protocol feature the running engine lacks is not offered at all:
// one that would only be refused is worse than one that is not there (R2Model.h).
static bool cmdAvailable(int id) {
  switch (id) {
    case CMD_ADVERT_NEAR: case CMD_ADVERT_MESH: return hasCap(CAP_ADVERT);
    case CMD_ANNOUNCE_NEAR: case CMD_ANNOUNCE_MESH: return hasCap(CAP_ANNOUNCE);
    case CMD_ADD_CONTACT: return hasCap(CAP_CONTACT_ADD);
    case CMD_DISCOVER:    return hasCap(CAP_DISCOVER);
    case CMD_NEW_CHANNEL: return hasCap(CAP_NEW_CHANNEL);
    case CMD_GO_SCAN:     return hasCap(CAP_RADAR);
    default:              return true;
  }
}

class PaletteSheet : public Sheet {
  enum { SRC_VIEW, SRC_GLOBAL, SRC_CONV };
  struct Row { char label[40]; char hint[14]; uint8_t src; bool danger; int id; int score; RiftConvKey conv; };
  static const int MAX_ROWS = 28;
  Row _rows[MAX_ROWS];
  int _n = 0;
  Field _q;
  ListNav _nav;
  View* _for = NULL;
  CmdSink _sink;
  char _title[32];

  void add(const char* label, const char* hint, uint8_t src, int id, bool danger, const RiftConvKey* conv) {
    int score = fuzzyScore(label, _q.buf);
    if (score <= 0) return;
    // context actions outrank a global one that matches equally well
    if (src == SRC_VIEW) score += 2;
    int at = _n;
    if (!_q.empty()) {
      // kept sorted, best first; stable, so the listed order breaks ties
      for (at = 0; at < _n; at++) if (_rows[at].score < score) break;
      if (at >= MAX_ROWS) return;
      int last = _n < MAX_ROWS ? _n : MAX_ROWS - 1;
      for (int i = last; i > at; i--) _rows[i] = _rows[i - 1];
      if (_n < MAX_ROWS) _n++;
    } else {
      if (_n >= MAX_ROWS) return;
      _n++;
    }
    Row& r = _rows[at];
    snprintf(r.label, sizeof(r.label), "%s", label);
    snprintf(r.hint, sizeof(r.hint), "%s", hint ? hint : "");
    r.src = src; r.id = id; r.danger = danger; r.score = score;
    r.conv = conv ? *conv : riftConvUnknown();
  }

  void rebuild() {
    _n = 0;
    for (int i = 0; i < _sink.n; i++)
      add(_sink.cmd[i].label, _sink.cmd[i].hint, SRC_VIEW, _sink.cmd[i].id, _sink.cmd[i].danger, NULL);
    for (int i = 0; i < GLOBAL_CMD_COUNT; i++) {
      if (GLOBAL_CMDS[i].id == CMD_GO_UNREAD && !unread().any()) continue;
      if (!cmdAvailable(GLOBAL_CMDS[i].id)) continue;   // not something this network's protocol does
      add(GLOBAL_CMDS[i].label, GLOBAL_CMDS[i].hint, SRC_GLOBAL, GLOBAL_CMDS[i].id, false, NULL);
    }
    if (!_q.empty()) {
      // conversations by name: the fastest way to any of them from anywhere
      static Conv* found = (Conv*) bigAlloc(sizeof(Conv) * 10);
      int n = convList(found, 10, _q.buf);
      for (int i = 0; i < n; i++) {
        char label[40], nm[34];
        translate(nm, found[i].name, sizeof(nm));
        snprintf(label, sizeof(label), "%s", nm);
        add(label, found[i].is_channel ? "CHANNEL" : (found[i].is_room ? "ROOM" : "MESSAGE"),
            SRC_CONV, 0, false, &found[i].key);
      }
    }
    _nav.reset();
  }

 public:
  void openFor(View* v) {
    _for = v;
    _sink.n = 0;
    if (v != NULL) v->commands(_sink);
    _q.set("", 24);
    snprintf(_title, sizeof(_title), "MENU");
    rebuild();
  }
  const char* title() override { return _title; }
  Field* field() override { return &_q; }
  Rect bounds() override { Rect r = { 24, (int16_t) (BODY_Y + 4), 272, (int16_t) (BODY_H - 8) }; return r; }

  int render(Gfx& g, const Rect& r) override {
    g.icon(R2_IC_SEARCH, r.x, r.y + 2, theme.ink3);
    if (_q.empty()) g.text(R2_MD, r.x + 18, r.y, "type to find anything", theme.ink3);
    drawFieldLine(g, R2_MD, r.x + 18, r.y, r.w - 20, _q, theme.ink, true);
    g.hline(r.x - 2, r.y + 17, r.w + 4, theme.line);
    const int top = r.y + 21, rows = (r.h - 21) / ROW_H;
    _nav.window(_n, rows);
    if (_n == 0) { g.text(R2_MD, r.x, top + 4, "Nothing matches.", theme.ink2); return 500; }
    for (int i = _nav.top; i < _n && i < _nav.top + rows; i++) {
      int y = top + (i - _nav.top) * ROW_H;
      bool sel = (i == _nav.sel);
      if (sel) drawSelection(g, r.x - 4, y, r.w + 4, ROW_H);
      Color ink = sel ? theme.sel_ink : (_rows[i].danger ? theme.warn : theme.ink);
      g.textFit(_rows[i].src == SRC_VIEW ? R2_BD : R2_MD, r.x, y, r.w - 70, _rows[i].label, ink);
      g.textRight(R2_SM, r.x + r.w - 8, y + 2, _rows[i].hint, sel ? theme.sel_ink : theme.ink3);
    }
    g.thumb(r.x + r.w + 2, top, rows * ROW_H, _nav.top, _n, rows);
    return 500;
  }

  void pick() {
    if (_n == 0) return;
    Row r = _rows[_nav.sel];
    View* v = _for;
    shell().close();
    if (r.src == SRC_VIEW) { if (v != NULL) v->command(r.id); }
    else if (r.src == SRC_GLOBAL) shell().run(r.id);
    else {
      Conv c;
      bool ok = (r.conv.kind == RIFT_CONV_CHANNEL) ? convForChannel(r.conv.channel_idx, &c)
                                                   : convForPeer(r.conv.peer, &c);
      if (ok) openThread(c);
    }
  }

  bool key(uint8_t k) override {
    if (k == K_UP || k == K_DOWN) { _nav.key(k, _n); return true; }
    if (k == K_ENTER) { pick(); return true; }
    // SPACE again with nothing typed puts the menu away: the key that opened it
    if (k == K_SPACE && _q.empty()) { shell().close(); return true; }
    if (k == K_LEFT || k == K_RIGHT) return true;
    bool had = !_q.empty();
    if (_q.key(k, nowMs())) { rebuild(); return true; }
    if ((k == K_BACK || k == K_ESC) && !had) return false;
    return true;
  }
  bool tap(int x, int y) override {
    (void) x;
    Rect r = bounds();
    int i = _nav.hit(y, r.y + 41, ROW_H, _n, (r.h - 47) / ROW_H);
    if (i < 0) return false;
    _nav.sel = i; pick();
    return true;
  }
  bool drag(int dy) override { return _nav.drag(dy, _n); }
  void legend(Legend& l) override { l.enter("Run"); l.back(_q.empty() ? "Close" : "Delete"); }
};

static PaletteSheet& paletteSheet() { static PaletteSheet* s = makeBig<PaletteSheet>(); return *s; }

void Shell::palette() {
  if (_sheets > 0) return;
  paletteSheet().openFor(current());
  open(&paletteSheet());
}

void Shell::run(int cmd) {
  switch (cmd) {
    case CMD_GO_HOME:   go(SPACE_HOME); break;
    case CMD_GO_MESH:   go(SPACE_MESH); break;
    case CMD_GO_SCAN:   go(SPACE_SCAN); break;
    case CMD_GO_SYSTEM: go(SPACE_SYSTEM); break;
    case CMD_GO_UNREAD: {
      Conv c;
      if (convNewestUnread(&c)) openThread(c);
      else toast("Nothing unread", 1200);
      break;
    }
    case CMD_ADVERT_NEAR: {
      // Other nodes cannot decrypt a direct message from a node they have never
      // heard an advert from, so this is the prerequisite for a two-way DM.
      bool ok = advertNear();
      riftLogf("advert neighbours: %s", ok ? "sent" : "FAILED");
      toast(ok ? "Advert sent to neighbours" : "Advert failed", 1500, ok ? TOAST_OK : TOAST_WARN);
      break;
    }
    case CMD_ADVERT_MESH: {
      bool ok = advertMesh();
      riftLogf("advert whole mesh: %s", ok ? "sent" : "FAILED");
      toast(ok ? "Advert flooded through the mesh" : "Advert failed", 1500, ok ? TOAST_OK : TOAST_WARN);
      break;
    }
    case CMD_ANNOUNCE_NEAR: case CMD_ANNOUNCE_MESH: {
      // Queued is all that is known now; whether it went out comes back later
      // (appAnnounced), and nothing here says "sent" before the radio has.
      bool mesh = cmd == CMD_ANNOUNCE_MESH;
      int r = announce(mesh);
      static const char* WHY[] = { "Advert refused - nothing sent", "", "Radio is off - turn it on in SYSTEM", "An advert is already waiting to go" };
      riftLogf("announce %s: %d", mesh ? "mesh" : "near", r);
      if (r == ANNOUNCE_QUEUED) toast(mesh ? "Advert queued for the mesh" : "Advert queued for nodes in range", 1500);
      else toast(WHY[r >= 0 && r <= 3 ? r : 0], 2400, TOAST_WARN);
      break;
    }
    case CMD_DISCOVER:     startDiscover(); break;
    case CMD_ADD_CONTACT:  flowAddContact(); break;
    case CMD_NEW_CHANNEL:  flowNewChannel(); break;
    case CMD_AIR_LOG:      openAirLog(); break;
    case CMD_EVENT_LOG:    openEventLog(); break;
    case CMD_DIAGNOSTICS:  openDiagnostics(); break;
    case CMD_KEYS_HELP:    openKeysHelp(); break;
    case CMD_THEME_NEXT: {
      cfg.theme = (uint8_t) ((cfg.theme + 1) % THEME_COUNT);
      applyTheme(cfg.theme);
      configSave();
      static const char* NAME[THEME_COUNT] = { "Night", "Day", "Red - keeps night vision" };
      toast(NAME[cfg.theme], 1400);
      break;
    }
    case CMD_SOUND_TOGGLE:
      if (!soundAvailable()) { toast("No speaker in this build", 1400, TOAST_WARN); break; }
      cfg.sound_on = !cfg.sound_on;
      configSave();
      // The loudest pattern, not the most discreet: this is how you find out the
      // speaker works at all.
      if (cfg.sound_on) sound(SND_NEAR);
      riftLogf("sound %s", cfg.sound_on ? "on" : "off");
      toast(cfg.sound_on ? "Sound on" : "Sound off", 1200);
      break;
    default: break;
  }
}

// ---- nordic picker -------------------------------------------------------------
class NordicSheet : public Sheet {
  Field* _f = NULL;
  const char* _v[RIFT_NORDIC_MAX_VARIANTS];
  int _n = 0, _sel = 0;
  char _base = 0;
 public:
  bool openFor(Field* f, char base) {
    _n = riftNordicVariants(base, _v);
    if (_n == 0 || f == NULL) return false;
    _f = f; _base = base; _sel = 0;
    return true;
  }
  const char* title() override { return ""; }
  // Just above the legend and at the left, next to the line it is about.
  Rect bounds() override {
    Rect r = { 4, (int16_t) (SCREEN_H - LEGEND_H - 50), (int16_t) (_n * 34 + 16), 44 };
    return r;
  }
  int render(Gfx& g, const Rect& r) override {
    for (int i = 0; i < _n; i++) {
      char gl[8];
      translate(gl, _v[i], sizeof(gl));
      int x = r.x + i * 34, y = r.y;
      if (i == _sel) g.slab(x - 4, y, 34, 32, theme.sel_bg, 1, 1);
      g.textCentre(R2_LG, x + 13, y + 6, gl, i == _sel ? theme.sel_ink : theme.ink);
    }
    return 1000;
  }
  bool key(uint8_t k) override {
    if (k == K_RIGHT) { _sel = (_sel + 1) % _n; return true; }
    if (k == K_LEFT)  { _sel = (_sel + _n - 1) % _n; return true; }
    if (k == K_ENTER) {
      // Both taps are in the line as ordinary letters; the form replaces the pair.
      _f->erase(); _f->erase();
      if (!_f->insert(_v[_sel])) {
        char pair[3] = { _base, _base, 0 };
        _f->insert(pair);
        shell().toast("No room for that character", 1200, TOAST_WARN);
      }
      shell().close();
      return true;
    }
    // Anything else keeps both letters exactly as typed, which is what makes a
    // false trigger on a real double vowel cost one keypress.
    shell().close();
    return true;
  }
  void legend(Legend& l) override { l.add(K_RIGHT, R2_S_ARR_LR, "Choose"); l.enter("Insert"); l.back("Keep both"); }
};

static NordicSheet& nordicSheet() { static NordicSheet* s = makeBig<NordicSheet>(); return *s; }

void openNordic(Field* f, char base) {
  if (nordicSheet().openFor(f, base)) shell().open(&nordicSheet());
}

// ---- keys help and first run ---------------------------------------------------
static const char* const KEYS_LINES[] = {
  "Roll up or down: move through the list.",
  "Roll left or right: next space, next",
  "conversation - or the caret while typing.",
  "Click or ENTER: open, or send your line.",
  "BACKSPACE: delete; go back if empty.",
  "SPACE on an empty line: the menu.",
  "Double click: home. Long press: the menu.",
  "The bottom row names the live keys.",
};

void openKeysHelp() { shell().info("KEYS", KEYS_LINES, 8); }

class OnboardSheet : public Sheet {
  int _page = 0;
  Field _f;
  void load() {
    if (_page == 1) { _f.set(nodeName(), 31); _f.nordic = true; }
    else if (_page == 2) {
      char tz[12];
      if (cfg.tz_quarters == 0) snprintf(tz, sizeof(tz), "+00:00");
      else riftTzShort(cfg.tz_quarters, tz, sizeof(tz));
      _f.set(tz, 6); _f.nordic = false;
    } else _f.clear();
  }
  void finish() {
    cfg.onboarded = true;
    configSave();
    shell().close();
    shell().toast("Ready. SPACE opens the menu.", 2600, TOAST_OK);
  }
 public:
  void start() { _page = 0; load(); }
  const char* title() override {
    static const char* T[4] = { "WELCOME", "1 OF 3  NAME", "2 OF 3  TIME ZONE", "3 OF 3  DISPLAY" };
    return T[_page];
  }
  Field* field() override { return (_page == 1 || _page == 2) ? &_f : NULL; }
  bool tapOutsideCloses() override { return false; }
  Rect bounds() override { Rect r = { 10, (int16_t) (BODY_Y + 6), 300, (int16_t) (BODY_H - 12) }; return r; }

  int render(Gfx& g, const Rect& r) override {
    if (_page == 0) {
      drawWordmark(g, r.x + 2, r.y, theme.ink, r.x - 8);
      g.text(R2_MD, r.x, r.y + 48, "A mesh radio you drive from its own keys.", theme.ink);
      static const char* L[5] = {
        "Roll to move. Click or ENTER opens, or sends.",
        "BACKSPACE deletes - and goes back if empty.",
        "SPACE on an empty line is the menu:",
        "everything the device can do, by typing.",
        "The bottom row always names the live keys.",
      };
      for (int i = 0; i < 5; i++) g.text(R2_MD, r.x, r.y + 68 + i * LINE_H, L[i], theme.ink2);
    } else if (_page == 1 || _page == 2) {
      const char* a = _page == 1 ? "What other nodes will see you as."
                                 : "Hours from UTC, like +01:00 or -05:00.";
      const char* b = _page == 1 ? "Send an advert afterwards so they learn it."
                                 : "Shown only: stored times stay UTC. No daylight";
      const char* c = _page == 1 ? "" : "saving - come back to this in spring and autumn.";
      g.text(R2_MD, r.x, r.y + 4, a, theme.ink);
      g.text(R2_MD, r.x, r.y + 4 + LINE_H, b, theme.ink2);
      g.text(R2_MD, r.x, r.y + 4 + LINE_H * 2, c, theme.ink2);
      int fy = r.y + 62;
      g.fill(r.x - 2, fy, r.w + 4, 22, theme.panel);
      g.hline(r.x - 2, fy + 22, r.w + 4, theme.hi);
      drawFieldLine(g, R2_BD, r.x + 4, fy + 4, r.w - 8, _f, theme.ink, true);
    } else {
      g.text(R2_MD, r.x, r.y + 4, "How the screen is lit. Change it any time", theme.ink);
      g.text(R2_MD, r.x, r.y + 4 + LINE_H, "from the menu: SPACE, then \"theme\".", theme.ink2);
      static const char* N[THEME_COUNT] = { "NIGHT", "DAY", "RED" };
      static const char* D[THEME_COUNT] = { "black field, for most light", "white field, for full sun",
                                            "red only, keeps night vision" };
      for (int i = 0; i < THEME_COUNT; i++) {
        int y = r.y + 46 + i * 24;
        bool sel = (cfg.theme == i);
        if (sel) drawSelection(g, r.x - 4, y, r.w + 4, 20);
        g.text(R2_BD, r.x + 4, y + 2, N[i], sel ? theme.sel_ink : theme.ink);
        g.text(R2_MD, r.x + 70, y + 2, D[i], sel ? theme.sel_ink : theme.ink2);
      }
    }
    return 500;
  }

  bool key(uint8_t k) override {
    if (_page == 0) {
      if (k == K_ENTER) { _page = 1; load(); }
      else if (k == K_BACK || k == K_ESC) finish();
      return true;
    }
    if (_page == 1) {
      if (k == K_ENTER) {
        if (_f.empty()) { shell().toast("A name cannot be empty", 1400, TOAST_WARN); return true; }
        if (strcmp(_f.buf, nodeName()) != 0) { setNodeName(_f.buf); riftLogf("node name set"); }
        _page = 2; load();
        return true;
      }
      if (_f.key(k, nowMs())) return true;
      if (k == K_BACK) { _page = 0; load(); }
      return true;
    }
    if (_page == 2) {
      if (k == K_ENTER) {
        int q = 0;
        if (!riftTzParse(_f.buf, &q)) { shell().toast("Need +HH:MM, minutes 00/15/30/45", 2200, TOAST_WARN); return true; }
        cfg.tz_quarters = q;
        _page = 3; load();
        return true;
      }
      if (_f.key(k, nowMs())) return true;
      if (k == K_BACK) { _page = 1; load(); }
      return true;
    }
    if (k == K_UP)   { cfg.theme = (uint8_t) ((cfg.theme + THEME_COUNT - 1) % THEME_COUNT); shell().applyTheme(cfg.theme); return true; }
    if (k == K_DOWN) { cfg.theme = (uint8_t) ((cfg.theme + 1) % THEME_COUNT); shell().applyTheme(cfg.theme); return true; }
    if (k == K_ENTER) { finish(); return true; }
    if (k == K_BACK) { _page = 2; load(); }
    return true;
  }
  void legend(Legend& l) override {
    if (_page == 0) { l.enter("Set up"); l.back("Skip"); }
    else if (_page == 3) { l.add(K_DOWN, R2_S_ARR_UD, "Choose"); l.enter("Finish"); l.back("Back"); }
    else { l.enter("Next"); l.back(_f.empty() ? "Back" : "Delete"); }
  }
};

static OnboardSheet& onboardSheet() { static OnboardSheet* s = makeBig<OnboardSheet>(); return *s; }

void openOnboarding() { onboardSheet().start(); shell().open(&onboardSheet()); }

}  // namespace r2
