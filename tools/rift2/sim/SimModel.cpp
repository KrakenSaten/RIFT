// A made-up mesh, for running the RIFT 2 screens on a desk.
//
// This is the other implementation of R2Model.h. The screens cannot tell: they
// are the same object files' worth of source that the firmware builds. What is
// here is data plausible enough to exercise every state a screen has - a busy
// public channel, a direct conversation with a delivered and an undelivered
// message, a room, routes with an unresolved hop, a node heard by flood only,
// a contact table near its cap, radar devices with one watched and absent.
//
// Names are invented. Nothing here is a real station.

#include <Arduino.h>
#include "R2App.h"
#include "R2Dual.h"
#include "R2FallbackMemo.h"

uint32_t sim_now_ms = 0;
uint32_t sim_utc = 1797000000u;          // a plausible clock; 0 makes it "unset"
int  sim_batt = 78;
bool sim_charging = false;
bool sim_heard = true;
bool sim_gps_fix = true;
bool sim_discovering = false;
uint32_t sim_last_rx_ms = 0;

namespace r2 {

void* bigAlloc(size_t bytes) { return calloc(1, bytes); }

// ---- time
uint32_t nowMs() { return sim_now_ms; }
uint32_t nowUtc() { return sim_utc == 0 ? 0 : sim_utc + sim_now_ms / 1000u; }
void setClockUtc(uint32_t s) { sim_utc = s - sim_now_ms / 1000u; }

// ---- this node
static char s_name[32] = "Rift Deck";
static uint8_t s_self[32] = { 0x4A, 0x1F, 0x93, 0x07, 0xC2, 0x5E };
static uint8_t s_hash_mode = 1;
const char* nodeName() { return s_name; }
void setNodeName(const char* n) { snprintf(s_name, sizeof(s_name), "%s", n); }
const uint8_t* selfKey() { return s_self; }
void radioInfo(RadioInfo* o) { o->freq_mhz = 869.618f; o->bw_khz = 62.5f; o->sf = 8; o->cr = 8; o->tx_dbm = 22; o->path_hash_mode = s_hash_mode; o->off = false; }
int         radioProfileCount() { return 0; }
const char* radioProfileName(int) { return NULL; }
int         radioProfileCurrent() { return -1; }
bool        radioSetProfile(int) { return false; }
bool        radioSetEnabled(bool) { return false; }
void setPathHashMode(uint8_t m) { s_hash_mode = m; }

bool heardMesh() { return sim_heard; }
uint32_t lastRxMs() { return sim_last_rx_ms; }
uint32_t rxCount() { return sim_heard ? 1284 : 0; }
float lastRssi() { return -81; }
float lastSnr() { return 11.5f; }
uint32_t txBudgetMs() { return 2600; }
bool advertNear() { return true; }
bool advertMesh() { return true; }
int  announce(bool) { return ANNOUNCE_FAILED; }

// ---- contacts
struct SimContact { const char* name; uint8_t type; uint8_t k0, k1, k2; uint8_t out_hops; uint8_t out[4]; };
static const SimContact CONTACTS[] = {
  { "TJ on the move",    RIFT_ADV_CHAT,     0xA3, 0x11, 0x5C, 2, { 0x7F, 0x2B } },
  { "Bj\xC3\xB8rn H",    RIFT_ADV_CHAT,     0xB7, 0x42, 0x09, 3, { 0x7F, 0x2B, 0xD1 } },
  { "Unicus",            RIFT_ADV_CHAT,     0x19, 0xE0, 0x77, 0xFF, { 0 } },
  { "NO-neero",          RIFT_ADV_CHAT,     0x5D, 0x08, 0x31, 1, { 0x7F } },
  { "VF Tag",            RIFT_ADV_CHAT,     0xC4, 0x9A, 0x02, 0xFF, { 0 } },
  { "Kari \xC3\x85s",    RIFT_ADV_CHAT,     0x62, 0x3D, 0xEE, 4, { 0x7F, 0x2B, 0xD1, 0x44 } },
  { "Pr\xC3\xB8verommet", RIFT_ADV_ROOM,    0x88, 0x70, 0x1A, 2, { 0x7F, 0x90 } },
  { "Grefsenkollen",     RIFT_ADV_REPEATER, 0x7F, 0xC1, 0x20, 0, { 0 } },
  { "Tryvann nord",      RIFT_ADV_REPEATER, 0x2B, 0x05, 0x6F, 1, { 0x7F } },
  { "Hassler\xC3\xA5sen", RIFT_ADV_REPEATER, 0xD1, 0x77, 0xA0, 2, { 0x7F, 0x2B } },
  { "Skedsmokorset",     RIFT_ADV_REPEATER, 0x44, 0xB2, 0x18, 3, { 0x7F, 0x2B, 0xD1 } },
  { "Kolsaas rpt",       RIFT_ADV_REPEATER, 0x90, 0x3C, 0x55, 1, { 0x7F } },
  { "V\xC3\xA6rstasjon Nord", RIFT_ADV_SENSOR, 0xE5, 0x21, 0x0B, 2, { 0x7F, 0x90 } },
};
#define N_CONTACTS ((int) (sizeof(CONTACTS) / sizeof(CONTACTS[0])))

static void fillContact(const SimContact& s, Contact* c) {
  memset(c, 0, sizeof(*c));
  c->key[0] = s.k0; c->key[1] = s.k1; c->key[2] = s.k2; c->key[3] = 0x10; c->key[4] = 0x20; c->key[5] = 0x30;
  snprintf(c->name, sizeof(c->name), "%s", s.name);
  c->type = s.type;
  c->out_path_len = s.out_hops;       // one-byte hashes: the count is the encoding
  memcpy(c->out_path, s.out, 4);
  c->last_advert = sim_utc;
}

bool contactByKey(const uint8_t* key, int len, Contact* out) {
  if (len > 3) len = 3;
  for (int i = 0; i < N_CONTACTS; i++) {
    uint8_t k[3] = { CONTACTS[i].k0, CONTACTS[i].k1, CONTACTS[i].k2 };
    if (memcmp(k, key, (size_t) len) == 0) { fillContact(CONTACTS[i], out); return true; }
  }
  return false;
}
bool contactNamed(const char* n) { for (int i = 0; i < N_CONTACTS; i++) if (strcmp(CONTACTS[i].name, n) == 0) return true; return false; }
int  contactCount() { return 289; }
int  contactCapacity() { return 350; }
bool contactsFull() { return false; }
bool chatReserveActive() { return false; }
bool contactsEverRefused() { return false; }
bool chatEverRefused() { return false; }
void contactsRecent(ContactFn fn, void* ctx) { for (int i = 0; i < N_CONTACTS; i++) { Contact c; fillContact(CONTACTS[i], &c); fn(ctx, c); } }

// ---- heard
struct SimHeard { int contact; const char* name; uint8_t k0; uint8_t hops; uint8_t path[10]; uint32_t age_s; bool confirmed; };
static const SimHeard HEARD[] = {
  {  7, NULL, 0, 0, { 0 }, 4, true },
  {  0, NULL, 0, 2, { 0x7F, 0x2B }, 38, true },
  {  8, NULL, 0, 1, { 0x7F }, 95, true },
  {  3, NULL, 0, 1, { 0x7F }, 210, false },
  {  9, NULL, 0, 2, { 0x7F, 0x2B }, 340, true },
  {  1, NULL, 0, 3, { 0x7F, 0x2B, 0xD1 }, 620, false },
  { 11, NULL, 0, 1, { 0x7F }, 1300, false },
  {  6, NULL, 0, 2, { 0x7F, 0x90 }, 1500, true },
  { 10, NULL, 0, 3, { 0x7F, 0x2B, 0xD1 }, 2400, false },
  {  5, NULL, 0, 4, { 0x7F, 0x2B, 0xD1, 0x44 }, 3100, false },
  { -1, "Nordmarka 4", 0x31, 5, { 0x7F, 0x2B, 0x9C, 0x44, 0x12 }, 4000, false },
  { 12, NULL, 0, 2, { 0x7F, 0x90 }, 5200, false },
  { -1, "Lillehammer S", 0x52, 9, { 0x7F, 0x2B, 0xD1, 0x44, 0x12, 0x33, 0x9C, 0x61, 0x08 }, 6100, false },
  {  2, NULL, 0, 0xFF, { 0 }, 7000, false },
  { -1, "Gj\xC3\xB8vik fjell", 0x6E, 7, { 0x7F, 0x2B, 0xD1, 0x44, 0x12, 0x33, 0x9C }, 9000, false },
  {  4, NULL, 0, 0xFF, { 0 }, 11000, false },
};
#define N_HEARD ((int) (sizeof(HEARD) / sizeof(HEARD[0])))

int heardList(Heard* dest, int max) {
  int n = 0;
  if (!sim_heard) return 0;
  for (int i = 0; i < N_HEARD && n < max; i++) {
    Heard* h = &dest[n++];
    memset(h, 0, sizeof(*h));
    if (HEARD[i].contact >= 0) {
      Contact c; fillContact(CONTACTS[HEARD[i].contact], &c);
      memcpy(h->key, c.key, 6); snprintf(h->name, sizeof(h->name), "%s", c.name);
    } else {
      h->key[0] = HEARD[i].k0; h->key[1] = 0x99; h->key[2] = 0x42; h->key[3] = 0x10;
      snprintf(h->name, sizeof(h->name), "%s", HEARD[i].name);
    }
    h->path_len = HEARD[i].hops;
    memcpy(h->path, HEARD[i].path, 10);
    h->recv_ms = sim_now_ms - HEARD[i].age_s * 1000u;
    h->recv_utc = nowUtc() - HEARD[i].age_s;
    h->confirmed = HEARD[i].confirmed;
  }
  return n;
}
int pathCacheUsed() { return sim_heard ? N_HEARD : 0; }
int pathCacheSize() { return 96; }
unsigned pathEvictions() { return 0; }
uint8_t hopCount(uint8_t pl) { return (uint8_t) (pl & 63); }
uint8_t hashSize(uint8_t pl) { return (uint8_t) ((pl >> 6) + 1); }
int resolveHash(const uint8_t* hash, uint8_t len, char* name, size_t n) {
  (void) len;
  if (hash[0] == 0x9C) return RIFT_RESOLVE_AMBIGUOUS;       // two nodes share this prefix
  for (int i = 0; i < N_CONTACTS; i++) {
    if (CONTACTS[i].k0 == hash[0]) { snprintf(name, n, "%s", CONTACTS[i].name); return RIFT_RESOLVE_UNIQUE; }
  }
  return RIFT_RESOLVE_NONE;
}

// ---- discovery
bool discoverStart() { sim_discovering = true; return true; }
bool discovering() { return sim_discovering; }
uint32_t discoverElapsedMs() { return 6400; }
int discoverCount() { return 3; }
bool discoverGet(int i, Discovered* o) {
  static const int who[3] = { 7, 8, 11 };
  static const int8_t rx[3] = { 46, 18, -22 }, tx[3] = { 41, 6, -30 };
  if (i < 0 || i >= 3) return false;
  Contact c; fillContact(CONTACTS[who[i]], &c);
  memcpy(o->key, c.key, 32); snprintf(o->name, sizeof(o->name), "%s", c.name);
  o->snr_rx4 = rx[i]; o->snr_tx4 = tx[i];
  return true;
}

// ---- channels
static char s_chan[8][32] = { "Public", "#test", "#lillemesh", "#oslo", "#bot", "", "", "" };
int channelSlots() { return 8; }
bool channelAt(int idx, Channel* o) {
  if (idx < 0 || idx >= 8 || s_chan[idx][0] == 0) return false;
  o->idx = (uint8_t) idx; snprintf(o->name, sizeof(o->name), "%s", s_chan[idx]); o->fp = 0x1000u + (uint32_t) idx;
  return true;
}
static int freeSlot() { for (int i = 1; i < 8; i++) if (s_chan[i][0] == 0) return i; return -1; }
int addChannelHashtag(const char* n) { int i = freeSlot(); if (i < 0) return -1; snprintf(s_chan[i], 32, "%s%s", n[0] == '#' ? "" : "#", n); return i; }
int addChannelRandom(const char* n, char* out, int len) { int i = freeSlot(); if (i < 0) return -1; snprintf(s_chan[i], 32, "%s", n); snprintf(out, (size_t) len, "q83hT0mVb1yC5sXwLr2JkQ=="); return i; }
int addChannelBase64(const char* n, const char* k) { if (strlen(k) != 24 && strlen(k) != 44) return -1; int i = freeSlot(); if (i < 0) return -1; snprintf(s_chan[i], 32, "%s", n); return i; }
bool removeChannel(int idx) { if (idx <= 0 || idx >= 8) return false; s_chan[idx][0] = 0; return true; }
bool sendChannel(int, const char*, int) { return true; }
void convRead(const RiftConvKey&) {}
int sendDirect(const uint8_t*, const char*, uint32_t* ack, uint32_t* to) { *ack = 0xBEEF0001u; *to = 9000; return SEND_DIRECT; }

bool repLogin(const uint8_t* k, const char*) { riftRepeater().beginPending(RIFT_REP_LOGIN, 8000); (void) k; return true; }
bool repStatus(const uint8_t*) { riftRepeater().beginPending(RIFT_REP_STATUS, 8000); return true; }
bool repTelemetry(const uint8_t*) { riftRepeater().beginPending(RIFT_REP_TELEMETRY, 8000); return true; }
bool repCli(const uint8_t*, const char* t) { riftRepeater().noteCliSent(t); riftRepeater().beginPending(RIFT_REP_CLI, 8000); return true; }
bool repRegions(const uint8_t*) { riftRepeater().beginPending(RIFT_REP_REGIONS, 8000); return true; }

// ---- device
int  battPercent() { return sim_batt; }
bool battCharging() { return sim_charging; }
uint16_t battMv() { return 3910; }
bool gpsPresent() { return true; }
static bool s_gps_on = true;
bool gpsEnabled() { return s_gps_on; }
void gpsToggle() { s_gps_on = !s_gps_on; }
bool gpsFix(int32_t* la, int32_t* lo, int* sats) {
  if (!sim_gps_fix) return false;
  if (la) *la = 59913900;
  if (lo) *lo = 10752200;
  if (sats) *sats = 9;
  return true;
}
bool cliRescue() { return false; }
bool factoryReset() { return true; }
void reboot() { }

// ---- the network: the MeshCore engine, with a UMSHNO engine in the other slot
// unless a scene says otherwise. A switch is recorded rather than performed.
}  // namespace r2
int  sim_umsh_kind = RIFT_DUAL_ENGINE_DUAL;   // what the second slot holds
int  sim_switched_to = -1;                    // where the last accepted switch went
bool sim_fell_back = false;
int  sim_fellback_probes = 0;                 // how often the loader was asked
namespace r2 {
// As on the device: asked once, and again only after otadata is written.
static FallbackMemo s_fell_back;
}  // namespace r2
void simFellBackChanged() { r2::s_fell_back.forget(); }
namespace r2 {
bool dualMesh() { return true; }
uint8_t meshProto() { return PROTO_MESHCORE; }
uint32_t meshCaps() {
  return CAP_PATHS | CAP_REPEATERS | CAP_DISCOVER | CAP_ADVERT | CAP_DIRECT | CAP_NEW_CHANNEL | CAP_RADAR | CAP_RESET;
}
bool protoInfo(int p, ProtoInfo* out) {
  memset(out, 0, sizeof(*out));
  if (p == PROTO_MESHCORE) { out->installed = out->returns = true; snprintf(out->version, sizeof(out->version), "RIFT 2.0.0"); return true; }
  if (p != PROTO_UMSHNO) return false;
  out->installed = sim_umsh_kind != RIFT_DUAL_ENGINE_NONE;
  out->returns = sim_umsh_kind == RIFT_DUAL_ENGINE_DUAL;
  if (out->installed) snprintf(out->version, sizeof(out->version), "0.1.0");
  return true;
}
bool protoSwitch(int p, const char** why) {
  static const char* unused;
  if (why == NULL) why = &unused;
  if (p == PROTO_MESHCORE) { *why = "Already on MeshCore"; return false; }
  if (sim_umsh_kind == RIFT_DUAL_ENGINE_NONE) { *why = "UMSHNO is not installed on this device"; return false; }
  sim_switched_to = p;
  s_fell_back.forget();                       // the device wrote otadata here
  return true;
}
bool protoFellBack(int* from) {
  bool fell = s_fell_back.get([] { sim_fellback_probes++; return sim_fell_back; });
  if (fell && from) *from = PROTO_UMSHNO;
  return fell;
}
uint32_t freeHeapKb() { return 142; }
void sound(int) { }
bool soundAvailable() { return true; }

void diagRows(DiagFn fn, void* ctx) {
  fn(ctx, "DEVICE", "Keyboard", "ok", 1);
  fn(ctx, NULL, "Last key", "13 / 13", 0);
  fn(ctx, NULL, "I2C bus", "14 55", 0);
  fn(ctx, NULL, "Touch", "212,96 (88,104) @14", 0);
  fn(ctx, NULL, "GPS", "on, 9 sat", 0);
  fn(ctx, NULL, "Audio", "ok, 1 pass", 1);
  fn(ctx, NULL, "External power", "none 3910mV", 0);
  fn(ctx, NULL, "USB serial", "companion", 0);
  fn(ctx, "RUNTIME", "Free heap", "142K", 0);
  fn(ctx, NULL, "Frame", "6.2 max 41.0ms n812", 0);
  fn(ctx, NULL, "Rows sent", "11% of drawn", 1);
  fn(ctx, NULL, "Loop", "1.4 max 44.8ms", 0);
  fn(ctx, NULL, "Last reset", "power on", 0);
  fn(ctx, NULL, "Boot", "5120ms", 0);
  fn(ctx, NULL, "Slowest phase", "msgs 1210ms", 0);
}

static uint8_t s_file[1200];
static int s_file_len = 0;
int settingsRead(uint8_t* b, int max) { int n = s_file_len < max ? s_file_len : max; memcpy(b, s_file, (size_t) n); return n; }
bool settingsWrite(const uint8_t* b, int len) { if (len > (int) sizeof(s_file)) return false; memcpy(s_file, b, (size_t) len); s_file_len = len; return true; }

// ---- radar
struct SimRf { const char* name; uint8_t k; int8_t rssi; uint8_t ch; bool wifi; uint32_t age_ms; };
static const SimRf RF[] = {
  { "Telenor-2G-8841", 0x11, -48, 6, true, 800 },
  { "Garmin fenix",    0x21, -57, 0, false, 1200 },
  { "Hytta-gjest",     0x12, -63, 1, true, 900 },
  { "",                0x22, -66, 0, false, 3000 },
  { "AirTag",          0x23, -71, 0, false, 2100 },
  { "ASUS_5E_2G",      0x13, -74, 11, true, 700 },
  { "Altibox774123",   0x14, -79, 6, true, 2600 },
  { "Polar H10",       0x24, -83, 0, false, 9000 },
  { "eduroam",         0x15, -86, 1, true, 12000 },
  { "",                0x25, -90, 0, false, 30000 },
};
#define N_RF ((int) (sizeof(RF) / sizeof(RF[0])))
static RfWatched s_watch[12];
static int s_watch_n = 0;
static uint8_t s_src = RF_SRC_BOTH;
bool sim_radar_on = false;

bool radarAvailable() { return true; }
void radarWant(bool on) { sim_radar_on = on; }
bool radarIdle() { return !sim_radar_on; }
bool radarUp() { return sim_radar_on; }
bool radarScannedOnce() { return sim_radar_on; }
uint8_t radarSource() { return s_src; }
void radarSetSource(uint8_t s) { s_src = s; }
int radarSnapshot(RfDevice* d, int max) {
  int n = 0;
  if (!sim_radar_on) return 0;
  for (int i = 0; i < N_RF && n < max; i++) {
    if (RF[i].wifi && s_src == RF_SRC_BLE) continue;
    if (!RF[i].wifi && s_src == RF_SRC_WIFI) continue;
    RfDevice* r = &d[n++];
    memset(r, 0, sizeof(*r));
    r->key[0] = RF[i].k; r->key[1] = 0xAB; r->key[2] = 0x4C; r->key[3] = 0x02; r->key[4] = 0x7E; r->key[5] = (uint8_t) (0x30 + i);
    snprintf(r->name, sizeof(r->name), "%s", RF[i].name);
    r->rssi = RF[i].rssi; r->channel = RF[i].ch; r->is_wifi = RF[i].wifi; r->encrypted = RF[i].wifi;
    r->seen_ms = sim_now_ms - RF[i].age_ms; r->first_ms = sim_now_ms - (i == 3 ? 20000u : 400000u);
  }
  return n;
}
int radarWatchCount() { return s_watch_n; }
int radarWatchMax() { return 12; }
bool radarWatchGet(int i, RfWatched* o) { if (i < 0 || i >= s_watch_n) return false; *o = s_watch[i]; return true; }
int radarWatchFind(const uint8_t* key, bool w) { for (int i = 0; i < s_watch_n; i++) if (s_watch[i].is_wifi == w && memcmp(s_watch[i].key, key, 6) == 0) return i; return -1; }
void radarWatchRestore(const uint8_t* key, bool w, const char* name) {
  if (s_watch_n >= 12) return;
  RfWatched* x = &s_watch[s_watch_n++];
  memcpy(x->key, key, 6); x->is_wifi = w; snprintf(x->name, sizeof(x->name), "%s", name); x->present = false;
}
int radarWatchToggle(const uint8_t* key, bool w, const char* name) {
  int at = radarWatchFind(key, w);
  if (at >= 0) { memmove(&s_watch[at], &s_watch[at + 1], (size_t) (s_watch_n - at - 1) * sizeof(RfWatched)); s_watch_n--; return RF_REMOVED; }
  if (s_watch_n >= 12) return RF_FULL;
  radarWatchRestore(key, w, name);
  return RF_ADDED;
}
void radarWatchRename(int i, const char* name) { if (i >= 0 && i < s_watch_n) snprintf(s_watch[i].name, sizeof(s_watch[i].name), "%s", name); }
void radarWatchReset() { s_watch_n = 0; }
void simWatchPresent(int i, bool p) { if (i >= 0 && i < s_watch_n) s_watch[i].present = p; }
int radarWaterfallRows() { return sim_radar_on ? 26 : 0; }
bool radarWaterfallRow(int back, int8_t out[14]) {
  if (back < 0 || back >= 26) return false;
  memset(out, 0, 14);
  // a busy channel 6, a steady 1 and 11, and something that came and went on 9
  uint32_t r = 2166136261u ^ (uint32_t) (back * 2654435761u);
  auto rnd = [&r]() { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; };
  out[6] = (int8_t) (-46 - (int) (rnd() % 8));
  out[1] = (int8_t) (-62 - (int) (rnd() % 10));
  out[11] = (int8_t) (-72 - (int) (rnd() % 9));
  if (rnd() % 3 == 0) out[5] = (int8_t) (-80 - (int) (rnd() % 8));
  if (back > 8 && back < 15) out[9] = (int8_t) (-58 - (int) (rnd() % 6));
  if (rnd() % 5 == 0) out[13] = (int8_t) (-88 - (int) (rnd() % 5));
  return true;
}

}  // namespace r2
