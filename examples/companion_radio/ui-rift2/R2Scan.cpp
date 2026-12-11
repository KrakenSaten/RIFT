#include "R2App.h"

// SCAN: what Wi-Fi and Bluetooth is around this device. Listening only - nothing
// is transmitted, and the screen says so.
//
// The classic RADAR was three views on one key: a device list, a waterfall, a
// watch list. A landscape panel holds all three at once. Devices are on the left,
// watched ones pinned above the rest whether or not they are in range - which is
// the only place a watch on a device that has walked away can be seen and removed.
// The right-hand column is the 2.4 GHz band over time, channels across and sweeps
// down, so "which channel is busy" is read without switching to it.
//
// The radios do not start because the cursor rolled past. Both stacks cost heap
// that is never given back until reboot (BLE cannot be de-initialised safely on
// this core), and battery while they run, so the first scan of a session is a
// deliberate ENTER. After that the screen resumes when you come back to it and
// stops when you leave.

namespace r2 {

#define SCAN_MAX 96

class ScanView : public View {
  struct Row { bool watch; int watch_idx; RfDevice d; bool present; };
  Row* _row;
  RfDevice* _snap;
  int _n = 0;
  ListNav _nav;
  bool _armed = false;            // a scan has been asked for this session
  uint8_t _sel_key[6];
  bool _sel_wifi = false, _have_sel = false;
  int _list_y = 0, _rows = 0;
  int _total = 0, _new = 0, _band[3];

  static const int HEAD_H = 46;
  static const int LIST_W = 204;

  void capture() {
    if (_nav.sel < 0 || _nav.sel >= _n) { _have_sel = false; return; }
    memcpy(_sel_key, _row[_nav.sel].d.key, 6);
    _sel_wifi = _row[_nav.sel].d.is_wifi;
    _have_sel = true;
  }

  void build() {
    RfDevice* snap = _snap;
    int n = radarSnapshot(snap, SCAN_MAX);
    uint32_t now = nowMs();
    _total = n; _new = 0; _band[0] = _band[1] = _band[2] = 0;
    for (int i = 0; i < n; i++) {
      if (now - snap[i].first_ms < 60000u) _new++;
      _band[snap[i].rssi > -60 ? 0 : (snap[i].rssi > -80 ? 1 : 2)]++;
    }
    // strongest first; the list is short and re-sorted every sweep
    for (int i = 1; i < n; i++) {
      RfDevice t = snap[i];
      int j = i - 1;
      while (j >= 0 && snap[j].rssi < t.rssi) { snap[j + 1] = snap[j]; j--; }
      snap[j + 1] = t;
    }
    _n = 0;
    // Watched devices first, present or not. A device that was marked and then
    // carried out of the room - the case a watch exists for - used to vanish from
    // the only list it could be unmarked in.
    int nw = radarWatchCount();
    for (int w = 0; w < nw && _n < SCAN_MAX; w++) {
      RfWatched wd;
      if (!radarWatchGet(w, &wd)) continue;
      Row& r = _row[_n++];
      memset(&r, 0, sizeof(r));
      r.watch = true; r.watch_idx = w;
      memcpy(r.d.key, wd.key, 6);
      r.d.is_wifi = wd.is_wifi;
      snprintf(r.d.name, sizeof(r.d.name), "%s", wd.name);
      r.present = false;
      for (int i = 0; i < n; i++) {
        if (snap[i].is_wifi == wd.is_wifi && memcmp(snap[i].key, wd.key, 6) == 0) {
          r.present = true; r.d.rssi = snap[i].rssi; r.d.seen_ms = snap[i].seen_ms; r.d.channel = snap[i].channel;
          break;
        }
      }
    }
    for (int i = 0; i < n && _n < SCAN_MAX; i++) {
      if (radarWatchFind(snap[i].key, snap[i].is_wifi) >= 0) continue;
      Row& r = _row[_n++];
      r.watch = false; r.watch_idx = -1; r.d = snap[i]; r.present = true;
    }
    // The selection is an identity: signals cross and the order changes under it.
    if (_have_sel) {
      int at = -1;
      for (int i = 0; i < _n; i++) if (_row[i].d.is_wifi == _sel_wifi && memcmp(_row[i].d.key, _sel_key, 6) == 0) { at = i; break; }
      if (at >= 0) _nav.sel = at; else _have_sel = false;
    }
    if (_nav.sel >= _n) _nav.sel = _n > 0 ? _n - 1 : 0;
    if (!_have_sel) capture();
  }

  void label(const Row& r, char* out, size_t n) const {
    if (r.d.name[0]) translate(out, r.d.name, n);
    else snprintf(out, n, "%02X:%02X:%02X:%02X:%02X:%02X", r.d.key[0], r.d.key[1], r.d.key[2], r.d.key[3], r.d.key[4], r.d.key[5]);
  }

  void drawHead(Gfx& g, const Rect& r) {
    int y = r.y;
    char t[48];
    bool pending = !radarIdle() && _total == 0 && !radarScannedOnce();
    if (pending) snprintf(t, sizeof(t), "--"); else snprintf(t, sizeof(t), "%d", _total);
    int x = g.text(R2_XL, PAD, y + 2, t, theme.ink) + 8;
    const char* src = radarSource() == RF_SRC_BOTH ? "WI-FI + BT" : (radarSource() == RF_SRC_WIFI ? "WI-FI" : "BLUETOOTH");
    const char* st = radarIdle() ? "STOPPED" : (!radarUp() ? "STARTING" : "LISTENING, NOTHING SENT");
    snprintf(t, sizeof(t), "%s  " R2_S_BULLET "  %s", src, st);
    g.text(R2_SM, x, y + 5, t, theme.ink2);
    // "and is that changing" - the second half of the question
    if (_new > 0) { snprintf(t, sizeof(t), "+%d NEW", _new); g.textRight(R2_SM, SCREEN_W - PAD, y + 22, t, theme.hi); }

    // Three bands by signal: a cell a device, so the count is a length. FAR is
    // hollow rather than dimmer - form survives sunlight, a grey step does not.
    static const char* BL[3] = { "NEAR", "MID", "FAR" };
    int bx = x;
    for (int b = 0; b < 3; b++) {
      bx = g.text(R2_SM, bx, y + 22, BL[b], theme.ink3) + 4;
      int cells = _band[b] > 9 ? 9 : _band[b];
      for (int c = 0; c < cells; c++) {
        if (b == 2) g.frame(bx, y + 25, 5, 8, theme.ink);
        else g.fill(bx, y + 25, 5, 8, theme.ink);
        bx += 7;
      }
      if (_band[b] > 9) bx = g.text(R2_SM, bx, y + 22, "+", theme.ink);
      if (_band[b] == 0) bx = g.text(R2_SM, bx, y + 22, "0", theme.ink3);
      bx += 9;
    }
    g.hline(0, y + HEAD_H - 1, SCREEN_W, theme.line);
  }

  void drawRow(Gfx& g, int y, const Row& r, bool sel) {
    if (sel) drawSelection(g, 0, y, LIST_W - 4, ROW_H);
    Color ink = sel ? theme.sel_ink : theme.ink;
    Color dim = sel ? theme.sel_ink : theme.ink2;
    g.icon(r.d.is_wifi ? R2_IC_WIFI : R2_IC_BT, PAD, y + 2, dim);
    char nm[40], t[10];
    label(r, nm, sizeof(nm));
    int nx = PAD + 16;
    if (r.watch) {
      // present is filled, absent hollow: the same pair every list here uses
      g.text(R2_SM, nx, y + 2, r.present ? R2_S_DOT : R2_S_RING, sel ? theme.sel_ink : (r.present ? theme.hi : theme.ink2));
      nx += 11;
    }
    g.textFit(r.watch ? R2_BD : R2_MD, nx, y, LIST_W - 4 - nx - 58, nm, r.present ? ink : dim);
    if (!r.present) { g.textRight(R2_SM, LIST_W - 10, y + 2, radarIdle() ? "not scanning" : "not heard", dim); return; }
    snprintf(t, sizeof(t), "%d", (int) r.d.rssi);
    g.textRight(R2_MD, LIST_W - 36, y, t, ink);
    uint32_t since = nowMs() - r.d.seen_ms;
    if (since < 2000u) snprintf(t, sizeof(t), "now"); else ageText(since, t, sizeof(t));
    g.textRight(R2_SM, LIST_W - 10, y + 2, t, dim);
  }

  // The band over time. One step of the ramp per 15 dB: this is the one place
  // brightness is the quantity, so it is the one place a ramp belongs - and the
  // strongest cell is marked in the accent so the peak is found without comparing
  // shades.
  void drawWaterfall(Gfx& g, const Rect& r, int top) {
    const int x0 = LIST_W + 8, cw = 8, rh = 4;
    g.vline(LIST_W, top, r.bottom() - top, theme.line);
    g.text(R2_SM, x0, top + 2, "2.4 GHz", theme.ink3);
    int rows = radarWaterfallRows();
    const int wy = top + 16;
    int max_rows = (r.bottom() - wy - 26) / rh;
    if (rows > max_rows) rows = max_rows;
    if (rows == 0) { g.text(R2_SM, x0, wy + 8, radarIdle() ? "no sweep" : "first sweep" R2_S_ELLIP, theme.ink3); return; }
    static const uint8_t NIGHT[4] = { 9, 15, 22, 31 }, DAY[4] = { 22, 15, 9, 0 };   // 5-bit grey levels
    const uint8_t* ramp = theme.id == THEME_DAY ? DAY : NIGHT;
    int8_t peak = 0, best[14];
    memset(best, 0, sizeof(best));
    for (int b = 0; b < rows; b++) {
      int8_t row[14];
      if (!radarWaterfallRow(b, row)) break;
      for (int ch = 1; ch <= 13; ch++) {
        if (row[ch] == 0) continue;
        if (peak == 0 || row[ch] > peak) peak = row[ch];
        if (best[ch] == 0 || row[ch] > best[ch]) best[ch] = row[ch];
      }
    }
    bool peak_drawn = false;
    for (int b = 0; b < rows; b++) {
      int8_t row[14];
      if (!radarWaterfallRow(b, row)) break;
      for (int ch = 1; ch <= 13; ch++) {
        int8_t v = row[ch];
        if (v == 0) continue;
        int lvl = v >= -55 ? 3 : (v >= -70 ? 2 : (v >= -85 ? 1 : 0));
        Color c = (Color) ((ramp[lvl] << 11) | ((ramp[lvl] * 2) << 5) | ramp[lvl]);
        if (!peak_drawn && v == peak) { c = theme.accent; peak_drawn = true; }
        g.fill(x0 + (ch - 1) * cw, wy + b * rh, cw - 1, rh - 1, c);
      }
    }
    int ay = wy + rows * rh + 2;
    g.hline(x0, ay - 1, 13 * cw - 1, theme.line);
    g.text(R2_SM, x0, ay, "1", theme.ink3);
    g.textCentre(R2_SM, x0 + 5 * cw + 3, ay, "6", theme.ink3);
    g.textCentre(R2_SM, x0 + 10 * cw + 3, ay, "11", theme.ink3);
    // Read the answer out rather than leaving it to the shading.
    int busiest = 0;
    for (int ch = 1; ch <= 13; ch++) if (best[ch] != 0 && (busiest == 0 || best[ch] > best[busiest])) busiest = ch;
    if (busiest > 0) {
      char t[24];
      snprintf(t, sizeof(t), "BUSIEST CH %d", busiest);
      g.text(R2_SM, x0, ay + 12, t, theme.ink2);
    }
  }

  // ---- acting on a device
  enum { DA_WATCH = 1, DA_RENAME, DA_FORGET };
  Row _act;
  static void onDevice(void* ctx, int id) { ((ScanView*) ctx)->deviceAction(id); }
  static bool onName(void* ctx, const char* text) {
    ScanView* v = (ScanView*) ctx;
    if (text[0] == 0) { shell().toast("A name cannot be empty", 1400, TOAST_WARN); return false; }
    int at = radarWatchFind(v->_act.d.key, v->_act.d.is_wifi);
    if (at < 0) return true;
    radarWatchRename(at, text);
    configSave();
    riftLogf("watch named %s", text);
    shell().toast("Watching - it will alert when it appears", 1800, TOAST_OK);
    return true;
  }
  void deviceAction(int id) {
    char nm[40];
    label(_act, nm, sizeof(nm));
    if (id == DA_WATCH) {
      int res = radarWatchToggle(_act.d.key, _act.d.is_wifi, _act.d.name[0] ? _act.d.name : nm);
      if (res == RF_FULL) { char m[40]; snprintf(m, sizeof(m), "Watch list is full (%d)", radarWatchMax()); shell().toast(m, 1800, TOAST_WARN); return; }
      configSave();
      riftLogf("watch + %s %s", _act.d.is_wifi ? "wifi" : "ble", nm);
      id = DA_RENAME;       // naming is the point of watching: what it broadcasts is often absent or shared
    }
    if (id == DA_RENAME) {
      static char hint[112];
      snprintf(hint, sizeof(hint), "%s %02X:%02X:%02X:%02X:%02X:%02X\nA name you will recognise it by.",
               _act.d.is_wifi ? "Wi-Fi" : "Bluetooth", _act.d.key[0], _act.d.key[1], _act.d.key[2], _act.d.key[3], _act.d.key[4], _act.d.key[5]);
      shell().input("NAME THIS DEVICE", hint, _act.d.name, 23, false, onName, this, true);
    } else if (id == DA_FORGET) {
      radarWatchToggle(_act.d.key, _act.d.is_wifi, "");
      configSave();
      riftLogf("watch - %s", nm);
      shell().toast("No longer watched", 1400);
    }
  }

  void start() {
    _armed = true;
    radarWant(true);
    riftLogf("scan started");
  }

 public:
  ScanView() { _row = (Row*) bigAlloc(sizeof(Row) * SCAN_MAX); _snap = (RfDevice*) bigAlloc(sizeof(RfDevice) * SCAN_MAX); memset(_sel_key, 0, sizeof(_sel_key)); _band[0] = _band[1] = _band[2] = 0; }
  const char* title() override { return "SCAN"; }
  // Intent only: the service does the work on the main loop, and keeps doing it
  // after this screen is left - which is when teardown has to run.
  void onEnter() override { if (_armed) radarWant(true); }
  void onLeave() override { radarWant(false); }

  int render(Gfx& g, const Rect& r) override {
    if (!radarAvailable()) { drawEmpty(g, r, "No scanner in this build", "This firmware was built without the Wi-Fi and Bluetooth radios."); return 2000; }
    build();
    drawHead(g, r);
    int top = r.y + HEAD_H;
    _list_y = top + 2;
    _rows = (r.bottom() - _list_y) / ROW_H;
    if (_n == 0) {
      Rect e = { 0, (int16_t) top, LIST_W, (int16_t) (r.bottom() - top) };
      if (radarIdle() && !_armed) drawEmpty(g, e, "Scan is off", "ENTER listens for Wi-Fi and Bluetooth. Nothing is sent.");
      else if (radarIdle()) drawEmpty(g, e, "Stopped", "ENTER starts listening again.");
      else if (!radarScannedOnce()) drawEmpty(g, e, "Listening" R2_S_ELLIP, "The first sweep takes a few seconds.");
      else drawEmpty(g, e, "Nothing in range", "S changes what is listened for. Walls cost 20 dB.");
    } else {
      _nav.window(_n, _rows);
      g.clip(0, _list_y, LIST_W, _rows * ROW_H);
      for (int i = _nav.top; i < _n && i < _nav.top + _rows; i++) drawRow(g, _list_y + (i - _nav.top) * ROW_H, _row[i], i == _nav.sel);
      g.clip(r);
      g.thumb(LIST_W - 3, _list_y, _rows * ROW_H, _nav.top, _n, _rows);
    }
    drawWaterfall(g, r, top);
    return radarIdle() ? 1500 : 700;      // coarse: the panel shares its bus with the LoRa radio
  }

  bool key(uint8_t k) override {
    if (!radarAvailable()) return false;
    build();          // a key must not act on the list as it was last drawn
    if (k == K_UP || k == K_DOWN) { _nav.key(k, _n); capture(); return true; }
    if (k == 's' || k == 'S') {
      uint8_t s = radarSource();
      s = (s == RF_SRC_BOTH) ? RF_SRC_WIFI : (s == RF_SRC_WIFI ? RF_SRC_BLE : RF_SRC_BOTH);
      radarSetSource(s);
      configSave();
      const char* label = s == RF_SRC_BOTH ? "Wi-Fi and Bluetooth" : (s == RF_SRC_WIFI ? "Wi-Fi only" : "Bluetooth only");
      shell().toast(label, 1400);
      riftLogf("scan source: %s", label);
      return true;
    }
    if (k == K_ENTER) {
      if (radarIdle() && (_n == 0 || !_armed)) { start(); return true; }
      if (_n == 0) return true;
      _act = _row[_nav.sel];
      static char title[28];
      char nm[40];
      label(_act, nm, sizeof(nm));
      snprintf(title, sizeof(title), "%.26s", nm);
      MenuItem it[3];
      int n = 0;
      if (_act.watch) { it[n++] = { "Rename", DA_RENAME, "", false }; it[n++] = { "Stop watching", DA_FORGET, "", false }; }
      else it[n++] = { "Name and watch", DA_WATCH, "", false };
      shell().menu(title, it, n, onDevice, this);
      return true;
    }
    if (isPrintable(k) && k != K_SPACE) return true;
    return false;
  }

  bool tap(int x, int y) override {
    if (x >= LIST_W) return false;
    int i = _nav.hit(y, _list_y, ROW_H, _n, _rows);
    if (i < 0) { if (radarIdle()) start(); return true; }
    _nav.sel = i; capture();
    return true;
  }
  bool drag(int dy) override { if (!_nav.drag(dy, _n)) return false; capture(); return true; }

  void legend(Legend& l) override {
    if (!radarAvailable()) return;
    if (radarIdle() && (_n == 0 || !_armed)) l.enter("Listen");
    else if (_n > 0) l.enter("Device");
    l.letter('s', "S", "Source");
    l.menu();
  }
  void commands(CmdSink& s) override {
    if (!radarAvailable()) return;
    if (radarIdle()) s.add(1, "Start listening", "SCAN");
    else s.add(2, "Stop listening", "SCAN");
  }
  void command(int id) override {
    if (id == 1) start();
    else if (id == 2) { _armed = false; radarWant(false); riftLogf("scan stopped"); }
  }
};

View* scanView() { static ScanView* v = makeBig<ScanView>(); return v; }

}  // namespace r2
