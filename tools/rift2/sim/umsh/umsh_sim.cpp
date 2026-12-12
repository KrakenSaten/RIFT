// RIFT 2 on a UMSHNO engine, on a desk.
//
// The screens, R2ModelUmsh.cpp and R2HostUmsh.cpp are the objects the UMSHNO image
// links; what is fake is below the ABI: an engine with two channels and two
// peers that records what it is asked to do. That makes two things checkable
// without hardware - that RIFT 2 runs over r2_umsh_abi.h at all, and that what it
// asks of the engine is right - and renders the screens as they look on UMSHNO.
//
//   tools/rift2/sim/umsh/build.sh             scenes to tools/rift2/sim/out-umsh/*.png
//   tools/rift2/sim/umsh/build.sh --selftest  checks only
//
// What it cannot say: anything about UMSHNO itself. The engine here is a table.

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include "R2App.h"
#include "R2Dual.h"
#include "r2_umsh_abi.h"

using namespace r2;

// ======================================================================== the engine
static uint32_t e_now_ms = 1000, e_utc = 1797000000u;
static uint32_t e_abi = R2U_ABI_VERSION;
static char e_name[32] = "Rift Deck";
static uint32_t e_rx = 0, e_last_rx = 0;
static bool e_meshcore = true;
static int e_switches = 0;
static int e_sent_idx = -1;
static std::string e_sent_text;
static uint8_t e_dm_key[32];
static std::string e_dm_text;
static uint8_t e_settings[1200];
static int e_settings_len = 0;

struct FakePeer { const char* name; uint8_t key[32]; uint32_t heard; };
static FakePeer PEERS[] = {
  { "Kari \xC3\x85s", { 0x62, 0x3D, 0xEE, 0x41, 0x07, 0x99, 0x10, 0x11 }, 1797000500u },
  { "Bj\xC3\xB8rn H",  { 0xB7, 0x42, 0x09, 0x5A, 0x77, 0x01, 0x20, 0x21 }, 1796990000u },
};
static const char* CHANNELS[] = { "Public", "#oslo" };

extern "C" {
uint32_t r2u_abi_version(void) { return e_abi; }
uint32_t r2u_now_ms(void) { return e_now_ms; }
uint32_t r2u_now_utc(void) { return e_utc + e_now_ms / 1000u; }
bool     r2u_set_utc(uint32_t s) { e_utc = s - e_now_ms / 1000u; return true; }
void*    r2u_big_alloc(size_t n) { return calloc(1, n); }
uint32_t r2u_free_heap_kb(void) { return 96; }
size_t   r2u_node_name(char* o, size_t c) { return (size_t) snprintf(o, c, "%s", e_name); }
bool     r2u_set_node_name(const char* n) { snprintf(e_name, sizeof(e_name), "%s", n); return true; }
bool     r2u_self_key(uint8_t o[32]) { for (int i = 0; i < 32; i++) o[i] = (uint8_t) (0x30 + i); return true; }
size_t   r2u_engine_version(char* o, size_t c) { return (size_t) snprintf(o, c, "UMSHNO 0.1.0"); }
static bool e_radio_on = false;
static int  e_profile = 5;
static const char* const E_PROFILES[] = {
  "UMSH USA/Canada", "MeshCore EU/UK (narrow)", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P9", "P10", "P11",
};
bool     r2u_radio(struct r2u_radio* o) {
  o->freq_mhz = 869.525f; o->bw_khz = 250.0f; o->sf = 11; o->cr = 5; o->tx_dbm = 14;
  snprintf(o->region, sizeof(o->region), "NO");
  o->enabled = e_radio_on;
  return true;
}
int      r2u_profile_count(void) { return 12; }
bool     r2u_profile_name(int i, char* o, size_t c) { if (i < 0 || i >= 12) return false; snprintf(o, c, "%s", E_PROFILES[i]); return true; }
int      r2u_profile_current(void) { return e_profile; }
bool     r2u_set_profile(int i) { if (i < 0 || i >= 12) return false; e_profile = i; return true; }
bool     r2u_set_radio_enabled(bool on) { e_radio_on = on; return true; }
uint32_t r2u_rx_count(void) { return e_rx; }
uint32_t r2u_last_rx_ms(void) { return e_last_rx; }
float    r2u_last_rssi(void) { return -97.0f; }
float    r2u_last_snr(void) { return 6.0f; }
int      r2u_channel_count(void) { return 2; }
bool     r2u_channel_at(int i, char* n, size_t c, uint32_t* f) {
  if (i < 0 || i >= 2) return false;
  snprintf(n, c, "%s", CHANNELS[i]);
  *f = 0xC0DE0000u + (uint32_t) i + 1;
  return true;
}
bool     r2u_send_channel(int i, const char* t, size_t l) { e_sent_idx = i; e_sent_text.assign(t, l); return true; }
int      r2u_peer_count(void) { return 2; }
int      r2u_peer_capacity(void) { return 64; }
bool     r2u_peer_at(int i, uint8_t k[32], char* n, size_t c, uint32_t* h) {
  if (i < 0 || i >= 2) return false;
  memcpy(k, PEERS[i].key, 32); snprintf(n, c, "%s", PEERS[i].name); *h = PEERS[i].heard;
  return true;
}
int      r2u_send_direct(const uint8_t k[32], const char* t, size_t l, uint32_t* x) {
  memcpy(e_dm_key, k, 32); e_dm_text.assign(t, l); *x = 0xACC0u;
  return R2U_SEND_ROUTED;
}
int      r2u_batt_percent(void) { return 64; }
bool     r2u_batt_external(void) { return false; }
uint16_t r2u_batt_mv(void) { return 3890; }
int      r2u_gps_state(void) { return R2U_GPS_ABSENT; }
void     r2u_gps_set(bool) {}
bool     r2u_gps_fix(int32_t*, int32_t*, int*) { return false; }
bool     r2u_sound_available(void) { return true; }
void     r2u_sound(int) {}
int      r2u_settings_read(uint8_t* b, int m) { int n = e_settings_len < m ? e_settings_len : m; memcpy(b, e_settings, (size_t) n); return n; }
bool     r2u_settings_write(const uint8_t* b, int l) {
  if (l > (int) sizeof(e_settings)) return false;
  memcpy(e_settings, b, (size_t) l); e_settings_len = l; return true;
}
void     r2u_reboot(void) {}
bool     r2u_meshcore_info(char* v, size_t c) { if (e_meshcore) snprintf(v, c, "RIFT 2.0.0-dual"); return e_meshcore; }
bool     r2u_switch_to_meshcore(void) { e_switches++; return true; }
}

// ======================================================================== driving it
static uint16_t canvas[R2H_SCREEN_W * R2H_SCREEN_H];
static std::string out_dir = "out-umsh";

static void draw() { struct r2h_span s[12]; uint32_t n; r2h_frame(true, s, 12, &n); }
static void key(uint8_t k, int times = 1) { while (times-- > 0) { r2h_key(k); draw(); } }
static void type(const char* s) { for (; *s; s++) { e_now_ms += 700; r2h_key((uint8_t) *s); draw(); } }
static void settle() {
  while (shell().sheetUp()) shell().close();
  shell().go(SPACE_HOME);
  Field* f = shell().activeField();
  if (f != NULL) f->clear();
  e_now_ms += 9000;
  r2h_tick();
  draw();
}
static void save(const char* name) {
  draw();
  std::string path = out_dir + "/" + name + ".rgb565";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path.c_str()); return; }
  fwrite(canvas, 2, sizeof(canvas) / 2, f);
  fclose(f);
  printf("  %s\n", name);
}
static void heard(int n) { e_rx += (uint32_t) n; e_last_rx = e_now_ms; }

static void seed() {
  heard(41);
  r2h_incoming_channel(0, "Kari \xC3\x85s", "Testing UMSH from the hill - anyone?", 2);
  e_now_ms += 60000; heard(3);
  r2h_incoming_channel(0, "Bj\xC3\xB8rn H", "Loud and clear, 3 hops here.", 3);
  e_now_ms += 30000; heard(2);
  r2h_incoming_channel(1, "Kari \xC3\x85s", "Meet at 18?", 1);
  e_now_ms += 20000; heard(1);
  r2h_incoming_direct(PEERS[0].key, PEERS[0].name, "Did the switch keep your MeshCore contacts?");
  e_now_ms += 5000;
}

// ======================================================================== checks
static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("  FAIL umsh_sim.cpp:%d  %s\n", __LINE__, #c); } } while (0)

static void openProtocolMenu() {
  shell().go(SPACE_SYSTEM); draw();
  Field* f = shell().activeField();
  if (f != NULL) f->clear();
  type("protocol");
  key(K_ENTER);
}

static int selftest() {
  printf("begin\n");
  e_abi = R2U_ABI_VERSION + 1;
  CHECK(!r2h_begin(canvas));                                     // a mismatched engine gets a blank screen, not a misread
  e_abi = R2U_ABI_VERSION;
  CHECK(r2h_begin(canvas));
  CHECK(meshProto() == PROTO_UMSHNO);
  CHECK(!hasCap(CAP_PATHS) && !hasCap(CAP_REPEATERS) && !hasCap(CAP_ADVERT) && !hasCap(CAP_RESET) && hasCap(CAP_DIRECT));

  printf("incoming\n");
  int before = msgLog().count;
  r2h_incoming_channel(1, "Kari", "hei", 1);
  CHECK(msgLog().count == before + 1 && unread().any());
  r2h_incoming_direct(PEERS[1].key, PEERS[1].name, "privat");
  Conv c;
  CHECK(convForPeer(PEERS[1].key, &c) && c.unread > 0);

  printf("sending\n");
  settle();
  CHECK(convForChannel(0, &c));
  openThread(c); draw();
  type("over");
  key(K_ENTER);
  CHECK(e_sent_idx == 0 && e_sent_text == "over");               // the channel, and exactly the line typed
  uint32_t ack = 0, to = 0;
  CHECK(sendDirect(PEERS[1].key, "hi", &ack, &to) == SEND_DIRECT);
  CHECK(memcmp(e_dm_key, PEERS[1].key, 32) == 0 && e_dm_text == "hi" && ack == 0xACC0u);   // six bytes in, the full key out

  printf("what UMSH does not have\n");
  settle();
  shell().go(SPACE_SYSTEM); draw();
  { Field* f = shell().activeField(); if (f) f->clear(); }
  type("factory"); key(K_ENTER);
  CHECK(!shell().sheetUp());                                     // no reset row to open
  key(K_BACK, 7);
  type("hash"); key(K_ENTER);
  CHECK(!shell().sheetUp());                                     // no path hash row either
  key(K_BACK, 4);

  printf("network\n");
  settle();
  openProtocolMenu();
  CHECK(shell().sheetUp());
  key(K_ENTER);                                                  // MeshCore -> the confirmation
  CHECK(shell().sheetUp());
  key(K_ENTER);                                                  // STAY
  CHECK(!shell().sheetUp() && e_switches == 0);
  key(K_BACK, 8);
  openProtocolMenu();
  key(K_ENTER); key(K_RIGHT); key(K_ENTER);                      // RESTART
  CHECK(e_switches == 1);
  settle();
  e_meshcore = false;
  openProtocolMenu();
  key(K_ENTER);
  CHECK(shell().sheetUp());                                      // "not installed", and nothing else
  key(K_RIGHT); key(K_ENTER);
  CHECK(e_switches == 1);
  e_meshcore = true;
  key(K_BACK, 8);
  settle();

  printf("radio\n");
  shell().go(SPACE_SYSTEM); draw();
  { Field* f = shell().activeField(); if (f != NULL) f->clear(); }
  type("radio"); key(K_ENTER);
  CHECK(shell().sheetUp());                                      // the radio is chosen here on UMSHNO
  key(K_DOWN); key(K_ENTER);                                     // the first profile
  CHECK(e_profile == 0 && !e_radio_on);                          // a profile does not turn the radio on
  { Field* f = shell().activeField(); if (f != NULL) f->clear(); }
  type("radio"); key(K_ENTER); key(K_ENTER);                     // "Turn the radio on"
  CHECK(e_radio_on);
  { Field* f = shell().activeField(); if (f != NULL) f->clear(); }
  type("radio"); key(K_ENTER);
  key(K_DOWN, 10); key(K_ENTER);                                 // the last row: the next page
  CHECK(shell().sheetUp());
  key(K_DOWN); key(K_ENTER);                                     // its first profile, the tenth
  CHECK(e_profile == 9);
  settle();

  printf("frames\n");
  struct r2h_span s[12]; uint32_t next = 0;
  int n = r2h_frame(true, s, 12, &next);
  CHECK(n >= 1 && s[0].y0 == 0 && s[n - 1].y1 == R2H_SCREEN_H);  // forced: the whole panel
  n = r2h_frame(false, s, 12, &next);
  CHECK(n == 0);                                                 // nothing moved: nothing on the bus
  r2h_notice("Switch failed: counters not saved", true);        // an accepted switch the engine abandoned
  n = r2h_frame(false, s, 12, &next);
  CHECK(n >= 1);                                                 // ...is said on the panel, not swallowed
  r2h_notice(NULL, true);                                        // and a NULL notice is ignored

  printf("%d checks, %d failed\n", g_checks, g_fail);
  return g_fail != 0;
}

static void scenes() {
  r2h_begin(canvas);
  seed();
  settle();
  save("umsh-home");
  Conv c;
  convForChannel(0, &c); openThread(c); save("umsh-thread");
  settle();
  shell().go(SPACE_SYSTEM); save("umsh-system");
  key(K_ENTER); save("umsh-network-menu");
  key(K_ENTER); save("umsh-network-confirm");
  settle();
  shell().go(SPACE_MESH); save("umsh-mesh");
  settle();
  key(' '); save("umsh-palette");
  settle();
  openDiagnostics(); save("umsh-diagnostics");
}

int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]) == "--selftest") return selftest();
  if (argc > 1) out_dir = argv[1];
  scenes();
  return 0;
}
