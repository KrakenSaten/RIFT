// The device side of R2Model.h: the mesh, the radios and the filesystem, read thinly.
//
// This file and UITask.cpp are the only two in ui-rift2 that include MeshCore or
// touch hardware. Nothing here decides anything - every rule lives either below
// (MyMesh, the RIFT services) or above (the screens). If a function here grows a
// branch that is not about translating one type into another, it is in the wrong
// file.

#include "R2FallbackMemo.h"
#include <Arduino.h>
#include "R2App.h"
#include "../MyMesh.h"
#include "target.h"
#include <helpers/sensors/LPPDataHelpers.h>
#if defined(ESP32)
  #include <SPIFFS.h>
#endif
#include "R2Dual.h"
#ifdef RIFT_DUAL_MESH
  #include <esp_ota_ops.h>
  #include <esp_partition.h>
#endif
// Included once, here: this header holds the radar's tables as statics, so a
// second translation unit including it would get a second, empty copy of them.
#include "../ui-rift/RiftRadar.h"

static_assert(R2_MAX_TEXT == MAX_TEXT_LEN, "R2_MAX_TEXT drifted from MAX_TEXT_LEN");
static_assert(R2_PATH_MAX == MAX_PATH_SIZE, "R2_PATH_MAX drifted from MAX_PATH_SIZE");
static_assert(RIFT_DRAFT_LEN == MAX_TEXT_LEN, "draft row no longer holds a full line");
static_assert(RIFT_ADV_CHAT == ADV_TYPE_CHAT && RIFT_ADV_REPEATER == ADV_TYPE_REPEATER
              && RIFT_ADV_ROOM == ADV_TYPE_ROOM && RIFT_ADV_SENSOR == ADV_TYPE_SENSOR, "advert type drift");
static_assert(sizeof(((r2::Heard*) 0)->key) == sizeof(((AdvertPath*) 0)->pubkey_prefix), "heard key size drift");
static_assert(r2::SEND_FAILED == MSG_SEND_FAILED && r2::SEND_FLOOD == MSG_SEND_SENT_FLOOD
              && r2::SEND_DIRECT == MSG_SEND_SENT_DIRECT, "send result drift");
// The telemetry labels in R2Repeater.cpp are keyed on these numbers.
static_assert(LPP_VOLTAGE == 116 && LPP_CURRENT == 117 && LPP_POWER == 128 && LPP_TEMPERATURE == 103
              && LPP_BAROMETRIC_PRESSURE == 115 && LPP_RELATIVE_HUMIDITY == 104 && LPP_ALTITUDE == 121, "LPP type drift");

namespace r2 {

void* bigAlloc(size_t bytes) {
  void* p = NULL;
#if defined(ESP32) && defined(BOARD_HAS_PSRAM)
  p = ps_malloc(bytes);
#endif
  if (p == NULL) p = malloc(bytes);          // no PSRAM, or it is full: internal RAM is better than nothing
  if (p != NULL) memset(p, 0, bytes);
  return p;
}

// ---- time
uint32_t nowMs() { return (uint32_t) millis(); }
uint32_t nowUtc() { return the_mesh.getRTCClock()->getCurrentTime(); }
// Through riftSetClock(), not setCurrentTime(): the offset samples measured against
// the old clock have to move with it, or the mesh steps this straight back.
void setClockUtc(uint32_t secs) { the_mesh.riftSetClock(secs); }

// ---- this node
const char* nodeName() { return the_mesh.getNodeName(); }
void setNodeName(const char* name) {
  NodePrefs* p = the_mesh.getNodePrefs();
  StrHelper::strncpy(p->node_name, name, sizeof(p->node_name));
  the_mesh.savePrefs();
}
const uint8_t* selfKey() { return the_mesh.self_id.pub_key; }
void radioInfo(RadioInfo* o) {
  NodePrefs* p = the_mesh.getNodePrefs();
  o->freq_mhz = p->freq; o->bw_khz = p->bw; o->sf = p->sf; o->cr = p->cr;
  o->tx_dbm = p->tx_power_dbm; o->path_hash_mode = p->path_hash_mode;
  o->off = false;
}
// MeshCore's radio settings are not chosen from SYSTEM (no CAP_RADIO_SET).
int         radioProfileCount() { return 0; }
const char* radioProfileName(int) { return NULL; }
int         radioProfileCurrent() { return -1; }
bool        radioSetProfile(int) { return false; }
bool        radioSetEnabled(bool) { return false; }
void setPathHashMode(uint8_t mode) {
  NodePrefs* p = the_mesh.getNodePrefs();
  p->path_hash_mode = (uint8_t) (mode % 3);
  the_mesh.savePrefs();
}

// ---- what the radio has heard
bool heardMesh() { return the_mesh.hasHeardMesh(); }
uint32_t lastRxMs() { return (uint32_t) the_mesh.getLastRxMillis(); }
uint32_t rxCount() { return the_mesh.getRxCount(); }
float lastRssi() { return radio_driver.getLastRSSI(); }
float lastSnr() { return radio_driver.getLastSNR(); }
uint32_t txBudgetMs() { return (uint32_t) the_mesh.getRemainingTxBudget(); }
bool advertNear() { return the_mesh.advert(); }
bool advertMesh() { return the_mesh.advertFlood(); }
int  announce(bool) { return ANNOUNCE_FAILED; }     // not offered: meshCaps() has no CAP_ANNOUNCE

bool discoverStart() { return the_mesh.startRepeaterDiscovery(); }
bool discovering() { return the_mesh.isDiscovering(); }
uint32_t discoverElapsedMs() { return the_mesh.discoveryElapsedMs(); }
int discoverCount() { return the_mesh.getDiscoveredCount(); }
bool discoverGet(int i, Discovered* out) {
  const MyMesh::DiscoveredRepeater* d = the_mesh.getDiscovered(i);
  if (d == NULL) return false;
  memcpy(out->key, d->pubkey, 32);
  out->snr_rx4 = d->snr_we_heard_them;
  out->snr_tx4 = d->snr_they_heard_us;
  out->name[0] = 0;
  ContactInfo* c = the_mesh.lookupContactByPubKey((uint8_t*) d->pubkey, PUB_KEY_SIZE);
  if (c != NULL) StrHelper::strncpy(out->name, c->name, sizeof(out->name));
  return true;
}

// ---- contacts
static void copyContact(const ContactInfo& c, Contact* out) {
  memcpy(out->key, c.id.pub_key, 32);
  StrHelper::strncpy(out->name, c.name, sizeof(out->name));
  out->type = c.type;
  out->out_path_len = c.out_path_len;
  memcpy(out->out_path, c.out_path, R2_PATH_MAX);
  out->last_advert = c.last_advert_timestamp;
}
bool contactByKey(const uint8_t* key, int key_len, Contact* out) {
  ContactInfo* c = the_mesh.lookupContactByPubKey(key, key_len);
  if (c == NULL) return false;
  copyContact(*c, out);
  return true;
}
bool contactNamed(const char* exact_name) {
  ContactInfo* c = the_mesh.searchContactsByPrefix(exact_name);
  return c != NULL && strcmp(c->name, exact_name) == 0;
}
int  contactCount() { return the_mesh.getNumContacts(); }
int  contactCapacity() { return the_mesh.getContactsCapacity(); }
bool contactsFull() { return the_mesh.contactsFullNow(); }
bool chatReserveActive() { return the_mesh.chatReserveActive(); }
bool contactsEverRefused() { return the_mesh.contactsEverRefused(); }
bool chatEverRefused() { return the_mesh.chatEverRefused(); }

struct Visit : public ContactVisitor {
  ContactFn fn; void* ctx;
  void onContactVisit(const ContactInfo& c) override {
    if (c.name[0] == 0) return;         // the reserved anonymous slots
    Contact out;
    copyContact(c, &out);
    fn(ctx, out);
  }
};
void contactsRecent(ContactFn fn, void* ctx) {
  Visit v;
  v.fn = fn; v.ctx = ctx;
  the_mesh.scanRecentContacts(0, &v);
}

// ---- heard
int heardList(Heard* dest, int max) {
  // The mesh's own type is copied out through a scratch array: it is 48 bytes an
  // entry and this runs every three seconds, not every frame.
  static AdvertPath* tmp = NULL;
  if (tmp == NULL) tmp = new AdvertPath[ADVERT_PATH_TABLE_SIZE];
  int cap = max < ADVERT_PATH_TABLE_SIZE ? max : ADVERT_PATH_TABLE_SIZE;
  int n = the_mesh.getRecentlyHeard(tmp, cap);
  int live = 0;
  for (int i = 0; i < n && live < max; i++) {
    // Occupancy is the valid flag, not a timestamp: recv_timestamp is legitimately
    // zero on a node whose clock was never set.
    if (!tmp[i].valid) continue;
    Heard* h = &dest[live++];
    memcpy(h->key, tmp[i].pubkey_prefix, sizeof(h->key));
    h->path_len = tmp[i].path_len;
    StrHelper::strncpy(h->name, tmp[i].name, sizeof(h->name));
    h->recv_utc = tmp[i].recv_timestamp;
    h->recv_ms = tmp[i].recv_millis;
    h->confirmed = tmp[i].confirmed;
    memcpy(h->path, tmp[i].path, R2_PATH_MAX);
  }
  return live;
}
int pathCacheUsed() { return the_mesh.getPathCacheUsed(); }
int pathCacheSize() { return the_mesh.getPathCacheSize(); }
unsigned pathEvictions() { return the_mesh.getPathEvictions(); }
// path_len is Packet's encoding: bits 6-7 the hash size less one, bits 0-5 the
// hop count. Read raw, a two-hop route at two-byte hashes is "66 hops".
uint8_t hopCount(uint8_t path_len) { return mesh::Packet::pathHashCount(path_len); }
uint8_t hashSize(uint8_t path_len) { return mesh::Packet::pathHashSize(path_len); }
int resolveHash(const uint8_t* hash, uint8_t len, char* name, size_t name_len) {
  if (len > sizeof(((AdvertPath*) 0)->pubkey_prefix)) len = sizeof(((AdvertPath*) 0)->pubkey_prefix);
  return the_mesh.resolvePathHash(hash, len, name, name_len);
}

// ---- channels
int channelSlots() { return MAX_GROUP_CHANNELS; }
bool channelAt(int idx, Channel* out) {
  ChannelDetails ch;
  if (idx < 0 || idx >= MAX_GROUP_CHANNELS || !the_mesh.getChannel(idx, ch) || ch.name[0] == 0) return false;
  out->idx = (uint8_t) idx;
  StrHelper::strncpy(out->name, ch.name, sizeof(out->name));
  // The fingerprint is taken over the real key - 16 bytes unless the upper half
  // is in use - which is the same test upstream makes between 128 and 256 bit.
  static const uint8_t zeroes[16] = { 0 };
  size_t klen = (memcmp(&ch.channel.secret[16], zeroes, 16) == 0) ? 16 : 32;
  out->fp = riftChannelFingerprint(ch.channel.secret, klen);
  return true;
}
// Not BaseChatMesh::addChannel(): it writes at num_channels, which stays 0 for
// channels restored from storage, and so overwrites Public. These find a free slot.
int addChannelHashtag(const char* name) { return the_mesh.addGroupChannelHashtag(name); }
int addChannelRandom(const char* name, char* key_b64_out, int out_len) { return the_mesh.addGroupChannelRandom(name, key_b64_out, out_len); }
int addChannelBase64(const char* name, const char* key_b64) { return the_mesh.addGroupChannelFromBase64(name, key_b64); }
bool removeChannel(int idx) { return the_mesh.removeChannel(idx); }
bool sendChannel(int idx, const char* text, int len) {
  ChannelDetails ch;
  if (!the_mesh.getChannel(idx, ch) || ch.name[0] == 0) return false;
  return the_mesh.sendGroupMessage(the_mesh.getRTCClock()->getCurrentTime(), ch.channel,
                                   the_mesh.getNodeName(), text, len);
}

// ---- direct
void convRead(const RiftConvKey&) {}              // MeshCore keeps no unread state of its own
// MeshCore keys conversations on six bytes, and its saved message log carries them:
// a UMSHNO build's whole-key length must never reach this engine.
static_assert(RIFT_CONV_PEER_LEN == 6, "MeshCore's conversation key is its six-byte prefix");

int sendDirect(const uint8_t* key6, const char* text, uint32_t* expected_ack, uint32_t* est_timeout) {
  // A live pointer, not a copy: ContactInfo caches its shared secret through a
  // mutable field, and a copy would pay for another ECDH on every send.
  ContactInfo* rcpt = the_mesh.lookupContactByPubKey(key6, 6);
  if (rcpt == NULL) return SEND_FAILED;
  uint32_t ack = 0, timeout = 0;
  int res = the_mesh.sendTextTo(rcpt, text, ack, timeout);
  *expected_ack = ack; *est_timeout = timeout;
  return res;
}

// ---- repeater
static ContactInfo* rep(const uint8_t* key6) { return the_mesh.lookupContactByPubKey(key6, 6); }
bool repLogin(const uint8_t* key6, const char* password) { ContactInfo* c = rep(key6); uint32_t est = 0; return c && the_mesh.riftLogin(*c, password, est); }
bool repStatus(const uint8_t* key6) { ContactInfo* c = rep(key6); uint32_t est = 0; return c && the_mesh.riftStatusReq(*c, est); }
bool repTelemetry(const uint8_t* key6) { ContactInfo* c = rep(key6); uint32_t est = 0; return c && the_mesh.riftTelemetryReq(*c, est); }
bool repCli(const uint8_t* key6, const char* text) { ContactInfo* c = rep(key6); uint32_t est = 0; return c && the_mesh.riftCliCommand(*c, text, est); }
bool repRegions(const uint8_t* key6) { ContactInfo* c = rep(key6); uint32_t est = 0; return c && the_mesh.riftRegionsReq(*c, est); }

// ---- device
bool gpsPresent() {
  int num = sensors.getNumSettings();
  for (int i = 0; i < num; i++) if (strcmp(sensors.getSettingName(i), "gps") == 0) return true;
  return false;
}
bool gpsEnabled() {
  int num = sensors.getNumSettings();
  for (int i = 0; i < num; i++) {
    if (strcmp(sensors.getSettingName(i), "gps") == 0) return strcmp(sensors.getSettingValue(i), "1") == 0;
  }
  return false;
}
void gpsToggle() {
  if (!gpsPresent()) return;
  bool on = !gpsEnabled();
  sensors.setSettingValue("gps", on ? "1" : "0");
  the_mesh.getNodePrefs()->gps_enabled = on ? 1 : 0;
  the_mesh.savePrefs();
  riftLogf("GPS %s", on ? "on" : "off");
}
bool gpsFix(int32_t* lat_e6, int32_t* lon_e6, int* sats) {
  LocationProvider* loc = sensors.getLocationProvider();
  if (loc == NULL || !loc->isValid()) return false;
  if (lat_e6) *lat_e6 = (int32_t) loc->getLatitude();
  if (lon_e6) *lon_e6 = (int32_t) loc->getLongitude();
  if (sats) *sats = (int) loc->satellitesCount();
  return true;
}
bool cliRescue() { return the_mesh.isCLIRescue(); }
bool factoryReset() { return the_mesh.riftFactoryReset(); }
uint32_t freeHeapKb() { return (uint32_t) (ESP.getFreeHeap() / 1024); }

// ---- the network
//
// This engine is MeshCore. The other one, when the partition table has room for
// it, is whatever image sits in the second app slot. Everything below is the
// ESP-IDF OTA API used as a boot selector: the otadata record it writes is
// sequence-numbered and CRC'd across two sectors, so a power cut mid-switch
// leaves either the old choice or the new one, never neither.
uint8_t meshProto() { return PROTO_MESHCORE; }

uint32_t meshCaps() {
  uint32_t c = CAP_PATHS | CAP_REPEATERS | CAP_DISCOVER | CAP_ADVERT | CAP_DIRECT | CAP_NEW_CHANNEL | CAP_RESET;
#ifdef RIFT_RADAR
  c |= CAP_RADAR;
#endif
  return c;
}

#ifdef RIFT_DUAL_MESH
static const esp_partition_t* engineSlot(int p) {
  return esp_partition_find_first(ESP_PARTITION_TYPE_APP,
      p == PROTO_UMSHNO ? ESP_PARTITION_SUBTYPE_APP_OTA_1 : ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
}
#endif

#ifdef RIFT_DUAL_MESH
static FallbackMemo s_fell_back;
#endif

bool dualMesh() {
#ifdef RIFT_DUAL_MESH
  // Read from the table on the device, not assumed from the build: this image
  // flashed with the stock table has nowhere for UMSHNO to keep anything, and must
  // not offer to start it.
  static int8_t known = -1;
  if (known < 0) {
    known = (engineSlot(PROTO_UMSHNO) != NULL
             && esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "umsh") != NULL
             && esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "chat") != NULL) ? 1 : 0;
  }
  return known == 1;
#else
  return false;
#endif
}

bool protoInfo(int p, ProtoInfo* out) {
  memset(out, 0, sizeof(*out));
  if (p == PROTO_MESHCORE) {
    out->installed = true;
    out->returns = true;
    snprintf(out->version, sizeof(out->version), "RIFT %s", RIFT_VERSION);
    return true;
  }
#ifdef RIFT_DUAL_MESH
  if (p != PROTO_UMSHNO || !dualMesh()) return false;
  esp_app_desc_t d;
  // Only the descriptor is read here; the whole image is checked when it is chosen.
  if (esp_ota_get_partition_description(engineSlot(p), &d) != ESP_OK) return true;   // an empty slot
  int kind = riftDualEngineKind(d.project_name);
  if (kind == RIFT_DUAL_ENGINE_NONE) return true;
  out->installed = true;
  out->returns = (kind == RIFT_DUAL_ENGINE_DUAL);
  snprintf(out->version, sizeof(out->version), "%.*s", (int) sizeof(d.version), d.version);
  return true;
#else
  return false;
#endif
}

bool protoSwitch(int p, const char** why) {
  static const char* unused;
  if (why == NULL) why = &unused;
  if (p == PROTO_MESHCORE) { *why = "Already on MeshCore"; return false; }
#ifdef RIFT_DUAL_MESH
  ProtoInfo info;
  if (!protoInfo(p, &info)) { *why = "This device has room for one engine only"; return false; }
  if (!info.installed) { *why = "UMSHNO is not installed on this device"; return false; }
  // Everything this engine holds goes to flash before the choice changes, so a
  // failure past this point loses nothing that a plain restart would keep. The
  // contact table is written by MeshCore's DataStore, which reports no failure; the
  // message log does, and a log that did not reach flash stops the switch.
  the_mesh.riftSavePending();
  if (msgLog().dirty && !msgLog().save()) {
    riftLogf("network: message log not saved; staying on MeshCore");
    *why = "Messages could not be saved";
    return false;
  }
  // The loader verifies the whole image here - checksum and hash - and refuses
  // one that would not boot. A refusal leaves otadata exactly as it was.
  esp_err_t e = esp_ota_set_boot_partition(engineSlot(p));
  s_fell_back.forget();   // otadata may have changed: the aborted record may be gone
  if (e != ESP_OK) {
    riftLogf("network: %s refused by the loader (%s)", protoName(p), esp_err_to_name(e));
    *why = "The UMSHNO image failed its check";
    return false;
  }
  // Quiet before the restart: nothing more of MeshCore's goes on the air, and the
  // other engine resets the radio as it starts. A radio that will not take the
  // sleep command is not handed over: the choice goes back to this engine, which
  // keeps running.
  if (!radio_driver.sleepConfirmed()) {
    esp_err_t back = esp_ota_set_boot_partition(esp_ota_get_running_partition());
    s_fell_back.forget();
    riftLogf("network: radio did not sleep; %s (%s)",
             back == ESP_OK ? "staying on MeshCore" : "restarting anyway", esp_err_to_name(back));
    if (back == ESP_OK) {
      // The command did not take, so the chip is where it was: receiving.
      *why = "The radio would not stop";
      return false;
    }
    // otadata already names UMSHNO and would not be put back: the restart that
    // follows is the switch, and UMSHNO resets the radio as it starts.
  }
  riftLogf("network: restarting into %s %s", protoName(p), info.version);
  reboot();
  return true;
#else
  *why = "This build has one engine only";
  return false;
#endif
}

bool protoFellBack(int* from) {
#ifdef RIFT_DUAL_MESH
  // The loader marks the second slot aborted when its engine was started and did
  // not confirm it was healthy before the next restart - and comes back here. The
  // mark stays until UMSHNO is chosen again, which is what this reports. Asked once
  // per boot (see R2FallbackMemo.h): the question validates the whole UMSHNO image.
  if (!dualMesh()) return false;
  bool fell = s_fell_back.get([] {
    const esp_partition_t* bad = esp_ota_get_last_invalid_partition();
    return bad != NULL && bad->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1;
  });
  if (fell && from) *from = PROTO_UMSHNO;
  return fell;
#else
  (void) from;
#endif
  return false;
}

// ---- settings file
#define R2_SETTINGS_PATH "/rift.cfg"
int settingsRead(uint8_t* buf, int max) {
#if defined(ESP32)
  File f = SPIFFS.open(R2_SETTINGS_PATH, "r");
  if (!f) return 0;
  int n = (int) f.read(buf, (size_t) max);
  f.close();
  return n < 0 ? 0 : n;
#else
  (void) buf; (void) max;
  return 0;
#endif
}
bool settingsWrite(const uint8_t* buf, int len) {
#if defined(ESP32)
  // Not staged through a temporary and renamed: remove and rename are two
  // operations on SPIFFS with a window between them holding no file at all. A
  // short write leaves a file the reader stops at the end of, which keeps the
  // sections that did arrive.
  File f = SPIFFS.open(R2_SETTINGS_PATH, "w");
  if (!f) return false;
  bool ok = f.write(buf, (size_t) len) == (size_t) len;
  f.close();
  return ok;
#else
  (void) buf; (void) len;
  return false;
#endif
}

// ---- radar
#ifdef RIFT_RADAR
bool radarAvailable() { return true; }
void radarWant(bool on) { riftRadarSvc().setWanted(on); }
bool radarIdle() { return riftRadarSvc().idle(); }
bool radarUp() { return riftRadarSvc().anyRadioUp(); }
bool radarScannedOnce() { return riftRadarSvc().scannedOnce(); }
uint8_t radarSource() { return rift_radar_src; }
void radarSetSource(uint8_t src) {
  if (src > RIFT_SRC_BLE) src = RIFT_SRC_BOTH;
  if (src == rift_radar_src) return;
  rift_radar_src = src;
  riftRadarSvc().sourceChanged();
}
int radarSnapshot(RfDevice* dest, int max) {
  // Under the lock for the copy, and no longer: the scan callbacks write this
  // table from the Wi-Fi and Bluedroid tasks.
  static RfContact* snap = (RfContact*) bigAlloc(sizeof(RfContact) * RIFT_RF_MAX);
  int n;
  portENTER_CRITICAL(&rf_mux);
  n = rf_count;
  memcpy(snap, rf_table, sizeof(RfContact) * (size_t) n);
  portEXIT_CRITICAL(&rf_mux);
  if (n > max) n = max;
  for (int i = 0; i < n; i++) {
    memcpy(dest[i].key, snap[i].key, 6);
    StrHelper::strncpy(dest[i].name, snap[i].name, sizeof(dest[i].name));
    dest[i].rssi = snap[i].rssi; dest[i].channel = snap[i].channel;
    dest[i].is_wifi = snap[i].is_wifi; dest[i].encrypted = snap[i].encrypted;
    dest[i].seen_ms = (uint32_t) snap[i].seen_at; dest[i].first_ms = (uint32_t) snap[i].first_seen;
  }
  return n;
}
int radarWatchCount() { return rf_watch_count; }
int radarWatchMax() { return RIFT_WATCH_MAX; }
bool radarWatchGet(int i, RfWatched* out) {
  if (i < 0 || i >= rf_watch_count) return false;
  memcpy(out->key, rf_watch[i].key, 6);
  out->is_wifi = rf_watch[i].is_wifi;
  StrHelper::strncpy(out->name, rf_watch[i].name, sizeof(out->name));
  out->present = rf_watch[i].present;
  return true;
}
int radarWatchFind(const uint8_t* key, bool is_wifi) { return rfWatchFind(key, is_wifi); }
int radarWatchToggle(const uint8_t* key, bool is_wifi, const char* name) {
  switch (rfWatchToggle(key, is_wifi, name)) {
    case RF_WATCH_ADDED:   return RF_ADDED;
    case RF_WATCH_REMOVED: return RF_REMOVED;
    default:               return RF_FULL;
  }
}
void radarWatchRename(int i, const char* name) {
  if (i < 0 || i >= rf_watch_count) return;
  // under the lock: the BLE advertisement callback reads this table on core 0
  portENTER_CRITICAL(&rf_mux);
  StrHelper::strncpy(rf_watch[i].name, name, sizeof(rf_watch[i].name));
  portEXIT_CRITICAL(&rf_mux);
}
void radarWatchReset() { rf_watch_count = 0; }
void radarWatchRestore(const uint8_t* key, bool is_wifi, const char* name) {
  if (rf_watch_count >= RIFT_WATCH_MAX) return;
  RfWatch w;
  memset(&w, 0, sizeof(w));
  memcpy(w.key, key, 6);
  w.is_wifi = is_wifi;
  StrHelper::strncpy(w.name, name, sizeof(w.name));
  // present starts false on purpose: a device that was in range when the node was
  // switched off should announce itself again, not be assumed there
  rf_watch[rf_watch_count++] = w;
}
int radarWaterfallRows() { return wf_count < RIFT_WF_SLICES ? wf_count : RIFT_WF_SLICES; }
bool radarWaterfallRow(int back, int8_t out[14]) {
  if (back < 0 || back >= radarWaterfallRows()) return false;
  int idx = (wf_head - back + RIFT_WF_SLICES * 2) % RIFT_WF_SLICES;
  memcpy(out, wf_hist[idx], RIFT_WF_CHANNELS);
  return true;
}
// Called from the UI task every pass, whatever is on screen: teardown has to keep
// running after SCAN has been left, which is exactly when the screen is gone.
void deviceRadarService() { riftRadarSvc().service(); }
void deviceRadarAttach(void (*near_fn)(const char*, bool)) {
  (void) &rfWatchPresent;     // the classic lamp used it; kept in the service, unused here
  riftRadarSvc().attach(near_fn);
}
#else
bool radarAvailable() { return false; }
void radarWant(bool) { }
bool radarIdle() { return true; }
bool radarUp() { return false; }
bool radarScannedOnce() { return false; }
uint8_t radarSource() { return RF_SRC_BOTH; }
void radarSetSource(uint8_t) { }
int radarSnapshot(RfDevice*, int) { return 0; }
int radarWatchCount() { return 0; }
int radarWatchMax() { return 0; }
bool radarWatchGet(int, RfWatched*) { return false; }
int radarWatchFind(const uint8_t*, bool) { return -1; }
int radarWatchToggle(const uint8_t*, bool, const char*) { return RF_FULL; }
void radarWatchRename(int, const char*) { }
void radarWatchReset() { }
void radarWatchRestore(const uint8_t*, bool, const char*) { }
int radarWaterfallRows() { return 0; }
bool radarWaterfallRow(int, int8_t*) { return false; }
void deviceRadarService() { }
void deviceRadarAttach(void (*)(const char*, bool)) { }
#endif

}  // namespace r2
