#include "R2App.h"

// A repeater, a room server or a sensor, asked directly: log in, read its status
// and telemetry, run a command on it.
//
// Everything shown here was already arriving at the radio; RiftRepeater.h keeps
// it and this draws it. The session state machine is serviced from appTick(), not
// from this screen, so a request still times out honestly after you leave.
//
// Four keys, each named in the legend and each a tap target: L, S, T, C. The
// command list is a menu and anything destructive goes through the same
// CANNOT BE UNDONE sheet as deleting a channel - one idiom for losing something.

namespace r2 {

struct RepCmd { const char* label; const char* cmd; };   // cmd NULL: typed. "": regions request.
// Each string is a command CommonCLI implements. Deliberately absent: `password`,
// which takes a secret, and `poweroff` / `start ota`, which are one press from
// unrecoverable; those stay reachable by typing, which is the right friction.
static const RepCmd REP_CMDS[] = {
  { "Send advert (flood)",  "advert" },
  { "Send advert (0-hop)",  "advert.zerohop" },
  { "Neighbours heard",     "neighbors" },
  { "Regions it floods",    "" },
  { "Firmware version",     "ver" },
  { "Board",                "board" },
  { "Read clock",           "clock" },
  { "Set clock from RIFT",  "clock sync" },
  { "Clear stats",          "clear stats" },
  { "Reboot",               "reboot" },
  { "Type a command" R2_S_ELLIP, NULL },
};
#define REP_CMD_COUNT ((int) (sizeof(REP_CMDS) / sizeof(REP_CMDS[0])))

static const char* loginText(uint8_t st) {
  switch (st) {
    case RIFT_LOGIN_WAITING: return "logging in";
    case RIFT_LOGIN_OK:      return "logged in";
    case RIFT_LOGIN_FAILED:  return "login refused";
    case RIFT_LOGIN_TIMEOUT: return "no answer";
    default:                 return "no login";
  }
}

// LPP type codes, as the telemetry reader stores them (helpers/sensors/LPPDataHelpers.h).
static const char* lppLabel(uint8_t t) {
  switch (t) {
    case 116: return "volt"; case 117: return "amp"; case 128: return "watt";
    case 103: return "temp"; case 115: return "pres"; case 104: return "hum"; case 121: return "alt";
    default:  return "?";
  }
}
static const char* lppUnit(uint8_t t) {
  switch (t) {
    case 116: return "V"; case 117: return "A"; case 128: return "W";
    case 103: return "\xB0" "C"; case 115: return "hPa"; case 104: return "%"; case 121: return "m";
    default:  return "";
  }
}

class RepeaterView : public View {
  uint8_t _key[6];
  bool _have = false;
  uint8_t _type = 0;
  bool _for_room = false;     // opened from a room to log in: leave as soon as that is done
  char _title[48];
  char _pending_cmd[64];

  bool contact(Contact* ct) const { return _have && contactByKey(_key, 6, ct); }
  bool isSensor() const { return _type == RIFT_ADV_SENSOR; }
  bool busy() const { return riftRepeater().pending() != RIFT_REP_IDLE; }

  static bool onPassword(void* ctx, const char* text) {
    RepeaterView* v = (RepeaterView*) ctx;
    if (!repLogin(v->_key, text)) shell().toast("No packet free - try again", 1400, TOAST_WARN);
    return true;      // the sheet wipes the field as it closes
  }
  static bool onTyped(void* ctx, const char* text) {
    RepeaterView* v = (RepeaterView*) ctx;
    if (text[0] == 0) return true;
    snprintf(v->_pending_cmd, sizeof(v->_pending_cmd), "%s", text);
    v->sendCli(false);
    return true;
  }
  static void onConfirm(void* ctx, bool yes) { if (yes) ((RepeaterView*) ctx)->sendCli(true); }
  static void onMenu(void* ctx, int id) { ((RepeaterView*) ctx)->pick(id); }

  void askPassword() {
    // A room takes a blank password from a node already on its member list,
    // which is the usual case after a reboot - so the prompt says so.
    shell().input(_type == RIFT_ADV_ROOM ? "ROOM PASSWORD" : "PASSWORD",
                  _type == RIFT_ADV_ROOM ? "Leave it blank if you are already a member." : "Guest or admin password for this node.",
                  "", 31, true, onPassword, this);
  }

  // The one place a command leaves, so the destructive rule is enforced once.
  void sendCli(bool confirmed) {
    Contact ct;
    if (!contact(&ct)) { shell().toast("That contact is gone", 1400, TOAST_WARN); return; }
    if (busy()) { shell().toast("Still waiting for the last answer", 1300); return; }
    // Refused rather than confirmed: upstream will not move a clock backwards,
    // so sending an unset one cannot be undone with the same command.
    if (strncmp(_pending_cmd, "clock sync", 10) == 0 && !riftClockPlausible(nowUtc())) {
      shell().toast("Set this device's clock first", 1800, TOAST_WARN);
      return;
    }
    if (riftCliIsDestructive(_pending_cmd) && !confirmed) {
      static char l0[54], l1[54];
      const char* lines[2] = { l0, l1 };
      char nm[40];
      translate(nm, ct.name, sizeof(nm));
      if (strncmp(_pending_cmd, "clock sync", 10) == 0) {
        // The value itself, and in UTC: this is what goes on the air, not a time
        // for the reader. A clock can only be pushed forwards.
        int y, mo, d, h, mi;
        riftCivilFromEpoch(nowUtc(), &y, &mo, &d, &h, &mi);
        snprintf(l0, sizeof(l0), "Sets %s to", nm);
        snprintf(l1, sizeof(l1), "%04d-%02d-%02d %02d:%02d UTC. It cannot be set back.", y, mo, d, h, mi);
      } else {
        snprintf(l0, sizeof(l0), "Runs \"%s\" on", _pending_cmd);
        snprintf(l1, sizeof(l1), "%s.", nm);
      }
      shell().confirm("REMOTE COMMAND", lines, 2, "Cancel", "Send", onConfirm, this);
      return;
    }
    if (!repCli(_key, _pending_cmd)) shell().toast("No packet free - try again", 1400, TOAST_WARN);
  }

  void pick(int id) {
    if (id < 0 || id >= REP_CMD_COUNT) return;
    const RepCmd& c = REP_CMDS[id];
    if (c.cmd == NULL) { shell().input("COMMAND", "Sent to the node's own command line.", "", 63, false, onTyped, this); return; }
    if (c.cmd[0] == 0) {
      Contact ct;
      if (!contact(&ct)) return;
      if (busy()) { shell().toast("Still waiting for the last answer", 1300); return; }
      // Needs a route: the far side answers a directly routed request only.
      if (riftHopsUnknown(ct.out_path_len)) shell().toast("No route to it yet", 1400, TOAST_WARN);
      else if (!repRegions(_key)) shell().toast("No packet free - try again", 1400, TOAST_WARN);
      return;
    }
    snprintf(_pending_cmd, sizeof(_pending_cmd), "%s", c.cmd);
    sendCli(false);
  }

  void pairs(Gfx& g, int x, int y, int w, const char* a, const char* av, const char* b, const char* bv) {
    int half = w / 2 - 6;
    g.text(R2_SM, x, y + 2, a, theme.ink3);
    g.textRight(R2_MD, x + half, y, av, theme.ink);
    if (b != NULL) {
      g.text(R2_SM, x + half + 12, y + 2, b, theme.ink3);
      g.textRight(R2_MD, x + w, y, bv, theme.ink);
    }
  }

 public:
  bool openFor(const uint8_t* key6, bool for_room) {
    Contact ct;
    if (!contactByKey(key6, 6, &ct)) return false;
    memcpy(_key, key6, 6);
    _type = ct.type;
    _have = true;
    _for_room = for_room;
    riftRepeater().setTarget(key6);      // drops any state that belonged to another node
    return true;
  }
  void promptIfRoom() { if (_for_room) askPassword(); }

  const char* title() override {
    Contact ct;
    char nm[40] = "gone";
    if (contact(&ct)) translate(nm, ct.name, sizeof(nm));
    RiftRepeaterSession& s = riftRepeater();
    // The session state in the title, because it decides what the keys will do.
    const char* st = s.loginState() == RIFT_LOGIN_OK ? (s.isAdmin() ? "admin" : "guest") : loginText(s.loginState());
    snprintf(_title, sizeof(_title), "%.22s  " R2_S_BULLET " %s", nm, st);
    return _title;
  }

  int render(Gfx& g, const Rect& r) override {
    RiftRepeaterSession& s = riftRepeater();
    // Opened from a room to log in, and logged in: the job is done, and the room
    // comes back with the line still in it.
    if (_for_room && s.loginState() == RIFT_LOGIN_OK && s.pending() == RIFT_REP_IDLE && !shell().sheetUp()) {
      _for_room = false;
      shell().pop();
      shell().toast("Logged in - ENTER posts your line", 2000, TOAST_OK);
      return 100;
    }
    const int x = PAD, w = SCREEN_W - 2 * PAD;
    int y = r.y + 4;
    char a[24], b[24], t[72];

    if (busy()) {
      g.chip(R2_SM, x, y, "WAITING FOR AN ANSWER", theme.accent, theme.on_accent, 5, 1);
      y += 16;
    }

    if (s.haveStats()) {
      const RiftRepeaterStats& st = s.stats();
      drawSection(g, x, y, w, "STATUS"); y += 14;
      riftFormatDuration(st.up_time_secs, a, sizeof(a));
      riftFormatDuration(st.air_time_secs, b, sizeof(b));
      pairs(g, x, y, w, "UP", a, "ON AIR", b); y += LINE_H;
      int duty = riftDutyTenths(st.air_time_secs, st.up_time_secs);
      if (duty >= 0) snprintf(a, sizeof(a), "%d.%d%%", duty / 10, duty % 10); else snprintf(a, sizeof(a), "-");
      snprintf(b, sizeof(b), "%u", (unsigned) st.tx_queue_len);
      pairs(g, x, y, w, "DUTY", a, "QUEUE", b); y += LINE_H;
      snprintf(a, sizeof(a), "%u.%02u V", (unsigned) (st.batt_milli_volts / 1000), (unsigned) ((st.batt_milli_volts % 1000) / 10));
      snprintf(b, sizeof(b), "%d dBm", (int) st.noise_floor);
      pairs(g, x, y, w, "BATTERY", a, "NOISE", b); y += LINE_H;
      // SNR arrives times four; the sign is carried apart, because between -1
      // and 0 the integer part is zero and would lose it.
      int snr10 = (st.last_snr_x4 * 10) / 4, sa = snr10 < 0 ? -snr10 : snr10;
      snprintf(a, sizeof(a), "%d dBm", (int) st.last_rssi);
      snprintf(b, sizeof(b), "%s%d.%d dB", snr10 < 0 ? "-" : "", sa / 10, sa % 10);
      pairs(g, x, y, w, "LAST RSSI", a, "LAST SNR", b); y += LINE_H;
      snprintf(a, sizeof(a), "%u / %u", (unsigned) st.packets_recv, (unsigned) st.packets_sent);
      if (st.have_dups) snprintf(b, sizeof(b), "%u / %u", (unsigned) st.direct_dups, (unsigned) st.flood_dups);
      else snprintf(b, sizeof(b), "-");          // a dash where older firmware sent nothing, never a zero
      pairs(g, x, y, w, "RX / TX", a, "DUPS", b); y += LINE_H;
      riftFormatDuration((nowMs() - s.statsAt()) / 1000, a, sizeof(a));
      snprintf(t, sizeof(t), "READ %s AGO  " R2_S_BULLET "  %u ERRORS", a, (unsigned) st.err_events);
      g.text(R2_SM, x, y + 1, t, theme.ink3); y += 14;
    } else if (!isSensor()) {
      g.text(R2_MD, x, y, "No status read yet.", theme.ink2); y += LINE_H + 2;
    }

    if (s.haveTelemetry()) {
      drawSection(g, x, y, w, "TELEMETRY"); y += 14;
      int cx = x;
      for (int i = 0; i < s.telemetryCount() && i < 8; i++) {
        const RiftTelemReading& rd = s.telemetry(i);
        snprintf(t, sizeof(t), "%.1f%s", rd.value, lppUnit(rd.type));
        int need = Gfx::textWidth(R2_SM, lppLabel(rd.type)) + Gfx::textWidth(R2_MD, t) + 14;
        if (cx + need > x + w) { cx = x; y += LINE_H; }
        cx = g.text(R2_SM, cx, y + 2, lppLabel(rd.type), theme.ink3) + 4;
        cx = g.text(R2_MD, cx, y, t, theme.ink) + 10;
      }
      y += LINE_H + 2;
    }

    if (s.cliCount() > 0) {
      drawSection(g, x, y, w, "ANSWERS"); y += 14;
      // Newest first, and as much as fits: this is scrollback, not layout.
      for (int i = 0; i < s.cliCount() && y + 12 <= r.bottom(); i++) {
        char shown[RIFT_REP_CLI_TEXT * 2];
        translate(shown, s.cliLine(i), sizeof(shown));
        g.textFit(R2_SM, x, y, w, shown, s.cliLine(i)[0] == '>' ? theme.ink3 : theme.ink);
        y += 12;
      }
    } else if (!s.haveStats() && !s.haveTelemetry()) {
      Rect e = { 0, (int16_t) y, SCREEN_W, (int16_t) (r.bottom() - y) };
      if (isSensor()) drawEmpty(g, e, "Nothing read yet", "T asks this sensor for its readings.");
      else drawEmpty(g, e, "Nothing asked yet", "L logs in. S reads its status. C runs a command once you are admin.");
    }
    return busy() ? 400 : 1000;
  }

  bool key(uint8_t k) override {
    RiftRepeaterSession& s = riftRepeater();
    Contact ct;
    if (!contact(&ct)) return false;
    if (k == 'l' || k == 'L') {
      if (isSensor()) return true;
      if (busy()) { shell().toast("Still waiting for the last answer", 1300); return true; }
      askPassword();
      return true;
    }
    if (k == 's' || k == 'S') {
      if (isSensor()) return true;
      if (busy()) { shell().toast("Still waiting for the last answer", 1300); return true; }
      if (!repStatus(_key)) shell().toast("No packet free - try again", 1400, TOAST_WARN);
      return true;
    }
    if (k == 't' || k == 'T') {
      if (busy()) { shell().toast("Still waiting for the last answer", 1300); return true; }
      if (!repTelemetry(_key)) shell().toast("No packet free - try again", 1400, TOAST_WARN);
      return true;
    }
    if (k == 'c' || k == 'C' || k == K_ENTER) {
      if (isSensor()) return true;
      // The CLI is admin-only on the far side; refusing here saves the airtime.
      if (!s.isAdmin()) { shell().toast("Log in as admin first: L", 1600, TOAST_WARN); return true; }
      static MenuItem it[REP_CMD_COUNT];
      for (int i = 0; i < REP_CMD_COUNT; i++) {
        bool danger = REP_CMDS[i].cmd != NULL && REP_CMDS[i].cmd[0] && riftCliIsDestructive(REP_CMDS[i].cmd);
        it[i] = { REP_CMDS[i].label, i, "", danger };
      }
      shell().menu("COMMANDS", it, REP_CMD_COUNT, onMenu, this);
      return true;
    }
    if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN) return true;
    if (isPrintable(k) && k != K_SPACE) return true;      // the panel owns its letters
    return false;
  }

  void legend(Legend& l) override {
    // The legend follows capability, not a fixed list: a key the node will not
    // answer is not offered.
    if (isSensor()) { l.letter('t', "T", "Telemetry"); l.back(); return; }
    l.letter('l', "L", "Log in"); l.letter('s', "S", "Status"); l.letter('t', "T", "Telem");
    if (riftRepeater().isAdmin()) l.letter('c', "C", "Cmd");
    l.back();
  }
};

static RepeaterView* repeater() { static RepeaterView* v = makeBig<RepeaterView>(); return v; }

void openRepeater(const uint8_t* key6, bool for_room_login) {
  // Every path either opens or says why. Refusing quietly is indistinguishable
  // from a key that was never registered.
  if (!repeater()->openFor(key6, for_room_login)) {
    riftLogf("repeater panel: not a contact");
    shell().toast("Not a contact yet", 1600, TOAST_WARN);
    return;
  }
  riftLogf(for_room_login ? "room login prompt opened" : "repeater panel opened");
  shell().push(repeater());
  repeater()->promptIfRoom();
}

}  // namespace r2
