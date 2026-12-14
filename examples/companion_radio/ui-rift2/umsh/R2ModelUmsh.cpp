// R2Model.h for a UMSHNO engine: RIFT 2's screens, read off UMSHNO.
//
// The third implementation of the seam, beside R2ModelDevice.cpp (MeshCore) and
// tools/rift2/sim/SimModel.cpp (a desk). Like the first, it decides nothing: it
// translates RIFT 2's questions into the r2u_* calls of r2_umsh_abi.h and back.
//
// What UMSH does not have, this says it does not have - meshCaps() - rather than
// approximating it. UMSH has no MeshCore-style hop-hash routes to draw, no
// repeater login, no "discover" round, and its channels are not made on the
// device in this milestone; the screens hide what depends on those. Nothing here
// pretends a UMSH node is a MeshCore contact beyond what the shape forces: a node
// is shown as a chat contact, and named by its whole public key everywhere -
// RIFT_CONV_PEER_LEN is 32 in this build, and a lookup by anything shorter finds
// nothing rather than the first node sharing a prefix.
//
// Built only into the UMSHNO engine's image, with RIFT_UMSH defined. See README.md.

#include "R2App.h"
#include "R2Dual.h"
#include "r2_umsh_abi.h"
#include "R2Umsh.h"

static_assert(R2_MAX_TEXT == 160, "R2_MAX_TEXT drifted");

namespace r2 {

// ---- time
uint32_t nowMs() { return r2u_now_ms(); }
uint32_t nowUtc() { return r2u_now_utc(); }
void setClockUtc(uint32_t secs) { r2u_set_utc(secs); }

void* bigAlloc(size_t bytes) { return r2u_big_alloc(bytes); }
uint32_t freeHeapKb() { return r2u_free_heap_kb(); }

// ---- this node
const char* nodeName() {
  static char name[32];
  if (r2u_node_name(name, sizeof(name)) == 0) snprintf(name, sizeof(name), "RIFT");
  return name;
}
void setNodeName(const char* name) { r2u_set_node_name(name); }
const uint8_t* selfKey() {
  static uint8_t key[32];
  r2u_self_key(key);
  return key;
}

void radioInfo(RadioInfo* out) {
  struct r2u_radio r;
  memset(&r, 0, sizeof(r));
  r2u_radio(&r);
  out->freq_mhz = r.freq_mhz;
  out->bw_khz = r.bw_khz;
  out->sf = r.sf;
  out->cr = r.cr;
  out->tx_dbm = r.tx_dbm;
  out->path_hash_mode = 0;
  out->off = !r.enabled;
}
int radioProfileCount() { return r2u_profile_count(); }
const char* radioProfileName(int index) {
  static char name[32];
  return r2u_profile_name(index, name, sizeof(name)) ? name : NULL;
}
int  radioProfileCurrent() { return r2u_profile_current(); }
bool radioSetProfile(int index) { return r2u_set_profile(index); }
bool radioSetEnabled(bool on) { return r2u_set_radio_enabled(on); }
void setPathHashMode(uint8_t) {}

// ---- the network
bool dualMesh() { return true; }
uint8_t meshProto() { return PROTO_UMSHNO; }
uint32_t meshCaps() { return CAP_DIRECT | CAP_RADIO_SET | CAP_ANNOUNCE | CAP_CONTACT_ADD; }

bool protoInfo(int p, ProtoInfo* out) {
  memset(out, 0, sizeof(*out));
  if (p == PROTO_UMSHNO) {
    out->installed = out->returns = true;
    r2u_engine_version(out->version, sizeof(out->version));
    return true;
  }
  if (p != PROTO_MESHCORE) return false;
  out->installed = r2u_meshcore_info(out->version, sizeof(out->version));
  out->returns = out->installed;    // every RIFT MeshCore engine has this setting
  return true;
}

bool protoSwitch(int p, const char** why) {
  static const char* unused;
  if (why == NULL) why = &unused;
  if (p == PROTO_UMSHNO) { *why = "Already on UMSHNO"; return false; }
  char v[32];
  if (!r2u_meshcore_info(v, sizeof(v))) { *why = "MeshCore is not installed on this device"; return false; }
  // The message history shown here is UMSHNO's, which the engine has stored as
  // each message arrived; nothing on this side needs saving first. The engine
  // does the restart itself, after its counters are on flash.
  if (r2u_switch_to_meshcore()) { *why = "Restarting into MeshCore"; return true; }
  *why = "The MeshCore image failed its check";
  return false;
}

bool protoFellBack(int*) { return false; }

// ---- what the radio has heard
bool     heardMesh() { return r2u_rx_count() > 0; }
uint32_t lastRxMs() { return r2u_last_rx_ms(); }
uint32_t rxCount() { return r2u_rx_count(); }
float    lastRssi() { return r2u_last_rssi(); }
float    lastSnr() { return r2u_last_snr(); }
uint32_t txBudgetMs() { return 0; }

bool advertNear() { return false; }   // MeshCore's; UMSH's own is announce()
bool advertMesh() { return false; }
int  announce(bool mesh) { return r2u_announce(mesh ? R2U_ANNOUNCE_MESH : R2U_ANNOUNCE_NEAR); }

bool     discoverStart() { return false; }
bool     discovering() { return false; }
uint32_t discoverElapsedMs() { return 0; }
int      discoverCount() { return 0; }
bool     discoverGet(int, Discovered*) { return false; }

// ---- nodes and contacts, by whole key
int  unodeCount() { return r2u_node_count(); }
bool unodeAt(int i, UNode* out) { memset(out, 0, sizeof(*out)); return r2u_node_at(i, out); }
bool unodeFind(const uint8_t* key32, UNode* out) {
  UNode tmp;
  if (out == NULL) out = &tmp;
  memset(out, 0, sizeof(*out));
  return key32 != NULL && r2u_node_find(key32, out);
}
void shortKey(const uint8_t* k, char* out, size_t cap) {
  snprintf(out, cap, "%02X%02X%02X%02X", k[0], k[1], k[2], k[3]);
}
void unodeLabel(const UNode& n, char* out, size_t cap) {
  if (n.name[0] != 0) { snprintf(out, cap, "%.*s", (int) sizeof(n.name), n.name); return; }
  char k[12];
  shortKey(n.key, k, sizeof(k));
  snprintf(out, cap, "Node %s", k);
}
void addressText(const uint8_t* key32, char* out, size_t cap) {
  if (cap == 0) return;
  out[0] = 0;
  r2u_address(key32, out, cap);
}
int  contactAdd(const char* text, uint8_t* key32_out) { return r2u_contact_add(text, key32_out); }
int  contactSave(const uint8_t* key32) { return r2u_contact_save(key32); }
bool contactForget(const uint8_t* key32) { return r2u_contact_forget(key32); }

static void toContact(const UNode& n, Contact* c) {
  memset(c, 0, sizeof(*c));
  memcpy(c->key, n.key, 32);
  unodeLabel(n, c->name, sizeof(c->name));
  c->type = RIFT_ADV_CHAT;
  c->out_path_len = RIFT_PATH_UNKNOWN;
  c->last_advert = 0;
}

// Only the whole key names a node. A caller holding fewer bytes holds a prefix,
// and a prefix is not looked up: two nodes can share one.
bool contactByKey(const uint8_t* key, int key_len, Contact* out) {
  if (key == NULL || key_len != 32) return false;
  UNode n;
  if (!unodeFind(key, &n)) return false;
  if (out) toContact(n, out);
  return true;
}
bool contactNamed(const char* exact_name) {
  int n = unodeCount();
  for (int i = 0; i < n; i++) {
    UNode u;
    if (unodeAt(i, &u) && u.name[0] != 0 && strcmp(u.name, exact_name) == 0) return true;
  }
  return false;
}
int  contactCount() { return r2u_contact_count(); }
int  contactCapacity() { return r2u_contact_capacity(); }
bool contactsFull() { return r2u_contact_count() >= r2u_contact_capacity(); }
bool chatReserveActive() { return false; }
bool contactsEverRefused() { return false; }
bool chatEverRefused() { return false; }
// Contacts first, then nodes only heard; each most recently heard first. Anyone
// known can be written to: UMSH needs no saved contact for a direct message.
void contactsRecent(ContactFn fn, void* ctx) {
  int n = unodeCount();
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < n; i++) {
      UNode u;
      if (!unodeAt(i, &u) || u.contact != (pass == 0)) continue;
      Contact c;
      toContact(u, &c);
      fn(ctx, c);
    }
  }
}

// ---- heard nodes and routes: MeshCore's advert-path cache has no UMSH twin
int      heardList(Heard*, int) { return 0; }
int      pathCacheUsed() { return 0; }
int      pathCacheSize() { return 0; }
unsigned pathEvictions() { return 0; }
uint8_t  hopCount(uint8_t path_len) { return path_len == RIFT_PATH_UNKNOWN ? 0 : (uint8_t) (path_len & 0x3F); }
uint8_t  hashSize(uint8_t) { return 0; }
int      resolveHash(const uint8_t*, uint8_t, char* name, size_t name_len) {
  if (name && name_len) name[0] = 0;
  return RIFT_RESOLVE_NONE;
}

// ---- channels
int  channelSlots() { return r2u_channel_count(); }
bool channelAt(int idx, Channel* out) {
  if (idx < 0 || idx >= r2u_channel_count() || idx > 255) return false;
  memset(out, 0, sizeof(*out));
  out->idx = (uint8_t) idx;
  return r2u_channel_at(idx, out->name, sizeof(out->name), &out->fp);
}
int  addChannelHashtag(const char*) { return -1; }
int  addChannelRandom(const char*, char* out, int len) { if (out && len) out[0] = 0; return -1; }
int  addChannelBase64(const char*, const char*) { return -1; }
bool removeChannel(int) { return false; }
bool sendChannel(int idx, const char* text, int len) {
  return len > 0 && r2u_send_channel(idx, text, (size_t) len);
}

// ---- direct messages: to the whole key, routed and retried by the engine
int sendDirect(const uint8_t* key, const char* text, uint32_t* expected_ack, uint32_t* est_timeout) {
  if (key == NULL || text == NULL || text[0] == 0) return SEND_FAILED;
  uint32_t ticket = 0;
  int r = r2u_send_direct(key, text, strlen(text), &ticket);
  if (r != R2U_SEND_QUEUED || ticket == 0) return SEND_FAILED;
  if (expected_ack) *expected_ack = ticket;
  // No deadline of RIFT's: UMSH retries on its own schedule, and says through
  // r2h_delivery() when it has given up. Until then the message is "sending".
  if (est_timeout) *est_timeout = 0;
  return SEND_QUEUED;
}

void convRead(const RiftConvKey& k) {
  if (k.kind == RIFT_CONV_CHANNEL) r2u_conversation_read(R2U_CONV_CHANNEL, k.channel_idx, NULL);
  else if (k.kind == RIFT_CONV_DM) r2u_conversation_read(R2U_CONV_DM, 0, k.peer);
}

// ---- repeaters and rooms: MeshCore's
bool repLogin(const uint8_t*, const char*) { return false; }
bool repStatus(const uint8_t*) { return false; }
bool repTelemetry(const uint8_t*) { return false; }
bool repCli(const uint8_t*, const char*) { return false; }
bool repRegions(const uint8_t*) { return false; }

// ---- the device
int  battPercent() { int p = r2u_batt_percent(); return p < 0 ? 0 : (p > 100 ? 100 : p); }
bool battCharging() { return r2u_batt_external(); }
uint16_t battMv() { return r2u_batt_mv(); }
bool gpsPresent() { return r2u_gps_state() != R2U_GPS_ABSENT; }
bool gpsEnabled() { return r2u_gps_state() == R2U_GPS_ON; }
void gpsToggle() { r2u_gps_set(!gpsEnabled()); }
bool gpsFix(int32_t* lat_e6, int32_t* lon_e6, int* sats) { return r2u_gps_fix(lat_e6, lon_e6, sats); }
bool cliRescue() { return false; }
bool factoryReset() { return false; }       // not offered: meshCaps() has no CAP_RESET
void reboot() { r2u_reboot(); }
bool soundAvailable() { return r2u_sound_available(); }
void sound(int which) { if (cfg.sound_on) r2u_sound(which); }

void diagRows(DiagFn fn, void* ctx) {
  char t[48];
  r2u_engine_version(t, sizeof(t));
  fn(ctx, "ENGINE", "Protocol", "UMSHNO", 0);
  fn(ctx, NULL, "Version", t, 0);
  snprintf(t, sizeof(t), "%u", (unsigned) r2u_abi_version());
  fn(ctx, NULL, "Interface", t, 0);
  struct r2u_radio r;
  memset(&r, 0, sizeof(r));
  if (r2u_radio(&r)) fn(ctx, NULL, "Region", r.region[0] ? r.region : "not set", r.region[0] ? 1 : 2);
  snprintf(t, sizeof(t), "%d", r2u_node_count());
  fn(ctx, NULL, "Nodes known", t, 0);
  snprintf(t, sizeof(t), "%u KB", (unsigned) r2u_free_heap_kb());
  fn(ctx, NULL, "Free heap", t, 0);
}

// ---- settings: RIFT's display settings, kept by the engine
int  settingsRead(uint8_t* buf, int max) { return r2u_settings_read(buf, max); }
bool settingsWrite(const uint8_t* buf, int len) { return r2u_settings_write(buf, len); }

// ---- radar: the 2.4 GHz radios are UMSHNO's (BLE, Wi-Fi bridge) in this engine
bool    radarAvailable() { return false; }
void    radarWant(bool) {}
bool    radarIdle() { return true; }
bool    radarUp() { return false; }
bool    radarScannedOnce() { return false; }
uint8_t radarSource() { return RF_SRC_BOTH; }
void    radarSetSource(uint8_t) {}
int     radarSnapshot(RfDevice*, int) { return 0; }
int     radarWatchCount() { return 0; }
int     radarWatchMax() { return 0; }
bool    radarWatchGet(int, RfWatched*) { return false; }
int     radarWatchFind(const uint8_t*, bool) { return -1; }
int     radarWatchToggle(const uint8_t*, bool, const char*) { return RF_FULL; }
void    radarWatchRename(int, const char*) {}
void    radarWatchReset() {}
void    radarWatchRestore(const uint8_t*, bool, const char*) {}
int     radarWaterfallRows() { return 0; }
bool    radarWaterfallRow(int, int8_t*) { return false; }

}  // namespace r2
