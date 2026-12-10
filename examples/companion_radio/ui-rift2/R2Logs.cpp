#include "R2App.h"

// The two logs: what happened on this device, and what happened on the air.

namespace r2 {

// ---- event log -----------------------------------------------------------------
//
// Newest at the bottom, the way a terminal reads. Long lines wrap rather than
// being cut: a log line whose end is missing has lost the half that mattered.
class EventLogView : public View {
  int _scroll = 0;       // lines back from the newest; 0 = pinned to it
  int _residual = 0;
  char _title[40];
 public:
  const char* title() override {
    RiftEventLog& lg = riftLog();
    if (lg.dropped > 0) snprintf(_title, sizeof(_title), "Event log  " R2_S_BULLET " %d, %u lost", lg.count, (unsigned) lg.dropped);
    else snprintf(_title, sizeof(_title), "Event log  " R2_S_BULLET " %d", lg.count);
    return _title;
  }
  void onEnter() override { _scroll = 0; }
  int render(Gfx& g, const Rect& r) override {
    RiftEventLog& lg = riftLog();
    if (lg.count == 0) { drawEmpty(g, r, "Nothing logged yet", "Events since boot appear here."); return 1000; }
    // Clamped: paging past the oldest line once left the screen blank with no way
    // to tell scroll position from an empty log.
    if (_scroll > lg.count - 1) _scroll = lg.count - 1;
    if (_scroll < 0) _scroll = 0;
    const int tx = PAD + 44, tw = SCREEN_W - tx - 10, pitch = 13;
    int y = r.bottom() - 2;
    for (int i = 0; ; i++) {
      const RiftEventLog::Line* l = lg.peek(_scroll + i);
      if (l == NULL) break;
      // Translated before it is measured: the log carries message text, so it
      // carries UTF-8, and a wrap must not cut a character in half.
      char shown[RIFT_LOG_TEXT * 2];
      translate(shown, l->text, sizeof(shown));
      int lines = wrapCount(R2_SM, shown, tw);
      y -= lines * pitch;
      if (y < r.y) break;
      char stamp[12];
      snprintf(stamp, sizeof(stamp), "%u.%u", (unsigned) (l->at_ms / 1000u), (unsigned) ((l->at_ms % 1000u) / 100u));
      g.textRight(R2_SM, tx - 6, y, stamp, theme.ink3);
      // Failures are found by scanning, not reading.
      bool bad = strstr(shown, "FAILED") != NULL || strstr(shown, "no ack") != NULL || strstr(shown, "PANIC") != NULL;
      wrapDraw(g, R2_SM, tx, y, tw, shown, bad ? theme.warn : theme.ink, pitch);
    }
    g.thumb(SCREEN_W - 3, r.y, r.h, lg.count - _scroll - 14 < 0 ? 0 : lg.count - _scroll - 14, lg.count, 14);
    return 1000;
  }
  bool key(uint8_t k) override {
    // Not wrapped: this is a position in a history, and wrapping from the oldest
    // line to the newest would read as the log having jumped.
    if (k == K_UP) { _scroll++; return true; }
    if (k == K_DOWN) { if (_scroll > 0) _scroll--; return true; }
    if (k == K_LEFT) { _scroll += 12; return true; }
    if (k == K_RIGHT) { _scroll = _scroll > 12 ? _scroll - 12 : 0; return true; }
    if (k == K_ENTER) { shell().pop(); return true; }
    if (isPrintable(k) && k != K_SPACE) return true;
    return false;
  }
  bool drag(int dy) override {
    int steps = riftDragSteps(&_residual, dy, RIFT_DRAG_PITCH);
    if (steps == 0) return false;
    _scroll -= steps; if (_scroll < 0) _scroll = 0;
    return true;
  }
  void legend(Legend& l) override { l.add(K_UP, R2_S_ARR_UD, "Line"); l.add(K_LEFT, R2_S_ARR_LR, "Page"); l.back(); }
};

void openEventLog() { static EventLogView* v = makeBig<EventLogView>(); shell().push(v); }

// ---- air log -------------------------------------------------------------------
//
// Every packet the radio hears and every one it sends, not only the ones meant for
// this node. It is the difference between "my messages are not arriving" and "this
// radio is not hearing anything", which are two problems with one symptom.
static Color airTypeColour(uint8_t pt) {
  switch (pt) {
    case 0x04: return riftNameColourAt(4);              // advert
    case 0x02: return theme.ok;                         // direct text: the rows most worth finding
    case 0x05: case 0x06: return riftNameColourAt(0);   // group text / data
    case 0x03: return riftNameColourAt(6);              // ack
    case 0x08: return riftNameColourAt(9);              // path
    case 0x00: case 0x01: case 0x07: return riftNameColourAt(10);
    case 0x0B: return riftNameColourAt(8);              // control
    case 0x09: return riftNameColourAt(5);              // trace
    default:   return theme.ink2;
  }
}
static const char* airTypeShort(uint8_t pt) {
  switch (pt) {
    case 0x00: return "REQ";  case 0x01: return "RESP"; case 0x02: return "MSG";  case 0x03: return "ACK";
    case 0x04: return "ADV";  case 0x05: return "GRP";  case 0x06: return "GRPD"; case 0x07: return "ANON";
    case 0x08: return "PATH"; case 0x09: return "TRAC"; case 0x0A: return "MULT"; case 0x0B: return "CTL";
    case 0x0F: return "RAW";  default: return "?";
  }
}

class AirLogView : public View {
  int _scroll = 0;       // packets back from the newest; 0 = live
  int _residual = 0;
  char _title[48];
 public:
  const char* title() override {
    snprintf(_title, sizeof(_title), "Air log  " R2_S_BULLET " %u heard, %u sent", (unsigned) riftRxLog().total, (unsigned) riftRxLog().total_tx);
    return _title;
  }
  void onEnter() override { _scroll = 0; }

  int render(Gfx& g, const Rect& r) override {
    RiftRxLog& log = riftRxLog();
    const int pitch = 13;
    const int X_T = PAD + 34, X_DIR = PAD + 40, X_TYPE = PAD + 54, X_RT = PAD + 86, X_SIG = PAD + 164, X_WHO = PAD + 172;
    char tmp[80];
    // The column heads sit over their columns; one over the two signal columns,
    // because no single head is true for both directions.
    g.textRight(R2_SM, X_T, r.y + 1, "SEC", theme.ink3);
    g.text(R2_SM, X_TYPE, r.y + 1, "TYPE", theme.ink3);
    g.text(R2_SM, X_RT, r.y + 1, "RT", theme.ink3);
    g.textRight(R2_SM, X_SIG, r.y + 1, "RSSI  SNR", theme.ink3);
    g.text(R2_SM, X_WHO, r.y + 1, "WHO", theme.ink3);
    // What is left to transmit with, and whether the view is following the air.
    unsigned long budget = txBudgetMs();
    if (budget >= 1000) snprintf(tmp, sizeof(tmp), "TX %lu.%lus", budget / 1000, (budget % 1000) / 100);
    else snprintf(tmp, sizeof(tmp), "TX %lums", budget);
    g.textRight(R2_SM, SCREEN_W - PAD - 30, r.y + 1, tmp, budget < 100 ? theme.warn : theme.ink3);
    g.textRight(R2_SM, SCREEN_W - PAD, r.y + 1, _scroll == 0 ? "LIVE" : "HELD", _scroll == 0 ? theme.hi : theme.ink2);
    g.hline(0, r.y + 13, SCREEN_W, theme.line);

    if (log.count == 0) {
      Rect e = { 0, (int16_t) (r.y + 14), SCREEN_W, (int16_t) (r.h - 14) };
      drawEmpty(g, e, "Nothing on the air yet", "Every packet heard and every packet sent shows here.");
      return 400;
    }
    if (_scroll > log.count - 1) _scroll = log.count - 1;
    if (_scroll < 0) _scroll = 0;

    int y = r.y + 16;
    const int bottom = r.bottom();
    g.clip(0, y, SCREEN_W, bottom - y);
    for (int i = 0; y + pitch <= bottom; i++) {
      const RiftRxLog::Entry* e = log.peek(_scroll + i);
      if (e == NULL) break;
      bool tx = (e->dir != RIFT_AIR_RX), fail = (e->dir == RIFT_AIR_TXFAIL);
      uint8_t pt = riftHeaderPayloadType(e->header);
      bool msg = (e->kind == RIFT_AIR_K_CHAN || e->kind == RIFT_AIR_K_DM) && e->text[0] != 0;

      // seconds since boot, like the event log, so the two read against each other
      snprintf(tmp, sizeof(tmp), "%u.%u", (unsigned) (e->at_ms / 1000u), (unsigned) ((e->at_ms % 1000u) / 100u));
      g.textRight(R2_SM, X_T, y, tmp, theme.ink3);
      // Direction as a shape, and a failed send as a third one rather than a
      // colour on the second: it is the row most worth finding.
      if (fail) g.text(R2_SM, X_DIR, y, R2_S_CROSS, theme.warn);
      else g.icon(tx ? R2_IC_TX : R2_IC_RX, X_DIR, y, tx ? theme.ok : theme.ink3);
      Color tc = airTypeColour(pt);
      g.text(R2_SM, X_TYPE, y, airTypeShort(pt), tc);
      // no path recorded is not sixty-three hops
      if (e->path_len == 0xFF) snprintf(tmp, sizeof(tmp), "%s -", riftRouteTypeName(riftHeaderRouteType(e->header)));
      else snprintf(tmp, sizeof(tmp), "%s %u", riftRouteTypeName(riftHeaderRouteType(e->header)), (unsigned) hopCount(e->path_len));
      g.text(R2_SM, X_RT, y, tmp, theme.ink2);
      if (tx) {
        // A failed row prints "-": the timeout path adds no air time, so zero
        // there is the absence of a measurement.
        if (fail) snprintf(tmp, sizeof(tmp), "-"); else snprintf(tmp, sizeof(tmp), "%ums", (unsigned) e->air_ms);
        g.textRight(R2_SM, X_SIG, y, tmp, fail ? theme.warn : theme.ink2);
      } else {
        int q = (int) e->rx.snr4; bool neg = q < 0; if (neg) q = -q;
        snprintf(tmp, sizeof(tmp), "%d  %s%d.%d", (int) e->rx.rssi, neg ? "-" : "", q / 4, (q % 4) * 25 / 10);
        g.textRight(R2_SM, X_SIG, y, tmp, theme.ink);
      }

      char who[40], what[96];
      translate(who, e->who, sizeof(who));
      Color wc = theme.ink;
      const char* body = NULL;
      char sender[RIFT_SENDER_MAX];
      switch (e->kind) {
        case RIFT_AIR_K_ADVERT:
          wc = identityInk(riftNameColour(e->who));
          snprintf(what, sizeof(what), "%s%s", who, e->text[0] ? " (new)" : "");
          break;
        case RIFT_AIR_K_CHAN: {
          int skip = riftChannelSender(e->text, sender, sizeof(sender));
          char snd[48];
          if (skip > 0) { translate(snd, sender, sizeof(snd)); wc = identityInk(riftNameColour(sender)); }
          else snprintf(snd, sizeof(snd), "?");
          // who spoke, and where: the channel by name, and the scope it came under
          snprintf(what, sizeof(what), "%s  " R2_S_ARR_R " %s%s%s", snd, who, e->scope[0] ? " / " : "", e->scope);
          body = e->text + (skip > 0 ? skip : 0);
          break;
        }
        case RIFT_AIR_K_DM:
          wc = identityInk(riftNameColour(e->who));
          snprintf(what, sizeof(what), "%s", who);
          body = e->text;
          break;
        case RIFT_AIR_K_ACK:  wc = tc; snprintf(what, sizeof(what), "ack %s %s", who, e->text); break;
        case RIFT_AIR_K_PATH: wc = tc; snprintf(what, sizeof(what), "path %s %s", who, e->text); break;
        case RIFT_AIR_K_CTRL: case RIFT_AIR_K_CLI: case RIFT_AIR_K_TRACE: {
          char t2[64];
          translate(t2, e->text, sizeof(t2));
          wc = tc; snprintf(what, sizeof(what), "%s %s", who, t2);
          break;
        }
        default:
          wc = theme.ink3;
          // someone else's traffic: which channel code it was on is still a fact
          if (e->has_hash) snprintf(what, sizeof(what), "ch %02X %s%uB%s", (unsigned) e->chan_hash, tx ? "sent " : "", (unsigned) e->len,
                                    riftHeaderRouteType(e->header) == 0x00 ? " scoped" : "");
          else snprintf(what, sizeof(what), "%s %u bytes", tx ? "sent" : "not ours", (unsigned) e->len);
          break;
      }
      g.textFit(R2_SM, X_WHO, y, SCREEN_W - 10 - X_WHO, what, wc);
      y += pitch;

      if (msg && body != NULL) {
        // The text in full, wrapped under the type column: the one thing on this
        // screen worth reading to the end.
        char txt[RIFT_AIR_TEXT_MAX * 2];
        translate(txt, body, sizeof(txt));
        int w = SCREEN_W - 10 - X_TYPE;
        int lines = wrapCount(R2_SM, txt, w);
        int room = (bottom - y) / pitch;
        if (lines > room && i > 0) break;        // drawn whole or not at all, except the newest
        wrapDraw(g, R2_SM, X_TYPE, y, w, txt, theme.ink, pitch, 0, lines > room ? room : 0);
        y += (lines > room ? room : lines) * pitch;
      }
    }
    g.clip(r);
    g.thumb(SCREEN_W - 3, r.y + 16, r.h - 16, _scroll, log.count, 12);
    // Faster than other screens because this one is watched; still coarse enough
    // that drawing it does not fight the radio for the bus.
    return 400;
  }

  bool key(uint8_t k) override {
    // Scrolling away from the newest holds the view: a list that reflows under
    // the eye while packets arrive cannot be read.
    if (k == K_UP) { _scroll++; return true; }
    if (k == K_DOWN) { if (_scroll > 0) _scroll--; return true; }
    if (k == K_LEFT) { _scroll += 10; return true; }
    if (k == K_RIGHT) { _scroll = _scroll > 10 ? _scroll - 10 : 0; return true; }
    if (k == K_ENTER) { _scroll = 0; return true; }
    if (isPrintable(k) && k != K_SPACE) return true;
    return false;
  }
  bool drag(int dy) override {
    int steps = riftDragSteps(&_residual, dy, RIFT_DRAG_PITCH);
    if (steps == 0) return false;
    _scroll += steps; if (_scroll < 0) _scroll = 0;
    return true;
  }
  void legend(Legend& l) override {
    l.add(K_UP, R2_S_ARR_UD, "Packet"); l.add(K_LEFT, R2_S_ARR_LR, "Page");
    if (_scroll > 0) l.enter("Live");
    l.back();
  }
};

void openAirLog() { static AirLogView* v = makeBig<AirLogView>(); shell().push(v); }

}  // namespace r2
