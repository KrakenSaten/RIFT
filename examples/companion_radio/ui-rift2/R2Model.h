#pragma once

// The seam between RIFT 2's screens and everything they are screens *of*.
//
// No screen includes MyMesh.h, target.h or an Arduino header. They include this,
// which is plain data and free functions, and it has two implementations chosen
// at link time: R2ModelDevice.cpp, which is a thin reading of the mesh, the board
// and the radios; and tools/rift2/sim/SimModel.cpp, which is a made-up mesh on a
// desk. That is the whole mechanism behind running the real UI off the device -
// no interface class, no virtual call, nothing in the firmware that exists for
// the simulator's sake.
//
// It also draws the line the brief asks for. What is above it is presentation and
// was rewritten; what is below it is MeshCore and RIFT's services, and was not.
//
// The service objects that are already host-clean (the message log, the air log,
// the event log, unread, drafts, favourites, scopes, mutes, the repeater session,
// the clock consensus) are used directly through their own headers. Only what
// needs the mesh object or the hardware comes through here.

#include <stdint.h>
#include <stddef.h>
#include "../ui-rift/RiftLogic.h"

namespace r2 {

#define R2_MAX_TEXT 160          // MAX_TEXT_LEN; asserted equal on the device side
#define R2_PATH_MAX 64           // MAX_PATH_SIZE; asserted likewise

// ---- time
uint32_t nowMs();                // monotonic milliseconds
uint32_t nowUtc();               // the RTC, which is UTC; below RIFT_CLOCK_MIN it is unset
void     setClockUtc(uint32_t secs);

// ---- this node
const char* nodeName();
void        setNodeName(const char* name);
const uint8_t* selfKey();        // 32 bytes

// off: the radio neither sends nor listens (an engine whose radio starts off until
// it is told otherwise).
struct RadioInfo { float freq_mhz, bw_khz; uint8_t sf, cr; int8_t tx_dbm; uint8_t path_hash_mode; bool off; };
void radioInfo(RadioInfo* out);
void setPathHashMode(uint8_t mode);     // 0..2: one to three bytes a hop

// ---- the network: which mesh engine this is, and the way to the other one
//
// RIFT runs one mesh protocol at a time, each in an engine of its own - MeshCore in
// the first app slot, UMSHNO in the second - and both draw this same interface.
// Choosing the other restarts into it. The choice is the bootloader's otadata
// record, which is also the only state the two engines share: identities, keys,
// contacts, messages and radio settings each stay in their own engine's storage.
// See docs/adr/0001-dual-mesh-engines.md.
enum { PROTO_MESHCORE = 0, PROTO_UMSHNO = 1, PROTO_COUNT = 2 };
static inline const char* protoName(int p) { return p == PROTO_UMSHNO ? "UMSHNO" : "MeshCore"; }
static inline const char* protoTag(int p)  { return p == PROTO_UMSHNO ? "UMSHNO" : "MESHCORE"; }

struct ProtoInfo {
  bool installed;          // an engine for it is in its slot, and the loader accepts it
  bool returns;            // that engine can bring you back from its own settings
  char version[32];        // the engine's own version string; empty when unknown
};
bool    dualMesh();                              // this device has the two-engine layout
uint8_t meshProto();                             // the engine running now
bool    protoInfo(int p, ProtoInfo* out);
// Writes the choice and restarts into p, after this engine has saved what it holds.
// Returns only when it refuses, with a reason for a person in *why.
bool    protoSwitch(int p, const char** why);
// True when the other engine was last chosen, did not confirm a healthy start, and
// the loader brought this one back instead - until that engine is chosen again.
bool    protoFellBack(int* from);

// What this engine's protocol has, so the screens offer what is real and say
// plainly what is not, rather than drawing one protocol's features over another.
enum {
  CAP_PATHS       = 1u << 0,   // routes as hop hashes, and their size
  CAP_REPEATERS   = 1u << 1,   // repeater and room login, status, telemetry, CLI
  CAP_DISCOVER    = 1u << 2,   // ask nodes in range to answer
  CAP_ADVERT      = 1u << 3,   // announce this node, near or across the mesh
  CAP_DIRECT      = 1u << 4,   // direct messages to a contact
  CAP_NEW_CHANNEL = 1u << 5,   // channels made and removed on the device
  CAP_RADAR       = 1u << 6,   // passive Wi-Fi and BLE scanning
  CAP_RESET       = 1u << 7,   // factory reset from the device's own settings
  CAP_RADIO_SET   = 1u << 8,   // the radio's profile, and on or off, chosen on the device
  CAP_ANNOUNCE    = 1u << 9,   // announce() below: an advertisement whose fate the engine reports
  CAP_CONTACT_ADD = 1u << 10,  // contacts added by address, saved and forgotten on the device
};

// ---- the radio's profile and switch, where CAP_RADIO_SET says the engine has them.
// A profile is a vetted frequency, bandwidth and spreading factor with its rules,
// named by the engine; the engine refuses what its region database does not allow.
int         radioProfileCount();
const char* radioProfileName(int index);   // NULL past the end; valid until the next call
int         radioProfileCurrent();          // -1 when the settings match none
bool        radioSetProfile(int index);
bool        radioSetEnabled(bool on);
uint32_t meshCaps();
static inline bool hasCap(uint32_t cap) { return (meshCaps() & cap) == cap; }

// ---- what the radio has heard
bool     heardMesh();
uint32_t lastRxMs();
uint32_t rxCount();
float    lastRssi();
float    lastSnr();
uint32_t txBudgetMs();

bool advertNear();               // zero hop: direct neighbours
bool advertMesh();               // flooded

// An engine that says what became of an advertisement (CAP_ANNOUNCE): queued
// now, and sent or not later, through appAnnounced(). mesh: as far as the
// engine's own introduction floods; otherwise the nodes in range only.
enum { ANNOUNCE_FAILED = 0, ANNOUNCE_QUEUED = 1, ANNOUNCE_RADIO_OFF = 2, ANNOUNCE_BUSY = 3 };
int  announce(bool mesh);

bool     discoverStart();
bool     discovering();
uint32_t discoverElapsedMs();
int      discoverCount();
struct Discovered { uint8_t key[32]; int8_t snr_rx4, snr_tx4; char name[32]; };
bool     discoverGet(int i, Discovered* out);    // name is empty when the node is not a contact

// ---- contacts: the stored table
struct Contact {
  uint8_t key[32];
  char    name[32];
  uint8_t type;                  // RIFT_ADV_*
  uint8_t out_path_len;          // Packet's encoding; RIFT_PATH_UNKNOWN when none is stored
  uint8_t out_path[R2_PATH_MAX];
  uint32_t last_advert;
};
bool contactByKey(const uint8_t* key, int key_len, Contact* out);
bool contactNamed(const char* exact_name);
int  contactCount();
int  contactCapacity();
bool contactsFull();
bool chatReserveActive();
bool contactsEverRefused();
bool chatEverRefused();
typedef void (*ContactFn)(void* ctx, const Contact& c);
void contactsRecent(ContactFn fn, void* ctx);    // most recently heard first

// ---- heard nodes: the recent-advert cache, cleared at boot
struct Heard {
  uint8_t  key[7];
  uint8_t  path_len;             // Packet's encoding - use hopCount(), never the raw byte
  char     name[32];
  uint32_t recv_utc, recv_ms;
  bool     confirmed;            // something came back through this route
  uint8_t  path[R2_PATH_MAX];
};
int      heardList(Heard* dest, int max);        // most recent first
int      pathCacheUsed();
int      pathCacheSize();
unsigned pathEvictions();
uint8_t  hopCount(uint8_t path_len);
uint8_t  hashSize(uint8_t path_len);
// RIFT_RESOLVE_UNIQUE with name filled, or NONE / AMBIGUOUS. Never the first candidate.
int      resolveHash(const uint8_t* hash, uint8_t len, char* name, size_t name_len);

// ---- channels
struct Channel { uint8_t idx; char name[32]; uint32_t fp; };
int  channelSlots();
bool channelAt(int idx, Channel* out);           // false for an empty slot
int  addChannelHashtag(const char* name);        // slot, or -1
int  addChannelRandom(const char* name, char* key_b64_out, int out_len);
int  addChannelBase64(const char* name, const char* key_b64);
bool removeChannel(int idx);                     // refuses slot 0
bool sendChannel(int idx, const char* text, int len);

// ---- direct messages
// key: RIFT_CONV_PEER_LEN bytes, the peer as its conversation names it.
// SEND_QUEUED: the engine took it and chooses the route itself; *est_timeout is 0
// when the engine, not a timer here, says when it has failed.
enum { SEND_FAILED = 0, SEND_FLOOD = 1, SEND_DIRECT = 2, SEND_QUEUED = 3 };
int  sendDirect(const uint8_t* key, const char* text, uint32_t* expected_ack, uint32_t* est_timeout);
// A conversation is read on the panel; an engine that keeps its own unread state
// is told, so it agrees after a restart.
void convRead(const RiftConvKey& k);

// ---- a repeater, room or sensor, asked something. Answers land in riftRepeater().
bool repLogin(const uint8_t* key6, const char* password);
bool repStatus(const uint8_t* key6);
bool repTelemetry(const uint8_t* key6);
bool repCli(const uint8_t* key6, const char* text);
bool repRegions(const uint8_t* key6);

// ---- the device
int  battPercent();              // smoothed; the last reading on the cell while charging
bool battCharging();             // the pin is being driven by something other than the cell
uint16_t battMv();
bool gpsPresent();
bool gpsEnabled();
void gpsToggle();
bool gpsFix(int32_t* lat_e6, int32_t* lon_e6, int* sats);
bool cliRescue();
bool factoryReset();
void reboot();
uint32_t freeHeapKb();

enum { SND_DM = 0, SND_CHANNEL = 1, SND_NEAR = 2 };
void sound(int which);
bool soundAvailable();

// Diagnostics the device side knows and the screens do not: hardware, runtime.
// group is non-NULL on the first row of a group. tone: 0 plain, 1 ok, 2 warn.
typedef void (*DiagFn)(void* ctx, const char* group, const char* label, const char* value, int tone);
void diagRows(DiagFn fn, void* ctx);

// Memory for anything large the UI keeps: zeroed, and from PSRAM on the device.
// Internal RAM is what the Wi-Fi and Bluetooth stacks need when SCAN starts, and
// a list of eighty conversations does not have to be in it. Never freed.
void* bigAlloc(size_t bytes);

// ---- settings file: whole-file read and write; the layout is in R2App.cpp
int  settingsRead(uint8_t* buf, int max);        // bytes read, 0 if none
bool settingsWrite(const uint8_t* buf, int len);

// ---- radar: passive Wi-Fi and BLE. The radios are the service's; this is its face.
struct RfDevice { uint8_t key[6]; char name[24]; int8_t rssi; uint8_t channel; bool is_wifi, encrypted;
                  uint32_t seen_ms, first_ms; };
struct RfWatched { uint8_t key[6]; bool is_wifi; char name[24]; bool present; };
enum { RF_SRC_BOTH = 0, RF_SRC_WIFI = 1, RF_SRC_BLE = 2 };
enum { RF_ADDED = 0, RF_REMOVED = 1, RF_FULL = 2 };
bool    radarAvailable();
void    radarWant(bool on);
bool    radarIdle();
bool    radarUp();
bool    radarScannedOnce();
uint8_t radarSource();
void    radarSetSource(uint8_t src);
int     radarSnapshot(RfDevice* dest, int max);
int     radarWatchCount();
int     radarWatchMax();
bool    radarWatchGet(int i, RfWatched* out);
int     radarWatchFind(const uint8_t* key, bool is_wifi);
int     radarWatchToggle(const uint8_t* key, bool is_wifi, const char* name);
void    radarWatchRename(int i, const char* name);
void    radarWatchReset();
void    radarWatchRestore(const uint8_t* key, bool is_wifi, const char* name);
int     radarWaterfallRows();                    // how many sweeps are held
bool    radarWaterfallRow(int back, int8_t out[14]);   // 0 = newest; index 1..13 used; 0 = silent

}  // namespace r2
