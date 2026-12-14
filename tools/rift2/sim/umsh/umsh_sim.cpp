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

// Kari and Kari's twin share their first eight key bytes - more than the six RIFT
// once matched on - and differ after: a collision that must keep them apart.
struct FakePeer { const char* name; uint8_t key[32]; uint32_t heard; bool contact; uint8_t hops; };
static FakePeer PEERS[] = {
  { "Kari \xC3\x85s", { 0x62, 0x3D, 0xEE, 0x41, 0x07, 0x99, 0x10, 0x11, 0xA1 }, 30, true, 1 },
  { "Bj\xC3\xB8rn H",  { 0xB7, 0x42, 0x09, 0x5A, 0x77, 0x01, 0x20, 0x21, 0xB1 }, 600, true, 3 },
  { "Kari twin",       { 0x62, 0x3D, 0xEE, 0x41, 0x07, 0x99, 0x10, 0x11, 0xC1 }, 90, false, 2 },
  { "",                { 0xD0, 0x0D, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0xD1 }, 0xFFFFFFFFu, false, 0 },
};
static const int N_PEERS = 4;
static int e_announce_scope = -1, e_announces = 0;
static int e_forgets = 0, e_saves = 0;
static uint8_t e_last_contact_key[32];
static int e_read_kind = 0, e_read_idx = -1, e_reads = 0;
static uint8_t e_read_key[32];
static uint32_t e_next_ticket = 0x100;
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
static void fakeNode(int i, struct r2u_node* o) {
  memset(o, 0, sizeof(*o));
  memcpy(o->key, PEERS[i].key, 32);
  snprintf(o->name, sizeof(o->name), "%s", PEERS[i].name);
  o->contact = PEERS[i].contact; o->verified = i != 2; o->forwards = i == 1;
  o->hops = PEERS[i].hops; o->route = i == 0 ? 0 : (i == 1 ? 2 : 0xFF);
  o->rssi_dbm = i == 0 ? -88 : R2U_UNKNOWN_I16; o->snr_cb = i == 0 ? 75 : R2U_UNKNOWN_I16;
  o->heard_ago_s = PEERS[i].heard;
}
int      r2u_node_count(void) { return N_PEERS; }
bool     r2u_node_at(int i, struct r2u_node* o) { if (i < 0 || i >= N_PEERS) return false; fakeNode(i, o); return true; }
bool     r2u_node_find(const uint8_t k[32], struct r2u_node* o) {
  for (int i = 0; i < N_PEERS; i++) if (memcmp(PEERS[i].key, k, 32) == 0) { fakeNode(i, o); return true; }
  return false;
}
// The fake's address is the key in hex; UMSHNO's is base58. Only the round trip matters here.
size_t   r2u_address(const uint8_t k[32], char* o, size_t c) {
  size_t n = 0;
  for (int i = 0; i < 32 && n + 3 <= c; i++) n += (size_t) snprintf(o + n, c - n, "%02x", k[i]);
  return n;
}
int      r2u_contact_capacity(void) { return 32; }
int      r2u_contact_count(void) { int n = 0; for (int i = 0; i < N_PEERS; i++) n += PEERS[i].contact; return n; }
int      r2u_contact_save(const uint8_t k[32]) {
  for (int i = 0; i < N_PEERS; i++) if (memcmp(PEERS[i].key, k, 32) == 0) {
    PEERS[i].contact = true; e_saves++; memcpy(e_last_contact_key, k, 32); return R2U_CONTACT_OK;
  }
  return R2U_CONTACT_INVALID;
}
int      r2u_contact_add(const char* text, uint8_t out[32]) {
  if (text == NULL || strlen(text) != 64) return R2U_CONTACT_INVALID;
  uint8_t k[32];
  for (int i = 0; i < 32; i++) { unsigned v; if (sscanf(text + 2 * i, "%2x", &v) != 1) return R2U_CONTACT_INVALID; k[i] = (uint8_t) v; }
  uint8_t self[32]; r2u_self_key(self);
  if (memcmp(k, self, 32) == 0) return R2U_CONTACT_SELF;
  int r = r2u_contact_save(k);
  if (r == R2U_CONTACT_OK) memcpy(out, k, 32);
  return r;
}
bool     r2u_contact_forget(const uint8_t k[32]) {
  for (int i = 0; i < N_PEERS; i++) if (memcmp(PEERS[i].key, k, 32) == 0 && PEERS[i].contact) {
    PEERS[i].contact = false; e_forgets++; memcpy(e_last_contact_key, k, 32); return true;
  }
  return false;
}
int      r2u_announce(int scope) {
  if (!e_radio_on) return R2U_ANNOUNCE_RADIO_OFF;
  e_announce_scope = scope; e_announces++;
  return R2U_ANNOUNCE_QUEUED;
}
void     r2u_conversation_read(int kind, int idx, const uint8_t key[32]) {
  e_read_kind = kind; e_read_idx = idx; e_reads++;
  if (key) memcpy(e_read_key, key, 32); else memset(e_read_key, 0, 32);
}
int      r2u_send_direct(const uint8_t k[32], const char* t, size_t l, uint32_t* x) {
  memcpy(e_dm_key, k, 32); e_dm_text.assign(t, l); *x = ++e_next_ticket;
  return R2U_SEND_QUEUED;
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
static void inCh(int i, const char* who, const char* t, uint8_t hops) { r2h_incoming_channel(i, who, t, strlen(t), hops); }
static void inDm(const FakePeer& p, const char* t, uint8_t hops = 0) { r2h_incoming_direct(p.key, p.name, t, strlen(t), hops); }

static void seed() {
  heard(41);
  inCh(0, "Kari \xC3\x85s", "Testing UMSH from the hill - anyone?", 2);
  e_now_ms += 60000; heard(3);
  inCh(0, "Bj\xC3\xB8rn H", "Loud and clear, 3 hops here.", 3);
  e_now_ms += 30000; heard(2);
  inCh(1, "Kari \xC3\x85s", "Meet at 18?", 1);
  e_now_ms += 20000; heard(1);
  inDm(PEERS[0], "Did the switch keep your MeshCore contacts?");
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


// The newest entry of a conversation, and how many it holds.
static const RiftMsgLog::Entry* newest(const RiftConvKey& k, int* n = NULL) {
  const RiftMsgLog::Entry* first = NULL;
  int c = 0;
  for (int b = 0; b < msgLog().count; b++) {
    const RiftMsgLog::Entry* e = msgLog().peek(b);
    if (e && riftConvSame(e->conv, k)) { if (!first) first = e; c++; }
  }
  if (n) *n = c;
  return first;
}
static bool shows(const RiftMsgLog::Entry* e, const char* what) {  // the thread's own reading of it
  if (e == NULL) return false;
  if (!strcmp(what, "delivered")) return e->delivered;
  bool expired = e->timeout_ms > 0 && nowMs() - e->sent_at_ms > e->timeout_ms;
  if (!strcmp(what, "no ack")) return !e->delivered && e->expected_ack != 0 && expired;
  if (!strcmp(what, "sending")) return !e->delivered && e->expected_ack != 0 && !expired;
  return false;
}

static int selftest() {
  printf("begin\n");
  e_abi = R2U_ABI_VERSION + 1;
  CHECK(!r2h_begin(canvas));                                     // a mismatched engine gets a blank screen, not a misread
  e_abi = R2U_ABI_VERSION;
  CHECK(r2h_begin(canvas));
  CHECK(meshProto() == PROTO_UMSHNO);
  CHECK(!hasCap(CAP_PATHS) && !hasCap(CAP_REPEATERS) && !hasCap(CAP_ADVERT) && !hasCap(CAP_RESET) && hasCap(CAP_DIRECT));
  CHECK(hasCap(CAP_ANNOUNCE) && hasCap(CAP_CONTACT_ADD) && !hasCap(CAP_DISCOVER));

  printf("incoming\n");
  int before = msgLog().count;
  inCh(1, "Kari", "hei", 1);
  CHECK(msgLog().count == before + 1 && unread().any());
  inDm(PEERS[1], "privat", 2);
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
  CHECK(sendDirect(PEERS[1].key, "hi", &ack, &to) == SEND_QUEUED);
  CHECK(memcmp(e_dm_key, PEERS[1].key, 32) == 0 && e_dm_text == "hi" && ack == e_next_ticket);  // the whole key, both ways
  CHECK(to == 0);                                                 // no deadline of RIFT's: the engine says when it failed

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

  printf("whole keys\n");
  settle();
  {
    // Kari and her twin share eight key bytes. Messages from each stay in their own
    // conversation, a reply goes to the whole key it came from, and a prefix finds
    // nobody at all.
    RiftConvKey a = riftConvDM(PEERS[0].key), b = riftConvDM(PEERS[2].key);
    CHECK(!riftConvSame(a, b));
    int na0 = 0, nb0 = 0;
    newest(a, &na0); newest(b, &nb0);
    inDm(PEERS[2], "from the twin", 2);
    int na1 = 0, nb1 = 0;
    newest(a, &na1); newest(b, &nb1);
    CHECK(na1 == na0 && nb1 == nb0 + 1);
    Contact ct;
    CHECK(!contactByKey(PEERS[0].key, 6, &ct) && !contactByKey(PEERS[0].key, 8, &ct));
    CHECK(contactByKey(PEERS[2].key, 32, &ct) && memcmp(ct.key, PEERS[2].key, 32) == 0);
    CHECK(convForPeer(PEERS[2].key, &c) && memcmp(c.peer, PEERS[2].key, 32) == 0);
    openThread(c); draw();
    type("hei tvilling");
    key(K_ENTER);
    CHECK(memcmp(e_dm_key, PEERS[2].key, 32) == 0 && memcmp(e_dm_key, PEERS[0].key, 32) != 0);
    CHECK(e_dm_text == "hei tvilling");
    const RiftMsgLog::Entry* sent = newest(b);
    CHECK(sent && sent->outgoing && sent->expected_ack == e_next_ticket);
    CHECK(e_reads > 0 && e_read_kind == R2U_CONV_DM && memcmp(e_read_key, PEERS[2].key, 32) == 0);  // read, by whole key
  }

  printf("delivery\n");
  {
    RiftConvKey b = riftConvDM(PEERS[2].key);
    const RiftMsgLog::Entry* e = newest(b);
    uint32_t t = e->expected_ack;
    e_now_ms += 600000;                                            // ten minutes, no word from the engine
    CHECK(shows(e, "sending") && !shows(e, "delivered"));         // never delivered on a guess, never failed on one
    r2h_delivery(t + 999, R2H_DELIVERED, 1200);                    // someone else's ticket
    CHECK(shows(e, "sending"));
    r2h_delivery(t, R2H_UNCONFIRMED, 0);
    CHECK(shows(e, "no ack") && !e->delivered);
    settle();
    CHECK(convForPeer(PEERS[2].key, &c)); openThread(c); type("again"); key(K_ENTER);
    e = newest(b);
    r2h_delivery(e->expected_ack, R2H_DELIVERED_FLOOD, 2300);
    CHECK(shows(e, "delivered") && e->trip_ms == 2300);
    type("third"); key(K_ENTER);
    e = newest(b);
    r2h_delivery(e->expected_ack, R2H_UNDELIVERED, 0);
    CHECK(shows(e, "no ack"));
  }

  printf("long messages\n");
  settle();
  {
    std::string longText;
    for (int i = 0; longText.size() < 520; i++) longText += "ord" + std::to_string(i) + " \xC3\xA6\xC3\xB8\xC3\xA5 ";
    RiftConvKey a = riftConvDM(PEERS[0].key);
    int n0 = 0; newest(a, &n0);
    r2h_incoming_direct(PEERS[0].key, PEERS[0].name, longText.c_str(), longText.size(), 1);
    int n1 = 0; newest(a, &n1);
    int parts = n1 - n0;
    CHECK(parts >= 4);
    // Every byte arrives, in order, behind its "(k/n) " marker: nothing is cut.
    std::string joined;
    for (int k = parts - 1; k >= 0; k--) {
      int seen = 0;
      for (int bk = 0; bk < msgLog().count; bk++) {
        const RiftMsgLog::Entry* e = msgLog().peek(bk);
        if (!e || !riftConvSame(e->conv, a)) continue;
        if (seen++ == k) { const char* p = strchr(e->msg, ')'); CHECK(p && e->msg[0] == '('); if (p) joined += p + 2; }
      }
    }
    CHECK(joined == longText);
    std::string chLong(400, 'x');
    for (size_t i = 7; i < chLong.size(); i += 9) chLong[i] = ' ';
    int before = msgLog().count;
    r2h_incoming_channel(1, "Kari", chLong.c_str(), chLong.size(), 1);
    CHECK(msgLog().count >= before + 3);
    const RiftMsgLog::Entry* last = msgLog().peek(0);
    char who[24];
    CHECK(last && senderSplit(last->msg, who, sizeof(who)) > 0 && !strcmp(who, "Kari"));   // each part keeps its sender
  }

  printf("restored history\n");
  {
    // What the engine replays at start: a restored conversation is its own, by
    // whole key, with its unread mark and the fate of what was sent.
    RiftConvKey d = riftConvDM(PEERS[1].key);
    int n0 = 0; newest(d, &n0);
    struct r2h_stored m;
    memset(&m, 0, sizeof(m));
    m.kind = R2U_CONV_DM; memcpy(m.key, PEERS[1].key, 32);
    m.sender = PEERS[1].name; m.text = "stored hello"; m.len = strlen(m.text); m.utc = 1797000100u; m.hops = 1;
    r2h_restore(&m);
    m.outgoing = true; m.text = "stored reply"; m.len = strlen(m.text); m.state = R2H_DELIVERED; m.ticket = 0x55;
    r2h_restore(&m);
    m.text = "stored pending"; m.len = strlen(m.text); m.state = R2H_PENDING; m.ticket = 0x56; m.unread = true;
    r2h_restore(&m);
    int n1 = 0; const RiftMsgLog::Entry* e = newest(d, &n1);
    CHECK(n1 == n0 + 3 && unread().count(d) > 0);
    CHECK(e && shows(e, "sending"));
    r2h_delivery(0x56, R2H_DELIVERED, R2H_TRIP_UNKNOWN);
    CHECK(shows(e, "delivered") && e->trip_ms == RIFT_TRIP_UNKNOWN);  // acknowledged; no invented round trip
    const RiftMsgLog::Entry* prev = msgLog().peek(1);
    CHECK(prev && prev->delivered);
    // Sent before a restart and never acknowledged: no ack, never sending.
    m.text = "stored lost"; m.len = strlen(m.text); m.state = R2H_UNCONFIRMED; m.ticket = 0x57;
    r2h_restore(&m);
    CHECK(shows(newest(d), "no ack"));
    CHECK(unread().count(d) == 1);                                 // an unread conversation, marked once
    // A long message sent from elsewhere, many lines under one ticket: every
    // line turns delivered with its acknowledgment.
    std::string big(2400, 'w');
    for (size_t i = 3; i < big.size(); i += 4) big[i] = ' ';
    m.text = big.c_str(); m.len = big.size(); m.state = R2H_PENDING; m.ticket = 0x58; m.unread = false;
    int nb0 = 0; newest(d, &nb0);
    r2h_restore(&m);
    int nb1 = 0; newest(d, &nb1);
    CHECK(nb1 - nb0 >= 14);
    r2h_delivery(0x58, R2H_DELIVERED, R2H_TRIP_UNKNOWN);
    int still = 0;
    for (int b = 0; b < msgLog().count; b++) {
      const RiftMsgLog::Entry* e = msgLog().peek(b);
      if (e && e->expected_ack == 0x58 && !e->delivered) still++;
    }
    CHECK(still == 0);
  }

  printf("channel sender\n");
  settle();
  {
    // A channel line names a sender and proves nothing: no direct message from it here.
    Conv ch; CHECK(convForChannel(0, &ch)); openThread(ch); draw();
    inCh(0, "Kari Ãs", "anyone?", 1);
    key(K_UP); key(K_ENTER);                                       // the message's actions
    CHECK(shell().sheetUp());
    key(K_DOWN); key(K_ENTER);                                     // the second row
    CHECK(threadShowing(ch.key));                                  // was "Copy into my line", never a DM by name
    settle();
  }

  printf("advert\n");
  settle();
  e_radio_on = false;
  shell().run(CMD_ANNOUNCE_NEAR);
  CHECK(e_announces == 0);                                         // radio off: refused, and nothing queued
  e_radio_on = true;
  key(' '); type("advert"); key(K_ENTER);                          // SPACE, "advert", ENTER: the first is nodes in range
  CHECK(e_announces == 1 && e_announce_scope == R2U_ANNOUNCE_NEAR);
  shell().run(CMD_ANNOUNCE_MESH);
  CHECK(e_announces == 2 && e_announce_scope == R2U_ANNOUNCE_MESH);
  r2h_announced(R2H_ANNOUNCE_SENT);
  r2h_announced(R2H_ANNOUNCE_NOT_SENT);

  printf("contacts\n");
  settle();
  {
    shell().go(SPACE_MESH); draw();
    // The twin is heard, not saved. ENTER on it, then "Save as a contact".
    for (int i = 0; i < 4; i++) key(K_DOWN);
    key(K_UP, 4);
    int at = -1;
    for (int i = 0; i < 4; i++) { if (memcmp(PEERS[i].key, PEERS[2].key, 32) == 0) at = i; }
    CHECK(at == 2 && !PEERS[2].contact);
    openNodeActions(PEERS[2].key); draw();
    key(K_DOWN); key(K_ENTER);                                     // "Save as a contact"
    CHECK(PEERS[2].contact && e_saves == 1 && memcmp(e_last_contact_key, PEERS[2].key, 32) == 0);
    openNodeActions(PEERS[2].key); draw();
    key(K_DOWN); key(K_ENTER);                                     // "Forget this contact" -> the confirmation
    CHECK(shell().sheetUp());
    key(K_RIGHT); key(K_ENTER);                                    // FORGET
    CHECK(!PEERS[2].contact && e_forgets == 1 && memcmp(e_last_contact_key, PEERS[2].key, 32) == 0);
    CHECK(convForPeer(PEERS[2].key, &c));                          // its conversation stays
    // Added by address: the whole key, typed.
    settle();
    PEERS[3].contact = false;
    char addr[80];
    r2u_address(PEERS[3].key, addr, sizeof(addr));
    flowAddContact(); draw();
    type("not-an-address"); key(K_ENTER);
    CHECK(shell().sheetUp() && !PEERS[3].contact);                 // refused, field still open
    { Field* f = shell().activeField(); if (f) f->clear(); }
    type(addr); key(K_ENTER);
    CHECK(PEERS[3].contact && memcmp(e_last_contact_key, PEERS[3].key, 32) == 0);
    uint8_t self[32]; r2u_self_key(self);
    char me[80]; r2u_address(self, me, sizeof(me));
    uint8_t got[32];
    CHECK(r2u_contact_add(me, got) == R2U_CONTACT_SELF);
  }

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
  e_radio_on = true;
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
  // ADVERT: SPACE, "advert" - then what the radio said.
  key(' '); type("advert"); save("umsh-advert-palette");
  key(K_ENTER); save("umsh-advert-queued");
  e_now_ms += 1200; r2h_announced(R2H_ANNOUNCE_SENT); save("umsh-advert-sent");
  settle();
  // MESH: contacts first, then nodes only heard.
  shell().go(SPACE_MESH); save("umsh-mesh");
  key(K_DOWN, 2); save("umsh-mesh-heard");
  key(K_ENTER); save("umsh-node-actions");
  key(K_DOWN, 2); key(K_ENTER); save("umsh-node-details");
  settle();
  flowAddContact(); type("62"); save("umsh-add-contact");
  settle();
  // A private conversation: received, delivered, waiting, not acknowledged.
  convForPeer(PEERS[0].key, &c); openThread(c);
  type("Ja, alt er der. Hoerer du meg?"); key(K_ENTER);
  r2h_delivery(e_next_ticket, R2H_DELIVERED, 1840);
  e_now_ms += 20000;
  inDm(PEERS[0], "Klart og tydelig fra DOORS.", 1);
  e_now_ms += 15000;
  type("Flott - sender en til."); key(K_ENTER);
  r2h_delivery(e_next_ticket, R2H_UNCONFIRMED, 0);
  e_now_ms += 4000;
  type("Siste test"); key(K_ENTER);
  e_now_ms += 2000;
  save("umsh-dm-thread");
  settle();
  save("umsh-home-dm");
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
