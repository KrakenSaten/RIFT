// RIFT 2 on a desk: the real screens, a made-up mesh, frames written to disk.
//
//   tools/rift2/sim/build.sh            build and render every scene
//   tools/rift2/sim/build.sh home       only scenes whose name starts with "home"
//
// A scene is a starting state and a script of keys; what is written out is the
// frame buffer the firmware would have sent to the panel, byte for byte. The
// pictures in design/rift2 come from here. Nothing in this file is compiled into
// the firmware.

#include <Arduino.h>
#include <string>
#include <vector>
#include <functional>
#include "R2App.h"
#include "R2Dual.h"

extern uint32_t sim_utc;
extern int sim_batt;
extern bool sim_charging, sim_heard, sim_gps_fix, sim_discovering;
namespace r2 { extern bool sim_radar_on; }
extern uint32_t sim_last_rx_ms;
namespace r2 { void simWatchPresent(int i, bool p); void drawBoot(Gfx& g, const char* status, const char* version_line); }

using namespace r2;

int selftest();      // selftest.cpp

static uint16_t fb[SCREEN_W * SCREEN_H];
static Gfx gfx;
static std::string out_dir = "out";

static void save(const char* name) {
  std::string path = out_dir + "/" + name + ".rgb565";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path.c_str()); return; }
  fwrite(fb, 2, SCREEN_W * SCREEN_H, f);
  fclose(f);
  printf("  %s\n", name);
}

static void frame(const char* name) { shell().render(); save(name); }

// The device draws after every key, so the simulator does too.
static void key(uint8_t k, int times = 1) { while (times-- > 0) { shell().key(k); shell().render(); } }
static void type(const char* s) { for (; *s; s++) { sim_now_ms += 700; shell().key((uint8_t) *s); shell().render(); } }

// ---- a mesh worth looking at
static const uint8_t K_TJ[6]    = { 0xA3, 0x11, 0x5C, 0x10, 0x20, 0x30 };
static const uint8_t K_BJORN[6] = { 0xB7, 0x42, 0x09, 0x10, 0x20, 0x30 };
static const uint8_t K_ROOM[6]  = { 0x88, 0x70, 0x1A, 0x10, 0x20, 0x30 };
static const uint8_t K_KARI[6]  = { 0x62, 0x3D, 0xEE, 0x10, 0x20, 0x30 };
static const uint8_t K_GREF[6]  = { 0x7F, 0xC1, 0x20, 0x10, 0x20, 0x30 };

// A repeater that has been logged into as admin and asked a few things.
static void seedRepeater() {
  RiftRepeaterSession& s = riftRepeater();
  s.setTarget(K_GREF);
  s.onLogin(K_GREF, true, 1, 1, 1);
  uint8_t st[60];
  memset(st, 0, sizeof(st));
  auto w16 = [&st](int o, uint16_t v) { st[o] = (uint8_t) v; st[o + 1] = (uint8_t) (v >> 8); };
  auto w32 = [&st](int o, uint32_t v) { for (int i = 0; i < 4; i++) st[o + i] = (uint8_t) (v >> (8 * i)); };
  // RepeaterStats, little-endian, after the 4-byte tag
  w16(4, 4012); w16(6, 2); w16(8, (uint16_t) (int16_t) -112); w16(10, (uint16_t) (int16_t) -84);
  w32(12, 18234); w32(16, 9120); w32(20, 4310); w32(24, 372000);
  w32(28, 14100); w32(32, 5020); w32(36, 3100); w32(40, 1210);
  w16(44, 3); w16(46, (uint16_t) (int16_t) 38); w16(48, 12); w16(50, 240);
  s.onStatus(K_GREF, st, 56);
  s.addTelemetry(1, 116, 4.01f); s.addTelemetry(1, 103, -3.5f); s.addTelemetry(2, 104, 81.0f);
  s.endTelemetry(K_GREF);
  s.noteCliSent("neighbors");
  s.onCliReply(K_GREF, "2B056F:38 D177A0:12 903C55:-9");
  s.noteCliSent("ver");
  s.onCliReply(K_GREF, "v1.17.0-0c1d3e4 (Build: 02-Nov-2026)");
}

static void say(int chan, int age_min, int hops, const char* who, const char* text) {
  char origin[62], body[200];
  Channel ch; channelAt(chan, &ch);
  snprintf(origin, sizeof(origin), "(%d) %s:", hops, ch.name);
  snprintf(body, sizeof(body), "%s: %s", who, text);
  msgLog().add(nowUtc() - (uint32_t) age_min * 60u, channelConv(chan), origin, body, false);
}
static void sayMine(int chan, int age_min, const char* text) {
  char origin[62];
  Channel ch; channelAt(chan, &ch);
  snprintf(origin, sizeof(origin), "to %s:", ch.name);
  msgLog().add(nowUtc() - (uint32_t) age_min * 60u, channelConv(chan), origin, text, true);
}
static void dm(const uint8_t* key, const char* name, int age_min, bool out, const char* text, int state = 0, int hops = 2) {
  char origin[62];
  if (out) snprintf(origin, sizeof(origin), "to %s:", name);
  else snprintf(origin, sizeof(origin), "(%d) %s:", hops, name);
  RiftMsgLog::Entry* e = msgLog().add(nowUtc() - (uint32_t) age_min * 60u, riftConvDM(key), origin, text, out);
  if (out && state == 1) { e->delivered = true; e->trip_ms = 2300; }
  if (out && state == 2) { e->expected_ack = 0x1234; e->sent_at_ms = sim_now_ms - 60000; e->timeout_ms = 9000; }
  if (out && state == 3) { e->expected_ack = 0x1235; e->sent_at_ms = sim_now_ms - 1500; e->timeout_ms = 9000; }
}

static void seedAir() {
  RiftRxLog& rx = riftRxLog();
  struct P { uint8_t pt; int klass; uint8_t kind; const char* who; const char* text; float snr, rssi; uint8_t hops; uint8_t rt; };
  static const P seq[] = {
    { 0x04, RIFT_ACT_ADVERT, RIFT_AIR_K_ADVERT, "Grefsenkollen", "", 11.5f, -81, 0, 1 },
    { 0x05, RIFT_ACT_CHANNEL, RIFT_AIR_K_CHAN, "Public", "TJ on the move: Sitter p\xC3\xA5 hassler\xC3\xA5sen n\xC3\xA5.. skrudd opp i t\xC3\xA5rn", 6.25f, -96, 3, 1 },
    { 0x03, RIFT_ACT_ACK, RIFT_AIR_K_ACK, "Bj\xC3\xB8rn H", "2.3s", 4.0f, -102, 3, 2 },
    { 0x05, RIFT_ACT_CHANNEL, RIFT_AIR_K_NONE, "", "", -3.5f, -113, 5, 1 },
    { 0x04, RIFT_ACT_ADVERT, RIFT_AIR_K_ADVERT, "Nordmarka 4", "x", 1.0f, -108, 5, 1 },
    { 0x02, RIFT_ACT_TXT, RIFT_AIR_K_DM, "Bj\xC3\xB8rn H", "Ja, h\xC3\xB8rer deg fint her oppe", 4.25f, -101, 3, 2 },
    { 0x08, RIFT_ACT_UNKNOWN, RIFT_AIR_K_PATH, "TJ on the mov", "2 hops", 7.0f, -92, 2, 2 },
    { 0x05, RIFT_ACT_CHANNEL, RIFT_AIR_K_CHAN, "oslo", "NO-neero: nice! :D", 9.0f, -88, 1, 0 },
  };
  uint32_t save_ms = sim_now_ms;
  // twenty minutes of traffic for the pulse
  uint32_t r = 12345;
  for (int m = 19; m >= 0; m--) {
    r = r * 1103515245u + 12345u;
    int n = 1 + (int) ((r >> 16) % 7) + (m == 6 ? 9 : 0) + (m < 3 ? 3 : 0);
    for (int i = 0; i < n; i++) {
      r = r * 1103515245u + 12345u;
      const P& p = seq[(r >> 16) % 8];
      sim_now_ms = save_ms - (uint32_t) m * 60000u - 58000u + (uint32_t) (i * 3000);
      rx.add(p.snr, p.rssi, (uint8_t) ((p.pt << 2) | p.rt), p.hops, 40 + (int) ((r >> 8) % 90), p.klass);
      if (p.kind != RIFT_AIR_K_NONE) rx.annotateLast(p.kind, p.who, p.text);
      else rx.setLastHash(0x3A);
      if (p.rt == 0) rx.setLastScope("#oslo");
      if (m == 0 && i == n - 2) rx.addTx(true, 412, (uint8_t) ((0x05 << 2) | 1), 0, 62);
    }
  }
  sim_now_ms = save_ms;
  sim_last_rx_ms = sim_now_ms - 3000;
  riftLogf("boot 5120ms, slowest msgs +1210ms");
  riftLogf("last reset: power on");
  riftLogf("clock 12:58");
  riftLogf("rx 3h (3) Public: TJ on the move: Sitter p\xC3\xA5 hassler\xC3\xA5sen");
  riftLogf("tx direct Bj\xC3\xB8rn H: Er du p\xC3\xA5 lufta?");
  riftLogf("advert neighbours: sent");
  riftLogf("GPS fix, 9 sat");
  riftLogf("TX FAILED to Kari \xC3\x85s");
  riftLogf("wake: screen on");
}

static void seedMessages() {
  say(0, 190, 4, "TJ on the move", "H\xC3\xB8rer deg p\xC3\xA5 Skedsmokorset, 4h");
  say(0, 176, 3, "TJ on the move", "Sitter p\xC3\xA5 hassler\xC3\xA5sen n\xC3\xA5.. skrudd opp i t\xC3\xA5rn");
  say(0, 175, 5, "VF Tag", "@[TJ on the move] Nice");
  sayMine(0, 171, "Fint signal herfra ogs\xC3\xA5, 11 dB SNR via Grefsenkollen");
  say(0, 170, 4, "TJ on the move", "Om andre med repeatere kan adverte litt...s\xC3\xA5 er det topp");
  say(0, 62, 8, "Unicus", "Kan kj\xC3\xB8re en p\xC3\xA5 min n\xC3\xA5");
  say(0, 55, 3, "NO-neero", "@[TJ on the move] nice! \xF0\x9F\x98\x80");
  say(0, 9, 2, "Kari \xC3\x85s", "Noen som har testet den nye antenna p\xC3\xA5 Tryvann? \xF0\x9F\x91\x8D");
  say(0, 2, 3, "TJ on the move", "Ja, +6 dB p\xC3\xA5 min side");
  say(3, 300, 1, "NO-neero", "Testmelding fra sentrum");
  say(3, 31, 1, "NO-neero", "nice! :D");
  say(1, 1500, 2, "Unicus", "test test");
  dm(K_BJORN, "Bj\xC3\xB8rn H", 48, true, "Er du p\xC3\xA5 lufta?", 1);
  dm(K_BJORN, "Bj\xC3\xB8rn H", 46, false, "Ja, h\xC3\xB8rer deg fint her oppe", 0, 3);
  dm(K_BJORN, "Bj\xC3\xB8rn H", 45, true, "Supert. Pr\xC3\xB8ver ruta via Hassler\xC3\xA5sen i kveld, si fra om det blir d\xC3\xA5rligere hos deg.", 1);
  dm(K_BJORN, "Bj\xC3\xB8rn H", 12, false, "Skal bli. 73!", 0, 3);
  dm(K_KARI, "Kari \xC3\x85s", 400, true, "Hei Kari, f\xC3\xA5r du denne?", 2);
  dm(K_ROOM, "Pr\xC3\xB8verommet", 900, false, "Velkommen til pr\xC3\xB8verommet", 0, 2);
  // unread: two on Public, one from Bjorn
  unread().mark(channelConv(0)); unread().mark(channelConv(0));
  unread().mark(riftConvDM(K_BJORN));
  drafts().put(channelConv(3), "p\xC3\xA5 vei n");
  riftMutes().set(4, 0x1004u, true);
  riftScopes().set(3, 0x1003u, "oslo");
  riftFavs().add(K_TJ);
  riftFavs().add(K_KARI);
}

extern int sim_umsh_kind;
extern bool sim_fell_back;
void simFellBackChanged();
struct Scene { const char* name; std::function<void()> run; };

static void reset() {
  shell().go(SPACE_HOME);
  while (shell().sheetUp()) shell().close();
  cfg.theme = THEME_NIGHT; cfg.legend_on = true; cfg.onboarded = true;
  shell().applyTheme(cfg.theme);
  sim_batt = 78; sim_charging = false; sim_heard = true; sim_gps_fix = true;
  sim_now_ms += 8000; shell().tick();          // any toast from the last scene has gone
  sim_last_rx_ms = sim_now_ms - 3000;
  // reading a conversation clears its mark, so each scene gets them back
  unread() = RiftUnread();
  unread().mark(channelConv(0)); unread().mark(channelConv(0));
  unread().mark(riftConvDM(K_BJORN));
}

int main(int argc, char** argv) {
  const char* only = argc > 1 ? argv[1] : "";
  if (argc > 2) out_dir = argv[2];
  sim_now_ms = 46u * 60u * 1000u;           // forty-six minutes up
  gfx.attach(fb, SCREEN_W, SCREEN_H);
  cfg.onboarded = true;
  appBegin(&gfx);
  seedMessages();
  seedAir();
  if (strcmp(only, "--selftest") == 0) return selftest();

  std::vector<Scene> scenes = {
    { "boot", [] { drawBoot(gfx, NULL, "RIFT 2.0.0  \x17  MeshCore 1.17.0"); save("boot"); } },
    { "boot-format", [] { drawBoot(gfx, "Formatting storage", "RIFT 2.0.0  \x17  MeshCore 1.17.0"); save("boot-format"); } },
    { "onboard-1", [] { openOnboarding(); frame("onboard-1"); } },
    { "onboard-2", [] { openOnboarding(); key(K_ENTER); frame("onboard-2"); } },
    { "onboard-4", [] { openOnboarding(); key(K_ENTER, 3); frame("onboard-4"); } },
    { "home", [] { frame("home"); } },
    { "home-day", [] { shell().applyTheme(THEME_DAY); frame("home-day"); } },
    { "home-red", [] { shell().applyTheme(THEME_RED); frame("home-red"); } },
    { "home-pulse", [] { key(K_UP); frame("home-pulse"); } },
    { "thread-red", [] { shell().applyTheme(THEME_RED); key(K_ENTER); frame("thread-red"); } },
    { "mesh-red", [] { shell().applyTheme(THEME_RED); shell().go(SPACE_MESH); key(K_DOWN, 4); frame("mesh-red"); } },
    { "home-find", [] { type("bj"); frame("home-find"); } },
    { "home-silent", [] { sim_heard = false; sim_batt = 9; frame("home-silent"); } },
    { "home-banner", [] { appIncoming(3, "Public", "TJ on the move: Noen p\xC3\xA5 Grefsen i kveld?", RIFT_CONV_CHANNEL, 0, NULL); frame("home-banner"); sim_now_ms += 5000; shell().tick(); } },
    { "menu", [] { key(K_DOWN, 3); key(K_SPACE); frame("menu"); } },
    { "menu-typed", [] { key(K_SPACE); type("adv"); frame("menu-typed"); } },
    { "thread-public", [] { key(K_ENTER); frame("thread-public"); } },
    { "thread-public-day", [] { shell().applyTheme(THEME_DAY); key(K_ENTER); frame("thread-public-day"); } },
    { "thread-cursor", [] { key(K_ENTER); key(K_UP, 3); frame("thread-cursor"); } },
    { "thread-actions", [] { key(K_ENTER); key(K_UP, 3); key(K_ENTER); frame("thread-actions"); } },
    { "thread-compose", [] { key(K_ENTER); type("Ja, tester den i morgen tidlig. Skal se om jeg f"); frame("thread-compose"); } },
    { "thread-compose-long", [] { key(K_ENTER); type("Ja, tester den i morgen tidlig fra Vettakollen og melder tilbake med SNR begge veier. Tar med den lille yagien ogsaa."); key(K_LEFT, 30); frame("thread-compose-long"); } },
    { "thread-nordic", [] { key(K_ENTER); type("Hei p"); sim_now_ms += 600; key('a'); sim_now_ms += 150; key('a'); frame("thread-nordic"); } },
    { "thread-dm", [] { type("bj"); key(K_ENTER); frame("thread-dm"); } },
    { "thread-empty", [] { key(K_DOWN, 2); key(K_ENTER); frame("thread-empty"); } },
    { "keys", [] { openKeysHelp(); frame("keys"); } },
    { "mesh", [] { shell().go(SPACE_MESH); key(K_DOWN, 1); frame("mesh"); } },
    { "mesh-deep", [] { shell().go(SPACE_MESH); key(K_DOWN, 13); frame("mesh-deep"); } },
    { "mesh-day", [] { shell().applyTheme(THEME_DAY); shell().go(SPACE_MESH); key(K_DOWN, 6); frame("mesh-day"); } },
    { "mesh-find", [] { shell().go(SPACE_MESH); type("tr"); frame("mesh-find"); } },
    { "mesh-node", [] { shell().go(SPACE_MESH); key(K_DOWN, 2); key(K_ENTER); frame("mesh-node"); } },
    { "mesh-details", [] { shell().go(SPACE_MESH); key(K_DOWN, 2); key(K_ENTER); key(K_DOWN, 3); key(K_ENTER); frame("mesh-details"); } },
    { "mesh-empty", [] { sim_heard = false; shell().go(SPACE_MESH); frame("mesh-empty"); } },
    { "discover", [] { shell().go(SPACE_MESH); sim_discovering = false; startDiscover(); sim_discovering = false; frame("discover"); } },
    { "repeater", [] { seedRepeater(); openRepeater(K_GREF, false); frame("repeater"); } },
    { "repeater-cmd", [] { seedRepeater(); openRepeater(K_GREF, false); key('c'); key(K_DOWN, 9); frame("repeater-cmd"); } },
    { "repeater-confirm", [] { seedRepeater(); openRepeater(K_GREF, false); key('c'); key(K_DOWN, 9); key(K_ENTER); frame("repeater-confirm"); } },
    { "room-login", [] { riftRepeater().reset(); type("pr"); key(K_ENTER); type("Hei alle"); key(K_ENTER); type("hemmelig"); frame("room-login"); } },
    { "scan-off", [] { sim_radar_on = false; shell().go(SPACE_SCAN); frame("scan-off"); } },
    { "scan", [] { shell().go(SPACE_SCAN); key(K_ENTER); key(K_DOWN, 2); frame("scan"); } },
    { "scan-day", [] { shell().applyTheme(THEME_DAY); shell().go(SPACE_SCAN); key(K_ENTER); frame("scan-day"); } },
    { "scan-name", [] { shell().go(SPACE_SCAN); key(K_ENTER); key(K_DOWN, 4); key(K_ENTER); key(K_ENTER); frame("scan-name"); key(K_ENTER); } },
    { "system", [] { shell().go(SPACE_SYSTEM); frame("system"); } },
    { "system-2", [] { shell().go(SPACE_SYSTEM); key(K_DOWN, 16); frame("system-2"); } },
    { "system-find", [] { shell().go(SPACE_SYSTEM); type("ti"); frame("system-find"); } },
    { "system-time", [] { shell().go(SPACE_SYSTEM); type("clock"); key(K_ENTER); frame("system-time"); } },
    { "system-reset", [] { shell().go(SPACE_SYSTEM); type("factory"); key(K_ENTER); frame("system-reset"); } },
    { "network-menu", [] { shell().go(SPACE_SYSTEM); key(K_ENTER); frame("network-menu"); } },
    { "network-confirm", [] { shell().go(SPACE_SYSTEM); key(K_ENTER); key(K_DOWN); key(K_ENTER); frame("network-confirm"); } },
    { "network-stock", [] { sim_umsh_kind = RIFT_DUAL_ENGINE_STOCK; shell().go(SPACE_SYSTEM); key(K_ENTER); key(K_DOWN); key(K_ENTER);
                            frame("network-stock"); sim_umsh_kind = RIFT_DUAL_ENGINE_DUAL; } },
    { "network-missing", [] { sim_umsh_kind = RIFT_DUAL_ENGINE_NONE; shell().go(SPACE_SYSTEM); key(K_ENTER); key(K_DOWN); key(K_ENTER);
                              frame("network-missing"); sim_umsh_kind = RIFT_DUAL_ENGINE_DUAL; } },
    { "network-fellback", [] { sim_fell_back = true; simFellBackChanged(); shell().go(SPACE_SYSTEM); frame("network-fellback");
                               sim_fell_back = false; simFellBackChanged(); } },
    { "channel-new", [] { flowNewChannel(); type("hytta"); frame("channel-new"); } },
    { "channel-kind", [] { flowNewChannel(); type("hytta"); key(K_ENTER); key(K_DOWN); frame("channel-kind"); } },
    { "channel-key", [] { flowNewChannel(); type("hytta"); key(K_ENTER); key(K_DOWN); key(K_ENTER); frame("channel-key"); key(K_ENTER); removeChannel(5); } },
    { "channel-remove", [] { flowRemoveChannel(3); frame("channel-remove"); } },
    { "diagnostics", [] { openDiagnostics(); frame("diagnostics"); } },
    { "eventlog", [] { openEventLog(); frame("eventlog"); } },
    { "airlog", [] { openAirLog(); frame("airlog"); } },
    { "airlog-day", [] { shell().applyTheme(THEME_DAY); openAirLog(); frame("airlog-day"); } },
    { "toast", [] { shell().run(CMD_ADVERT_MESH); frame("toast"); sim_now_ms += 4000; shell().tick(); } },
    { "nolegend", [] { cfg.legend_on = false; key(K_ENTER); frame("nolegend"); } },
  };

  int ran = 0;
  for (auto& s : scenes) {
    if (only[0] && strncmp(s.name, only, strlen(only)) != 0) continue;
    reset();
    // every scene starts from the same history
    s.run();
    // put things back for the next one
    while (shell().sheetUp()) shell().close();
    Field* f = shell().activeField();
    if (f != NULL) f->clear();
    shell().go(SPACE_HOME);
    f = shell().activeField();
    if (f != NULL) f->clear();
    shell().key(K_DOWN);
    for (int i = 0; i < 40; i++) shell().key(K_UP);
    shell().key(K_DOWN);
    ran++;
  }
  printf("%d scene%s\n", ran, ran == 1 ? "" : "s");
  return 0;
}
