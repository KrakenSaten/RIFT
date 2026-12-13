#include "R2App.h"

// SYSTEM: settings, and what this device is doing.
//
// One list. A setting shows its current value where a reading would stand, so the
// list answers "what is it set to" without opening anything; ENTER changes it, in
// place where the choice is one of a few, in a field where it is something typed.
// Typing filters the list, as it does on every list on the device.
//
// The channel flows live here because they are flows, but they are started from
// where the channels are: HOME and the conversation itself offer them in the menu.

namespace r2 {

#ifndef RIFT_VERSION
  #define RIFT_VERSION "2.0.0-dev"
#endif

// ---- channel flows -------------------------------------------------------------
static char s_ch_name[32];
static char s_ch_key[48];

static void channelAdded(int idx, int kind) {
  static const char* KIND[] = { "hashtag", "random key", "pasted key" };
  riftLogf("channel + slot%d %s (%s)", idx, s_ch_name, KIND[kind]);
  Conv c;
  bool have = convForChannel(idx, &c);
  if (kind == 1) {
    // The key is shown once, here, and wiped when this closes. Of the texts this
    // device keeps, this is one that prevents a loss rather than explains a thing.
    static char l0[56], l1[56], l2[56];
    const char* lines[5] = { l0, "Enter this key on your other nodes to join:", l1, l2, "!Write it down - it is not shown again." };
    snprintf(l0, sizeof(l0), "\"%s\" created.", s_ch_name);
    int n = (int) strlen(s_ch_key);
    snprintf(l1, sizeof(l1), "%.24s", s_ch_key);
    snprintf(l2, sizeof(l2), "%s", n > 24 ? s_ch_key + 24 : "");
    memset(s_ch_key, 0, sizeof(s_ch_key));
    if (have) openThread(c);
    shell().info("CHANNEL KEY", lines, 5);
    memset(l1, 0, sizeof(l1)); memset(l2, 0, sizeof(l2));
    return;
  }
  if (have) openThread(c);
  shell().toast(kind == 0 ? "Added. Open topic: anyone with the name can read it" : "Channel added", 2400, TOAST_OK);
}

static bool onChannelKey(void*, const char* text) {
  int idx = addChannelBase64(s_ch_name, text);
  if (idx < 0) { shell().toast("Not a valid key, or no free slot", 1800, TOAST_WARN); return false; }
  channelAdded(idx, 2);
  return true;
}

static void onChannelKind(void*, int kind) {
  if (kind == 2) {
    shell().input("CHANNEL KEY", "The base64 key somebody gave you: 24 or 44 characters.", "", 44, false, onChannelKey, NULL);
    return;
  }
  int idx = (kind == 0) ? addChannelHashtag(s_ch_name) : addChannelRandom(s_ch_name, s_ch_key, sizeof(s_ch_key));
  if (idx < 0) { shell().toast("No free channel slot", 1800, TOAST_WARN); return; }
  channelAdded(idx, kind);
}

static bool onChannelName(void*, const char* text) {
  if (text[0] == 0) { shell().toast("A name cannot be empty", 1400, TOAST_WARN); return false; }
  snprintf(s_ch_name, sizeof(s_ch_name), "%s", text);
  // The difference that matters is secrecy, not encryption: all three are
  // encrypted on the air. A hashtag's key is its name.
  static const MenuItem KIND[3] = {
    { "Open topic",           0, "NOT SECRET", false },
    { "Private, new key",     1, "SECRET",     false },
    { "Private, key I have",  2, "JOIN",       false },
  };
  shell().menu("WHAT KIND", KIND, 3, onChannelKind, NULL);
  return true;
}

void flowNewChannel() {
  // one shorter than the store allows: a hashtag channel gains its '#', and the
  // normalised name is what the key is derived from
  shell().input("NEW CHANNEL", "Its name. A # is added for an open topic.", "", 30, false, onChannelName, NULL, true);
}

static int s_del_idx = -1;

static void onRemoveChannel(void*, bool yes) {
  if (!yes || s_del_idx <= 0) return;
  // The conversation key is taken BEFORE the channel goes: a blanked slot answers
  // unknown, which matches nothing, and the purge would remove nothing at all.
  RiftConvKey gone = channelConv(s_del_idx);
  bool ok = removeChannel(s_del_idx);
  // The scope and the mute belong to the channel, not the slot, so both go with it.
  bool dropped = riftScopes().clear((uint8_t) s_del_idx);
  dropped = riftMutes().clear((uint8_t) s_del_idx) || dropped;
  if (ok && dropped) configSave();
  if (ok && gone.kind == RIFT_CONV_CHANNEL) {
    int purged = msgLog().purgeConversation(gone);
    unread().clear(gone);
    drafts().clear(gone);
    if (purged > 0) riftLogf("purged %d msg from deleted channel", purged);
  }
  riftLogf("channel slot %d deleted: %s", s_del_idx, ok ? "ok" : "FAILED");
  if (ok && threadShowing(gone)) shell().go(SPACE_HOME);
  shell().toast(ok ? "Channel removed" : "Remove failed", 1500, ok ? TOAST_OK : TOAST_WARN);
}

void flowRemoveChannel(int idx) {
  Channel ch;
  if (idx <= 0) {
    // Why Public cannot go: a text that prevents a loss, so it stays.
    shell().toast("Public stays: it is the one channel a new node can talk on", 2600);
    return;
  }
  if (!channelAt(idx, &ch)) return;
  s_del_idx = idx;
  RiftConvKey conv = channelConv(idx);
  int stored = 0;
  for (int i = 0; i < msgLog().count; i++) if (riftConvSame(msgLog().entries[i].conv, conv)) stored++;
  static char l0[54], l1[54];
  char nm[40];
  translate(nm, ch.name, sizeof(nm));
  // Counted, and said as the code behaves: an earlier wording promised the
  // messages would stay while the handler purged them.
  snprintf(l0, sizeof(l0), "Removes %s from this device.", nm);
  snprintf(l1, sizeof(l1), "Its key and %d stored message%s are erased.", stored, stored == 1 ? "" : "s");
  const char* lines[3] = { l0, l1, "Other members keep the channel; you leave it." };
  shell().confirm("REMOVE CHANNEL", lines, 3, "Keep", "Remove", onRemoveChannel, NULL);
}

static int s_scope_idx = -1;

static bool onScope(void*, const char* text) {
  Channel ch;
  if (!channelAt(s_scope_idx, &ch)) return true;
  if (text[0] == 0) {
    riftScopes().clear((uint8_t) s_scope_idx);
    riftLogf("scope cleared on channel %d", s_scope_idx);
    shell().toast("Back to the node's default region", 1500);
  } else if (!riftScopeNameValid(text)) {
    // Says which rule was broken: "invalid" for a name that looks fine is the
    // least helpful thing a field can say.
    shell().toast(strchr(text, ' ') != NULL ? "No spaces in a region name"
                  : (text[0] == '$' ? "Private regions are not supported" : "Not a valid region name"), 2000, TOAST_WARN);
    return false;
  } else if (!riftScopes().set((uint8_t) s_scope_idx, ch.fp, text)) {
    shell().toast(ch.fp == 0 ? "This channel has no key yet" : "No scope slots left", 1700, TOAST_WARN);
    return false;
  } else {
    const char* saved = riftScopes().nameFor((uint8_t) s_scope_idx, ch.fp);
    riftLogf("scope on channel %d: %s", s_scope_idx, saved ? saved : "?");
    shell().toast("Region saved", 1300, TOAST_OK);
  }
  configSave();
  return true;
}

void flowChannelScope(int idx) {
  Channel ch;
  if (!channelAt(idx, &ch)) return;
  s_scope_idx = idx;
  const char* cur = riftScopes().nameFor((uint8_t) idx, ch.fp);
  shell().input("REGION SCOPE", "Limits this channel's floods to one region.\nEmpty means the node's default.",
                cur ? cur : "", RIFT_SCOPE_NAME_MAX - 1, false, onScope, NULL);
}

void toggleChannelMute(int idx) {
  Channel ch;
  if (!channelAt(idx, &ch)) return;
  bool want = !riftMutes().isMuted((uint8_t) idx, ch.fp);
  if (!riftMutes().set((uint8_t) idx, ch.fp, want)) {
    shell().toast(ch.fp == 0 ? "This channel has no identity" : "No mute slots left", 1600, TOAST_WARN);
    return;
  }
  configSave();
  riftLogf("channel slot %d: %s", idx, want ? "muted" : "notifies");
  // What mute does and does not do; without the second half the unread count
  // appearing anyway reads as the setting not having taken.
  shell().toast(want ? "Muted: no sound, no wake. Unread still counts." : "Notifies again", 2200);
}

// ---- the network: which mesh this RIFT is on ------------------------------------
//
// One protocol at a time, each in its own engine (R2Model.h). Choosing the other is
// a restart into it, so it is confirmed, the safe button is the default, and the
// confirmation says what stays where: nothing either engine holds is touched.
static int s_proto_target = -1;

static void onProtoConfirm(void*, bool yes) {
  if (!yes || s_proto_target < 0) return;
  const char* why = NULL;
  riftLogf("network: %s chosen", protoName(s_proto_target));
  // On the device this does not return: the engine saves, goes quiet and restarts.
  if (!protoSwitch(s_proto_target, &why)) { shell().toast(why ? why : "Could not switch", 2400, TOAST_WARN); return; }
  shell().toast("Restarting on the new network", 2400, TOAST_OK);
}

static void onProtoPick(void*, int id) {
  if (id == (int) meshProto()) { shell().toast("Already on this network", 1400); return; }
  ProtoInfo info;
  if (!protoInfo(id, &info) || !info.installed) {
    static const char* const NOT_THERE[] = {
      "This RIFT has no UMSHNO engine yet.",
      "It is installed with the dual-mesh image,",
      "beside MeshCore - nothing here is erased.",
    };
    shell().info("UMSHNO NOT INSTALLED", NOT_THERE, 3);
    return;
  }
  s_proto_target = id;
  static char title[28], l0[52], l1[52];
  snprintf(title, sizeof(title), "SWITCH TO %s", protoTag(id));
  snprintf(l0, sizeof(l0), "RIFT restarts on the %s network.", protoName(id));
  snprintf(l1, sizeof(l1), "%s keeps its identity, contacts,", protoName(meshProto()));
  const char* lines[6] = { l0, l1, "channels and messages for when you", "come back. Nothing crosses between them." };
  int n = 4;
  if (!info.returns) {
    // UMSHNO's own image runs here, but cannot choose MeshCore from its settings.
    lines[n++] = "That build has no way back in its menus:";
    lines[n++] = "restart the device to return here.";
  }
  shell().confirm(title, lines, n, "Stay", "Restart", onProtoConfirm, NULL, "A RESTART, NOT A RESET");
}

static void flowMeshProtocol() {
  static char hint[PROTO_COUNT][16];
  MenuItem it[PROTO_COUNT];
  for (int p = 0; p < PROTO_COUNT; p++) {
    ProtoInfo info;
    bool known = protoInfo(p, &info);
    snprintf(hint[p], sizeof(hint[p]), "%s",
             p == (int) meshProto() ? "IN USE" : (known && info.installed ? "RESTART" : "NOT INSTALLED"));
    it[p] = { protoName(p), p, hint[p], false };
  }
  shell().menu("MESH PROTOCOL", it, PROTO_COUNT, onProtoPick, NULL);
}

// ---- the radio, where the engine lets it be chosen here (CAP_RADIO_SET) ----------
//
// The UMSHNO engine starts with its radio off and on UMSH's default profile, which
// is not a European one: what it sends on and whether it sends at all are the
// owner's to choose. Profiles are paged, nine at a time, behind the on/off row.
static int  s_radio_page = 0;
static char s_radio_names[12][28];
static void flowRadio();

static void onRadioPick(void*, int id) {
  if (id == -2) {
    RadioInfo ri;
    radioInfo(&ri);
    if (!radioSetEnabled(ri.off)) { shell().toast("The radio did not take it", 2400, TOAST_WARN); return; }
    shell().toast(ri.off ? "Radio on" : "Radio off: nothing sent or heard", 2400, TOAST_OK);
    return;
  }
  if (id == -3) { s_radio_page++; flowRadio(); return; }
  if (!radioSetProfile(id)) { shell().toast("The radio refused that profile", 2400, TOAST_WARN); return; }
  static char t[56];
  snprintf(t, sizeof(t), "Radio: %s", radioProfileName(id) ? radioProfileName(id) : "?");
  shell().toast(t, 2400, TOAST_OK);
}

static void flowRadio() {
  MenuItem it[12];
  int n = 0;
  RadioInfo ri;
  radioInfo(&ri);
  it[n++] = { ri.off ? "Turn the radio on" : "Turn the radio off", -2, ri.off ? "OFF NOW" : "ON NOW", false };
  const int count = radioProfileCount(), per = 9;
  if (s_radio_page * per >= count) s_radio_page = 0;
  const int cur = radioProfileCurrent();
  for (int i = s_radio_page * per; i < count && i < (s_radio_page + 1) * per; i++) {
    const char* name = radioProfileName(i);
    snprintf(s_radio_names[n], sizeof(s_radio_names[n]), "%s", name ? name : "?");
    it[n] = { s_radio_names[n], i, i == cur ? "IN USE" : "", false };
    n++;
  }
  if ((s_radio_page + 1) * per < count) it[n++] = { "More profiles", -3, "", false };
  shell().menu("RADIO", it, n, onRadioPick, NULL);
}

// ---- the list ------------------------------------------------------------------
enum {
  IT_PROTO = 40,
  IT_NAME = 1, IT_THEME, IT_SCREEN, IT_LEGEND, IT_SOUND, IT_BANNER, IT_TIME, IT_TZ, IT_HASH, IT_GPS,
  IT_NEWCHAN, IT_DIAG, IT_LOG, IT_AIR, IT_KEYS, IT_SETUP, IT_RESET, IT_RADIO, IT_ABOUT,
};

class SystemView : public View {
  struct Row { uint8_t id; bool section; bool readonly; bool danger; char label[26]; char value[40]; };
  static const int MAX_ROWS = 34;
  Row _rows[MAX_ROWS];
  int _n = 0;
  ListNav _nav;
  Field _filter;
  int _list_y = 0, _vis = 0;

  void section(const char* label) {
    if (!_filter.empty() || _n >= MAX_ROWS) return;
    Row& r = _rows[_n++];
    r.id = 0; r.section = true; r.readonly = true; r.danger = false;
    snprintf(r.label, sizeof(r.label), "%s", label); r.value[0] = 0;
  }
  void item(uint8_t id, const char* label, const char* value, bool readonly = false, bool danger = false) {
    if (_n >= MAX_ROWS) return;
    if (!_filter.empty() && !riftContainsFold(label, _filter.buf) && !riftContainsFold(value, _filter.buf)) return;
    Row& r = _rows[_n++];
    r.id = id; r.section = false; r.readonly = readonly; r.danger = danger;
    snprintf(r.label, sizeof(r.label), "%s", label);
    snprintf(r.value, sizeof(r.value), "%s", value);
  }

  void build() {
    _n = 0;
    char v[48];
    if (dualMesh()) {
      section("NETWORK");
      int from = PROTO_UMSHNO;
      if (protoFellBack(&from)) snprintf(v, sizeof(v), "%s (%s failed)", protoName(meshProto()), protoName(from));
      else snprintf(v, sizeof(v), "%s", protoName(meshProto()));
      item(IT_PROTO, "Mesh protocol", v);
    }
    section("THIS NODE");
    translate(v, nodeName(), sizeof(v));
    item(IT_NAME, "Name", v);
    RadioInfo ri;
    radioInfo(&ri);
    snprintf(v, sizeof(v), "%d byte%s per hop", ri.path_hash_mode + 1, ri.path_hash_mode == 0 ? "" : "s");
    if (hasCap(CAP_PATHS)) item(IT_HASH, "Path hash size", v);
    if (ri.off) snprintf(v, sizeof(v), "off");
    else snprintf(v, sizeof(v), "%.3f MHz SF%d %ddBm", ri.freq_mhz, (int) ri.sf, (int) ri.tx_dbm);
    item(IT_RADIO, "Radio", v, !hasCap(CAP_RADIO_SET));
    if (gpsPresent()) {
      int sats = 0;
      if (!gpsEnabled()) snprintf(v, sizeof(v), "off");
      else if (gpsFix(NULL, NULL, &sats)) snprintf(v, sizeof(v), "on, %d satellites", sats);
      else snprintf(v, sizeof(v), "on, no fix");
      item(IT_GPS, "GPS", v);
    }

    section("DISPLAY");
    static const char* TH[THEME_COUNT] = { "night", "day", "red" };
    item(IT_THEME, "Theme", TH[cfg.theme < THEME_COUNT ? cfg.theme : 0]);
    // A charger that does not enumerate as a USB host reads as battery, so the
    // display cannot tell it is powered: this is the switch that needs no detection.
    item(IT_SCREEN, "Screen", cfg.always_on ? "always on" : "sleeps when idle");
    item(IT_LEGEND, "Key legend", cfg.legend_on ? "shown" : "hidden");

    section("ALERTS");
    item(IT_SOUND, "Sound", !soundAvailable() ? "no speaker" : (cfg.sound_on ? "on" : "off"));
    item(IT_BANNER, "Message banner", cfg.banner_on ? "on" : "off");

    section("TIME");
    clockText(nowUtc(), v, sizeof(v));
    item(IT_TIME, "Clock", v);
    riftTzFormat(cfg.tz_quarters, v, sizeof(v));
    item(IT_TZ, "Time zone", v);

    section("CHANNELS");
    int nch = 0;
    Channel ch;
    for (int i = 0; i < channelSlots(); i++) if (channelAt(i, &ch)) nch++;
    snprintf(v, sizeof(v), "%d of %d in use", nch, channelSlots());
    if (hasCap(CAP_NEW_CHANNEL)) item(IT_NEWCHAN, "New channel", v);
    else item(IT_NEWCHAN, "Channels", v, true);

    section("UNDER THE HOOD");
    int32_t median = 0; int agree = 0;
    v[0] = 0;
    if (riftClockConsensus(&riftClockState(), nowMs(), &median, &agree) > 0) {
      char off[12];
      riftClockOffsetText(median, off, sizeof(off));
      snprintf(v, sizeof(v), "clock %s vs mesh", off);
    }
    item(IT_DIAG, "Diagnostics", v);
    snprintf(v, sizeof(v), "%d line%s", riftLog().count, riftLog().count == 1 ? "" : "s");
    item(IT_LOG, "Event log", v);
    snprintf(v, sizeof(v), "%u heard, %u sent", (unsigned) riftRxLog().total, (unsigned) riftRxLog().total_tx);
    item(IT_AIR, "Air log", v);
    item(IT_KEYS, "Keys", "how to drive this");
    item(IT_SETUP, "Run setup again", "");
    snprintf(v, sizeof(v), "RIFT %s", RIFT_VERSION);
    item(IT_ABOUT, "Version", v, true);

    // Alone, under its own heading, last: a row that erases the device must be a
    // deliberate scroll away from one that sets the clock.
    if (hasCap(CAP_RESET)) {
      section("RESET");
      snprintf(v, sizeof(v), "%d contacts, %d messages", contactCount(), msgLog().count);
      item(IT_RESET, "Factory reset", v, false, true);
    }
  }

  bool selectable(int i) const { return i >= 0 && i < _n && !_rows[i].section && !_rows[i].readonly; }
  void move(int dir) {
    int i = _nav.sel;
    for (int k = 0; k < _n; k++) {
      i += dir;
      if (i < 0 || i >= _n) return;
      if (selectable(i)) { _nav.sel = i; return; }
    }
  }

  // ---- handlers
  static bool onName(void*, const char* text) {
    if (text[0] == 0) { shell().toast("A name cannot be empty", 1400, TOAST_WARN); return false; }
    setNodeName(text);
    // the new name is what outgoing channel messages carry, and what other nodes
    // show once they hear the next advert
    shell().toast("Saved. Send an advert so others learn it.", 2200, TOAST_OK);
    return true;
  }
  static bool onTime(void*, const char* text) {
    uint32_t epoch = 0;
    if (!riftParseCivil(text, &epoch)) { shell().toast("Need YYYY-MM-DD HH:MM", 2000, TOAST_WARN); return false; }
    // Typed local, stored UTC; and backwards is allowed, because correcting a
    // clock that runs ahead is the main reason to type one in.
    setClockUtc(riftUtcFromLocal(epoch, cfg.tz_quarters));
    riftLogf("clock set to %s local", text);
    shell().toast("Clock set", 1400, TOAST_OK);
    return true;
  }
  static bool onTz(void*, const char* text) {
    int q = 0;
    if (!riftTzParse(text, &q)) { shell().toast("Need +HH:MM, minutes 00/15/30/45", 2200, TOAST_WARN); return false; }
    cfg.tz_quarters = q;
    configSave();
    char shown[16], msg[40];
    riftTzFormat(q, shown, sizeof(shown));
    riftLogf("timezone %s", shown);
    snprintf(msg, sizeof(msg), "Times shown in %s", shown);
    shell().toast(msg, 1600, TOAST_OK);
    return true;
  }
  static void onReset(void*, bool yes) {
    if (!yes) return;
    riftLogf("factory reset: %d contacts, %d msgs", contactCount(), msgLog().count);
    // Emptied in RAM first, which clears its dirty flag - so nothing writes the
    // log back onto the filesystem that is about to be formatted.
    msgLog().clearAll();
    if (!factoryReset()) { riftLogf("factory reset FAILED - format refused"); shell().toast("Reset failed - restarting", 2000, TOAST_WARN); }
    reboot();
  }

  void activate(int id) {
    char v[24];
    switch (id) {
      case IT_NAME:
        shell().input("NODE NAME", "What other nodes will see you as.", nodeName(), 31, false, onName, NULL, true);
        break;
      case IT_HASH: {
        RadioInfo ri;
        radioInfo(&ri);
        // Bigger hashes mean fewer collisions on a busy mesh, at slightly larger
        // packets; it only affects flooded traffic.
        setPathHashMode((uint8_t) ((ri.path_hash_mode + 1) % 3));
        break;
      }
      case IT_GPS: gpsToggle(); break;
      case IT_THEME: shell().run(CMD_THEME_NEXT); break;
      case IT_SCREEN: cfg.always_on = !cfg.always_on; configSave(); break;
      case IT_LEGEND:
        cfg.legend_on = !cfg.legend_on; configSave();
        if (!cfg.legend_on) shell().toast("Hidden. SPACE still opens the menu.", 2200);
        break;
      case IT_SOUND: shell().run(CMD_SOUND_TOGGLE); break;
      case IT_BANNER: cfg.banner_on = !cfg.banner_on; configSave(); riftLogf("banner %s", cfg.banner_on ? "on" : "off"); break;
      case IT_TIME: {
        // Prefilled: correcting four digits is less work than typing sixteen,
        // and it shows the format by example.
        char init[20];
        uint32_t now = nowUtc();
        if (!riftClockPlausible(now)) snprintf(init, sizeof(init), "2026-01-01 12:00");
        else {
          int y, mo, d, h, mi;
          riftCivilFromEpoch(localTime(now), &y, &mo, &d, &h, &mi);
          snprintf(init, sizeof(init), "%04d-%02d-%02d %02d:%02d", y, mo, d, h, mi);
        }
        shell().input("SET THE CLOCK", "YYYY-MM-DD HH:MM, in your local time.", init, 16, false, onTime, NULL);
        break;
      }
      case IT_TZ:
        if (cfg.tz_quarters == 0) snprintf(v, sizeof(v), "+00:00");
        else riftTzShort(cfg.tz_quarters, v, sizeof(v));
        shell().input("TIME ZONE", "Hours from UTC, like +01:00.\nShown only: stored times stay UTC.\nNo daylight saving - set it again in spring.",
                      v, 6, false, onTz, NULL);
        break;
      case IT_NEWCHAN: flowNewChannel(); break;
      case IT_PROTO: flowMeshProtocol(); break;
      case IT_RADIO: if (hasCap(CAP_RADIO_SET)) { s_radio_page = 0; flowRadio(); } break;
      case IT_DIAG: openDiagnostics(); break;
      case IT_LOG: openEventLog(); break;
      case IT_AIR: openAirLog(); break;
      case IT_KEYS: openKeysHelp(); break;
      case IT_SETUP: openOnboarding(); break;
      case IT_RESET: {
        // Counted, not described: "293 contacts" can be checked against what the
        // reader thinks is on the device. And the identity is said in words,
        // because a reset that changes the public key is a different event from
        // one that only empties a table.
        static char l0[54];
        snprintf(l0, sizeof(l0), "Erases %d contacts, %d messages, every", contactCount(), msgLog().count);
        const char* lines[5] = { l0, "channel, repeater, room and the node name.",
                                 "The identity goes too: this node returns with",
                                 "a new key, and everyone who holds you as a",
                                 "contact must add you again." };
        shell().confirm("FACTORY RESET", lines, 5, "Keep", "Erase", onReset, NULL);
        break;
      }
      default: break;
    }
  }

 public:
  SystemView() { _filter.set("", 16); _nav.sel = 1; }
  const char* title() override { return "SYSTEM"; }
  Field* field() override { return &_filter; }

  int render(Gfx& g, const Rect& r) override {
    build();
    if (!selectable(_nav.sel)) { _nav.sel = -1; move(1); if (_nav.sel < 0) _nav.sel = 0; }
    int y = r.y + 2;
    if (!_filter.empty()) {
      g.icon(R2_IC_SEARCH, PAD, y + 2, theme.hi);
      drawFieldLine(g, R2_BD, PAD + 17, y + 1, 160, _filter, theme.ink, true);
      y += 18;
    }
    _list_y = y;
    _vis = (r.bottom() - y) / ROW_H;
    if (_n == 0) { Rect e = { 0, (int16_t) y, SCREEN_W, (int16_t) (r.bottom() - y) }; drawEmpty(g, e, "No setting by that name", "BACKSPACE clears the search."); return 1000; }
    // keep the section heading above the first item in view when at the top
    _nav.window(_n, _vis);
    if (_nav.top > 0 && _nav.sel == _nav.top && _rows[_nav.top - 1].section) _nav.top--;
    for (int i = _nav.top; i < _n && i < _nav.top + _vis; i++) {
      const Row& row = _rows[i];
      int ry = y + (i - _nav.top) * ROW_H;
      if (row.section) { drawSection(g, PAD, ry + 1, SCREEN_W - 2 * PAD - 6, row.label); continue; }
      bool sel = (i == _nav.sel);
      if (sel) drawSelection(g, 0, ry, SCREEN_W - 6, ROW_H);
      Color li = sel ? theme.sel_ink : (row.danger ? theme.warn : (row.readonly ? theme.ink2 : theme.ink));
      int lw = g.textFit(R2_MD, PAD + 4, ry, 130, row.label, li);
      g.textFitRight(R2_MD, SCREEN_W - 14, ry, SCREEN_W - 14 - (PAD + 4 + lw + 10), row.value, sel ? theme.sel_ink : theme.ink2);
    }
    g.thumb(SCREEN_W - 3, y, _vis * ROW_H, _nav.top, _n, _vis);
    return 1000;
  }

  bool key(uint8_t k) override {
    build();          // a key must not act on the list as it was last drawn
    if (k == K_UP) { move(-1); return true; }
    if (k == K_DOWN) { move(1); return true; }
    if (k == K_ENTER) { if (selectable(_nav.sel)) activate(_rows[_nav.sel].id); return true; }
    if (k == K_LEFT || k == K_RIGHT) return !_filter.empty();
    bool had = !_filter.empty();
    if (_filter.key(k, nowMs())) { build(); _nav.sel = -1; _nav.top = 0; move(1); if (_nav.sel < 0) _nav.sel = 0; return true; }
    if (k == K_BACK && had) return true;
    return false;
  }
  bool tap(int x, int y) override {
    (void) x;
    int i = _nav.hit(y, _list_y, ROW_H, _n, _vis);
    // Only a setting answers a tap: a heading or a reading selects nothing.
    if (i < 0 || !selectable(i)) return false;
    // The first tap selects, the second acts - a tap that was meant as a scroll
    // must not be able to open the reset sheet.
    if (i == _nav.sel) activate(_rows[i].id); else _nav.sel = i;
    return true;
  }
  bool drag(int dy) override {
    int steps = riftDragSteps(&_nav.residual, dy, RIFT_DRAG_PITCH);
    if (steps == 0) return false;
    int before = _nav.sel;
    for (int i = 0; i < (steps > 0 ? steps : -steps); i++) move(steps > 0 ? 1 : -1);
    return _nav.sel != before;
  }
  void legend(Legend& l) override {
    l.enter("Change");
    if (_filter.empty()) { l.menu(); l.add(0, "A-Z", "Find"); } else l.back("Clear");
  }
};

View* systemView() { static SystemView* v = makeBig<SystemView>(); return v; }

// ---- diagnostics ---------------------------------------------------------------
//
// Readings, one a row, none of them a setting. This is the screen that found every
// hardware fault the project has had, so nothing was dropped from it in the
// redesign: the device half comes from diagRows(), the rest is computed here.
class DiagView : public View {
  struct Row { bool section; uint8_t tone; char label[24]; char value[44]; };
  static const int MAX_ROWS = 56;
  Row _rows[MAX_ROWS];
  int _n = 0;
  int _top = 0, _residual = 0;

  void add(const char* group, const char* label, const char* value, int tone) {
    if (group != NULL && _n < MAX_ROWS) {
      Row& s = _rows[_n++];
      s.section = true; s.tone = 0; snprintf(s.label, sizeof(s.label), "%s", group); s.value[0] = 0;
    }
    if (_n >= MAX_ROWS) return;
    Row& r = _rows[_n++];
    r.section = false; r.tone = (uint8_t) tone;
    snprintf(r.label, sizeof(r.label), "%s", label);
    translate(r.value, value, sizeof(r.value));
  }
  static void sink(void* ctx, const char* group, const char* label, const char* value, int tone) {
    ((DiagView*) ctx)->add(group, label, value, tone);
  }

  void build() {
    _n = 0;
    char t[64], off[12], age[RIFT_AGE_BUF_LEN];
    // ---- time
    uint32_t now = nowUtc();
    int32_t median = 0; int agree = 0;
    int n = riftClockConsensus(&riftClockState(), nowMs(), &median, &agree);
    if (n > 0) riftClockOffsetText(median, off, sizeof(off));
    char clk[8];
    clockText(now, clk, sizeof(clk));
    if (!riftClockPlausible(now)) add("CLOCK", "Clock", "not set", 2);
    else if (n > 0) { snprintf(t, sizeof(t), "%s, mesh says %s (%d)", clk, off, n); add("CLOCK", "Clock", t, riftClockShouldStep(agree, median) ? 2 : 0); }
    else { snprintf(t, sizeof(t), "%s, mesh has no opinion", clk); add("CLOCK", "Clock", t, 0); }
    RiftClockSync& cs = riftClockState();
    if (cs.steps > 0) {
      ageText(nowMs() - cs.last_step_ms, age, sizeof(age));
      riftClockOffsetText(cs.last_step, off, sizeof(off));
      snprintf(t, sizeof(t), "%u step%s, last %s %s ago", (unsigned) cs.steps, cs.steps == 1 ? "" : "s", off, age);
      add(NULL, "Clock sync", t, 0);
    } else add(NULL, "Clock sync", "no step since boot", 0);

    // ---- mesh
    int used = contactCount(), cap = contactCapacity();
    // The chat reserve is the table doing what it was set to do, so it is not a
    // warning; full is.
    if (contactsFull()) snprintf(t, sizeof(t), "%d/%d FULL", used, cap);
    else if (chatReserveActive()) snprintf(t, sizeof(t), "%d/%d repeaters only", used, cap);
    else if (contactsEverRefused()) snprintf(t, sizeof(t), "%d/%d was full", used, cap);
    else if (chatEverRefused()) snprintf(t, sizeof(t), "%d/%d was capped", used, cap);
    else snprintf(t, sizeof(t), "%d/%d", used, cap);
    add("MESH", "Contacts", t, contactsFull() ? 2 : 0);
    // The rest of this group is MeshCore's own machinery - its path cache, its
    // airtime budget, its message-log writes to SPIFFS, its companion link, its
    // key-export policy. Another engine reports its own under diagRows() instead,
    // rather than showing these as zeros a reader would take for faults.
    if (meshProto() == PROTO_MESHCORE) {
      if (pathEvictions() > 0) snprintf(t, sizeof(t), "%d/%d, %u evicted", pathCacheUsed(), pathCacheSize(), pathEvictions());
      else snprintf(t, sizeof(t), "%d/%d", pathCacheUsed(), pathCacheSize());
      add(NULL, "Path cache", t, pathEvictions() > 0 ? 2 : 0);
      RiftTropo& tr = riftTropoState();
      snprintf(t, sizeof(t), "%s, %u deep, peak %u, base %u of %u", tr.active ? "OPEN" : "quiet", (unsigned) tr.deep_count,
               (unsigned) tr.peak_hops, (unsigned) tr.base_hops, (unsigned) tr.seen_count);
      add(NULL, "Tropo", t, tr.active ? 2 : 0);
      uint32_t budget = txBudgetMs();
      if (budget >= 1000) snprintf(t, sizeof(t), "%lu.%lu s", (unsigned long) (budget / 1000), (unsigned long) ((budget % 1000) / 100));
      else snprintf(t, sizeof(t), "%lu ms", (unsigned long) budget);
      add(NULL, "Transmit budget", t, budget < 100 ? 2 : 0);
      RiftMsgLog& ml = msgLog();
      snprintf(t, sizeof(t), "%d stored, last save %u ms", ml.count, (unsigned) ml.last_save_ms);
      add(NULL, "Message log", t, 0);
      snprintf(t, sizeof(t), "open %u  write %u  close %u ms", (unsigned) ml.t_open, (unsigned) ml.t_write, (unsigned) ml.t_close);
      add(NULL, "Save phases", t, 0);
      add(NULL, "USB link", cliRescue() ? "RESCUE CLI" : "companion", cliRescue() ? 2 : 0);
#ifdef ENABLE_PRIVATE_KEY_EXPORT
      add(NULL, "Private key export", "on", 2);
#else
      add(NULL, "Private key export", "off", 1);
#endif
    }

    diagRows(sink, this);

    // ---- the newest few log lines, so this answers its own question most times
    if (riftLog().count > 0) {
      add("LATEST EVENTS", "", "", 0);
      _n--;                               // the heading only; the rows follow
      for (int k = 3; k >= 0; k--) {
        const RiftEventLog::Line* l = riftLog().peek(k);
        if (l == NULL) continue;
        snprintf(t, sizeof(t), "%u.%u", (unsigned) (l->at_ms / 1000u), (unsigned) ((l->at_ms % 1000u) / 100u));
        add(NULL, t, l->text, 0);
      }
    }
  }

 public:
  const char* title() override { return "Diagnostics"; }
  void onEnter() override { _top = 0; }
  int render(Gfx& g, const Rect& r) override {
    build();
    int vis = r.h / ROW_H;
    if (_top > _n - vis) _top = _n - vis;
    if (_top < 0) _top = 0;
    for (int i = _top; i < _n && i < _top + vis; i++) {
      const Row& row = _rows[i];
      int y = r.y + (i - _top) * ROW_H;
      if (row.section) { drawSection(g, PAD, y + 1, SCREEN_W - 2 * PAD - 6, row.label); continue; }
      int lw = g.textFit(R2_MD, PAD + 4, y, 110, row.label, theme.ink2);
      g.textFitRight(R2_MD, SCREEN_W - 14, y, SCREEN_W - 14 - (PAD + 4 + lw + 8), row.value,
                     row.tone == 1 ? theme.ok : (row.tone == 2 ? theme.warn : theme.ink));
    }
    g.thumb(SCREEN_W - 3, r.y, vis * ROW_H, _top, _n, vis);
    return 1000;
  }
  bool key(uint8_t k) override {
    if (k == K_UP) { if (_top > 0) _top--; return true; }
    if (k == K_DOWN) { _top++; return true; }       // clamped when drawn
    if (k == K_LEFT) { _top -= 10; if (_top < 0) _top = 0; return true; }
    if (k == K_RIGHT) { _top += 10; return true; }
    if (k == K_ENTER) { shell().pop(); return true; }
    if (isPrintable(k) && k != K_SPACE) return true;
    return false;
  }
  bool drag(int dy) override {
    int steps = riftDragSteps(&_residual, dy, RIFT_DRAG_PITCH);
    if (steps == 0) return false;
    _top += steps; if (_top < 0) _top = 0;
    return true;
  }
  void legend(Legend& l) override { l.add(K_DOWN, R2_S_ARR_UD, "Scroll"); l.add(K_RIGHT, R2_S_ARR_LR, "Page"); l.back(); }
};

void openDiagnostics() { static DiagView* v = makeBig<DiagView>(); shell().push(v); }

}  // namespace r2
