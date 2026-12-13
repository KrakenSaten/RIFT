#include "R2App.h"

// HOME: is the mesh alive, and who is talking.
//
// The classic build asked those on two screens - a signal dashboard and COMMS -
// and you chose which one to be looking at. Picking the device up answers both at
// once here: the pulse across the top is the radio (state, last packet, twenty
// minutes of traffic by kind), and under it every conversation with its newest
// line, so the common case - "did anyone say anything" - needs no keypress at all.
//
// Typing filters, and a filter also reaches people you have never written to,
// which is how a first message starts. ENTER opens. The pulse is the first stop
// above the list: ENTER there is the air log, the detail behind the summary.

namespace r2 {

#define HOME_MAX_CONV 80

class HomeView : public View {
  Conv* _conv;
  int _n = 0;
  ListNav _nav;
  bool _on_pulse = false;
  Field _filter;
  uint32_t _built_at = 0;
  uint32_t _rev = 0xFFFFFFFFu;
  bool _have_sel = false;
  RiftConvKey _sel_key;
  int _list_y = 0, _rows = 0;

  static const int PULSE_H = 62;

  // Anything that would change a row. Cheap to compute, so the list is rebuilt
  // when it would differ rather than on a timer alone.
  uint32_t revision() const {
    return (uint32_t) msgLog().count * 131u + (uint32_t) unread().total() * 31u
         + (uint32_t) drafts().n * 7u + (uint32_t) riftMutes().count() + msgLog().entries[0].timestamp;
  }

  void rebuild() {
    _n = convList(_conv, HOME_MAX_CONV, _filter.buf);
    _built_at = nowMs();
    _rev = revision();
    // The selection is an identity. The list reorders when a message arrives, and
    // a cursor held as an index would then be on somebody else - ENTER would open
    // the wrong conversation.
    if (_have_sel) {
      for (int i = 0; i < _n; i++) {
        if (riftConvSame(_conv[i].key, _sel_key)) { _nav.sel = i; return; }
      }
    }
    capture();
  }

  void capture() {
    if (_nav.sel >= _n) _nav.sel = _n > 0 ? _n - 1 : 0;
    _have_sel = _n > 0;
    if (_have_sel) _sel_key = _conv[_nav.sel].key;
  }

  void drawPulse(Gfx& g, const Rect& r) {
    const int x = PAD, y = r.y;
    uint32_t now = nowMs();
    uint32_t since = now - lastRxMs();
    int act = riftMeshActivity(heardMesh(), since);

    if (_on_pulse) { g.fill(0, y, SCREEN_W, PULSE_H - 2, theme.panel); g.fill(0, y, 3, PULSE_H - 2, theme.accent); }

    // The state as a block: filled while the mesh is being heard, hollow once it
    // has gone idle. Fill against outline, because that survives sunlight and a
    // dimmer grey does not.
    const char* word = "NO SIGNAL";
    int cx = x;
    if (act == RIFT_MESH_ACTIVE) { word = "LIVE"; cx += g.chip(R2_BD, x, y + 4, word, theme.ok, theme.bg, 6, 1); }
    else if (act == RIFT_MESH_NEVER) { cx += g.chip(R2_BD, x, y + 4, word, theme.warn, theme.on_warn, 6, 1); }
    else {
      word = (act == RIFT_MESH_IDLE) ? "IDLE" : "QUIET";
      int w = Gfx::textWidth(R2_BD, word) + 12;
      g.frame(x, y + 4, w, 15, theme.ink2);
      g.text(R2_BD, x + 6, y + 4, word, theme.ink);
      cx += w;
    }
    char t[64], age[RIFT_AGE_BUF_LEN];
    int right = SCREEN_W - PAD;
    if (heardMesh()) {
      snprintf(t, sizeof(t), "%.0f dBm  SNR %.0f", lastRssi(), lastSnr());
      right -= Gfx::textWidth(R2_MD, t);
      g.text(R2_MD, right, y + 4, t, theme.ink);
      ageText(since, age, sizeof(age));
      snprintf(t, sizeof(t), "%s ago  " R2_S_BULLET "  %lu heard", age, (unsigned long) rxCount());
    } else {
      snprintf(t, sizeof(t), "nothing heard since boot");
    }
    g.textFit(R2_MD, cx + 8, y + 4, right - cx - 16, t, theme.ink2);

    // Twenty minutes of what was heard, a column a minute, stacked by kind.
    RiftActivity& a = riftActivity();
    riftActivityRoll(&a, now);                 // silence advances history too
    uint32_t peak = 0;
    for (int i = 0; i < RIFT_ACT_MINUTES; i++) {
      uint32_t tot = riftActivityTotal(riftActivityAt(&a, i));
      if (tot > peak) peak = tot;
    }
    const uint32_t scale = riftActivityScale(peak);
    const int gx = x, gh = 22, base = y + 46;
    const int pitch = (SCREEN_W - 2 * PAD) / RIFT_ACT_MINUTES, bw = pitch - 3;
    for (int i = 0; i < RIFT_ACT_MINUTES; i++) {
      int bx = gx + pitch * i;
      g.hline(bx, base, bw, theme.line);
      uint8_t px[RIFT_ACT_CLASSES];
      riftActivityStack(riftActivityAt(&a, i), scale, gh, px);
      int yy = base;
      for (int k = 0; k < RIFT_ACT_CLASSES; k++) {
        if (!px[k]) continue;
        yy -= px[k];
        g.fill(bx, yy, bw, px[k], riftActivityColour(k, theme.id == THEME_DAY));
      }
    }
    // Under the columns: the scale on the left, and on the right whichever of
    // three things most needs saying - an opening, a full contact table, or
    // otherwise what the colours mean.
    if (contactsFull()) {
      snprintf(t, sizeof(t), "CONTACTS FULL %d/%d", contactCount(), contactCapacity());
      g.text(R2_SM, x, y + 48, t, theme.warn);
    } else {
      snprintf(t, sizeof(t), "20 MIN  " R2_S_BULLET "  PEAK %lu", (unsigned long) peak);
      g.text(R2_SM, x, y + 48, t, theme.ink3);
    }
    const RiftTropo& tr = riftTropoState();
    if (tr.active) {
      snprintf(t, sizeof(t), R2_S_UP " TROPO OPEN  PEAK %d HOPS", (int) tr.peak_hops);
      g.textRight(R2_SM, SCREEN_W - PAD, y + 48, t, theme.warn);
    } else {
      static const int KEY[5] = { RIFT_ACT_ADVERT, RIFT_ACT_CHANNEL, RIFT_ACT_TXT, RIFT_ACT_ACK, RIFT_ACT_UNKNOWN };
      static const char* NAME[5] = { "ADV", "CHAN", "MSG", "ACK", "OTHER" };
      int kx = SCREEN_W - PAD;
      for (int i = 4; i >= 0; i--) {
        kx -= Gfx::textWidth(R2_SM, NAME[i]);
        g.text(R2_SM, kx, y + 48, NAME[i], theme.ink3);
        kx -= 8;
        g.fill(kx, y + 51, 5, 6, riftActivityColour(KEY[i], theme.id == THEME_DAY));
        kx -= 7;
      }
    }
    g.hline(0, y + PULSE_H - 1, SCREEN_W, theme.line);
  }

  void drawRow(Gfx& g, int y, const Conv& c, bool sel) {
    if (sel) drawSelection(g, 0, y, SCREEN_W - 6, ROW_H);
    Color ink = sel ? theme.sel_ink : theme.ink;
    Color dim = sel ? theme.sel_ink : theme.ink2;

    // What kind of thing this is, in the place a row is scanned first. A channel
    // carries its identity colour here and nowhere else on the row.
    if (c.is_channel) {
      Color cc = riftChannelColour(c.channel_idx);
      g.icon(R2_IC_HASH, PAD, y + 2, sel ? theme.sel_ink : (cc != RIFT_CHAN_COL_NONE ? cc : theme.ink2));
    } else {
      Color nc = riftNameColour(c.name);
      g.icon(c.is_room ? R2_IC_ROOM : R2_IC_PERSON, PAD, y + 2,
             sel ? theme.sel_ink : (nc != RIFT_CHAN_COL_NONE ? nc : theme.ink2));
    }

    char nm[40];
    translate(nm, c.name, sizeof(nm));
    const char* shown = (c.is_channel && nm[0] == '#') ? nm + 1 : nm;   // the mark already says '#'
    int nw = g.textFit(c.unread ? R2_BD : R2_MD, PAD + 17, y, 92, shown, ink);

    // Right to left: age, then the marks that say something about this row.
    int rx = SCREEN_W - 12;
    char age[RIFT_AGE_BUF_LEN + 2];
    uint32_t now = nowUtc();
    if (c.last_ts == 0) age[0] = 0;
    else if (!riftClockPlausible(now) || now < c.last_ts) snprintf(age, sizeof(age), "?");
    else riftFormatAgeSecs(now - c.last_ts, age, sizeof(age));
    g.textRight(R2_SM, rx, y + 2, age, dim);
    rx -= 26;
    if (c.unread) {
      char u[6];
      snprintf(u, sizeof(u), c.unread > 99 ? "99+" : "%d", (int) c.unread);
      int w = Gfx::textWidth(R2_SM, u) + 10;
      rx -= w;
      g.slab(rx, y + 2, w, 12, sel ? theme.sel_ink : theme.accent, 1, 1);
      g.text(R2_SM, rx + 5, y + 2, u, sel ? theme.sel_bg : theme.on_accent);
      rx -= 4;
    }
    if (c.has_draft) { rx -= 12; g.icon(R2_IC_DRAFT, rx, y + 2, dim); rx -= 3; }
    if (c.muted)     { rx -= 12; g.icon(R2_IC_MUTE, rx, y + 2, dim); rx -= 3; }

    int px0 = PAD + 17 + (nw < 60 ? 60 : nw) + 8;
    if (rx - px0 > 30) {
      if (c.preview[0]) g.textFit(R2_MD, px0, y, rx - px0, c.preview, dim);
      else if (!c.has_history) g.textFit(R2_MD, px0, y, rx - px0, c.is_channel ? "no messages yet" : "say hello", sel ? theme.sel_ink : theme.ink3);
    }
  }

 public:
  HomeView() { _conv = (Conv*) bigAlloc(sizeof(Conv) * HOME_MAX_CONV); _filter.set("", 20); }

  const char* title() override { return "HOME"; }
  Field* field() override { return &_filter; }
  void onEnter() override { _rev = 0xFFFFFFFFu; }

  int render(Gfx& g, const Rect& r) override {
    if (_rev != revision() || nowMs() - _built_at > 2000) rebuild();
    drawPulse(g, r);

    int y = r.y + PULSE_H;
    // One line between the pulse and the list: the filter while there is one,
    // otherwise what the list is.
    if (!_filter.empty()) {
      g.icon(R2_IC_SEARCH, PAD, y + 2, theme.hi);
      drawFieldLine(g, R2_BD, PAD + 17, y + 1, 150, _filter, theme.ink, true);
      char t[32];
      snprintf(t, sizeof(t), "%d MATCH%s", _n, _n == 1 ? "" : "ES");
      g.textRight(R2_SM, SCREEN_W - PAD, y + 3, t, theme.ink3);
    } else {
      char t[40];
      int un = (int) unread().total();
      if (un > 0) snprintf(t, sizeof(t), "CONVERSATIONS  " R2_S_BULLET "  %d UNREAD", un);
      else snprintf(t, sizeof(t), "CONVERSATIONS");
      // On a RIFT with two engines the same screen can be either mesh, so the
      // conversations say which network they are on, where the rule has room.
      if (dualMesh()) {
        const char* net = protoTag(meshProto());
        int nw = Gfx::textWidth(R2_SM, net);
        drawSection(g, PAD, y + 1, SCREEN_W - 2 * PAD - nw - 6, t);
        g.text(R2_SM, SCREEN_W - PAD - nw, y + 3, net, theme.hi);
      } else {
        drawSection(g, PAD, y + 1, SCREEN_W - 2 * PAD, t);
      }
    }
    y += 17;
    _list_y = y;
    _rows = (r.bottom() - y) / ROW_H;

    if (_n == 0) {
      Rect e = { 0, (int16_t) y, SCREEN_W, (int16_t) (r.bottom() - y) };
      if (!_filter.empty()) drawEmpty(g, e, "Nobody by that name", "BACKSPACE clears the search.");
      else drawEmpty(g, e, "No channels yet", "SPACE opens the menu - New channel is in it.");
      return 1000;
    }
    _nav.window(_n, _rows);
    for (int i = _nav.top; i < _n && i < _nav.top + _rows; i++) {
      drawRow(g, y + (i - _nav.top) * ROW_H, _conv[i], !_on_pulse && i == _nav.sel);
    }
    g.thumb(SCREEN_W - 3, y, _rows * ROW_H, _nav.top, _n, _rows);
    return 1000;
  }

  bool key(uint8_t k) override {
    if (_rev != revision()) rebuild();     // a key must not act on the list as it was last drawn
    if (k == K_UP) {
      if (_on_pulse) return true;
      if (_nav.sel == 0 && _filter.empty()) { _on_pulse = true; return true; }
      _nav.key(k, _n); capture();
      return true;
    }
    if (k == K_DOWN) {
      if (_on_pulse) { _on_pulse = false; return true; }
      _nav.key(k, _n); capture();
      return true;
    }
    if (k == K_ENTER) {
      if (_on_pulse) { openAirLog(); return true; }
      if (_n > 0) {
        Conv c = _conv[_nav.sel];
        _filter.clear();
        openThread(c);
      }
      return true;
    }
    if (k == K_LEFT || k == K_RIGHT) { if (_filter.empty()) return false; return true; }
    bool had = !_filter.empty();
    if (_filter.key(k, nowMs())) {
      _on_pulse = false; _have_sel = false; _nav.reset();
      rebuild();
      return true;
    }
    if (k == K_BACK && had) return true;
    return false;
  }

  bool tap(int x, int y) override {
    (void) x;
    if (y < _list_y - 17) { _on_pulse = true; openAirLog(); return true; }
    int i = _nav.hit(y, _list_y, ROW_H, _n, _rows);
    if (i < 0) return false;
    _on_pulse = false; _nav.sel = i; capture();
    Conv c = _conv[i];
    _filter.clear();
    openThread(c);
    return true;
  }

  bool drag(int dy) override {
    if (_on_pulse) return false;
    if (!_nav.drag(dy, _n)) return false;
    capture();
    return true;
  }

  void legend(Legend& l) override {
    if (_on_pulse) { l.enter("Air log"); l.menu(); return; }
    l.enter("Open");
    if (_filter.empty()) { l.menu(); l.add(0, "A-Z", "Find"); }
    else l.back("Clear");
  }

  void commands(CmdSink& s) override {
    if (_on_pulse || _n == 0) return;
    const Conv& c = _conv[_nav.sel];
    char nm[36], t[40];
    translate(nm, c.name, sizeof(nm));
    if (c.is_channel) {
      snprintf(t, sizeof(t), c.muted ? "Unmute %s" : "Mute %s", nm);
      s.add(1, t, "CHANNEL");
      snprintf(t, sizeof(t), "Region scope for %s", nm);
      if (hasCap(CAP_PATHS)) s.add(2, t, "CHANNEL");          // flood scopes are MeshCore's
      if (c.channel_idx != 0 && hasCap(CAP_NEW_CHANNEL)) { snprintf(t, sizeof(t), "Remove %s", nm); s.add(3, t, "CHANNEL", true); }
    } else {
      snprintf(t, sizeof(t), "About %s", nm);
      s.add(4, t, "NODE");
    }
  }

  void command(int id) override {
    if (_n == 0) return;
    const Conv c = _conv[_nav.sel];
    if (id == 1) toggleChannelMute(c.channel_idx);
    else if (id == 2) flowChannelScope(c.channel_idx);
    else if (id == 3) flowRemoveChannel(c.channel_idx);
    else if (id == 4) openNodeActions(c.peer);
    _rev = 0xFFFFFFFFu;
  }
};

View* homeView() { static HomeView* v = makeBig<HomeView>(); return v; }

}  // namespace r2
