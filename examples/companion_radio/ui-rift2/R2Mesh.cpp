#include "R2App.h"

// MeshCore's MESH. A UMSHNO engine has no hop hashes or advert-path cache to draw,
// and draws its own nodes and contacts instead: R2MeshUmsh.cpp.
#ifndef RIFT_UMSH

// MESH: who is out there, how far, and by what road.
//
// Three things on one panel, because the panel is wider than it is tall and a
// phone-shaped list wastes half of it. Across the top, the depth of the mesh: one
// column per hop count, fixed, so a column means the same thing from one look to
// the next. On the left, everyone heard, most recent first, favourites pinned.
// On the right, the node under the cursor: what it is, when it was heard, whether
// anything has ever come back from it, and the route its advert took drawn as
// what it is - a chain of repeaters, top to bottom.
//
// The chain is the network visualisation. A 320x240 panel cannot place forty
// nodes faithfully, and the classic build proved it twice; one route, hop by hop,
// with '?' where a hash is ambiguous, is a picture that is true.
//
// Typing filters by name or key prefix. '*' pins. ENTER offers what this node can
// actually be asked.

namespace r2 {

#define MESH_MAX 96
#define HOP_COLS 12          // 0..9, 10+, and unknown

static int hopColumn(uint8_t path_len) {
  if (riftHopsUnknown(path_len)) return HOP_COLS - 1;
  int h = (int) hopCount(path_len);
  return h > 10 ? 10 : h;
}

static const R2Icon& typeIcon(uint8_t type) {
  switch (type) {
    case RIFT_ADV_REPEATER: return R2_IC_REPEATER;
    case RIFT_ADV_ROOM:     return R2_IC_ROOM;
    case RIFT_ADV_SENSOR:   return R2_IC_SENSOR;
    default:                return R2_IC_PERSON;
  }
}

// The newest delivered direct message to a node: the only proof the device holds
// that it has ever reached it. An advert says the node is out there; an ack says
// something went there and came back.
static const RiftMsgLog::Entry* lastAck(const uint8_t* key6) {
  RiftConvKey want = riftConvDM(key6);
  RiftMsgLog& log = msgLog();
  for (int b = 0; b < log.count; b++) {
    const RiftMsgLog::Entry* e = log.peek(b);
    if (e == NULL) break;
    if (e->outgoing && e->delivered && riftConvSame(e->conv, want)) return e;
  }
  return NULL;
}

// ---- what a node can be asked -------------------------------------------------
enum { NA_MESSAGE = 1, NA_CONTROL, NA_READ, NA_FAV, NA_DETAILS };
static uint8_t s_na_key[7];
static Heard s_na_heard;
static bool s_na_have_heard = false;

static void nodeDetails() {
  static char L[8][56];
  const char* P[8];
  int n = 0;
  Contact ct;
  bool have = contactByKey(s_na_key, 6, &ct);
  char nm[48];
  translate(nm, s_na_have_heard && s_na_heard.name[0] ? s_na_heard.name : (have ? ct.name : "(unnamed)"), sizeof(nm));
  snprintf(L[n++], 56, "%s", nm);
  // The key, because it is the identity; the name is only what the node says.
  snprintf(L[n++], 56, "%02X%02X%02X%02X%02X%02X  " R2_S_BULLET "  %s", s_na_key[0], s_na_key[1], s_na_key[2],
           s_na_key[3], s_na_key[4], s_na_key[5], have ? riftAdvertTypeName(ct.type) : "not a contact");
  char route[52];
  int amb = 0;
  if (s_na_have_heard) {
    if (riftHopsUnknown(s_na_heard.path_len)) snprintf(L[n++], 56, "Advert: no route, heard by flood");
    else {
      routeText(s_na_heard.path, s_na_heard.path_len, route, 40, &amb);
      int hops = (int) hopCount(s_na_heard.path_len);
      if (hops == 0) snprintf(L[n++], 56, "Advert: direct");
      else if (amb > 0) snprintf(L[n++], 56, "Advert: %d hops, %d unresolved", hops, amb);
      else snprintf(L[n++], 56, "Advert: %s", route);
    }
  } else snprintf(L[n++], 56, "Not heard since boot");
  if (!have) snprintf(L[n++], 56, "Outbound: not a contact, nothing to send through");
  else if (riftHopsUnknown(ct.out_path_len)) snprintf(L[n++], 56, "Outbound: none stored - a send will flood");
  else {
    routeText(ct.out_path, ct.out_path_len, route, 40, &amb);
    int hops = (int) hopCount(ct.out_path_len);
    if (hops == 0) snprintf(L[n++], 56, "Outbound: direct");
    else if (amb > 0) snprintf(L[n++], 56, "Outbound: %d hops, %d unresolved", hops, amb);
    else snprintf(L[n++], 56, "Outbound: %s", route);
  }
  // Has the way there been moving: oldest to newest, the way a trend is read.
  RiftRouteLog& rl = riftRoutes();
  int changes = rl.countFor(s_na_key);
  if (changes == 0) snprintf(L[n++], 56, "Route steady since boot");
  else {
    char seq[32]; size_t u = 0;
    int take = changes < 4 ? changes : 4;
    seq[0] = 0;
    for (int i = take - 1; i >= 0; i--) {
      const RiftRouteChange* ch = rl.peekFor(s_na_key, i);
      if (ch == NULL) continue;
      u += (size_t) snprintf(seq + u, sizeof(seq) - u, "%s%d", u ? " " R2_S_ARR_R " " : "", (int) ch->hops);
      if (u >= sizeof(seq) - 1) break;
    }
    snprintf(L[n++], 56, "%sRoute changed %d time%s: %s hops", changes > 1 ? "!" : "", changes, changes == 1 ? "" : "s", seq);
  }
  for (int i = 0; i < n; i++) P[i] = L[i];
  shell().info("NODE", P, n);
}

static void onNodeAction(void*, int id) {
  if (id == NA_MESSAGE) {
    Conv c;
    if (convForPeer(s_na_key, &c)) openThread(c);
    else shell().toast("Not a contact yet", 1400, TOAST_WARN);
  } else if (id == NA_CONTROL || id == NA_READ) {
    openRepeater(s_na_key, false);
  } else if (id == NA_FAV) {
    RiftFavourites& fv = riftFavs();
    if (!fv.has(s_na_key) && fv.full()) { shell().toast("16 pinned nodes is the limit", 1600, TOAST_WARN); return; }
    bool now = fv.toggle(s_na_key);
    configSave();
    riftLogf("fav %02X%02X: %s", s_na_key[0], s_na_key[1], now ? "on" : "off");
    shell().toast(now ? "Pinned to the top of MESH" : "Unpinned", 1200);
  } else if (id == NA_DETAILS) {
    nodeDetails();
  }
}

static void nodeActions(const uint8_t* key6, const Heard* heard) {
  memset(s_na_key, 0, sizeof(s_na_key));
  memcpy(s_na_key, key6, 6);
  s_na_have_heard = heard != NULL;
  if (heard != NULL) s_na_heard = *heard;
  Contact ct;
  bool have = contactByKey(key6, 6, &ct);
  static char title[28];
  char nm[40];
  translate(nm, have ? ct.name : (heard ? heard->name : "NODE"), sizeof(nm));
  snprintf(title, sizeof(title), "%.26s", nm);
  MenuItem it[5];
  int n = 0;
  // Offered only when it would work: an action that will be refused is worse
  // than no action shown.
  if (have && riftCanDirectMessage(ct.type)) it[n++] = { ct.type == RIFT_ADV_ROOM ? "Open the room" : "Message", NA_MESSAGE, "", false };
  if (have && (ct.type == RIFT_ADV_REPEATER || ct.type == RIFT_ADV_ROOM)) it[n++] = { "Log in, status, commands", NA_CONTROL, "", false };
  if (have && ct.type == RIFT_ADV_SENSOR) it[n++] = { "Read telemetry", NA_READ, "", false };
  it[n++] = { riftFavs().has(key6) ? "Unpin" : "Pin to the top", NA_FAV, "*", false };
  it[n++] = { "Details and routes", NA_DETAILS, "", false };
  shell().menu(title, it, n, onNodeAction, NULL);
}

void openNodeActions(const uint8_t* key6) { nodeActions(key6, NULL); }

// ---- the screen ---------------------------------------------------------------
class MeshView : public View {
  Heard* _h;
  int _n = 0;
  ListNav _nav;
  uint8_t _sel_key[7];
  bool _have_sel = false;
  Field _filter;
  uint32_t _refreshed = 0;
  bool _fresh = false;
  int _cols[HOP_COLS];
  int _recent = 0, _total = 0, _maxhop = -1;
  int _inj_lo = 0, _inj_hi = 0;      // favourites listed from the contact table, not heard
  int _list_y = 0, _rows = 0;

  static const int HEAD_H = 44;
  static const int LIST_W = 180;

  bool notHeard(int i) const { return i >= _inj_lo && i < _inj_hi; }

  void capture() {
    if (_nav.sel < 0 || _nav.sel >= _n) { _have_sel = false; return; }
    memcpy(_sel_key, _h[_nav.sel].key, sizeof(_sel_key));
    _have_sel = true;
  }

  void refresh() {
    int n = heardList(_h, MESH_MAX);
    uint32_t now = nowMs();
    // The summary describes the mesh, not the query, so it is taken before the
    // filter narrows anything.
    for (int c = 0; c < HOP_COLS; c++) _cols[c] = 0;
    _recent = 0; _maxhop = -1; _total = n;
    for (int i = 0; i < n; i++) {
      _cols[hopColumn(_h[i].path_len)]++;
      if (now - _h[i].recv_ms < 1800000u) _recent++;
      if (!riftHopsUnknown(_h[i].path_len)) { int hh = (int) hopCount(_h[i].path_len); if (hh > _maxhop) _maxhop = hh; }
    }
    int live = 0;
    for (int i = 0; i < n; i++) {
      if (!riftNodeMatches(_h[i].name, _h[i].key, sizeof(_h[i].key), _filter.buf)) continue;
      if (live != i) _h[live] = _h[i];
      live++;
    }
    _n = live;

    // Favourites to the front, as a stable partition: the order behind them is
    // recency, and that order is the list's other answer.
    RiftFavourites& fv = riftFavs();
    int w = 0;
    for (int i = 0; i < _n; i++) {
      if (!fv.has(_h[i].key)) continue;
      if (w != i) { Heard t = _h[i]; memmove(&_h[w + 1], &_h[w], (size_t) (i - w) * sizeof(Heard)); _h[w] = t; }
      w++;
    }
    // And the favourites nobody has mentioned since boot: the cache is cleared at
    // startup, so without this a pinned node is missing exactly when it is wanted.
    _inj_lo = _inj_hi = w;
    for (int i = 0; i < fv.n && _n < MESH_MAX; i++) {
      bool present = false;
      for (int j = 0; j < _n && !present; j++) if (memcmp(_h[j].key, fv.keys[i], RIFT_FAV_KEY_LEN) == 0) present = true;
      if (present) continue;
      Heard p;
      memset(&p, 0, sizeof(p));
      memcpy(p.key, fv.keys[i], RIFT_FAV_KEY_LEN);
      Contact ct;
      if (contactByKey(fv.keys[i], RIFT_FAV_KEY_LEN, &ct)) snprintf(p.name, sizeof(p.name), "%s", ct.name);
      p.path_len = RIFT_PATH_UNKNOWN;
      if (!riftNodeMatches(p.name, p.key, sizeof(p.key), _filter.buf)) continue;
      memmove(&_h[_inj_hi + 1], &_h[_inj_hi], (size_t) (_n - _inj_hi) * sizeof(Heard));
      _h[_inj_hi] = p;
      _inj_hi++; _n++;
    }

    // Re-find the selection by key. If it is gone the cursor adopts what is there
    // now, which is visible; carrying it silently onto another node is not.
    if (_have_sel) {
      int at = -1;
      for (int i = 0; i < _n; i++) if (memcmp(_h[i].key, _sel_key, sizeof(_sel_key)) == 0) { at = i; break; }
      if (at >= 0) _nav.sel = at; else _have_sel = false;
    }
    if (_nav.sel >= _n) _nav.sel = _n > 0 ? _n - 1 : 0;
    if (!_have_sel) capture();
    _refreshed = now; _fresh = true;
  }

  void drawHead(Gfx& g, const Rect& r) {
    char t[64];
    int y = r.y;
    if (!_filter.empty()) {
      g.icon(R2_IC_SEARCH, PAD, y + 3, theme.hi);
      drawFieldLine(g, R2_BD, PAD + 17, y + 2, 130, _filter, theme.ink, true);
      // "3 of 42", so the count that vanished is still on screen: a query that
      // matches nothing reads as 0 of 42 rather than as an empty mesh.
      snprintf(t, sizeof(t), "%d OF %d", _n, _total);
      g.textRight(R2_SM, SCREEN_W - PAD, y + 4, t, theme.ink3);
    } else {
      if (_maxhop >= 0) snprintf(t, sizeof(t), "%d HEARD  " R2_S_BULLET "  %d IN 30 MIN  " R2_S_BULLET "  DEEPEST %d HOPS", _total, _recent, _maxhop);
      else snprintf(t, sizeof(t), "%d HEARD", _total);
      g.text(R2_SM, PAD, y + 4, t, theme.ink3);
      if (pathCacheUsed() >= pathCacheSize() && pathEvictions() > 0) {
        snprintf(t, sizeof(t), "CACHE FULL  %u LOST", pathEvictions());
        g.textRight(R2_SM, SCREEN_W - PAD, y + 4, t, theme.warn);
      }
    }

    // Depth: one column per hop count, fixed, so a column means the same thing
    // from one look to the next. The count is a number - a bar two pixels tall
    // cannot say "1" - and the bar under it is a length, compared along the row.
    int maxc = 1, sel_col = -1;
    for (int c = 0; c < HOP_COLS; c++) if (_cols[c] > maxc) maxc = _cols[c];
    if (_n > 0 && !notHeard(_nav.sel)) sel_col = hopColumn(_h[_nav.sel].path_len);
    const int cw = 25, x0 = PAD + 1, bw = cw - 4;
    static const char* LAB[HOP_COLS] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10+", "?" };
    for (int c = 0; c < HOP_COLS; c++) {
      int x = x0 + c * cw + (c == HOP_COLS - 1 ? 6 : 0);
      bool sel = (c == sel_col);
      if (sel) g.fill(x - 1, y + 15, bw + 2, 12, theme.accent);
      if (_cols[c] > 0) {
        char n[6];
        snprintf(n, sizeof(n), "%d", _cols[c]);
        g.textCentre(R2_SM, x + bw / 2, y + 15, n, sel ? theme.on_accent : theme.ink);
      }
      g.hline(x, y + 30, bw, theme.line);
      if (_cols[c] > 0) {
        int len = (_cols[c] * bw + maxc - 1) / maxc;
        if (len < 2) len = 2;
        g.fill(x, y + 28, len, 3, sel ? theme.hi : theme.ink2);
      }
      g.textCentre(R2_SM, x + bw / 2, y + 31, LAB[c], sel ? theme.hi : theme.ink3);
    }
    g.hline(0, y + HEAD_H - 1, SCREEN_W, theme.line);
  }

  void drawRow(Gfx& g, int y, int i, bool sel) {
    const Heard& h = _h[i];
    if (sel) drawSelection(g, 0, y, LIST_W - 4, ROW_H);
    Color ink = sel ? theme.sel_ink : theme.ink;
    Color dim = sel ? theme.sel_ink : theme.ink2;
    bool nh = notHeard(i);
    // Freshness is a shape: filled inside half an hour, hollow after, and nothing
    // at all for a node that has not been heard - a hollow mark there would claim
    // an observation that never happened.
    if (!nh) g.text(R2_SM, PAD, y + 2, (nowMs() - h.recv_ms) < 1800000u ? R2_S_DOT : R2_S_RING, ink);
    char nm[40];
    translate(nm, h.name[0] ? h.name : "(unnamed)", sizeof(nm));
    bool fav = riftFavs().has(h.key);
    int name_w = LIST_W - 4 - (PAD + 13) - 60 - (fav ? 13 : 0);
    int nw = g.textFit(fav ? R2_BD : R2_MD, PAD + 13, y, name_w, nm, ink);
    if (fav) g.icon(R2_IC_STAR, PAD + 13 + nw + 3, y + 2, sel ? theme.sel_ink : theme.hi);
    // Hops in a box, the same square the route chain is made of. A bare "3h"
    // beside an age of "40m" read as three hours forty.
    char t[8];
    if (riftHopsUnknown(h.path_len)) snprintf(t, sizeof(t), "?");
    else snprintf(t, sizeof(t), "%d", (int) hopCount(h.path_len));
    const int hx = LIST_W - 59;
    g.frame(hx, y + 2, 17, 12, riftHopsUnknown(h.path_len) ? dim : ink);
    g.textCentre(R2_SM, hx + 9, y + 2, t, riftHopsUnknown(h.path_len) ? dim : ink);
    if (nh) snprintf(t, sizeof(t), "-");
    else ageText(nowMs() - h.recv_ms, t, sizeof(t));
    g.textRight(R2_SM, LIST_W - 13, y + 2, t, dim);
  }

  // The node under the cursor, in the right-hand pane.
  void drawDetail(Gfx& g, const Rect& r, int top) {
    const int x = LIST_W + 6, w = SCREEN_W - x - PAD;
    g.vline(LIST_W, top, r.bottom() - top, theme.line);
    if (_n == 0) return;
    const Heard& h = _h[_nav.sel];
    bool nh = notHeard(_nav.sel);
    Contact ct;
    bool have = contactByKey(h.key, 6, &ct);
    int y = top + 3;
    char nm[40], t[48];
    translate(nm, h.name[0] ? h.name : "(unnamed)", sizeof(nm));
    g.icon(typeIcon(have ? ct.type : RIFT_ADV_CHAT), x, y + 2, theme.hi);
    y += wrapDraw(g, R2_BD, x + 16, y, w - 16, nm, theme.ink, LINE_H, 0, 2) * LINE_H;
    snprintf(t, sizeof(t), "%02X%02X%02X  %s", h.key[0], h.key[1], h.key[2],
             have ? riftAdvertTypeName(ct.type) : "not a contact");
    g.textFit(R2_SM, x, y, w, t, theme.ink3);
    y += 15;

    char age[RIFT_AGE_BUF_LEN], clk[8];
    if (nh) snprintf(t, sizeof(t), "not heard since boot");
    else {
      ageText(nowMs() - h.recv_ms, age, sizeof(age));
      clockText(h.recv_utc, clk, sizeof(clk));
      if (riftClockPlausible(h.recv_utc) && riftClockPlausible(nowUtc())) snprintf(t, sizeof(t), "%s ago  " R2_S_BULLET "  %s", age, clk);
      else snprintf(t, sizeof(t), "heard %s ago", age);     // no invented clock time
    }
    g.textFit(R2_MD, x, y, w, t, theme.ink2);
    y += LINE_H;
    // The one line that says the road works in the direction that matters.
    const RiftMsgLog::Entry* ack = lastAck(h.key);
    if (ack != NULL) {
      snprintf(t, sizeof(t), R2_S_CHECK " reached in %u.%us", (unsigned) (ack->trip_ms / 1000u), (unsigned) ((ack->trip_ms % 1000u) / 100u));
      g.textFit(R2_MD, x, y, w, t, theme.ok);
    } else {
      g.textFit(R2_MD, x, y, w, have && riftCanDirectMessage(ct.type) ? "no ack from it yet" : "", theme.ink3);
    }
    y += LINE_H + 3;

    // ---- the route, as a chain from this device down to the node
    g.hline(x, y, w, theme.line);
    y += 3;
    if (nh) { g.textFit(R2_SM, x, y, w, "NO ROUTE HEARD", theme.ink3); return; }
    const int cx = x + 4, pitch = 13;
    int hops = riftHopsUnknown(h.path_len) ? -1 : (int) hopCount(h.path_len);
    int hsz = (int) hashSize(h.path_len);
    int room = (r.bottom() - y - 2) / pitch;         // rows available, ends included
    int y0 = y;
    auto node = [&](int row, const char* label, bool solid, Color ink) {
      int yy = y0 + row * pitch;
      if (solid) g.fill(cx - 3, yy + 3, 7, 7, ink);
      else g.frame(cx - 3, yy + 3, 7, 7, ink);
      g.textFit(R2_SM, cx + 9, yy + 1, w - 14, label, ink);
    };
    if (hops < 0) {
      node(0, "THIS DEVICE", true, theme.ink2);
      g.textFit(R2_SM, cx + 9, y0 + pitch + 1, w - 14, "route unknown:", theme.ink3);
      g.textFit(R2_SM, cx + 9, y0 + pitch * 2 + 1, w - 14, "heard by flood", theme.ink3);
      return;
    }
    // ends plus hops, squeezed to fit: the far end is the part worth keeping
    int rows = hops + 2;
    int skip = rows > room ? rows - room + 1 : 0;      // hops hidden behind one "more" row
    int shown_rows = skip ? room : rows;
    g.vline(cx, y0 + 6, (shown_rows - 1) * pitch, h.confirmed ? theme.ok : theme.ink3);
    node(0, "THIS DEVICE", true, theme.ink2);
    int row = 1;
    for (int k = 0; k < hops; k++) {
      if (skip && k >= 1 && k < 1 + skip) {
        if (k == 1) { char m[24]; snprintf(m, sizeof(m), R2_S_ELLIP " %d more", skip); g.textFit(R2_SM, cx + 9, y0 + row * pitch + 1, w - 14, m, theme.ink3); row++; }
        continue;
      }
      char resolved[32], label[40];
      int via = resolveHash(&h.path[k * hsz], (uint8_t) hsz, resolved, sizeof(resolved));
      // Unknown and ambiguous both read '?', with the hash, and never a guess.
      if (via == RIFT_RESOLVE_UNIQUE) translate(label, resolved, sizeof(label));
      else snprintf(label, sizeof(label), "? %02X%s", h.path[k * hsz], via == RIFT_RESOLVE_AMBIGUOUS ? " ambiguous" : "");
      node(row++, label, false, via == RIFT_RESOLVE_UNIQUE ? theme.ink : theme.ink2);
    }
    node(row, nm, true, theme.hi);
  }

 public:
  MeshView() { _h = (Heard*) bigAlloc(sizeof(Heard) * MESH_MAX); _filter.set("", 16); memset(_sel_key, 0, sizeof(_sel_key)); }

  const char* title() override { return "MESH"; }
  Field* field() override { return &_filter; }
  void onEnter() override { _fresh = false; }

  int render(Gfx& g, const Rect& r) override {
    if (!_fresh || nowMs() - _refreshed >= 3000) refresh();
    drawHead(g, r);
    int top = r.y + HEAD_H;
    _list_y = top + 2;
    _rows = (r.bottom() - _list_y) / ROW_H;
    if (_n == 0) {
      Rect e = { 0, (int16_t) top, SCREEN_W, (int16_t) (r.bottom() - top) };
      if (!_filter.empty()) drawEmpty(g, e, "Nothing matches", "The nodes are there; the search found none. BACKSPACE clears it.");
      // "since boot" is part of the claim: the cache is cleared at startup, so an
      // empty list after a restart is normal and not a fault.
      // This map is drawn from MeshCore's adverts and hop hashes. On a network whose
      // protocol has neither, it is empty because there is nothing to draw, and it
      // says so rather than suggesting an advert that is not there to send.
      else if (!hasCap(CAP_PATHS)) drawEmpty(g, e, "No route map on this network", "Nodes and routes are MeshCore's. Messages work as usual.");
      else drawEmpty(g, e, "No nodes heard since boot", "SPACE, then \"advert\" asks neighbours to answer.");
      return 1000;
    }
    _nav.window(_n, _rows);
    g.clip(0, _list_y, LIST_W, _rows * ROW_H);
    for (int i = _nav.top; i < _n && i < _nav.top + _rows; i++) drawRow(g, _list_y + (i - _nav.top) * ROW_H, i, i == _nav.sel);
    g.clip(r);
    g.thumb(LIST_W - 3, _list_y, _rows * ROW_H, _nav.top, _n, _rows);
    drawDetail(g, r, top);
    return 1000;
  }

  void toggleFav() {
    if (_n == 0) return;
    RiftFavourites& fv = riftFavs();
    const uint8_t* key = _h[_nav.sel].key;
    if (!fv.has(key) && fv.full()) { shell().toast("16 pinned nodes is the limit", 1600, TOAST_WARN); return; }
    bool now = fv.toggle(key);
    configSave();
    riftLogf("fav %02X%02X: %s", key[0], key[1], now ? "on" : "off");
    refresh();       // it has just changed which group it sorts into; the cursor follows by key
  }

  bool key(uint8_t k) override {
    if (!_fresh) refresh();       // a key must not act on the list as it was last drawn
    if (k == K_UP || k == K_DOWN) { _nav.key(k, _n); capture(); return true; }
    if (k == K_ENTER) {
      if (_n > 0) nodeActions(_h[_nav.sel].key, notHeard(_nav.sel) ? NULL : &_h[_nav.sel]);
      return true;
    }
    if (k == K_LEFT || k == K_RIGHT) return !_filter.empty();
    // '*' pins, and is taken out of the query: no node name holds one and no hex
    // key can, so it costs the search nothing.
    if (k == '*') { toggleFav(); return true; }
    bool had = !_filter.empty();
    if (_filter.key(k, nowMs())) { _have_sel = false; _nav.reset(); refresh(); return true; }
    if (k == K_BACK && had) return true;
    return false;
  }

  bool tap(int x, int y) override {
    if (x >= LIST_W) { if (_n > 0) nodeActions(_h[_nav.sel].key, notHeard(_nav.sel) ? NULL : &_h[_nav.sel]); return true; }
    int i = _nav.hit(y, _list_y, ROW_H, _n, _rows);
    if (i < 0) return false;
    // A tap on the row already under the cursor opens it; the first tap selects.
    if (i == _nav.sel) nodeActions(_h[i].key, notHeard(i) ? NULL : &_h[i]);
    _nav.sel = i; capture();
    return true;
  }

  bool drag(int dy) override { if (!_nav.drag(dy, _n)) return false; capture(); return true; }

  void legend(Legend& l) override {
    l.enter("Node");
    if (_filter.empty()) { l.letter('*', "*", "Pin"); l.menu(); l.add(0, "A-Z", "Find"); }
    else l.back("Clear");
  }
};

View* meshView() { static MeshView* v = makeBig<MeshView>(); return v; }

// ---- discovery: which repeaters can hear us, right now -------------------------
//
// The two SNR columns are the point. RX is how well the answer was heard; TX is
// what the repeater measured on our request. Nothing else on the device can show
// the second one, and an asymmetric link is exactly what is worth knowing before
// relying on a route.
class DiscoverSheet : public Sheet {
  ListNav _nav;
 public:
  const char* title() override { return discovering() ? "LISTENING FOR REPEATERS" : "REPEATERS IN RANGE"; }
  Rect bounds() override { Rect r = { 4, (int16_t) (BODY_Y + 6), 312, (int16_t) (BODY_H - 12) }; return r; }
  int render(Gfx& g, const Rect& r) override {
    int n = discoverCount();
    bool live = discovering();
    char t[40];
    g.text(R2_SM, r.x, r.y, "REPEATER", theme.ink3);
    g.textRight(R2_SM, r.x + r.w - 84, r.y, "HEARD IT", theme.ink3);
    g.textRight(R2_SM, r.x + r.w - 8, r.y, "IT HEARD US", theme.ink3);
    if (live) { snprintf(t, sizeof(t), "%us", (unsigned) (discoverElapsedMs() / 1000)); g.textRight(R2_SM, r.x + r.w - 150, r.y, t, theme.hi); }
    g.hline(r.x, r.y + 13, r.w, theme.line);
    const int top = r.y + 16, rows = (r.h - 16) / ROW_H;
    if (n == 0) {
      Rect e = { r.x, (int16_t) top, r.w, (int16_t) (r.h - 16) };
      // Answers arrive over seconds by design, so an empty list one second in
      // means nothing yet and must not read as none found.
      if (live) drawEmpty(g, e, "Waiting for replies", "Repeaters answer after a random delay.");
      else drawEmpty(g, e, "No repeater answered", "Zero hop asks direct neighbours only. Move, or try again.");
      return live ? 500 : 1000;
    }
    _nav.window(n, rows);
    for (int i = _nav.top; i < n && i < _nav.top + rows; i++) {
      Discovered d;
      if (!discoverGet(i, &d)) continue;
      int y = top + (i - _nav.top) * ROW_H;
      bool sel = i == _nav.sel;
      if (sel) drawSelection(g, r.x - 4, y, r.w + 4, ROW_H);
      Color ink = sel ? theme.sel_ink : theme.ink;
      char label[40];
      // A repeater can answer without ever having sent an advert: then the key
      // prefix is what there honestly is.
      if (d.name[0]) translate(label, d.name, sizeof(label));
      else snprintf(label, sizeof(label), "%02X%02X%02X%02X" R2_S_ELLIP, d.key[0], d.key[1], d.key[2], d.key[3]);
      g.textFit(R2_MD, r.x, y, r.w - 160, label, ink);
      int q = d.snr_rx4;
      snprintf(t, sizeof(t), "%s%d.%d dB", q < 0 ? "-" : "", (q < 0 ? -q : q) / 4, ((q < 0 ? -q : q) % 4) * 25 / 10);
      g.textRight(R2_MD, r.x + r.w - 84, y, t, ink);
      q = d.snr_tx4;
      snprintf(t, sizeof(t), "%s%d.%d dB", q < 0 ? "-" : "", (q < 0 ? -q : q) / 4, ((q < 0 ? -q : q) % 4) * 25 / 10);
      // a link they hear worse than we do is the asymmetric case this exists for
      g.textRight(R2_MD, r.x + r.w - 8, y, t, sel ? theme.sel_ink : (d.snr_tx4 < 0 ? theme.warn : theme.ink));
    }
    return live ? 500 : 1000;
  }
  bool key(uint8_t k) override {
    int n = discoverCount();
    if (_nav.key(k, n)) return true;
    if (k == K_ENTER) {
      if (n == 0) { if (!discovering()) startDiscover(); return true; }
      Discovered d;
      if (!discoverGet(_nav.sel, &d)) return true;
      uint8_t key[6];
      memcpy(key, d.key, 6);
      // Closing does not cancel the round: late replies are still collected.
      shell().close();
      nodeActions(key, NULL);
      return true;
    }
    if (k == K_BACK || k == K_ESC) return false;
    return true;
  }
  bool drag(int dy) override { return _nav.drag(dy, discoverCount()); }
  void legend(Legend& l) override {
    if (discoverCount() == 0) { if (!discovering()) l.enter("Ask again"); }
    else l.enter("Node");
    l.back("Close");
  }
};

static DiscoverSheet& discoverSheet() { static DiscoverSheet* s = makeBig<DiscoverSheet>(); return *s; }

void startDiscover() {
  // Refused rather than restarted while a round runs: the tag names the round,
  // and a restart would discard replies still arriving from the first.
  if (!discovering()) {
    if (!discoverStart()) { shell().toast("No packet free - try again", 1400, TOAST_WARN); return; }
    riftLogf("discover 0-hop started");
  }
  if (shell().sheet() != &discoverSheet()) shell().open(&discoverSheet());
}

// Not offered: meshCaps() has no CAP_CONTACT_ADD. MeshCore adds contacts from adverts.
void flowAddContact() {}

}  // namespace r2

#endif  // !RIFT_UMSH
