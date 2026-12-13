#pragma once

#include <Arduino.h>
#include <Mesh.h>
#include "AbstractUITask.h"

/*------------ Frame Protocol --------------*/
#define FIRMWARE_VER_CODE 13

#ifndef FIRMWARE_BUILD_DATE
#define FIRMWARE_BUILD_DATE "9 Aug 2026"
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "v1.17.0"
#endif

#if defined(NRF52_PLATFORM) || defined(STM32_PLATFORM)
#include <InternalFileSystem.h>
#elif defined(RP2040_PLATFORM)
#include <LittleFS.h>
#elif defined(ESP32)
#include <SPIFFS.h>
#endif

#include "DataStore.h"
#include "NodePrefs.h"

#include <RTClib.h>
#include <helpers/ArduinoHelpers.h>
#include <helpers/BaseSerialInterface.h>
#include <helpers/IdentityStore.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>
#include <target.h>

/* ---------------------------------- CONFIGURATION ------------------------------------- */

#ifndef LORA_FREQ
#define LORA_FREQ 915.0
#endif
#ifndef LORA_BW
#define LORA_BW 250
#endif
#ifndef LORA_SF
#define LORA_SF 10
#endif
#ifndef LORA_CR
#define LORA_CR 5
#endif
#ifndef LORA_TX_POWER
#define LORA_TX_POWER 20
#endif
#ifndef MAX_LORA_TX_POWER
#define MAX_LORA_TX_POWER LORA_TX_POWER
#endif

#ifndef MAX_CONTACTS
#define MAX_CONTACTS 100
#endif

#ifndef OFFLINE_QUEUE_SIZE
#define OFFLINE_QUEUE_SIZE 16
#endif

#ifndef BLE_NAME_PREFIX
#define BLE_NAME_PREFIX "MeshCore-"
#endif

#include <helpers/BaseChatMesh.h>
#include <helpers/TransportKeyStore.h>

/* -------------------------------------------------------------------------------------- */

#define REQ_TYPE_GET_STATUS             0x01 // same as _GET_STATS
#define REQ_TYPE_KEEP_ALIVE             0x02
#define REQ_TYPE_GET_TELEMETRY_DATA     0x03

struct AdvertPath {
  uint8_t pubkey_prefix[7];
  uint8_t path_len;
  char    name[32];
  // Wall clock, for showing an absolute time. Zero when the RTC has never been set,
  // which is the normal state of a node with no companion app and no GPS fix - so it
  // cannot be used to decide slot occupancy or to measure age.
  uint32_t recv_timestamp;
  // Monotonic, from millis(). This is what recency, eviction and age are computed
  // from. Using the wall clock for them meant that with the RTC unset every entry
  // carried timestamp 0, the eviction scan found "oldest" on the first slot and
  // never moved, and every advert overwrote slot 0 - so the cache held exactly one
  // node however many were heard. Age came out as 0 - 0 = 0, so every node read as
  // just heard, forever.
  uint32_t recv_millis;
  // Explicit, rather than inferring occupancy from a timestamp or a name. Both of
  // those were tried and both were wrong for a value that is legitimately zero.
  bool valid;
  // Whether the route has been seen to work: a path return or an ACK came back
  // through it since the advert that set it. An advert only says how far the node
  // is; this says the way there has carried something. NODES draws the two
  // differently (September design round, 8.1). Cleared whenever an advert
  // rewrites the path.
  bool confirmed;
  uint8_t path[MAX_PATH_SIZE];
};

class MyMesh : public BaseChatMesh, public DataStoreHost {
public:
  MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store, AbstractUITask* ui=NULL);

  void begin(bool has_display);
  void startInterface(BaseSerialInterface &serial);

  const char *getNodeName();
  NodePrefs *getNodePrefs();
  uint32_t getBLEPin();

  void loop();
  void handleCmdFrame(size_t len);
  bool advert();
  void enterCLIRescue();
  // Whether the node is in CLI rescue mode. In that mode the mesh, the display
  // and the keyboard all run as usual and the USB companion protocol does not,
  // which is invisible from the screen - and was, for every boot from 0.9.1 to
  // 0.9.2, while the I2S master clock held the boot button down. SYSTEM shows it.
  bool isCLIRescue() const { return _cli_rescue; }

  // The route to this node has just carried something back - a path return or
  // an ACK - so the advert cache's entry for it is marked confirmed. A prefix
  // of the public key, as the cache stores it.
  void markPathConfirmed(const uint8_t* pubkey, int len);

#ifdef RIFT_VERSION
  // Records in the air log which flood scope a received packet came under, by
  // recognising its transport code against the keys this node holds. channel
  // may be NULL for a direct message.
  void riftNoteScope(const mesh::Packet* pkt, const mesh::GroupChannel* channel);
#endif

  // advert() sends zero-hop, so only direct neighbours hear it. This floods the
  // advert through the mesh instead, which is what distant nodes need before
  // they can decrypt a direct message from us. Mirrors the companion protocol's
  // CMD_SEND_SELF_ADVERT with its flood flag set.
  bool advertFlood();

  int  getRecentlyHeard(AdvertPath dest[], int max_num);

  // How many ordinary contacts the table can hold. The anonymous slots are
  // pre-allocated by resetContacts() and never handed to a normal contact, so they are
  // not part of this - and getNumContacts() already excludes them, which is what makes
  // the two comparable.
  int getContactsCapacity() const { return MAX_CONTACTS; }

  // Has an advert been refused for want of a slot, and when.
  //
  // Being full is not a state the table itself reports - allocateContactSlot() simply
  // returns NULL - so it is recorded when it happens. Cleared by nothing: once a node
  // has been turned away, that stays true until the table has room again, which
  // nothing here can undo on its own.
  // Two different questions, and they were one value. "Is the table full right now"
  // decides whether the UI should say FULL; "has it ever refused a node" is history
  // worth keeping. The latch answered the second and was read as the first, so after
  // deleting a contact to make room the screen still said FULL.
  bool     contactsFullNow() const { return getNumContacts() >= getContactsCapacity(); }
  bool     contactsEverRefused() const { return _contacts_refused; }
  uint32_t contactsRefusedAt() const { return _contacts_refused_at; }

#ifdef RIFT_VERSION
  // Whether the chat reserve is in force right now, and whether it has ever turned
  // a node away. Two questions again, for the reason the pair above documents: the
  // first decides what SYSTEM should say, the second is history that stays true
  // after contacts are deleted and the count drops back under the line.
  //
  // The rule is riftShouldStoreContact in ui-rift/RiftLogic.h, which has the tests.
  // Asked here with the same arguments the advert path passes it, so the row cannot
  // claim a state the decision does not actually have.
  // Out of line: the rule lives in ui-rift/RiftLogic.h, and this header is included
  // far too widely to start pulling that in for one predicate.
  bool     chatReserveActive() const;
  bool     chatEverRefused() const { return _chat_refused; }
#endif

  // Resolve a path hash to a node, against every identity this node knows.
  //
  // Lives here rather than in the UI because this is the layer that has both sets.
  // The screen used to resolve against the recent advert cache alone, which is the
  // smaller of the two by an order of magnitude - up to 96 entries against 358 stored
  // contacts - so a hash that was unique among recently heard nodes reported UNIQUE
  // while a stored contact it collided with went unseen. Saying "via ALPHA" when the
  // honest answer is "ALPHA or BRAVO" is the failure this whole three-state result
  // exists to prevent, and the candidate set was quietly undermining it.
  //
  // Deduplicated, and that is load-bearing rather than tidy: a node is normally in
  // both sets, so counting matches without it would report almost every known node as
  // ambiguous with itself.
  //
  // Returns RIFT_RESOLVE_UNIQUE with out_name filled, or NONE / AMBIGUOUS - all
  // defined in ui-rift/RiftLogic.h, along with the accumulator that holds the rule.
  // RIFT-only, like logTx below: nothing else asks, and the constants live in a header
  // the other builds do not include.
#ifdef RIFT_VERSION
  int resolvePathHash(const uint8_t* hash, uint8_t hash_len, char* out_name, size_t name_len);

  // ------------------------------------------------- repeater control
  //
  // The four things the device can ask a repeater, for the panel that reaches
  // them from NODES. Each makes the same mesh call the matching companion
  // command makes; the difference is only who asked, and that nothing here
  // needs a phone.
  //
  // They do NOT share the companion's pending slots and do not call
  // clearPendingReqs(). They did at first, and it meant a local request silently
  // discarded whatever the phone was waiting for, and the reverse. See
  // rift_pending_kind below.
  //
  // Each returns false when the send itself failed, and sets est_timeout so the
  // UI can size its wait from the airtime rather than from a guess. Replies land
  // in riftRepeater() via onContactResponse and onCommandDataRecv.
  //
  // The password is forwarded to sendLogin and not retained: no field of this
  // class, and no log line, ever holds it.
  bool riftLogin(const ContactInfo& contact, const char* password, uint32_t& est_timeout);
  bool riftStatusReq(const ContactInfo& contact, uint32_t& est_timeout);
  bool riftTelemetryReq(const ContactInfo& contact, uint32_t& est_timeout);
  bool riftCliCommand(const ContactInfo& contact, const char* text, uint32_t& est_timeout);

  // ------------------------------------------------- factory reset
  //
  // Erase the device back to first boot, for SYSTEM's reset action. The same call
  // CMD_FACTORY_RESET makes from a phone, and deliberately so: a second way to
  // erase a device is a second thing that can be wrong about what it erased.
  //
  // On ESP32 that is a SPIFFS format plus an NVS erase, so it takes the node's
  // identity with it and the next boot comes up with a new public key. Every node
  // that holds us as a contact then holds one that no longer resolves. The
  // confirmation on SYSTEM says that in those words - a reset that quietly changed
  // this node's address on the mesh would be the one kind of wrong a confirmation
  // must never be.
  //
  // Returns false only if the format itself failed. The serial interface is down
  // by then either way, so the caller reboots on both paths: see the handler.
  bool riftFactoryReset();

  // Write whatever is waiting to be written - the contact table is saved lazily -
  // ahead of a restart into the other mesh engine, which does not come back here.
  void riftSavePending();

  // Ask a repeater which regions it will flood for.
  //
  // An anonymous REGIONS request, which the repeater answers with the names it
  // knows - so scopes CAN be discovered, by asking rather than by listening. The
  // transport code on a packet is an HMAC over that packet and identifies
  // nothing, which is what made this look impossible from the receive side.
  //
  // The far side requires a directly routed packet, so this only reaches a
  // repeater we already hold a path to.
  bool riftRegionsReq(const ContactInfo& contact, uint32_t& est_timeout);

  // Matches a response against the panel state above, ahead of the companion
  // chain and without touching it. Returns whether it matched; the caller does
  // not branch on it.
  bool riftMatchResponse(const ContactInfo& contact, const uint8_t* data,
                         uint8_t len, uint32_t tag);
#endif
  // occupancy and pressure on the path cache, for the SYSTEM diagnostics
  int  getPathCacheUsed() const;
  int  getPathCacheSize() const;   // defined out of line: the table size is #defined below
  uint16_t getPathEvictions() const { return path_evictions; }

  // ------------------------------------------------- zero-hop repeater discovery
  //
  // An active question the rest of this firmware cannot ask: which repeaters can
  // hear *me*, right now, and how well in both directions.
  //
  // A DISCOVER_REQ control packet is sent zero-hop with a type filter, and every
  // repeater in direct range answers with its own SNR reading of our request plus
  // its identity. So a response carries both halves of the link - how they heard
  // us and how we heard them - and asymmetric links are common. Adverts only ever
  // tell us the inbound half.
  //
  // The wire format is not invented here: examples/simple_repeater/MyMesh.cpp
  // implements the responder and its own `discover.neighbors`, and this mirrors it
  // byte for byte. docs/payloads.md documents it.
  //
  // Responses trickle in. Repeaters deliberately answer after a widened random
  // delay, because many of them reply at once, so the window stays open for
  // RIFT_DISCOVER_WINDOW_MS rather than expecting an immediate answer.
  struct DiscoveredRepeater {
    uint8_t pubkey[32];
    int8_t  snr_they_heard_us;   // from the response payload, SNR*4
    int8_t  snr_we_heard_them;   // from the radio on the response itself, SNR*4
    uint32_t at_millis;
  };
  #define MAX_DISCOVERED_REPEATERS  16
  #define RIFT_DISCOVER_WINDOW_MS   30000

  // Starts a round. Returns false if the packet could not be allocated.
  bool startRepeaterDiscovery();
  bool isDiscovering() const;
  uint32_t discoveryElapsedMs() const;
  int  getDiscoveredCount() const { return discovered_count; }
  const DiscoveredRepeater* getDiscovered(int i) const {
    return (i >= 0 && i < discovered_count) ? &discovered[i] : NULL;
  }

  // Mesh receive activity. Nothing tracked this before, so the only "is the
  // network there" signal any UI could reach was the USB/BLE companion link -
  // a different question entirely.
  //
  // Fed from logRxRaw(), which Dispatcher calls for every raw radio reception
  // before parsing, so this counts packets addressed to other nodes and
  // packets that fail to decrypt. Not a contact or message count.
  //
  // hasHeardMesh() is false until the first reception; the caller needs it
  // because millis() 0 is a legitimate timestamp. Ages are computed as
  // millis() - getLastRxMillis() in unsigned arithmetic, which is wrap-safe.
  // Set the clock, and correct the offset samples by however far it moved. Every
  // clock change has to do this - see riftClockAdjusted() - so this is the seam,
  // and setCurrentTime() should not be called directly on a RIFT build.
  //
  // Covers what RIFT owns: the SYSTEM screen and the companion command. It does
  // NOT cover the GPS provider (MicroNMEALocationProvider) or the CLI, which set
  // the clock through the shared RTCClock interface and would need a hook in
  // src/helpers to reach - nothing in src/ includes a RIFT header today, and this
  // was not worth being the first. The mesh step already refuses to fight a live
  // GPS fix, so the gap is the sequence the review named: fix, then sync, then the
  // fix is lost.
#ifdef RIFT_VERSION
  void riftSetClock(uint32_t secs);
#endif

  bool          hasHeardMesh() const { return _rx_ever; }
  unsigned long getLastRxMillis() const { return _last_rx_millis; }
  uint32_t      getRxCount() const { return _rx_count; }

  // Send a text message to a contact from local UI code. Mirrors the companion
  // app's CMD_SEND_TXT_MSG path, including registering the expected ACK, which
  // callers outside this class cannot do (expected_ack_table is private).
  // 'recipient' should still be a live pointer from lookupContactByPubKey()
  // rather than a copy - no longer for the ACK table, which now keeps the public
  // key, but because ContactInfo caches its shared secret through a mutable field
  // (ContactInfo.h:22), so a copy discards the secret computed during the send and
  // pays for another ECDH next time.
  // Returns MSG_SEND_FAILED / MSG_SEND_SENT_FLOOD / MSG_SEND_SENT_DIRECT.
  int  sendTextTo(ContactInfo* recipient, const char* text, uint32_t& expected_ack, uint32_t& est_timeout);

  // Add a group channel from local UI code, and persist it.
  //
  // BaseChatMesh::addChannel() deliberately isn't used: it writes at
  // num_channels, which only counts channels added through that method and
  // stays 0 for channels restored from storage - so it would silently overwrite
  // an existing channel. These find a genuinely free slot instead.
  //
  // Both return the slot index, or -1 on failure (bad key, or no free slot).
  int  addGroupChannelFromBase64(const char* name, const char* psk_base64);
  bool removeChannel(int idx);   // refuses slot 0, which is Public
  // hashtag channel: the key is derived from the name, so anyone who knows the
  // name can read the traffic. Encrypted on air, but not secret.
  int  addGroupChannelHashtag(const char* name);
  // generates a fresh random key; psk_base64_out receives it so the UI can show
  // the key for entering on other nodes
  int  addGroupChannelRandom(const char* name, char* psk_base64_out, int out_len);

protected:
  float getAirtimeBudgetFactor() const override;
  int getInterferenceThreshold() const override;
  bool getCADEnabled() const override;
  int calcRxDelay(float score, uint32_t air_time) const override;
  uint32_t getRetransmitDelay(const mesh::Packet *packet) override;
  uint32_t getDirectRetransmitDelay(const mesh::Packet *packet) override;
  uint8_t getExtraAckTransmitCount() const override;
  bool filterRecvFloodPacket(mesh::Packet* packet) override;
  bool allowPacketForward(const mesh::Packet* packet) override;

  void sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis);
  void sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis=0) override;
  void sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis=0) override;

  void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) override;

#ifdef RIFT_VERSION
  // Ties the air-log row to the packet it describes.
  //
  // logRx() runs right after the frame is parsed and before the Dispatcher decides
  // whether to decode it now or hold it, which is the last moment at which "the
  // newest row" is certainly this packet's row. onRecvPacket() then points the
  // annotators back at that row for the whole of the decode, however long the
  // packet was held. Both wrap the base class rather than replacing it.
  void logRx(mesh::Packet* packet, int len, float score) override;
  mesh::DispatcherAction onRecvPacket(mesh::Packet* pkt) override;
#endif

  // The transmit side of the air log. Upstream declares both of these empty, so
  // overriding them costs no divergence - the log was receive-only because nothing
  // here had asked, not because the hooks were missing.
  void logTx(mesh::Packet* packet, int len) override;
  void logTxFail(mesh::Packet* packet, int len) override;

  // getTotalAirTime() is cumulative and outbound_start is private in Dispatcher, so
  // this packet's air time is the delta since the last transmit. logTx() is called
  // immediately after Dispatcher adds to the total, so the delta is exactly this send.
  unsigned long _last_air_total = 0;
  bool isAutoAddEnabled() const override;
  bool shouldAutoAddContactType(uint8_t type) const override;
  bool shouldOverwriteWhenFull() const override;
  uint8_t getAutoAddMaxHops() const override;
  void onContactsFull() override;

  // millis() when a contact was last turned away, 0 if never. Monotonic on purpose:
  // this has to work on a node whose clock was never set, which is the normal state
  // of a standalone RIFT.
  // An explicit flag rather than a zero timestamp as the sentinel: a refusal in the
  // first millisecond after boot would have read as "never happened".
  bool     _contacts_refused = false;
  uint32_t _contacts_refused_at = 0;
#ifdef RIFT_VERSION
  // mutable because shouldAutoAddContactType() is const and is the only place that
  // can see the refusal happen. The alternative was to drop the const, which is a
  // signature MeshCore owns; recording that something was turned away does not make
  // the decision itself any less of a pure question about the table.
  mutable bool     _chat_refused = false;
  mutable uint32_t _chat_refused_logged = 0;
  mutable bool     _chat_ever_logged = false;
#endif
  void onContactOverwrite(const uint8_t* pub_key) override;
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override;
  void onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) override;
  void onContactPathUpdated(const ContactInfo &contact) override;
  ContactInfo* processAck(const uint8_t *data) override;
  void queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt, uint32_t sender_timestamp,
                    const uint8_t *extra, int extra_len, const char *text);

  void onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                     const char *text) override;
  void onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                         const char *text) override;
  void onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const uint8_t *sender_prefix, const char *text) override;
  void onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                            const char *text) override;
  void onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                         const uint8_t *data, size_t data_len) override;

  uint8_t onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                           uint8_t len, uint8_t *reply) override;
  void onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) override;
  void onControlDataRecv(mesh::Packet *packet) override;
  void onRawDataRecv(mesh::Packet *packet) override;
  void onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                   const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) override;

  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override;
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override;
  void onSendTimeout() override;

  // DataStoreHost methods
  bool onContactLoaded(const ContactInfo& contact) override { return addContact(contact); }
  bool getContactForSave(uint32_t idx, ContactInfo& contact) override { return getContactByIdx(idx, contact); }
  bool onChannelLoaded(uint8_t channel_idx, const ChannelDetails& ch) override { return setChannel(channel_idx, ch); }
  bool getChannelForSave(uint8_t channel_idx, ChannelDetails& ch) override { return getChannel(channel_idx, ch); }

  int findFreeChannelSlot();
  int installChannel(int idx, const char* name, const uint8_t* psk, int psk_len);

  // Companion slots only. The RIFT panel's own matching state is deliberately
  // not cleared here: this runs on every companion send, and clearing it there
  // is exactly the cross-talk the separate state exists to remove.
  void clearPendingReqs() {
    pending_login = pending_status = pending_telemetry = pending_discovery = pending_req = 0;
  }

public:
  void savePrefs() {
    _prefs.node_lat = sensors.node_lat;
    _prefs.node_lon = sensors.node_lon;
    _store->savePrefs(_prefs);
  }

#if ENV_INCLUDE_GPS == 1
  void applyGpsPrefs() {
    sensors.setSettingValue("gps", _prefs.gps_enabled ? "1" : "0");
    if (_prefs.gps_interval > 0) {
      char interval_str[12];  // Max: 24 hours = 86400 seconds (5 digits + null)
      sprintf(interval_str, "%u", _prefs.gps_interval);
      sensors.setSettingValue("gps_interval", interval_str);
    }
  }
#endif

  // To check if there is pending work
  bool hasPendingWork() const;

private:
  void writeOKFrame();
  void writeErrFrame(uint8_t err_code);
  void writeDisabledFrame();
  void writeContactRespFrame(uint8_t code, const ContactInfo &contact);
  void updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len);
  void addToOfflineQueue(const uint8_t frame[], int len);
  int getFromOfflineQueue(uint8_t frame[]);
  int getBlobByKey(const uint8_t key[], int key_len, uint8_t dest_buf[]) override { 
    return _store->getBlobByKey(key, key_len, dest_buf);
  }
  bool putBlobByKey(const uint8_t key[], int key_len, const uint8_t src_buf[], int len) override {
    return _store->putBlobByKey(key, key_len, src_buf, len);
  }

  void checkCLIRescueCmd();
  void checkSerialInterface();
  bool isValidClientRepeatFreq(uint32_t f) const;

  // helpers, short-cuts
  void saveChannels() { _store->saveChannels(this); }
  void saveContacts();
  // Record that contacts[] has changed and a write is owed. Every place that used
  // to assign dirty_contacts_expiry calls this instead, so the hard deadline cannot
  // be forgotten at one of them.
  void markContactsDirty();

  DataStore* _store;
  NodePrefs _prefs;
  uint32_t pending_login;
  uint32_t pending_status;
  uint32_t pending_telemetry, pending_discovery;   // pending _TELEMETRY_REQ
  uint32_t pending_req;   // pending _BINARY_REQ

#ifdef RIFT_VERSION
  // Request matching for the on-device repeater panel, kept entirely separate
  // from the five slots above.
  //
  // The panel first reused them, the way the companion handlers do, and that was
  // wrong: every send calls clearPendingReqs(), which zeroes all five. A local
  // status request therefore discarded a phone's outstanding login, telemetry,
  // path discovery or binary request, and a phone's request discarded the
  // panel's - each side reporting a timeout for a reply that had arrived and
  // been dropped on the floor. The release note claimed no arbitration was
  // needed because the panel only observes replies. That is true of the receive
  // path and was never true of the send path.
  //
  // So the panel owns these and touches nothing else. Matching is by the tag the
  // request carried, which BaseChatMesh::sendRequest sets from the clock and the
  // far side reflects back in the first four bytes of its reply - stronger than
  // the key-prefix match the companion still uses for status. A login response
  // carries the server's own timestamp instead, so that one matches on the key.
  uint8_t  rift_pending_kind;      // RIFT_REP_* from ui-rift/RiftRepeater.h
  uint32_t rift_pending_tag;       // status and telemetry
  uint8_t  rift_pending_key[4];    // login
  // The last login sent and when, kept past the wait so a reply that arrives
  // after the timeout can still be recognised. 0 = none outstanding.
  uint8_t  rift_login_key[4];
  uint32_t rift_login_sent_ms;
#endif
  BaseSerialInterface *_serial;
  AbstractUITask* _ui;

  ContactsIterator _iter;
  uint32_t _iter_filter_since;
  uint32_t _most_recent_lastmod;
  uint32_t _active_ble_pin;
  bool _iter_started;
  bool _cli_rescue;
  bool send_unscoped;   // force un-scoped flood (instead of using send_scope)
  char cli_command[80];
  uint8_t app_target_ver;
  uint8_t *sign_data;
  uint32_t sign_data_len;
  unsigned long dirty_contacts_expiry;
  // The hard deadline, measured from the oldest unsaved change rather than the
  // newest. dirty_contacts_expiry alone coalesces a burst, and a burst that never
  // ends - a contact advert every few seconds on a busy mesh - pushed it forward
  // forever, so nothing was written at all. Set on the clean-to-dirty transition
  // only; see markContactsDirty().
  unsigned long dirty_contacts_deadline;

  TransportKey send_scope;

  DiscoveredRepeater discovered[MAX_DISCOVERED_REPEATERS];
  int discovered_count;
  uint32_t discover_tag;        // 0 when no round is open
  unsigned long discover_until;

  bool _rx_ever;
  unsigned long _last_rx_millis;
  uint32_t _rx_count;

  uint8_t cmd_frame[MAX_FRAME_SIZE + 1];
  uint8_t out_frame[MAX_FRAME_SIZE + 1];
  CayenneLPP telemetry;

  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];

    bool isChannelMsg() const;
  };
  int offline_queue_len;
  Frame offline_queue[OFFLINE_QUEUE_SIZE];

  struct AckTableEntry {
    unsigned long msg_sent;
    uint32_t ack;
    // The recipient's identity, not the slot it happened to be sitting in. This
    // was a ContactInfo* into the contacts array, and that array moves:
    // removeContact() shifts every later entry down to close the gap, and
    // allocateContactSlot() returns an existing slot when the table is full and
    // the oldest non-favourite gets overwritten. Either one leaves a stored
    // pointer meaning a different person - contacts A, B, C, a message to B, then
    // A deleted, and B's ACK credits C. It is a wrong identity rather than a
    // freed pointer, since the array itself is fixed, which is why the repair is
    // to store what does not move and look the contact up on arrival.
    //
    // The whole key, not a prefix: a prefix is the thing that collides.
    uint8_t pub_key[PUB_KEY_SIZE];
  };
  #define EXPECTED_ACK_TABLE_SIZE 8
  AckTableEntry expected_ack_table[EXPECTED_ACK_TABLE_SIZE]; // circular table
  int next_ack_idx;

  // Upstream's 16 unless the build says otherwise. RIFT sets 96 from its own
  // environment, because NODES sorts and buckets this table and 16 was thrashing
  // on a mesh of that size. It was set to 96 here for a while, which put +9.4 KB
  // of .bss into every companion build on every board - including STM32WLE5
  // targets with 64 KB of SRAM that nothing in RIFT's CI compiles.
  #ifndef ADVERT_PATH_TABLE_SIZE
    #define ADVERT_PATH_TABLE_SIZE   16
  #endif
  AdvertPath advert_paths[ADVERT_PATH_TABLE_SIZE]; // circular table
  // How many times a live entry has been dropped to make room. Exposed because it
  // is the number that says whether the cache is big enough for the mesh in front of
  // and the alternative to guessing is measuring it in the field.
  uint16_t path_evictions = 0;
};

extern MyMesh the_mesh;
