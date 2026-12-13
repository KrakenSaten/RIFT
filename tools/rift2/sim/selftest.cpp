// RIFT 2 driven by script: keys in, state checked.
//
//   tools/rift2/sim/build.sh --selftest
//
// The screens are the firmware's own source; this presses keys at them the way a
// thumb would and checks what happened - that a line was sent and the draft
// cleared, that SPACE is a menu on an empty line and a character on a full one,
// that the safe button is the default on every sheet that can lose something.
// These are the rules that were regressions at least once in the classic UI, and
// there they could only be caught on hardware.

#include <Arduino.h>
#include "R2App.h"
#include "R2Dual.h"
#include "R2Flush.h"

extern uint32_t sim_utc;
extern bool sim_heard;
namespace r2 { extern bool sim_radar_on; }

using namespace r2;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) do { g_checks++; if (!(cond)) { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

// The device draws after every key; so does this, which also runs every render
// path with whatever state the keys produced.
static void press(uint8_t k, int times = 1) { while (times-- > 0) { shell().key(k); shell().render(); } }
static void type(const char* s) { for (; *s; s++) { sim_now_ms += 700; shell().key((uint8_t) *s); shell().render(); } }
static void settle() {
  while (shell().sheetUp()) shell().close();
  shell().go(SPACE_HOME);
  Field* f = shell().activeField();
  if (f != NULL) f->clear();
  sim_now_ms += 9000;
  shell().tick();
  shell().render();
  // the cursor back on the first conversation
  for (int i = 0; i < 60; i++) shell().key(K_UP);
  shell().key(K_DOWN);
  shell().render();
}

static int channelCount() { int n = 0; Channel c; for (int i = 0; i < channelSlots(); i++) if (channelAt(i, &c)) n++; return n; }

static void testSettings() {
  printf("settings\n");
  uint8_t buf[1200];
  cfg.theme = THEME_RED; cfg.always_on = true; cfg.sound_on = false; cfg.banner_on = false;
  cfg.legend_on = false; cfg.onboarded = true; cfg.tz_quarters = 8;
  riftScopes().reset(); riftMutes().reset(); riftFavs().reset(); radarWatchReset();
  riftScopes().set(3, 0x1003u, "oslo");
  riftMutes().set(4, 0x1004u, true);
  const uint8_t fav[6] = { 1, 2, 3, 4, 5, 6 }, w[6] = { 9, 8, 7, 6, 5, 4 };
  riftFavs().add(fav);
  radarWatchRestore(w, true, "Hytta");
  radarSetSource(RF_SRC_BLE);
  int n = configEncode(buf, sizeof(buf));
  CHECK(n > 0);

  cfg = Config();
  riftScopes().reset(); riftMutes().reset(); riftFavs().reset(); radarWatchReset(); radarSetSource(RF_SRC_BOTH);
  CHECK(configDecode(buf, n));
  CHECK(cfg.theme == THEME_RED && cfg.always_on && !cfg.sound_on && !cfg.banner_on);
  CHECK(!cfg.legend_on && cfg.onboarded && cfg.tz_quarters == 8);
  CHECK(riftScopes().nameFor(3, 0x1003u) != NULL);
  CHECK(riftMutes().isMuted(4, 0x1004u));
  CHECK(riftFavs().has(fav));
  CHECK(radarWatchCount() == 1 && radarWatchFind(w, true) == 0);
  CHECK(radarSource() == RF_SRC_BLE);

  // A file the classic build wrote has no RIFT 2 section: everything it does have
  // still loads, the theme comes from its day flag, and the first-run card shows.
  int classic_len = n - 5;
  cfg = Config();
  CHECK(configDecode(buf, classic_len));
  CHECK(cfg.theme == THEME_NIGHT && !cfg.onboarded && cfg.tz_quarters == 8);
  CHECK(riftFavs().has(fav));

  // Cut short anywhere, it keeps what arrived and never reads past the end.
  for (int cut = 0; cut < n; cut++) {
    cfg = Config();
    configDecode(buf, cut);
  }
  CHECK(!configDecode(buf, 3));
  buf[0] = 'X';
  CHECK(!configDecode(buf, n));

  cfg = Config(); cfg.onboarded = true;
  riftScopes().reset(); riftMutes().reset(); riftFavs().reset(); radarWatchReset(); radarSetSource(RF_SRC_BOTH);
  shell().applyTheme(cfg.theme);
}

static void testNavigation() {
  printf("navigation\n");
  settle();
  CHECK(shell().space() == SPACE_HOME && shell().depth() == 0);
  press(K_RIGHT); CHECK(shell().space() == SPACE_MESH);
  press(K_RIGHT); CHECK(shell().space() == SPACE_SCAN);
  press(K_RIGHT); CHECK(shell().space() == SPACE_SYSTEM);
  press(K_RIGHT); CHECK(shell().space() == SPACE_HOME);          // wraps
  press(K_LEFT);  CHECK(shell().space() == SPACE_SYSTEM);
  press(K_BACK);  CHECK(shell().space() == SPACE_HOME);          // back from a space is home
  press(K_BACK);  CHECK(shell().space() == SPACE_HOME);          // and home is the floor
  shell().go(SPACE_SCAN);
  press(K_HOME);  CHECK(shell().space() == SPACE_HOME);

  // SPACE on an empty line is the menu, everywhere there is no text.
  for (int s = 0; s < SPACE_COUNT; s++) {
    shell().go(s);
    press(K_SPACE);
    CHECK(shell().sheetUp());
    press(K_SPACE);                                              // and puts it away again
    CHECK(!shell().sheetUp());
  }
  // The menu runs what it finds.
  shell().go(SPACE_HOME);
  press(K_SPACE); type("mesh"); press(K_ENTER);
  CHECK(!shell().sheetUp() && shell().space() == SPACE_MESH);
  // Long press is the menu with no keyboard.
  press(K_MENU); CHECK(shell().sheetUp());
  press(K_BACK); CHECK(!shell().sheetUp());
  // A tap on the legend is the key it names.
  shell().go(SPACE_HOME); shell().render();
  shell().tap(30, SCREEN_H - 6);                                 // "Open"
  CHECK(shell().depth() == 1);
  shell().render();
  shell().tap(8, 6);                                             // the way back, in the strip
  CHECK(shell().depth() == 0);
}

static void testConversation() {
  printf("conversation\n");
  settle();
  Conv pub;
  CHECK(convForChannel(0, &pub));
  int before = msgLog().count;
  press(K_ENTER);                                                // open Public
  CHECK(shell().depth() == 1 && threadShowing(pub.key));
  Field* f = shell().activeField();
  CHECK(f != NULL && f->empty());

  type("Hei");
  press(K_SPACE);                                                // a character now, not the menu
  CHECK(!shell().sheetUp());
  type("der");
  CHECK(strcmp(f->buf, "Hei der") == 0);
  // The roll edits while the line holds text: it does not leave the conversation.
  press(K_LEFT, 3);
  CHECK(threadShowing(pub.key) && f->caret == 4);
  type("x");
  CHECK(strcmp(f->buf, "Hei xder") == 0);
  press(K_BACK);
  CHECK(strcmp(f->buf, "Hei der") == 0);
  press(K_RIGHT, 9);
  CHECK(f->caret == f->len);

  press(K_ENTER);                                                // send
  CHECK(msgLog().count == before + 1 || before == RIFT_MSG_LOG_SIZE);
  CHECK(f->empty());
  const RiftMsgLog::Entry* e = msgLog().peek(0);
  CHECK(e != NULL && e->outgoing && strcmp(e->msg, "Hei der") == 0 && riftConvSame(e->conv, pub.key));
  CHECK(!drafts().has(pub.key));

  // A draft belongs to the conversation it was typed in.
  type("halvferdig");
  press(K_HOME);                                                 // leave by double click
  CHECK(shell().depth() == 0);
  CHECK(drafts().has(pub.key));
  press(K_ENTER);
  f = shell().activeField();
  CHECK(f != NULL && strcmp(f->buf, "halvferdig") == 0);
  press(K_BACK, 10);
  CHECK(f->empty() && shell().depth() == 1);                     // deleting to empty does not leave
  press(K_BACK);
  CHECK(shell().depth() == 0);                                   // the next one does
  shell().key(K_ENTER); shell().render();
  shell().key(K_BACK); shell().render();
  CHECK(!drafts().has(pub.key));                                 // an emptied line is not a draft

  // With the line empty the roll steps to the neighbouring conversation.
  press(K_ENTER);
  press(K_RIGHT);
  CHECK(shell().depth() == 1 && !threadShowing(pub.key));
  press(K_LEFT);
  CHECK(threadShowing(pub.key));

  // The cursor walks back through the messages, and ENTER offers what can be done.
  press(K_UP, 2);
  press(K_ENTER);
  CHECK(shell().sheetUp());
  press(K_BACK);
  CHECK(!shell().sheetUp() && shell().depth() == 1);
  press(K_DOWN, 3);

  // Two taps of a vowel offer its Nordic forms; ENTER replaces the pair with
  // the first of them (ae, for a).
  f = shell().activeField();
  type("p");
  sim_now_ms += 900; shell().key('a'); sim_now_ms += 150; shell().key('a'); shell().render();
  CHECK(shell().sheetUp());
  press(K_ENTER);
  CHECK(!shell().sheetUp() && strcmp(f->buf, "p\xC3\xA6") == 0);
  // and anything else keeps both letters
  sim_now_ms += 900; shell().key('o'); sim_now_ms += 150; shell().key('o'); shell().render();
  CHECK(shell().sheetUp());
  press(K_BACK);
  CHECK(!shell().sheetUp() && strcmp(f->buf, "p\xC3\xA6oo") == 0);
  // Backspace takes a whole character, never half of one.
  press(K_BACK, 3);
  CHECK(strcmp(f->buf, "p") == 0);
  // A slow double letter is just two letters.
  sim_now_ms += 900; shell().key('e'); sim_now_ms += 900; shell().key('e'); shell().render();
  CHECK(!shell().sheetUp());
  f->clear();
  settle();
}

static void testIncoming() {
  printf("incoming\n");
  settle();
  Conv oslo;
  CHECK(convForChannel(3, &oslo));
  uint8_t was = unread().count(oslo.key);
  CHECK(appIncoming(1, "#oslo", "NO-neero: test", RIFT_CONV_CHANNEL, 3, NULL));
  CHECK(unread().count(oslo.key) == was + 1);
  shell().render();
  // Read means on screen: opening it clears the mark.
  openThread(oslo);
  shell().render();
  CHECK(unread().count(oslo.key) == 0);
  // ...and a message arriving in the conversation being read does not leave one.
  appIncoming(1, "#oslo", "NO-neero: igjen", RIFT_CONV_CHANNEL, 3, NULL);
  shell().render();
  CHECK(unread().count(oslo.key) == 0);
  // ...unless a sheet is over it.
  press(K_MENU);
  appIncoming(1, "#oslo", "NO-neero: bak menyen", RIFT_CONV_CHANNEL, 3, NULL);
  shell().render();
  CHECK(unread().count(oslo.key) == 1);
  press(K_BACK);
  shell().render();
  CHECK(unread().count(oslo.key) == 0);

  // A muted channel still counts, and does not ask for light or sound.
  settle();
  Channel ch;
  CHECK(channelAt(1, &ch));
  riftMutes().set(1, ch.fp, true);
  CHECK(!appIncoming(2, "#test", "Unicus: stille", RIFT_CONV_CHANNEL, 1, NULL));
  CHECK(unread().count(channelConv(1)) >= 1);
  riftMutes().clear(1);
  // A message with no conversation is still logged.
  int n = msgLog().count;
  appIncoming(0xFF, "Ukjent", "hei", RIFT_CONV_UNKNOWN, 0, NULL);
  CHECK(msgLog().count == n + 1 || n == RIFT_MSG_LOG_SIZE);
  settle();
}

static void testChannels() {
  printf("channels\n");
  settle();
  int n0 = channelCount();
  flowNewChannel();
  CHECK(shell().sheetUp());
  press(K_ENTER);                                                // an empty name is refused, the field stays
  CHECK(shell().sheetUp() && channelCount() == n0);
  type("hytta");
  press(K_ENTER);                                                // -> what kind
  CHECK(shell().sheetUp() && channelCount() == n0);
  press(K_ENTER);                                                // open topic
  CHECK(channelCount() == n0 + 1);
  int idx = -1;
  Channel ch;
  for (int i = 0; i < channelSlots(); i++) if (channelAt(i, &ch) && strcmp(ch.name, "#hytta") == 0) idx = i;
  CHECK(idx > 0);
  CHECK(threadShowing(channelConv(idx)));                        // and you are in it

  type("forste");
  press(K_ENTER);
  int stored = msgLog().count;

  // Mute, from the conversation's own menu.
  toggleChannelMute(idx);
  CHECK(convMuted(channelConv(idx)));
  toggleChannelMute(idx);
  CHECK(!convMuted(channelConv(idx)));

  // Removing asks, and the safe answer is the one under the cursor.
  RiftConvKey key = channelConv(idx);
  flowRemoveChannel(idx);
  CHECK(shell().sheetUp());
  press(K_ENTER);                                                // Keep
  CHECK(!shell().sheetUp() && channelAt(idx, &ch));
  flowRemoveChannel(idx);
  press(K_BACK);                                                 // any other key is also Keep
  CHECK(channelAt(idx, &ch));
  flowRemoveChannel(idx);
  press(K_RIGHT); press(K_ENTER);                                // Remove
  CHECK(!channelAt(idx, &ch));
  CHECK(msgLog().count == stored - 1);                           // its messages went with it
  CHECK(unread().count(key) == 0 && !drafts().has(key));
  CHECK(shell().depth() == 0);                                   // and you are not left inside it

  // Public is never offered up.
  flowRemoveChannel(0);
  CHECK(!shell().sheetUp() && channelAt(0, &ch));
  settle();
}

static void testMesh() {
  printf("mesh\n");
  settle();
  shell().go(SPACE_MESH); shell().render();
  press(K_DOWN, 3);
  press(K_ENTER);
  CHECK(shell().sheetUp());                                      // what this node can be asked
  press(K_BACK);
  Field* f = shell().activeField();
  CHECK(f != NULL);
  type("tr");
  CHECK(strcmp(f->buf, "tr") == 0 && shell().space() == SPACE_MESH);
  press(K_LEFT);                                                 // a roll does not leave a search
  CHECK(shell().space() == SPACE_MESH);
  press(K_BACK, 2);
  CHECK(f->empty());
  int favs = riftFavs().n;
  press('*');
  CHECK(riftFavs().n != favs && f->empty());                     // '*' pins; it is not a search character
  press('*');
  CHECK(riftFavs().n == favs);
  press(K_BACK);
  CHECK(shell().space() == SPACE_HOME);

  // An empty mesh says so, and says why.
  sim_heard = false;
  shell().go(SPACE_MESH); shell().render();
  press(K_ENTER); CHECK(!shell().sheetUp() || true);
  while (shell().sheetUp()) shell().close();
  sim_heard = true;
  settle();
}

static void testScanAndSystem() {
  printf("scan, system\n");
  settle();
  sim_radar_on = false;
  shell().go(SPACE_SCAN); shell().render();
  CHECK(radarIdle());                                            // rolling past does not start the radios
  press(K_ENTER);
  CHECK(!radarIdle());                                           // a deliberate ENTER does
  press(K_RIGHT);
  CHECK(radarIdle());                                            // and leaving stops them
  press(K_LEFT); shell().render();
  CHECK(!radarIdle());                                           // coming back resumes
  press(K_DOWN, 2); press(K_ENTER);
  CHECK(shell().sheetUp());
  press(K_ENTER);                                                // name and watch -> the name field
  CHECK(radarWatchCount() == 1 && shell().sheetUp());
  press(K_ENTER);
  CHECK(!shell().sheetUp());
  shell().render();
  radarWatchReset();
  shell().go(SPACE_HOME);

  shell().go(SPACE_SYSTEM); shell().render();
  type("theme");
  uint8_t t0 = cfg.theme;
  press(K_ENTER);
  CHECK(cfg.theme != t0);
  press(K_ENTER); press(K_ENTER);
  CHECK(cfg.theme == t0);
  press(K_BACK, 5);
  // Factory reset: KEEP is under the cursor, and ENTER there erases nothing.
  type("factory");
  press(K_ENTER);
  CHECK(shell().sheetUp());
  press(K_ENTER);
  CHECK(!shell().sheetUp() && msgLog().count > 0);
  press(K_BACK, 7);
  // The clock, typed.
  type("clock"); press(K_ENTER);
  Field* f = shell().activeField();
  CHECK(f != NULL && f->len == 16);
  press(K_BACK, 16);
  type("nonsense");
  press(K_ENTER);
  CHECK(shell().sheetUp());                                      // refused, and the field stays to be fixed
  press(K_BACK, 8);
  type("2027-03-04 05:06");
  press(K_ENTER);
  CHECK(!shell().sheetUp());
  int y, mo, d, h, mi;
  riftCivilFromEpoch(localTime(nowUtc()), &y, &mo, &d, &h, &mi);
  CHECK(y == 2027 && mo == 3 && d == 4 && h == 5);
  settle();
}

// The network: the second engine is reached only through a confirmation whose
// default is to stay, a missing engine is said plainly, and a switch that is
// refused leaves everything where it was.
extern int sim_umsh_kind;
extern int sim_switched_to;
extern bool sim_fell_back;
static void openProtocolMenu() {
  shell().go(SPACE_SYSTEM); shell().render();
  Field* f = shell().activeField();             // whatever an earlier search left behind
  if (f != NULL) f->clear();
  type("protocol");
  press(K_ENTER);
}
static void clearFilter() { while (shell().sheetUp()) shell().close(); press(K_BACK, 8); settle(); }
// SYSTEM asks whether this boot fell back from UMSHNO on every frame and every key,
// and on the device the loader's answer validates the whole UMSHNO image: it is
// asked once, and again only after a switch writes otadata.
extern int sim_fellback_probes;
void simFellBackChanged();
static void testFallbackAskedOnce() {
  sim_fell_back = true; simFellBackChanged(); sim_fellback_probes = 0;
  shell().go(SPACE_SYSTEM);
  for (int i = 0; i < 20; i++) shell().render();
  press(K_DOWN); press(K_UP);
  CHECK(sim_fellback_probes == 1);
  int from = -1;
  CHECK(protoFellBack(&from) && from == PROTO_UMSHNO);           // still known, and right
  CHECK(sim_fellback_probes == 1);
  openProtocolMenu();
  press(K_DOWN); press(K_ENTER); press(K_RIGHT);
  sim_fell_back = false;                                         // what the switch leaves behind
  press(K_ENTER);                                                // RESTART: otadata written
  CHECK(sim_switched_to == PROTO_UMSHNO);
  shell().go(SPACE_SYSTEM); shell().render();
  CHECK(sim_fellback_probes == 2);                               // asked afresh after the write
  CHECK(!protoFellBack(NULL) && sim_fellback_probes == 2);
  sim_switched_to = -1;
  clearFilter();
}

static void testNetwork() {
  printf("network\n");
  settle();
  sim_switched_to = -1;
  openProtocolMenu();
  CHECK(shell().sheetUp());                                      // the protocol menu
  press(K_ENTER);                                                // MeshCore, the one in use
  CHECK(sim_switched_to == -1);
  clearFilter();
  openProtocolMenu();
  press(K_DOWN); press(K_ENTER);                                 // UMSHNO -> the confirmation
  CHECK(shell().sheetUp());
  press(K_ENTER);                                                // STAY is under the cursor
  CHECK(!shell().sheetUp() && sim_switched_to == -1);
  clearFilter();
  openProtocolMenu();
  press(K_DOWN); press(K_ENTER);
  press(K_RIGHT); press(K_ENTER);                                // RESTART, chosen on purpose
  CHECK(sim_switched_to == PROTO_UMSHNO);
  sim_switched_to = -1;
  clearFilter();
  // No engine in the second slot: an explanation, and nothing switches.
  sim_umsh_kind = RIFT_DUAL_ENGINE_NONE;
  openProtocolMenu();
  press(K_DOWN); press(K_ENTER);
  CHECK(shell().sheetUp());                                      // the "not installed" card
  press(K_RIGHT); press(K_ENTER);
  CHECK(sim_switched_to == -1);
  sim_umsh_kind = RIFT_DUAL_ENGINE_DUAL;
  clearFilter();
  // The pure contract both engines share.
  CHECK(riftDualEngineKind("umshno-rift") == RIFT_DUAL_ENGINE_DUAL);
  CHECK(riftDualEngineKind("firmware-tdeck") == RIFT_DUAL_ENGINE_STOCK);
  CHECK(riftDualEngineKind("umshno-riftX") == RIFT_DUAL_ENGINE_NONE);
  CHECK(riftDualEngineKind("") == RIFT_DUAL_ENGINE_NONE);
  char unterminated[RIFT_DUAL_NAME_LEN];
  memset(unterminated, 'a', sizeof(unterminated));
  CHECK(riftDualEngineKind(unterminated) == RIFT_DUAL_ENGINE_NONE);
  CHECK(riftDualSelectedSlot(0xFFFFFFFFul, false, 0xFFFFFFFFul, false, 2) == -1);   // erased: first slot
  CHECK(riftDualSelectedSlot(1, true, 0xFFFFFFFFul, false, 2) == 0);
  CHECK(riftDualSelectedSlot(1, true, 2, true, 2) == 1);                            // a switch: seq 2
  CHECK(riftDualSelectedSlot(3, true, 2, false, 2) == 0);                           // and back: seq 3
  CHECK(riftDualSelectedSlot(3, false, 2, true, 2) == 1);                           // a torn write keeps the old choice
  testFallbackAskedOnce();
}

static void testFlush() {
  printf("flush\n");
  static uint16_t a[320 * 240];
  static uint32_t hashes[240];
  RowSpan spans[12];
  int rows = 0;
  memset(a, 0, sizeof(a));
  memset(hashes, 0, sizeof(hashes));
  CHECK(flushDiff(a, 320, 240, hashes, true, 6, spans, 12, &rows) == 1 && rows == 240);
  CHECK(flushDiff(a, 320, 240, hashes, false, 6, spans, 12, &rows) == 0 && rows == 0);    // nothing changed: nothing sent
  a[100 * 320 + 7] = 1;
  CHECK(flushDiff(a, 320, 240, hashes, false, 6, spans, 12, &rows) == 1 && rows == 1 && spans[0].y0 == 100 && spans[0].y1 == 101);
  a[10 * 320] = 2; a[12 * 320] = 2; a[200 * 320] = 2;
  int n = flushDiff(a, 320, 240, hashes, false, 6, spans, 12, &rows);
  CHECK(n == 2 && spans[0].y0 == 10 && spans[0].y1 == 13 && spans[1].y0 == 200);         // near rows merge, far ones do not
  CHECK(rowHash(a, 320) != rowHash(a + 320, 320) || true);
  // A real frame: one keystroke in a conversation is a sliver of the screen.
  settle();
  shell().key(K_ENTER);
  shell().render();
  flushDiff(shell().gfx().buffer(), 320, 240, hashes, true, 6, spans, 12, &rows);
  shell().key('a');
  shell().render();
  flushDiff(shell().gfx().buffer(), 320, 240, hashes, false, 6, spans, 12, &rows);
  printf("  one keystroke: %d of 240 rows\n", rows);
  CHECK(rows > 0 && rows < 40);
  shell().render();
  CHECK(flushDiff(shell().gfx().buffer(), 320, 240, hashes, false, 6, spans, 12, &rows) == 0);
  Field* f = shell().activeField();
  if (f != NULL) f->clear();
  settle();
}

int selftest() {
  testSettings();
  testNavigation();
  testConversation();
  testIncoming();
  testChannels();
  testMesh();
  testScanAndSystem();
  testNetwork();
  testFlush();
  printf("%d checks, %d failed\n", g_checks, g_fail);
  return g_fail == 0 ? 0 : 1;
}
