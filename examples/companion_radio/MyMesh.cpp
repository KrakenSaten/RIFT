#include "MyMesh.h"
#include "CompanionCmdLimits.h"   // one length check ahead of the dispatch chain
#include <helpers/UTF8Helpers.h>   // mesh::validUtf8PrefixLength, for the frame cuts below

#include <Arduino.h> // needed for PlatformIO
#include <Mesh.h>

#ifdef RIFT_VERSION
// RIFT-only. Both headers are standalone, and every call site below is guarded,
// so the other T-Deck builds are untouched by this.
#include "ui-rift/RiftEventLog.h"
#include "ui-rift/RiftRxLog.h"
#include "ui-rift/RiftLogic.h"
#include "ui-rift/RiftRepeater.h"
#include "ui-rift/RiftScopes.h"
#include "ui-rift/RiftScreenDump.h"
#include "ui-rift/RiftClock.h"
#include <helpers/sensors/LPPDataHelpers.h>   // LPPReader, to decode a telemetry reply
#endif
// Channel PSKs are shared between nodes as base64. Declared rather than
// included: base64.hpp defines these without `inline`, so including it here as
// well as in BaseChatMesh.cpp gives duplicate definitions at link time.
unsigned int encode_base64(const unsigned char input[], unsigned int input_length, unsigned char output[]);
unsigned int decode_base64(const unsigned char input[], unsigned int input_length, unsigned char output[]);
unsigned int decode_base64_length(const unsigned char input[], unsigned int input_length);

#define CMD_APP_START                 1
#define CMD_SEND_TXT_MSG              2
#define CMD_SEND_CHANNEL_TXT_MSG      3
#define CMD_GET_CONTACTS              4 // with optional 'since' (for efficient sync)
#define CMD_GET_DEVICE_TIME           5
#define CMD_SET_DEVICE_TIME           6
#define CMD_SEND_SELF_ADVERT          7
#define CMD_SET_ADVERT_NAME           8
#define CMD_ADD_UPDATE_CONTACT        9
#define CMD_SYNC_NEXT_MESSAGE         10
#define CMD_SET_RADIO_PARAMS          11
#define CMD_SET_RADIO_TX_POWER        12
#define CMD_RESET_PATH                13
#define CMD_SET_ADVERT_LATLON         14
#define CMD_REMOVE_CONTACT            15
#define CMD_SHARE_CONTACT             16
#define CMD_EXPORT_CONTACT            17
#define CMD_IMPORT_CONTACT            18
#define CMD_REBOOT                    19
#define CMD_GET_BATT_AND_STORAGE      20   // was CMD_GET_BATTERY_VOLTAGE
#define CMD_SET_TUNING_PARAMS         21
#define CMD_DEVICE_QUERY              22
#define CMD_EXPORT_PRIVATE_KEY        23
#define CMD_IMPORT_PRIVATE_KEY        24
#define CMD_SEND_RAW_DATA             25
#define CMD_SEND_LOGIN                26
#define CMD_SEND_STATUS_REQ           27
#define CMD_HAS_CONNECTION            28
#define CMD_LOGOUT                    29 // 'Disconnect'
#define CMD_GET_CONTACT_BY_KEY        30
#define CMD_GET_CHANNEL               31
#define CMD_SET_CHANNEL               32
#define CMD_SIGN_START                33
#define CMD_SIGN_DATA                 34
#define CMD_SIGN_FINISH               35
#define CMD_SEND_TRACE_PATH           36
#define CMD_SET_DEVICE_PIN            37
#define CMD_SET_OTHER_PARAMS          38
#define CMD_SEND_TELEMETRY_REQ        39  // can deprecate this
#define CMD_GET_CUSTOM_VARS           40
#define CMD_SET_CUSTOM_VAR            41
#define CMD_GET_ADVERT_PATH           42
#define CMD_GET_TUNING_PARAMS         43
// NOTE: CMD range 44..49 parked, potentially for WiFi operations
#define CMD_SEND_BINARY_REQ           50
#define CMD_FACTORY_RESET             51
#define CMD_SEND_PATH_DISCOVERY_REQ   52
#define CMD_SET_FLOOD_SCOPE_KEY       54   // v8+
#define CMD_SEND_CONTROL_DATA         55   // v8+
#define CMD_GET_STATS                 56   // v8+, second byte is stats type
#define CMD_SEND_ANON_REQ             57
#define CMD_SET_AUTOADD_CONFIG        58
#define CMD_GET_AUTOADD_CONFIG        59
#define CMD_GET_ALLOWED_REPEAT_FREQ   60
#define CMD_SET_PATH_HASH_MODE        61
#define CMD_SEND_CHANNEL_DATA         62
#define CMD_SET_DEFAULT_FLOOD_SCOPE   63
#define CMD_GET_DEFAULT_FLOOD_SCOPE   64
#define CMD_SEND_RAW_PACKET           65

// Stats sub-types for CMD_GET_STATS
#define STATS_TYPE_CORE               0
#define STATS_TYPE_RADIO              1
#define STATS_TYPE_PACKETS             2

#define RESP_CODE_OK                  0
#define RESP_CODE_ERR                 1
#define RESP_CODE_CONTACTS_START      2  // first reply to CMD_GET_CONTACTS
#define RESP_CODE_CONTACT             3  // multiple of these (after CMD_GET_CONTACTS)
#define RESP_CODE_END_OF_CONTACTS     4  // last reply to CMD_GET_CONTACTS
#define RESP_CODE_SELF_INFO           5  // reply to CMD_APP_START
#define RESP_CODE_SENT                6  // reply to CMD_SEND_TXT_MSG
#define RESP_CODE_CONTACT_MSG_RECV    7  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CHANNEL_MSG_RECV    8  // a reply to CMD_SYNC_NEXT_MESSAGE (ver < 3)
#define RESP_CODE_CURR_TIME           9  // a reply to CMD_GET_DEVICE_TIME
#define RESP_CODE_NO_MORE_MESSAGES    10 // a reply to CMD_SYNC_NEXT_MESSAGE
#define RESP_CODE_EXPORT_CONTACT      11
#define RESP_CODE_BATT_AND_STORAGE    12 // a reply to a CMD_GET_BATT_AND_STORAGE
#define RESP_CODE_DEVICE_INFO         13 // a reply to CMD_DEVICE_QUERY
#define RESP_CODE_PRIVATE_KEY         14 // a reply to CMD_EXPORT_PRIVATE_KEY
#define RESP_CODE_DISABLED            15
#define RESP_CODE_CONTACT_MSG_RECV_V3 16 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_MSG_RECV_V3 17 // a reply to CMD_SYNC_NEXT_MESSAGE (ver >= 3)
#define RESP_CODE_CHANNEL_INFO        18 // a reply to CMD_GET_CHANNEL
#define RESP_CODE_SIGN_START          19
#define RESP_CODE_SIGNATURE           20
#define RESP_CODE_CUSTOM_VARS         21
#define RESP_CODE_ADVERT_PATH         22
#define RESP_CODE_TUNING_PARAMS       23
#define RESP_CODE_STATS               24   // v8+, second byte is stats type
#define RESP_CODE_AUTOADD_CONFIG      25
#define RESP_ALLOWED_REPEAT_FREQ      26
#define RESP_CODE_CHANNEL_DATA_RECV   27
#define RESP_CODE_DEFAULT_FLOOD_SCOPE 28

#define MAX_CHANNEL_DATA_LENGTH       (MAX_FRAME_SIZE - 9)

#define SEND_TIMEOUT_BASE_MILLIS        500
#define FLOOD_SEND_TIMEOUT_FACTOR       16.0f
#define DIRECT_SEND_PERHOP_FACTOR       6.0f
#define DIRECT_SEND_PERHOP_EXTRA_MILLIS 250
#define LAZY_CONTACTS_WRITE_DELAY       5000
// The longest contacts[] may go unsaved while changes keep arriving. The delay
// above waits for a burst to settle, which is the right thing for a burst that
// ends; a mesh busy enough to re-advert an existing contact every few seconds is
// a burst that does not, and the write was deferred indefinitely.
// 120s matches RIFT_MSGLOG_MAX_UNSAVED_MILLIS, for the same trade: a bounded loss
// window on unexpected power loss, against writing flash more often than the data
// is worth.
#define MAX_CONTACTS_WRITE_DELAY        120000

#define PUBLIC_GROUP_PSK                "izOH6cXN6mrJ5e26oRXNcg=="

// these are _pushed_ to client app at any time
#define PUSH_CODE_ADVERT                0x80
#define PUSH_CODE_PATH_UPDATED          0x81
#define PUSH_CODE_SEND_CONFIRMED        0x82
#define PUSH_CODE_MSG_WAITING           0x83
#define PUSH_CODE_RAW_DATA              0x84
#define PUSH_CODE_LOGIN_SUCCESS         0x85
#define PUSH_CODE_LOGIN_FAIL            0x86
#define PUSH_CODE_STATUS_RESPONSE       0x87
#define PUSH_CODE_LOG_RX_DATA           0x88
#define PUSH_CODE_TRACE_DATA            0x89
#define PUSH_CODE_NEW_ADVERT            0x8A
#define PUSH_CODE_TELEMETRY_RESPONSE    0x8B
#define PUSH_CODE_BINARY_RESPONSE       0x8C
#define PUSH_CODE_PATH_DISCOVERY_RESPONSE 0x8D
#define PUSH_CODE_CONTROL_DATA          0x8E   // v8+
#define PUSH_CODE_CONTACT_DELETED       0x8F // used to notify client app of deleted contact when overwriting oldest
#define PUSH_CODE_CONTACTS_FULL         0x90 // used to notify client app that contacts storage is full

#define ERR_CODE_UNSUPPORTED_CMD        1
#define ERR_CODE_NOT_FOUND              2
#define ERR_CODE_TABLE_FULL             3
#define ERR_CODE_BAD_STATE              4
#define ERR_CODE_FILE_IO_ERROR          5
#define ERR_CODE_ILLEGAL_ARG            6

#define MAX_SIGN_DATA_LEN               (8 * 1024) // 8K

// Auto-add config bitmask
// Bit 0: If set, overwrite oldest non-favourite contact when contacts file is full
// Bits 1-4: these indicate which contact types to auto-add when manual_contact_mode = 0x01
#define AUTO_ADD_OVERWRITE_OLDEST (1 << 0)  // 0x01 - overwrite oldest non-favourite when full
#define AUTO_ADD_CHAT             (1 << 1)  // 0x02 - auto-add Chat (Companion) (ADV_TYPE_CHAT)
#define AUTO_ADD_REPEATER         (1 << 2)  // 0x04 - auto-add Repeater (ADV_TYPE_REPEATER)
#define AUTO_ADD_ROOM_SERVER      (1 << 3)  // 0x08 - auto-add Room Server (ADV_TYPE_ROOM)
#define AUTO_ADD_SENSOR           (1 << 4)  // 0x10 - auto-add Sensor (ADV_TYPE_SENSOR)

void MyMesh::writeOKFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_OK;
  _serial->writeFrame(buf, 1);
}
void MyMesh::writeErrFrame(uint8_t err_code) {
  uint8_t buf[2];
  buf[0] = RESP_CODE_ERR;
  buf[1] = err_code;
  _serial->writeFrame(buf, 2);
}

void MyMesh::writeDisabledFrame() {
  uint8_t buf[1];
  buf[0] = RESP_CODE_DISABLED;
  _serial->writeFrame(buf, 1);
}

void MyMesh::writeContactRespFrame(uint8_t code, const ContactInfo &contact) {
  int i = 0;
  out_frame[i++] = code;
  memcpy(&out_frame[i], contact.id.pub_key, PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  out_frame[i++] = contact.type;
  out_frame[i++] = contact.flags;
  out_frame[i++] = contact.out_path_len;
  memcpy(&out_frame[i], contact.out_path, MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  StrHelper::strzcpy((char *)&out_frame[i], contact.name, 32);
  i += 32;
  memcpy(&out_frame[i], &contact.last_advert_timestamp, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lat, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.gps_lon, 4);
  i += 4;
  memcpy(&out_frame[i], &contact.lastmod, 4);
  i += 4;
  _serial->writeFrame(out_frame, i);
}

void MyMesh::updateContactFromFrame(ContactInfo &contact, uint32_t& last_mod, const uint8_t *frame, int len) {
  int i = 0;
  uint8_t code = frame[i++]; // eg. CMD_ADD_UPDATE_CONTACT
  (void) code;   // read to advance i; RIFT builds with -Wall and would warn
  memcpy(contact.id.pub_key, &frame[i], PUB_KEY_SIZE);
  i += PUB_KEY_SIZE;
  contact.type = frame[i++];
  contact.flags = frame[i++];
  // Validated against the same rule the packet layer uses, rather than stored as
  // sent. This value decides how many bytes of out_path are put on the air, so a
  // companion could otherwise persist a length the radio then acts on.
  // OUT_PATH_UNKNOWN is the legitimate "no path, flood it" value.
  {
    uint8_t pl = frame[i++];
    contact.out_path_len =
        (pl == OUT_PATH_UNKNOWN || mesh::Packet::isValidPathLen(pl)) ? pl : OUT_PATH_UNKNOWN;
  }
  memcpy(contact.out_path, &frame[i], MAX_PATH_SIZE);
  i += MAX_PATH_SIZE;
  // 31 plus a terminator, not 32. ContactInfo::name is char[32] and the rest of
  // the firmware treats it as a C string, so a companion sending a full 32-byte
  // name left it unterminated and every later strlen/strcpy ran past the field
  // into type, flags and out_path_len.
  memcpy(contact.name, &frame[i], 31);
  contact.name[31] = 0;
  i += 32;
  memcpy(&contact.last_advert_timestamp, &frame[i], 4);
  i += 4;
  // Absent GPS means "leave it as it was", which for an update is the previous
  // fix and for a new contact is the zero the caller value-initialised. It used
  // to mean whatever was on the stack: ContactInfo has no constructor, the new
  // contact was declared uninitialised, and a companion that omitted these fields
  // got two words of stack presented as coordinates.
  if (len >= i + 8) { // optional fields
    memcpy(&contact.gps_lat, &frame[i], 4);
    i += 4;
    memcpy(&contact.gps_lon, &frame[i], 4);
    i += 4;
    if (len >= i + 4) {
      memcpy(&last_mod, &frame[i], 4);
    }
  }
}

bool MyMesh::Frame::isChannelMsg() const {
  return buf[0] == RESP_CODE_CHANNEL_MSG_RECV || buf[0] == RESP_CODE_CHANNEL_MSG_RECV_V3 ||
         buf[0] == RESP_CODE_CHANNEL_DATA_RECV;
}

void MyMesh::addToOfflineQueue(const uint8_t frame[], int len) {
  if (offline_queue_len >= OFFLINE_QUEUE_SIZE) {
    MESH_DEBUG_PRINTLN("WARN: offline_queue is full!");
    int pos = 0;
    while (pos < offline_queue_len) {
      if (offline_queue[pos].isChannelMsg()) {
        for (int i = pos; i < offline_queue_len - 1; i++) { // delete oldest channel msg from queue
          offline_queue[i] = offline_queue[i + 1];
        }
        MESH_DEBUG_PRINTLN("INFO: removed oldest channel message from queue.");
        offline_queue[offline_queue_len - 1].len = len;
        memcpy(offline_queue[offline_queue_len - 1].buf, frame, len);
        return;
      }
      pos++;
    }
    MESH_DEBUG_PRINTLN("INFO: no channel messages to remove from queue.");
  } else {
    offline_queue[offline_queue_len].len = len;
    memcpy(offline_queue[offline_queue_len].buf, frame, len);
    offline_queue_len++;
  }
}

int MyMesh::getFromOfflineQueue(uint8_t frame[]) {
  if (offline_queue_len > 0) {         // check offline queue
    size_t len = offline_queue[0].len; // take from top of queue
    memcpy(frame, offline_queue[0].buf, len);

    offline_queue_len--;
    for (int i = 0; i < offline_queue_len; i++) { // delete top item from queue
      offline_queue[i] = offline_queue[i + 1];
    }
    return len;
  }
  return 0; // queue is empty
}

float MyMesh::getAirtimeBudgetFactor() const {
  return _prefs.airtime_factor;
}

int MyMesh::getInterferenceThreshold() const {
  return 0; // disabled for now, until currentRSSI() problem is resolved
}
bool MyMesh::getCADEnabled() const {
  return false; // hardware CAD before TX (disabled by default, until configurable)
}

int MyMesh::calcRxDelay(float score, uint32_t air_time) const {
  if (_prefs.rx_delay_base <= 0.0f) return 0;
  return (int)((pow(_prefs.rx_delay_base, 0.85f - score) - 1.0) * air_time);
}

uint32_t MyMesh::getRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * 0.5f);
  return getRNG()->nextInt(0, 5*t + 1);
}
uint32_t MyMesh::getDirectRetransmitDelay(const mesh::Packet *packet) {
  uint32_t t = (_radio->getEstAirtimeFor(packet->getPathByteLen() + packet->payload_len + 2) * 0.2f);
  return getRNG()->nextInt(0, 5*t + 1);
}

uint8_t MyMesh::getExtraAckTransmitCount() const {
  return _prefs.multi_acks;
}

#ifdef RIFT_VERSION
void MyMesh::logTx(mesh::Packet* packet, int len) {
  unsigned long total = getTotalAirTime();
  unsigned long air = total - _last_air_total;
  _last_air_total = total;
  riftRxLog().addTx(true, (uint32_t) air, packet->header, packet->path_len, len);
  uint8_t pt = packet->getPayloadType();
  if ((pt == PAYLOAD_TYPE_GRP_TXT || pt == PAYLOAD_TYPE_GRP_DATA) && packet->payload_len > 0) {
    riftRxLog().setLastHash(packet->payload[0]);
  }
}

// Names the flood scope a received packet came under, for the air log.
//
// A scoped flood carries two transport codes, and the first is an HMAC of the
// payload under the scope key - so the scope cannot be read off the packet, only
// recognised: compute the code under each key this node holds and see which one
// matches. Two candidates, which is all this node ever sends under: the node
// default, and the channel's own scope when the message was on a channel that has
// one. A code that matches neither is a scope this node is not part of, which is
// worth knowing too, and is shown as "?".
//
// One HMAC-SHA256 per candidate, on a path that has just done an AES decrypt of
// the same payload. Only for packets that carried codes at all.
void MyMesh::riftNoteScope(const mesh::Packet* pkt, const mesh::GroupChannel* channel) {
  if (pkt == NULL || !pkt->hasTransportCodes()) return;   // unscoped: nothing to say

  const char* name = "?";
  TransportKey k;
  memcpy(k.key, _prefs.default_scope_key, sizeof(k.key));
  if (!k.isNull() && k.calcTransportCode(pkt) == pkt->transport_codes[0]) {
    name = _prefs.default_scope_name;
  } else if (channel != NULL) {
    int idx = findChannelIdx(*channel);
    if (idx >= 0) {
      static const uint8_t zeroes[16] = { 0 };
      size_t klen = (memcmp(&channel->secret[16], zeroes, 16) == 0) ? 16 : 32;
      uint32_t fp = riftChannelFingerprint(channel->secret, klen);
      if (riftScopeKeyFor((uint8_t) idx, fp, k.key) && k.calcTransportCode(pkt) == pkt->transport_codes[0]) {
        name = riftScopes().nameFor((uint8_t) idx, fp);
      }
    }
  }
  // Per-channel scopes are stored canonical, with the '#'; the node default is
  // stored as the app sent it, usually without. One form on the screen.
  char shown[RIFT_AIR_SCOPE_MAX];
  if (name == NULL || name[0] == 0) name = "?";
  snprintf(shown, sizeof(shown), "%s%s", (name[0] == '#' || name[0] == '?') ? "" : "#", name);
  riftRxLog().setLastScope(shown);
}

void MyMesh::logTxFail(mesh::Packet* packet, int len) {
  // Deliberately does not resync _last_air_total. The send-timeout path in Dispatcher
  // does not add to the total, so there is nothing to consume - and the CAD-failure
  // path has not transmitted either. Resyncing here would silently charge the next
  // successful send with this one's non-existent air time.
  riftRxLog().addTx(false, 0, packet->header, packet->path_len, len);
  riftLogf("TX FAILED on air: %s", riftPayloadTypeName(riftHeaderPayloadType(packet->header)));
}
#else
void MyMesh::logTx(mesh::Packet* packet, int len) { (void) packet; (void) len; }
void MyMesh::logTxFail(mesh::Packet* packet, int len) { (void) packet; (void) len; }
#endif

#ifdef RIFT_VERSION
void MyMesh::logRx(mesh::Packet* packet, int len, float score) {
  // logRxRaw() created the row a moment ago and nothing has been logged since, so
  // the newest row is this packet's. Recorded here rather than there because that
  // hook is handed the raw bytes and this one is handed the Packet, and the Packet
  // is what the delayed queue holds and what the decode handlers are given.
  (void) len; (void) score;
  riftRxLog().bindPacket(packet);
}

mesh::DispatcherAction MyMesh::onRecvPacket(mesh::Packet* pkt) {
  // The decode runs inside this call, however long the packet waited to get here,
  // so this is the one place that knows which row every annotateLast() below
  // belongs to. Cleared afterwards so anything decoded outside a received packet -
  // a loopback from importContact(), say - falls back to the newest row.
  riftRxLog().beginDecode(pkt);
  mesh::DispatcherAction action = BaseChatMesh::onRecvPacket(pkt);
  riftRxLog().endDecode();
  return action;
}
#endif

void MyMesh::logRxRaw(float snr, float rssi, const uint8_t raw[], int len) {
  // Recorded before the companion-link check below, and deliberately outside it:
  // this is the device's own record of mesh activity, and gating it on a
  // connected app would make it read as silence exactly when the node is
  // standalone. See hasHeardMesh() in the header for what "heard" covers.
  _last_rx_millis = millis();
  _rx_ever = true;
  _rx_count++;

#ifdef RIFT_VERSION
  // Every packet, not only the ones addressed to this node. Six fields copied and
  // nothing formatted: this runs on the packet path, and there is no watchdog on the
  // main loop, so the string work waits until somebody opens the screen.
  //
  // The header is raw[0]. The path length is raw[1] for plain flood and direct
  // packets and raw[5] when the route type carries transport codes - Packet's own
  // layout, and riftRawPathLenIndex is where that rule lives and is tested. This
  // used to read raw[1] for every packet, so a transport-coded one fed a transport
  // byte into the RX log and the tropo detector. Both are read defensively because
  // a runt frame would otherwise index past the buffer.
  uint8_t header = (len > 0) ? raw[0] : 0;
  int pl_idx = riftRawPathLenIndex(header);
  uint8_t path_len = (len > pl_idx) ? raw[pl_idx] : 0;
  static_assert(MAX_PATH_SIZE == 64 && MAX_PACKET_PAYLOAD == 184 && MAX_TRANS_UNIT == 255,
                "Update activity framing checks for changed MeshCore limits");
  static_assert(PUB_KEY_SIZE == 32 && SIGNATURE_SIZE == 64 && CIPHER_MAC_SIZE == 2 && CIPHER_BLOCK_SIZE == 16,
                "Update activity envelope checks for changed MeshCore sizes");
  // Observational only: invalid/unsupported envelopes count as UNKNOWN, but the
  // original bytes still follow exactly the same MeshCore receive/decode path.
  riftRxLog().add(snr, rssi, header, path_len, len, riftActivityRawClass(raw, len));

  // A group packet's first payload byte is the channel hash, sent in clear so
  // receivers can pick which keys to try. The payload starts after the path,
  // which is hash-count times hash-size bytes - Packet's own encoding of
  // path_len. One byte copied; the air log turns it into "ch 3A" when asked.
  uint8_t pt = riftHeaderPayloadType(header);
  if (pt == PAYLOAD_TYPE_GRP_TXT || pt == PAYLOAD_TYPE_GRP_DATA) {
    int pay_idx = pl_idx + 1 + mesh::Packet::pathHashCount(path_len) * mesh::Packet::pathHashSize(path_len);
    if (len > pay_idx) riftRxLog().setLastHash(raw[pay_idx]);
  }

  // Tropo: a mask, a compare and a counter. The transition is noticed by the UI
  // on its own timer, so nothing here formats a string or takes a decision.
  riftTropoStep(&riftTropoState(), (uint32_t) millis(), path_len);
#endif

  if (_serial->isConnected() && len + 3 <= MAX_FRAME_SIZE) {
    int i = 0;
    out_frame[i++] = PUSH_CODE_LOG_RX_DATA;
    out_frame[i++] = (int8_t)(snr * 4);
    out_frame[i++] = (int8_t)(rssi);
    memcpy(&out_frame[i], raw, len);
    i += len;

    _serial->writeFrame(out_frame, i);
  }
}

bool MyMesh::isAutoAddEnabled() const {
  return (_prefs.manual_add_contacts & 1) == 0;
}

#ifdef RIFT_VERSION
bool MyMesh::chatReserveActive() const {
  // Asked with the same arguments the advert path passes, so the row on SYSTEM
  // cannot report a state the decision does not have.
  return !riftShouldStoreContact(RIFT_ADV_CHAT, getNumContacts(), getContactsCapacity());
}
#endif

bool MyMesh::shouldAutoAddContactType(uint8_t contact_type) const {
#ifdef RIFT_VERSION
  // Ahead of the auto-add preferences, because it answers a different question.
  // Those say which kinds of node this operator wants stored; this says what is
  // left to store them in. A preference for chat nodes cannot be honoured once
  // there is no room for the repeaters that carry them, so the reserve wins - and
  // it has to be checked before the early return above, which grants everything.
  //
  // Which types are kept is riftShouldStoreContact's business, not this function's:
  // it is half the rule, and splitting it across two files is how the two halves
  // start disagreeing. UITask.cpp static_asserts RIFT_ADV_* against ADV_TYPE_*.
  if (!riftShouldStoreContact(contact_type, getNumContacts(), getContactsCapacity())) {
    // Recorded and said, for the reason onContactsFull() sets out at length: a
    // device that quietly stops accepting nodes looks like a radio fault. The
    // difference here is that it is not a fault at all - the table is doing what
    // it was asked to - so it has to be even easier to find out about.
    _chat_refused = true;

    // One line an hour. The caller is the advert path, and on a busy mesh past the
    // cap this fires every few seconds; the event log holds 128 lines.
    uint32_t now = (uint32_t) millis();
    if (!_chat_ever_logged || (uint32_t) (now - _chat_refused_logged) > 3600000u) {
      riftLogf("chat reserve: %d/%d, repeaters and rooms only",
               getNumContacts(), getContactsCapacity());
      _chat_refused_logged = now;
      _chat_ever_logged = true;
    }
    return false;
  }
#endif

  if ((_prefs.manual_add_contacts & 1) == 0) {
    return true;
  }

  uint8_t type_bit = 0;
  switch (contact_type) {
    case ADV_TYPE_CHAT:
      type_bit = AUTO_ADD_CHAT;
      break;
    case ADV_TYPE_REPEATER:
      type_bit = AUTO_ADD_REPEATER;
      break;
    case ADV_TYPE_ROOM:
      type_bit = AUTO_ADD_ROOM_SERVER;
      break;
    case ADV_TYPE_SENSOR:
      type_bit = AUTO_ADD_SENSOR;
      break;
    default:
      return false;  // Unknown type, don't auto-add
  }

  return (_prefs.autoadd_config & type_bit) != 0;
}

bool MyMesh::shouldOverwriteWhenFull() const {
  return (_prefs.autoadd_config & AUTO_ADD_OVERWRITE_OLDEST) != 0;
}

uint8_t MyMesh::getAutoAddMaxHops() const {
  return _prefs.autoadd_max_hops;
}

void MyMesh::onContactOverwrite(const uint8_t* pub_key) {
    _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE); // delete from storage
  if (_serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACT_DELETED;
    memcpy(&out_frame[1], pub_key, PUB_KEY_SIZE);
    _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
  }
}

void MyMesh::onContactsFull() {
  // Recorded first and unconditionally. This used to tell a companion app and nothing
  // else, so a standalone device stopped accepting nodes in complete silence - and the
  // symptom is an unchanging NODES screen, which reads as a radio, antenna or network
  // fault rather than as a table with no room. Third time this pattern has been found
  // here: notify() gated on isConnected, hasConnection() taken to mean "on the mesh",
  // and now this.
  _contacts_refused = true;
  _contacts_refused_at = (uint32_t) millis();

#ifdef RIFT_VERSION
  // Rate limited to one line an hour. The caller is the advert path, so on a busy mesh
  // with a full table this fires every few seconds, and a 128-line log would hold
  // nothing else within a minute. One line is enough to be found; a thousand is fewer.
  static uint32_t last_logged = 0;
  static bool ever_logged = false;
  uint32_t now = (uint32_t) millis();
  if (!ever_logged || now - last_logged >= 3600000u) {
    ever_logged = true;
    last_logged = now;
    riftLogf("CONTACTS FULL at %d - new nodes refused", getNumContacts());
  }
#endif

  if (_serial->isConnected()) {
    out_frame[0] = PUSH_CODE_CONTACTS_FULL;
    _serial->writeFrame(out_frame, 1);
  }
}

void MyMesh::onDiscoveredContact(ContactInfo &contact, bool is_new, uint8_t path_len, const uint8_t* path) {
#ifdef RIFT_VERSION
  // Logged before anything else and regardless of whether a companion is attached:
  // a received advert is the most frequent evidence that this radio is hearing the
  // mesh at all, and it was the obvious thing missing from the first version of the
  // log - which recorded only the adverts this node sent itself.
  riftLogf("%s %s %s %dh", is_new ? "NEW" : "adv", riftAdvertTypeName(contact.type),
           contact.name, (int) mesh::Packet::pathHashCount(path_len));
  riftRxLog().annotateLast(RIFT_AIR_K_ADVERT, contact.name, is_new ? "new" : NULL);

  // The sender's clock against ours, one sample per node; when enough of them
  // agree that we are off by more than the margin, the clock is stepped. See
  // RiftClock.h for why a standalone node comes up late after a flash and has
  // nothing else to correct it. A GPS fix outranks the mesh: the location
  // provider sets the clock itself.
  {
    uint32_t ours = getRTCClock()->getCurrentTime();
    uint32_t now_ms = (uint32_t) millis();
    RiftClockSync& cs = riftClockState();
    if (riftClockNote(&cs, contact.id.pub_key, contact.last_advert_timestamp, ours, now_ms)) {
      int32_t median = 0;
      int agree = 0;
      riftClockConsensus(&cs, now_ms, &median, &agree);
      LocationProvider* gps = sensors.getLocationProvider();
      bool gps_fix = (gps != NULL && gps->isValid());
      if (!gps_fix && riftClockShouldStep(agree, median)) {
        riftSetClock((uint32_t) ((int64_t) ours + median));   // corrects the samples
        riftClockStepped(&cs, median, now_ms);                 // records that it was the mesh
        riftLogf("clock %s%lds from mesh, %d nodes agree", median < 0 ? "" : "+",
                 (long) median, agree);
      }
    }
  }
#endif
  if (_serial->isConnected()) {
    if (is_new) {
      writeContactRespFrame(PUSH_CODE_NEW_ADVERT, contact);
    } else {
      out_frame[0] = PUSH_CODE_ADVERT;
      memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
      _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE);
    }
  } else {
#ifdef DISPLAY_CLASS
    if (_ui) _ui->notify(UIEventType::newContactMessage);
#endif
  }

  // add inbound-path to mem cache
  if (path && mesh::Packet::isValidPathLen(path_len)) {
    // Three steps in order, because collapsing them into one scan is what broke it.
    // The old loop tracked "oldest by recv_timestamp" while looking for a match, and
    // with the RTC unset every timestamp is 0: the first slot won on 0 < 0xFFFFFFFF
    // and no later slot could beat it on 0 < 0, so every advert landed in slot 0 and
    // overwrote the one before it. The cache held one node however many were heard -
    // on exactly the standalone node this table exists to serve.
    AdvertPath* p = NULL;

    // 1. already known: update in place
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE && p == NULL; i++) {
      if (advert_paths[i].valid &&
          memcmp(advert_paths[i].pubkey_prefix, contact.id.pub_key,
                 sizeof(AdvertPath::pubkey_prefix)) == 0) {
        p = &advert_paths[i];
      }
    }
    // 2. an unused slot, before anything is evicted
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE && p == NULL; i++) {
      if (!advert_paths[i].valid) p = &advert_paths[i];
    }
    // 3. full: drop the one heard longest ago, by monotonic time
    if (p == NULL) {
      uint32_t now = millis();
      uint32_t worst = 0;
      p = &advert_paths[0];
      for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
        uint32_t age = now - advert_paths[i].recv_millis;   // unsigned: wrap-safe
        if (age >= worst) { worst = age; p = &advert_paths[i]; }
      }
      path_evictions++;
    }

    memcpy(p->pubkey_prefix, contact.id.pub_key, sizeof(p->pubkey_prefix));
    StrHelper::strncpy(p->name, contact.name, sizeof(p->name));
    p->recv_timestamp = getRTCClock()->getCurrentTime();
    p->recv_millis = millis();
    p->valid = true;
    p->confirmed = false;   // a new path, until something comes back through it
    p->path_len = mesh::Packet::copyPath(p->path, path, path_len);
  }


  if (!is_new) markContactsDirty(); // only schedule lazy write for contacts that are in contacts[]
}

int MyMesh::getPathCacheSize() const { return ADVERT_PATH_TABLE_SIZE; }

int MyMesh::getPathCacheUsed() const {
  int used = 0;
  for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) if (advert_paths[i].valid) used++;
  return used;
}

// Recency is monotonic. Sorting on recv_timestamp was wrong for the reason the
// eviction was wrong: on a node whose RTC was never set every entry carries 0, so the
// order was arbitrary - and if the clock is later set, or steps, the order changes
// without any advert having arrived.
//
// This also no longer reorders the cache. qsort on advert_paths mutated shared state
// because a screen wanted sorted output; the copy the caller asked for is the thing
// that gets sorted. An insertion sort over sixteen entries is a few hundred
// comparisons at worst and is easier to be sure of than a comparator contract.
#ifdef RIFT_VERSION
// Both identity sets, deduplicated. The rule is riftResolveStep() in RiftLogic.h, so
// it has tests without a mesh; this is only the traversal.
int MyMesh::resolvePathHash(const uint8_t* hash, uint8_t hash_len,
                            char* out_name, size_t name_len) {
  if (hash == NULL || hash_len == 0) return RIFT_RESOLVE_NONE;
  if (hash_len > RIFT_RESOLVE_DEDUP_LEN) hash_len = RIFT_RESOLVE_DEDUP_LEN;

  RiftHashResolve r;
  riftResolveBegin(&r);
  char found[32];
  found[0] = 0;

  // Stored contacts first: the larger set by an order of magnitude, and the one the
  // screen could not see.
  ContactsIterator it = startContactsIterator();
  ContactInfo c;
  while (it.hasNext(this, c)) {
    if (c.name[0] == 0) continue;                        // reserved anon slot
    if (riftResolveStep(&r, hash, hash_len, c.id.pub_key)) {
      StrHelper::strncpy(found, c.name, sizeof(found));
    }
  }

  // Then the recent advert cache, which holds nodes heard but never added as contacts
  // - with auto-add on that is unusual, but a hop limit or a full table leaves entries
  // here and nowhere else.
  for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
    if (!advert_paths[i].valid) continue;
    if (riftResolveStep(&r, hash, hash_len, advert_paths[i].pubkey_prefix)) {
      StrHelper::strncpy(found, advert_paths[i].name, sizeof(found));
    }
  }

  int result = riftResolveResult(&r);
  if (result == RIFT_RESOLVE_UNIQUE && out_name != NULL && name_len > 0) {
    StrHelper::strncpy(out_name, found, name_len);
  }
  return result;
}

// Match a response against the repeater panel's own pending request.
//
// Reads only, decides only, and clears only the panel's state. It runs ahead of
// the companion chain in onContactResponse and returns whether it matched purely
// for the log; the caller ignores it and carries on, so a phone attached to the
// same radio sees precisely what it saw before this existed.
bool MyMesh::riftMatchResponse(const ContactInfo& contact, const uint8_t* data,
                              uint8_t len, uint32_t tag) {
  // A login answered after the wait gave up. Seen on the device: LOGIN sent to a
  // room seven hops out, "no answer" at twelve seconds, the reply - riding on
  // the path return - at twenty-eight. The server had admitted us and began
  // pushing posts, while the screen still said no answer and Enter kept asking
  // for the password. So a reply from the node the last login went to, in the
  // shape of a login OK, is taken while nothing else is outstanding and the
  // login is recent. Only OK: a late refusal changes nothing the timeout did
  // not already say.
  if (rift_pending_kind == RIFT_REP_IDLE && rift_login_sent_ms != 0
      && memcmp(rift_login_key, contact.id.pub_key, 4) == 0
      && (uint32_t) millis() - rift_login_sent_ms < 300000u) {
    if (len >= 13 && data[4] == RESP_SERVER_LOGIN_OK) {
      rift_login_sent_ms = 0;
      riftRepeater().onLogin(contact.id.pub_key, true, data[6], data[7], data[12]);
      riftLogf("LOGIN ok from %s (late)", contact.name);
      return true;
    }
    if (len >= 6 && memcmp(&data[4], "OK", 2) == 0) {
      rift_login_sent_ms = 0;
      riftRepeater().onLogin(contact.id.pub_key, true, 0, 0, 0);
      riftLogf("LOGIN ok from %s (late)", contact.name);
      return true;
    }
  }
  if (rift_pending_kind == RIFT_REP_IDLE) return false;

  if (rift_pending_kind == RIFT_REP_LOGIN) {
    // A login reply carries the server's own timestamp, not our tag, so this is
    // the one case that has to match on the key.
    if (memcmp(rift_pending_key, contact.id.pub_key, 4) != 0) return false;
    rift_pending_kind = RIFT_REP_IDLE;
    rift_login_sent_ms = 0;   // answered in time; nothing for the late path to take

    // The two shapes upstream accepts, each stating the length it reads. Parsed
    // here rather than shared with the companion branch below, because sharing
    // would mean depending on that branch having matched - which is exactly the
    // coupling being removed.
    if (len >= 13 && data[4] == RESP_SERVER_LOGIN_OK) {
      riftRepeater().onLogin(contact.id.pub_key, true, data[6], data[7], data[12]);
    } else if (len >= 6 && memcmp(&data[4], "OK", 2) == 0) {
      // legacy repeater: no permissions in the reply, so admin is not claimed
      riftRepeater().onLogin(contact.id.pub_key, true, 0, 0, 0);
    } else {
      riftRepeater().onLogin(contact.id.pub_key, false, 0, 0, 0);
    }
    return true;
  }

  if (tag != rift_pending_tag || len <= 4) return false;

  if (rift_pending_kind == RIFT_REP_STATUS) {
    rift_pending_kind = RIFT_REP_IDLE;
    riftRepeater().onStatus(contact.id.pub_key, data, len);   // tag included: the decoder owns the offset
    return true;
  }

  if (rift_pending_kind == RIFT_REP_REGIONS) {
    rift_pending_kind = RIFT_REP_IDLE;
    // {tag:4}{repeater clock:4}{comma-separated names}. Bounded and terminated
    // here rather than trusting the sender to have done either.
    if (len <= 8) { riftRepeater().onRegions(contact.id.pub_key, NULL); return true; }
    char names[96];
    int n = len - 8;
    if (n > (int) sizeof(names) - 1) n = (int) sizeof(names) - 1;
    memcpy(names, &data[8], (size_t) n);
    names[n] = 0;
    riftRepeater().onRegions(contact.id.pub_key, names);
    return true;
  }

  if (rift_pending_kind == RIFT_REP_TELEMETRY) {
    rift_pending_kind = RIFT_REP_IDLE;
    // Cayenne LPP, walked with the same reader the sensors screen uses rather
    // than a second parser for the same format. Decoded here rather than stored
    // raw because the render path would otherwise re-parse it every frame.
    riftRepeater().beginTelemetry();
    LPPReader reader(&data[4], (uint8_t) (len - 4));
    uint8_t lpp_ch, lpp_type;
    while (reader.readHeader(lpp_ch, lpp_type)) {
      float v = 0;
      bool got = false;
      switch (lpp_type) {
        case LPP_VOLTAGE:             got = reader.readVoltage(v); break;
        case LPP_CURRENT:             got = reader.readCurrent(v); break;
        case LPP_POWER:               got = reader.readPower(v); break;
        case LPP_TEMPERATURE:         got = reader.readTemperature(v); break;
        case LPP_BAROMETRIC_PRESSURE: got = reader.readPressure(v); break;
        case LPP_RELATIVE_HUMIDITY:   got = reader.readRelativeHumidity(v); break;
        case LPP_ALTITUDE:            got = reader.readAltitude(v); break;
        default:
          // Unknown type: skipData knows its width, so the walk stays in step
          // instead of stopping at the first thing we do not render.
          reader.skipData(lpp_type);
          break;
      }
      if (got) riftRepeater().addTelemetry(lpp_ch, lpp_type, v);
    }
    riftRepeater().endTelemetry(contact.id.pub_key);
    return true;
  }

  return false;
}

// ---- repeater control, issued by the device rather than by a phone ----------
//
// Each of these is the body of the matching companion command handler with the
// serial frame taken off the end. clearPendingReqs() first, then set the one
// pending slot, exactly as the handler does: the reply then matches in
// onContactResponse through code that is already proven, and the companion app
// still receives its push frame from there as before.

bool MyMesh::riftLogin(const ContactInfo& contact, const char* password, uint32_t& est_timeout) {
  if (password == NULL) return false;
  int result = sendLogin(contact, password, est_timeout);
  if (result == MSG_SEND_FAILED) return false;
  // No clearPendingReqs() and no companion slot: see rift_pending_kind.
  rift_pending_kind = RIFT_REP_LOGIN;
  rift_pending_tag = 0;
  memcpy(rift_pending_key, contact.id.pub_key, 4);
  memcpy(rift_login_key, contact.id.pub_key, 4);
  rift_login_sent_ms = (uint32_t) millis();
  if (rift_login_sent_ms == 0) rift_login_sent_ms = 1;   // 0 means "no login outstanding"
  riftRepeater().beginPending(RIFT_REP_LOGIN, est_timeout);
  // Deliberately no password in this line, or in any other.
  riftLogf("LOGIN sent to %s", contact.name);
  return true;
}

bool MyMesh::riftStatusReq(const ContactInfo& contact, uint32_t& est_timeout) {
  uint32_t tag;
  int result = sendRequest(contact, REQ_TYPE_GET_STATUS, tag, est_timeout);
  if (result == MSG_SEND_FAILED) return false;
  // Matched on the tag, which the far side reflects in the first four bytes of
  // its reply. The companion path still matches status on the key prefix and its
  // own comment calls that legacy; there is no reason to inherit it here, and
  // the tag distinguishes two requests to the same node where the key cannot.
  rift_pending_kind = RIFT_REP_STATUS;
  rift_pending_tag = tag;
  riftRepeater().beginPending(RIFT_REP_STATUS, est_timeout);
  return true;
}

bool MyMesh::riftTelemetryReq(const ContactInfo& contact, uint32_t& est_timeout) {
  uint32_t tag;
  int result = sendRequest(contact, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
  if (result == MSG_SEND_FAILED) return false;
  rift_pending_kind = RIFT_REP_TELEMETRY;
  rift_pending_tag = tag;
  riftRepeater().beginPending(RIFT_REP_TELEMETRY, est_timeout);
  return true;
}

bool MyMesh::riftRegionsReq(const ContactInfo& contact, uint32_t& est_timeout) {
  // {req_type}{reply_path_len}{reply_path...}. sendAnonReq prefixes the tag, and
  // the repeater reads the type at data[4].
  //
  // The reply path is our route to the repeater reversed, so its answer comes
  // back through the same hops. This used to send a length of zero, on the
  // reading that zero meant "back the way it came"; the responder reads zero as
  // a direct path of no hops and answers zero-hop, so only repeaters in direct
  // range ever answered and everything routed reported a timeout. The far side
  // requires a directly routed request, so a contact with no route cannot be
  // asked at all - riftReversePath refuses OUT_PATH_UNKNOWN and this returns
  // false rather than sending something the repeater will not answer.
  uint8_t req[2 + MAX_PATH_SIZE];
  req[0] = 0x01;   // ANON_REQ_TYPE_REGIONS, as simple_repeater defines it
  int path_bytes = riftReversePath(contact.out_path, contact.out_path_len, &req[2]);
  if (path_bytes < 0) return false;
  req[1] = contact.out_path_len;   // same encoding, same hash size and count

  uint32_t tag;
  int result = sendAnonReq(contact, req, (uint8_t) (2 + path_bytes), tag, est_timeout);
  if (result == MSG_SEND_FAILED) return false;
  rift_pending_kind = RIFT_REP_REGIONS;
  rift_pending_tag = tag;
  riftRepeater().beginPending(RIFT_REP_REGIONS, est_timeout);
  riftLogf("regions asked of %s", contact.name);
  return true;
}

bool MyMesh::riftCliCommand(const ContactInfo& contact, const char* text, uint32_t& est_timeout) {
  if (text == NULL || *text == 0) return false;
  // The node's own clock, not a caller-supplied timestamp: the companion path
  // notes that an app timestamp trips the replay protection on the far side.
  uint32_t ts = getRTCClock()->getCurrentTimeUnique();
  int result = sendCommandData(contact, ts, 0, text, est_timeout);
  if (result == MSG_SEND_FAILED) return false;
  // No pending slot to set: a CLI answer arrives as command data, not as a
  // response, so onCommandDataRecv matches it by sender and nothing else.
  riftRepeater().noteCliSent(text);
  riftRepeater().beginPending(RIFT_REP_CLI, est_timeout);

  // The verb only. The repeater CLI includes `password <new>`, so logging the
  // whole line would put somebody else's repeater password into the event log -
  // which is scrollback, drawn on screen long after the command was typed. The
  // panel echoes the full line where it was entered; the log gets the verb.
  char verb[16];
  size_t vn = 0;
  while (vn + 1 < sizeof(verb) && text[vn] && text[vn] != ' ') { verb[vn] = text[vn]; vn++; }
  verb[vn] = 0;
  riftLogf("CLI %s: %s%s", contact.name, verb, text[vn] ? " ..." : "");
  return true;
}

void MyMesh::riftSavePending() {
  if (dirty_contacts_expiry) {
    saveContacts();
    dirty_contacts_expiry = 0;
  }
}

bool MyMesh::riftFactoryReset() {
  // Serial goes down first, which is the companion path's reasoning and applies
  // here for a second reason. There it is that a phone app reconnects during the
  // format and can write contacts back into a filesystem that was just emptied.
  // Here the link is also how this session is being watched over USB, and a host
  // that keeps writing frames into a formatting filesystem is the same hazard
  // wearing different clothes.
  if (_serial) _serial->disable();
  return _store->formatFileSystem();
}
#endif

int MyMesh::getRecentlyHeard(AdvertPath dest[], int max_num) {
  if (dest == NULL || max_num <= 0) return 0;
  if (max_num > ADVERT_PATH_TABLE_SIZE) max_num = ADVERT_PATH_TABLE_SIZE;

  uint32_t now = millis();
  int n = 0;
  for (int i = 0; i < ADVERT_PATH_TABLE_SIZE && n < max_num; i++) {
    if (!advert_paths[i].valid) continue;

    // insert by elapsed-since-now, smallest first. Unsigned subtraction, so this is
    // correct across the millis wrap where comparing the stamps directly is not.
    uint32_t age = now - advert_paths[i].recv_millis;
    int at = n;
    while (at > 0 && (now - dest[at - 1].recv_millis) > age) {
      dest[at] = dest[at - 1];
      at--;
    }
    dest[at] = advert_paths[i];
    n++;
  }

  // The rest is cleared rather than left as whatever the caller's array held. Callers
  // are written to stop at the first invalid entry, and a stale one here would read as
  // a node that is still around.
  // Zeroed so a caller that trusts max_num does not read a stale entry, which is
  // what made returning the wrong count survivable rather than correct.
  for (int i = n; i < max_num; i++) {
    memset(&dest[i], 0, sizeof(dest[i]));
  }
  // How many were actually found, not how many were asked for. Returning max_num
  // meant an empty cache reported the full request; every caller happened to survive
  // it - RIFT filters on .valid afterwards and the other two UIs ignore the return
  // entirely - so the contract was wrong without anything being visibly broken.
  return n;
}

void MyMesh::markPathConfirmed(const uint8_t* pubkey, int len) {
  if (pubkey == NULL || len <= 0) return;
  if (len > (int) sizeof(AdvertPath::pubkey_prefix)) len = sizeof(AdvertPath::pubkey_prefix);
  for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
    if (advert_paths[i].valid && memcmp(advert_paths[i].pubkey_prefix, pubkey, (size_t) len) == 0) {
      advert_paths[i].confirmed = true;
    }
  }
}

void MyMesh::onContactPathUpdated(const ContactInfo &contact) {
#ifdef RIFT_VERSION
  // A route changing is the difference between a DM that lands and one that does
  // not, and nothing on screen said it had happened.
  // The hop count, not the raw path_len: bits 6-7 of that byte are the hash
  // size, so a five-hop route with two-byte hashes logged as "69 hop".
  riftLogf("path %s now %d hop", contact.name, (int) mesh::Packet::pathHashCount(contact.out_path_len));
  // Kept as well as logged. That line scrolls out of a 128-entry ring long before
  // anyone asks the question a change actually raises - has the way to this node been
  // moving, or has it been steady? - and one line could not answer it anyway. The
  // node card reads the last few. note() drops a repeat of the same hop count,
  // because this hook fires on a route being re-confirmed unchanged too.
  riftRoutes().note(contact.id.pub_key,
                    (uint8_t) mesh::Packet::pathHashCount(contact.out_path_len),
                    (uint32_t) millis());
  // A path return is the route being seen to work in one direction at least.
  markPathConfirmed(contact.id.pub_key, sizeof(AdvertPath::pubkey_prefix));
  {
    char hops[12];
    snprintf(hops, sizeof(hops), "%d hop", (int) mesh::Packet::pathHashCount(contact.out_path_len));
    riftRxLog().annotateLast(RIFT_AIR_K_PATH, contact.name, hops);
  }
#endif
  out_frame[0] = PUSH_CODE_PATH_UPDATED;
  memcpy(&out_frame[1], contact.id.pub_key, PUB_KEY_SIZE);
  _serial->writeFrame(out_frame, 1 + PUB_KEY_SIZE); // NOTE: app may not be connected

  markContactsDirty();
}

int MyMesh::sendTextTo(ContactInfo* recipient, const char* text, uint32_t& expected_ack, uint32_t& est_timeout) {
  expected_ack = 0;
  est_timeout = 0;
  if (recipient == NULL) return MSG_SEND_FAILED;

  // use our own RTC rather than an externally supplied timestamp, to avoid
  // tripping replay protection (see CMD_SEND_TXT_MSG handler)
  int result = sendMessage(*recipient, getRTCClock()->getCurrentTimeUnique(), 0, text, expected_ack, est_timeout);

  if (result != MSG_SEND_FAILED && expected_ack) {
    expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis(); // add to circular table
    expected_ack_table[next_ack_idx].ack = expected_ack;
    memcpy(expected_ack_table[next_ack_idx].pub_key, recipient->id.pub_key, PUB_KEY_SIZE);
    next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
  }
  return result;
}

// find a slot with no channel in it, or -1 if all are taken
// Deleting a channel is clearing its slot: findFreeChannelSlot() looks for an
// empty name, and every RIFT screen that walks the channels skips those, so the
// slot disappears from the picker and the strip and is reused by the next add.
//
// Slot 0 is Public and is refused. It is the only channel a fresh node can talk
// on, and deleting it would leave the device with nothing to send to and no
// obvious way back.
bool MyMesh::removeChannel(int idx) {
  if (idx <= 0 || idx >= MAX_GROUP_CHANNELS) return false;

  ChannelDetails existing;
  if (!getChannel(idx, existing) || existing.name[0] == 0) return false;

  ChannelDetails blank;
  memset(&blank, 0, sizeof(blank));
  if (!setChannel(idx, blank)) return false;

  saveChannels();
  return true;
}

int MyMesh::findFreeChannelSlot() {
  for (int i = 0; i < MAX_GROUP_CHANNELS; i++) {
    ChannelDetails existing;
    if (!getChannel(i, existing) || existing.name[0] == 0) return i;
  }
  return -1;
}

int MyMesh::installChannel(int idx, const char* name, const uint8_t* psk, int psk_len) {
  if (idx < 0 || (psk_len != 16 && psk_len != 32)) return -1;

  ChannelDetails ch;
  memset(&ch, 0, sizeof(ch));
  StrHelper::strncpy(ch.name, name, sizeof(ch.name));
  memcpy(ch.channel.secret, psk, psk_len);   // setChannel() derives the hash

  if (!setChannel(idx, ch)) return -1;
  saveChannels();
  return idx;
}

int MyMesh::addGroupChannelFromBase64(const char* name, const char* psk_base64) {
  uint8_t psk[32];
  memset(psk, 0, sizeof(psk));

  // decode_base64() is not given an output length, so it cannot bound its own
  // writes - checking the result afterwards is checking after the damage. The
  // key field accepts up to 67 characters, which decodes to 50 bytes and runs 18
  // bytes past psk[]. Size it first; the library provides exactly that call.
  unsigned int in_len = strlen(psk_base64);
  unsigned int want = decode_base64_length((const unsigned char *) psk_base64, in_len);
  if (want != 16 && want != 32) return -1;   // MeshCore only accepts 128/256-bit

  unsigned int len = decode_base64((const unsigned char *) psk_base64, in_len, psk);
  if (len != want) return -1;   // the two disagreeing means malformed input

  // Bounding the write is not the same as accepting only well-formed input. The
  // decoder stops at the first character outside the alphabet, so "<22 good
  // chars>garbage" decoded to a valid-looking 16 bytes and installed a key the
  // user never typed - silently, and with no way to notice until messages failed
  // to decrypt. Re-encoding and comparing rejects anything that is not the
  // canonical spelling of the bytes we just produced.
  unsigned char canonical[64];
  unsigned int canon_len = encode_base64(psk, len, canonical);
  if (canon_len >= sizeof(canonical)) return -1;

  bool exact = (in_len == canon_len)
               && memcmp(canonical, psk_base64, in_len) == 0;

  // also accept the unpadded spelling, which other tools produce
  unsigned int unpadded = canon_len;
  while (unpadded > 0 && canonical[unpadded - 1] == '=') unpadded--;
  bool without_padding = (in_len == unpadded)
                         && memcmp(canonical, psk_base64, in_len) == 0;

  if (!exact && !without_padding) return -1;

  return installChannel(findFreeChannelSlot(), name, psk, (int) len);
}

int MyMesh::addGroupChannelHashtag(const char* name) {
  // Key is the first 16 bytes of sha256 over the channel name *including* the
  // leading '#' - see docs/companion_protocol.md, which gives the test vector
  // "#test" -> 9cd8fcf22a47333b591d96a2b848b73f (verified against this code).
  // Same idea as TransportKeyStore::getAutoKeyFor() for hashtag regions.
  // The key is sha256 over the normalised name, and ChannelDetails::name is the
  // same 32 bytes this buffer is, so a name that only fits without the '#' would
  // silently key a different channel from the one that was typed. Refuse it.
  char full[32];
  size_t needed = strlen(name) + (name[0] == '#' ? 0 : 1);
  if (needed >= sizeof(full)) return -1;

  if (name[0] == '#') {
    StrHelper::strncpy(full, name, sizeof(full));
  } else {
    full[0] = '#';
    StrHelper::strncpy(&full[1], name, sizeof(full) - 1);
  }

  uint8_t psk[16];
  mesh::Utils::sha256(psk, sizeof(psk), (const uint8_t *) full, strlen(full));

  return installChannel(findFreeChannelSlot(), full, psk, sizeof(psk));
}

int MyMesh::addGroupChannelRandom(const char* name, char* psk_base64_out, int out_len) {
  uint8_t psk[16];   // 128-bit, matching what the companion app writes
  getRNG()->random(psk, sizeof(psk));

  int idx = installChannel(findFreeChannelSlot(), name, psk, sizeof(psk));
  if (idx < 0) return -1;

  if (psk_base64_out != NULL && out_len > 0) {
    unsigned char enc[32];
    int n = encode_base64(psk, sizeof(psk), enc);
    if (n >= out_len) n = out_len - 1;
    memcpy(psk_base64_out, enc, n);
    psk_base64_out[n] = 0;
  }
  return idx;
}

#ifdef RIFT_VERSION
void MyMesh::riftSetClock(uint32_t secs) {
  const uint32_t was = getRTCClock()->getCurrentTime();
  getRTCClock()->setCurrentTime(secs);
  // Signed, and computed in 64 bits first: the correction that matters most is a
  // large one - the clock this was written for was thirteen hours out.
  const int32_t by = (int32_t) ((int64_t) secs - (int64_t) was);
  const int n = riftClockAdjusted(&riftClockState(), by);
  // Only when it did something. A set that corrected nothing is the ordinary case -
  // no adverts heard yet - and would otherwise be a line on every boot.
  if (n > 0) {
    riftLogf("clock %s%lds, %d samples moved with it", by < 0 ? "" : "+", (long) by, n);
  }
}
#endif   // RIFT_VERSION

ContactInfo*  MyMesh::processAck(const uint8_t *data) {
  // see if matches any in a table
  for (int i = 0; i < EXPECTED_ACK_TABLE_SIZE; i++) {
    // An ack of 0 is an empty slot, or one already answered - the clear at the
    // bottom of this loop sets it. It is not a hash anyone is waiting for, and
    // matching it handed an incoming zero crc whatever identity the slot held.
    if (expected_ack_table[i].ack == 0) continue;
    if (memcmp(data, &expected_ack_table[i].ack, 4) == 0) { // got an ACK from recipient
      out_frame[0] = PUSH_CODE_SEND_CONFIRMED;
      memcpy(&out_frame[1], data, 4);
      uint32_t trip_time = _ms->getMillis() - expected_ack_table[i].msg_sent;
      memcpy(&out_frame[5], &trip_time, 4);
      _serial->writeFrame(out_frame, 9);

      if (_ui) {
        uint32_t ack_hash;
        memcpy(&ack_hash, data, 4);
        _ui->msgDelivered(ack_hash, trip_time);
      }
      // Looked up now, from the identity the entry stored, rather than trusted
      // from a pointer taken when the message was sent. See AckTableEntry.
      ContactInfo* from = lookupContactByPubKey(expected_ack_table[i].pub_key, PUB_KEY_SIZE);
#ifdef RIFT_VERSION
      // An ACK is the route having carried a message there and something back.
      // Keyed off the stored identity rather than the contact record, so it still
      // holds when the contact was deleted between the send and the ACK.
      markPathConfirmed(expected_ack_table[i].pub_key, sizeof(AdvertPath::pubkey_prefix));
      char trip[16];
      snprintf(trip, sizeof(trip), "%.1fs", trip_time / 1000.0f);
      if (from != NULL) {
        riftRxLog().annotateLast(RIFT_AIR_K_ACK, from->name, trip);
      } else {
        // Deleted between the send and the ACK. The message's own delivery mark
        // still lands - msgDelivered() above matches on the ack hash, not on a
        // contact - so the trip time is still worth logging; there is simply no
        // name left to put beside it. Naming the wrong one is what this fixes.
        riftRxLog().annotateLast(RIFT_AIR_K_ACK, NULL, trip);
      }
#endif

      // NOTE: the same ACK can be received multiple times! The clear below means a
      // repeat falls through to checkConnectionsAck(), as it did before.
      expected_ack_table[i].ack = 0; // clear expected hash, now that we have received ACK
      return from;
    }
  }
  return checkConnectionsAck(data);
}

void MyMesh::queueMessage(const ContactInfo &from, uint8_t txt_type, mesh::Packet *pkt,
                          uint32_t sender_timestamp, const uint8_t *extra, int extra_len, const char *text) {
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CONTACT_MSG_RECV;
  }
  memcpy(&out_frame[i], from.id.pub_key, 6);
  i += 6; // just 6-byte prefix
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = txt_type;
  memcpy(&out_frame[i], &sender_timestamp, 4);
  i += 4;
  if (extra_len > 0) {
    memcpy(&out_frame[i], extra, extra_len);
    i += extra_len;
  }
  // Cut on a code point boundary, not a byte.
  //
  // Upstream left a "TODO: UTF-8 ??" here and the question is a fair one: with
  // MAX_FRAME_SIZE at 176 and this frame's overhead, the cut only bites above 160
  // bytes of text, and MAX_TEXT_LEN is 160 - so nothing a conforming MeshCore node
  // sends can trigger it. But MAX_PACKET_PAYLOAD is 184, so a peer with a different
  // implementation can hand us 179 bytes, and this is remote input. A byte-wise cut
  // there splits a two-byte 'ae' or a four-byte emoji and puts a dangling lead byte
  // into the companion's frame.
  //
  // Same helper the compose line already uses before putting text on the air, so the
  // two ends of the device agree about where a character starts.
  int tlen = strlen(text);
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = (int) mesh::validUtf8PrefixLength(text, (size_t) (MAX_FRAME_SIZE - i));
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }

#ifdef DISPLAY_CLASS
  // we only want to show text messages on display, not cli data
  bool should_display = txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_SIGNED_PLAIN;
  if (should_display && _ui) {
    // 2 = direct. The sender's key prefix identifies the conversation; the name
    // does not, because two contacts may share one and a rename changes it.
    // A room server relays posts as signed messages: the text is the post and
    // `extra` is the first four bytes of the author's public key. The companion
    // app resolves that prefix itself; this UI got the text alone, so a room
    // read as the server talking to itself. The author goes in front of the
    // text the way a channel message carries its sender - by name when the
    // author is a contact, else as the prefix in hex, which is what the room's
    // other members can be asked about.
    const char* shown = text;
#ifdef RIFT_VERSION
    char with_author[MAX_TEXT_LEN + 40];
    if (txt_type == TXT_TYPE_SIGNED_PLAIN && extra != NULL && extra_len >= 4) {
      ContactInfo* author = lookupContactByPubKey(extra, 4);
      if (author != NULL) {
        snprintf(with_author, sizeof(with_author), "%s: %s", author->name, text);
      } else {
        snprintf(with_author, sizeof(with_author), "%02X%02X%02X%02X: %s",
                 extra[0], extra[1], extra[2], extra[3], text);
      }
      shown = with_author;
    }
    riftRxLog().annotateLast(RIFT_AIR_K_DM, from.name, shown);
    riftNoteScope(pkt, NULL);
    // A room only pushes to members: this post is the login having worked,
    // whether or not its reply was seen.
    if (from.type == ADV_TYPE_ROOM) riftRepeater().noteRoomTraffic(from.id.pub_key);
#endif
    _ui->newMsgConv(path_len, from.name, shown, offline_queue_len,
                    2, 0, from.id.pub_key);
    if (!_serial->isConnected() || _ui->notifiesWhileConnected()) {
      _ui->notify(UIEventType::contactMessage);
    }
  }
#endif
}

bool MyMesh::filterRecvFloodPacket(mesh::Packet* packet) {
  // REVISIT: try to determine which Region (from transport_codes[1]) that Sender is indicating for replies/responses
  //    if unknown, fallback to finding Region from transport_codes[0], the 'scope' used by Sender
  return false;
}

bool MyMesh::allowPacketForward(const mesh::Packet* packet) {
  return _prefs.isRepeatEn();
}

void MyMesh::sendFloodScoped(const TransportKey& scope, mesh::Packet* pkt, uint32_t delay_millis) {
  if (scope.isNull()) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);
  } else {
    uint16_t codes[2];
    codes[0] = scope.calcTransportCode(pkt);
    codes[1] = 0;  // REVISIT: set to 'home' Region, for sender/return region?
    sendFlood(pkt, codes, delay_millis, _prefs.path_hash_mode + 1);
  }
}

void MyMesh::sendFloodScoped(const ContactInfo& recipient, mesh::Packet* pkt, uint32_t delay_millis) {
  // TODO: dynamic send_scope, depending on recipient and current 'home' Region
  if (send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;
    sendFloodScoped(*scope, pkt, delay_millis);
  }
}
void MyMesh::sendFloodScoped(const mesh::GroupChannel& channel, mesh::Packet* pkt, uint32_t delay_millis) {
  if (send_unscoped) {
    sendFlood(pkt, delay_millis, _prefs.path_hash_mode + 1);  // app has explicitly requested un-scoped
  } else {
    TransportKey default_scope;
    memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));

    auto scope = send_scope.isNull() ? &default_scope : &send_scope;

#ifdef RIFT_VERSION
    // Per-channel scope, which is the TODO this replaced. A channel that should
    // stay inside a region needs its own, or the node default forces every other
    // channel to be regional too - and the scope belongs to the channel.
    //
    // Ranked below an explicit send_scope, which the app sets for one send, and
    // above the node default. findChannelIdx is how the GroupChannel handed in
    // here is mapped back to the slot the name is stored against.
    TransportKey chan_scope;
    if (send_scope.isNull()) {
      int idx = findChannelIdx(channel);
      if (idx >= 0) {
        // The fingerprint comes from the channel handed in here, not from a table
        // lookup, so what is checked is the key actually about to be used. Same
        // 16-or-32 rule setChannel uses, so the two agree about which bytes are
        // the key and which are padding.
        static const uint8_t zeroes[16] = { 0 };
        size_t klen = (memcmp(&channel.secret[16], zeroes, 16) == 0) ? 16 : 32;
        uint32_t fp = riftChannelFingerprint(channel.secret, klen);
        if (riftScopeKeyFor((uint8_t) idx, fp, chan_scope.key)) {
          scope = &chan_scope;
        }
      }
    }
#endif

    sendFloodScoped(*scope, pkt, delay_millis);
  }
}

void MyMesh::onMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                           const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
  queueMessage(from, TXT_TYPE_PLAIN, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onCommandDataRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                               const char *text) {
  markConnectionActive(from); // in case this is from a server, and we have a connection
#ifdef RIFT_VERSION
  // Asked before anything keeps the text, not after. The repeater panel redacted
  // its own copy inside onCliReply() below, but the air log had already stored the
  // raw reply - so `get guest.password` showed "(secret reply not shown)" on the
  // panel and the password itself on AIR, which is a redaction in name only. The
  // classification is one question now, and every on-device copy asks it.
  const bool cli_secret = riftRepeater().replyIsSecret(from.id.pub_key, text);
  riftRxLog().annotateLast(RIFT_AIR_K_CLI, from.name,
                           cli_secret ? RIFT_CLI_SECRET_SHOWN : text);
  // A repeater answers a CLI command here. Upstream queues it for the companion
  // app and that is the only copy, so with no phone attached the answer to
  // something the device itself asked was thrown away. Observed, not diverted:
  // queueMessage below still runs exactly as before.
  riftRepeater().onCliReply(from.id.pub_key, text);
#endif
  queueMessage(from, TXT_TYPE_CLI_DATA, pkt, sender_timestamp, NULL, 0, text);
}

void MyMesh::onSignedMessageRecv(const ContactInfo &from, mesh::Packet *pkt, uint32_t sender_timestamp,
                                 const uint8_t *sender_prefix, const char *text) {
  markConnectionActive(from);
  // from.sync_since change needs to be persisted
  markContactsDirty();
  queueMessage(from, TXT_TYPE_SIGNED_PLAIN, pkt, sender_timestamp, sender_prefix, 4, text);
}

void MyMesh::onChannelMessageRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint32_t timestamp,
                                  const char *text) {
  int i = 0;
  if (app_target_ver >= 3) {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV_V3;
    out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
    out_frame[i++] = 0; // reserved1
    out_frame[i++] = 0; // reserved2
  } else {
    out_frame[i++] = RESP_CODE_CHANNEL_MSG_RECV;
  }

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  uint8_t path_len = out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;

  out_frame[i++] = TXT_TYPE_PLAIN;
  memcpy(&out_frame[i], &timestamp, 4);
  i += 4;
  // Cut on a code point boundary, not a byte.
  //
  // Upstream left a "TODO: UTF-8 ??" here and the question is a fair one: with
  // MAX_FRAME_SIZE at 176 and this frame's overhead, the cut only bites above 160
  // bytes of text, and MAX_TEXT_LEN is 160 - so nothing a conforming MeshCore node
  // sends can trigger it. But MAX_PACKET_PAYLOAD is 184, so a peer with a different
  // implementation can hand us 179 bytes, and this is remote input. A byte-wise cut
  // there splits a two-byte 'ae' or a four-byte emoji and puts a dangling lead byte
  // into the companion's frame.
  //
  // Same helper the compose line already uses before putting text on the air, so the
  // two ends of the device agree about where a character starts.
  int tlen = strlen(text);
  if (i + tlen > MAX_FRAME_SIZE) {
    tlen = (int) mesh::validUtf8PrefixLength(text, (size_t) (MAX_FRAME_SIZE - i));
  }
  memcpy(&out_frame[i], text, tlen);
  i += tlen;
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
#ifdef DISPLAY_CLASS
  // Not an else: a UI that is the client itself still wants to be told, and the
  // tickle above is for an app that may or may not exist. See
  // AbstractUITask::notifiesWhileConnected().
  //
  // The mute is asked here rather than left to the UI, because by the time
  // newMsgConv() checked it the sound had already played: muting a channel
  // suppressed the popup and the wake and kept the beep. See
  // AbstractUITask::isChannelMuted().
  if (_ui && (!_serial->isConnected() || _ui->notifiesWhileConnected())
      && !_ui->isChannelMuted(channel_idx)) {
    _ui->notify(UIEventType::channelMessage);
  }
#endif
#ifdef DISPLAY_CLASS
  // Get the channel name from the channel index
  const char *channel_name = "Unknown";
  ChannelDetails channel_details;
  if (getChannel(channel_idx, channel_details)) {
    channel_name = channel_details.name;
  }
  // 1 = channel. The index rather than the name for the same reason: the name is a
  // label the user can edit, the index is what the message actually arrived on.
#ifdef RIFT_VERSION
  riftRxLog().annotateLast(RIFT_AIR_K_CHAN, channel_name, text);
  riftNoteScope(pkt, &channel);
#endif
  if (_ui) _ui->newMsgConv(path_len, channel_name, text, offline_queue_len,
                           1, (uint8_t) channel_idx, NULL);
#endif
}

void MyMesh::onChannelDataRecv(const mesh::GroupChannel &channel, mesh::Packet *pkt, uint16_t data_type,
                               const uint8_t *data, size_t data_len) {
  if (data_len > MAX_CHANNEL_DATA_LENGTH) {
    MESH_DEBUG_PRINTLN("onChannelDataRecv: dropping payload_len=%d exceeds frame limit=%d",
                       (uint32_t)data_len, (uint32_t)MAX_CHANNEL_DATA_LENGTH);
    return;
  }

  int i = 0;
  out_frame[i++] = RESP_CODE_CHANNEL_DATA_RECV;
  out_frame[i++] = (int8_t)(pkt->getSNR() * 4);
  out_frame[i++] = 0; // reserved1
  out_frame[i++] = 0; // reserved2

  uint8_t channel_idx = findChannelIdx(channel);
  out_frame[i++] = channel_idx;
  out_frame[i++] = pkt->isRouteFlood() ? pkt->path_len : 0xFF;
  out_frame[i++] = (uint8_t)(data_type & 0xFF);
  out_frame[i++] = (uint8_t)(data_type >> 8);
  out_frame[i++] = (uint8_t)data_len;

  int copy_len = (int)data_len;
  if (copy_len > 0) {
    memcpy(&out_frame[i], data, copy_len);
    i += copy_len;
  }
  addToOfflineQueue(out_frame, i);

  if (_serial->isConnected()) {
    uint8_t frame[1];
    frame[0] = PUSH_CODE_MSG_WAITING; // send push 'tickle'
    _serial->writeFrame(frame, 1);
  }
}

uint8_t MyMesh::onContactRequest(const ContactInfo &contact, uint32_t sender_timestamp, const uint8_t *data,
                                 uint8_t len, uint8_t *reply) {
  // Remote input again: data[0] was read with no guarantee a byte arrived, and the
  // permission mask below reads data[1] on a request that may be one byte long. A
  // request that cannot be understood gets no reply, which is what returning 0 means.
  if (data == NULL || len < 1) return 0;

  if (data[0] == REQ_TYPE_GET_TELEMETRY_DATA) {
    if (len < 2) return 0;
    uint8_t permissions = 0;
    uint8_t cp = contact.flags >> 1; // LSB used as 'favourite' bit (so only use upper bits)

    if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_ALL) {
      permissions = TELEM_PERM_BASE;
    } else if (_prefs.telemetry_mode_base == TELEM_MODE_ALLOW_FLAGS) {
      permissions = cp & TELEM_PERM_BASE;
    }

    if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_LOCATION;
    } else if (_prefs.telemetry_mode_loc == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_LOCATION;
    }

    if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_ALL) {
      permissions |= TELEM_PERM_ENVIRONMENT;
    } else if (_prefs.telemetry_mode_env == TELEM_MODE_ALLOW_FLAGS) {
      permissions |= cp & TELEM_PERM_ENVIRONMENT;
    }

    uint8_t perm_mask = ~(data[1]);    // NEW: first reserved byte (of 4), is now inverse mask to apply to permissions
    permissions &= perm_mask;

    if (permissions & TELEM_PERM_BASE) { // only respond if base permission bit is set
      telemetry.reset();
      telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
      // query other sensors -- target specific
      sensors.querySensors(permissions, telemetry);

      float temperature = board.getMCUTemperature();
      if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
        telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
      }

      memcpy(reply, &sender_timestamp,
             4); // reflect sender_timestamp back in response packet (kind of like a 'tag')

      uint8_t tlen = telemetry.getSize();
      memcpy(&reply[4], telemetry.getBuffer(), tlen);
      return 4 + tlen;
    }
  }
  return 0; // unknown
}

void MyMesh::onContactResponse(const ContactInfo &contact, const uint8_t *data, uint8_t len) {
#ifdef RIFT_VERSION
  riftRxLog().annotateLast(RIFT_AIR_K_CTRL, contact.name, "response");
#endif
  // Remote input. Every read below is into a buffer whose length a sender chose, and
  // the tag read was unconditional - a four-byte response, or an empty one, read past
  // the end. The bytes do not come from unmapped memory on this part, so it does not
  // fault; it copies whatever is adjacent into out_frame and hands it to the
  // companion, which is worse than a crash because nothing reports it.
  if (data == NULL || len < 4) return;

  uint32_t tag;
  memcpy(&tag, data, 4);

#ifdef RIFT_VERSION
  // The repeater panel matches its own request first, against its own state, and
  // returns nothing - the companion chain below then runs exactly as it would
  // have. Neither side can consume or clear the other's pending request, which is
  // the whole point of keeping these separate.
  riftMatchResponse(contact, data, len, tag);
#endif

  if (pending_login && memcmp(&pending_login, contact.id.pub_key, 4) == 0) { // check for login response
    // yes, is response to pending sendLogin()
    pending_login = 0;

    int i = 0;
    // The legacy form needs data[4..5] and the new one reads as far as data[12], so
    // each branch states the length it requires rather than trusting the other's.
    if (len >= 6 && memcmp(&data[4], "OK", 2) == 0) { // legacy Repeater login OK response
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = 0; // legacy: is_admin = false
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6;                                     // pub_key_prefix
    } else if (len >= 13 && data[4] == RESP_SERVER_LOGIN_OK) { // new login response
      uint16_t keep_alive_secs = ((uint16_t)data[5]) * 16;
      if (keep_alive_secs > 0) {
        startConnection(contact, keep_alive_secs);
      }
      out_frame[i++] = PUSH_CODE_LOGIN_SUCCESS;
      out_frame[i++] = data[6]; // permissions (eg. is_admin)
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
      memcpy(&out_frame[i], &tag, 4);
      i += 4; // NEW: include server timestamp
      out_frame[i++] = data[7]; // NEW (v7): ACL permissions
      out_frame[i++] = data[12]; // FIRMWARE_VER_LEVEL
    } else {
      out_frame[i++] = PUSH_CODE_LOGIN_FAIL;
      out_frame[i++] = 0; // reserved
      memcpy(&out_frame[i], contact.id.pub_key, 6);
      i += 6; // pub_key_prefix
    }
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && // check for status response
             pending_status &&
             memcmp(&pending_status, contact.id.pub_key, 4) == 0 // legacy matching scheme
                                                                 // FUTURE: tag == pending_status
  ) {
    pending_status = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_STATUS_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && tag == pending_telemetry) {  // check for matching response tag
    pending_telemetry = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], contact.id.pub_key, 6);
    i += 6; // pub_key_prefix
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  } else if (len > 4 && tag == pending_req) {  // check for matching response tag
    pending_req = 0;

    int i = 0;
    out_frame[i++] = PUSH_CODE_BINARY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], &tag, 4);   // app needs to match this to RESP_CODE_SENT.tag
    i += 4;
    memcpy(&out_frame[i], &data[4], len - 4);
    i += (len - 4);
    _serial->writeFrame(out_frame, i);
  }
}

bool MyMesh::onContactPathRecv(ContactInfo& contact, uint8_t* in_path, uint8_t in_path_len, uint8_t* out_path, uint8_t out_path_len, uint8_t extra_type, uint8_t* extra, uint8_t extra_len) {
  if (extra_type == PAYLOAD_TYPE_RESPONSE && extra_len > 4) {
    uint32_t tag;
    memcpy(&tag, extra, 4);

    if (tag == pending_discovery) {  // check for matching response tag)
      pending_discovery = 0;

      if (!mesh::Packet::isValidPathLen(in_path_len) || !mesh::Packet::isValidPathLen(out_path_len)) {
        MESH_DEBUG_PRINTLN("onContactPathRecv, invalid path sizes: %d, %d", in_path_len, out_path_len);
      } else {
        int i = 0;
        out_frame[i++] = PUSH_CODE_PATH_DISCOVERY_RESPONSE;
        out_frame[i++] = 0; // reserved
        memcpy(&out_frame[i], contact.id.pub_key, 6);
        i += 6; // pub_key_prefix
        out_frame[i++] = out_path_len;
        i += mesh::Packet::writePath(&out_frame[i], out_path, out_path_len);
        out_frame[i++] = in_path_len;
        i += mesh::Packet::writePath(&out_frame[i], in_path, in_path_len);
        // NOTE: telemetry data in 'extra' is discarded at present

        _serial->writeFrame(out_frame, i);
      }
      return false;  // DON'T send reciprocal path!
    }
  }
  // let base class handle received path and data
  return BaseChatMesh::onContactPathRecv(contact, in_path, in_path_len, out_path, out_path_len, extra_type, extra, extra_len);
}

// Mirrors examples/simple_repeater/MyMesh.cpp - the responder side of this exchange
// lives there, and the byte layout is copied from it rather than from the docs so the
// two cannot drift.
#define CTL_TYPE_NODE_DISCOVER_REQ   0x80
#define CTL_TYPE_NODE_DISCOVER_RESP  0x90

bool MyMesh::startRepeaterDiscovery() {
  // Defence in depth, not a fix: UITask::startRepeaterDiscovery already refuses while
  // a round is open and re-opens the progress overlay instead. This is here because
  // re-arming would issue a new tag and reset the count, so every repeater that had
  // already answered would be discarded - and a method that destroys results should
  // not depend on its caller remembering to check.
  if (isDiscovering()) return false;

  uint8_t data[10];
  data[0] = CTL_TYPE_NODE_DISCOVER_REQ;      // prefix_only = 0, so we get full keys
  data[1] = (1 << ADV_TYPE_REPEATER);        // type filter: repeaters only
  // Generated, normalised, then serialised - in that order, and the order is the
  // whole point. This used to write the RNG straight into the packet and normalise
  // the local copy afterwards, so a tag of zero went out on the air while this node
  // waited for one. Responses echo the tag, so the round would have been ignored
  // entirely. One in 2^32, which is exactly the kind of odds that gets seen once by
  // somebody and is never reproduced.
  uint32_t tag;
  getRNG()->random((uint8_t*) &tag, 4);
  if (tag == 0) tag = 1;                     // zero reads as "no round open"
  memcpy(&data[2], &tag, 4);                 // reflected in every response

  uint32_t since = 0;                        // no "changed since" filter
  memcpy(&data[6], &since, 4);

  auto pkt = createControlData(data, sizeof(data));
  if (!pkt) return false;                    // packet pool exhausted - say so

  discover_tag = tag;
  discover_until = futureMillis(RIFT_DISCOVER_WINDOW_MS);
  discovered_count = 0;

  sendZeroHop(pkt);
  return true;
}

bool MyMesh::isDiscovering() const {
  return discover_tag != 0 && !millisHasNowPassed(discover_until);
}

uint32_t MyMesh::discoveryElapsedMs() const {
  if (discover_tag == 0) return 0;
  // discover_until is window-end; elapsed is what the caller wants for a progress bar
  uint32_t remain = millisHasNowPassed(discover_until)
                    ? 0 : (uint32_t) (discover_until - millis());
  return RIFT_DISCOVER_WINDOW_MS - remain;
}

void MyMesh::onControlDataRecv(mesh::Packet *packet) {
  // Repeater discovery responses are consumed here as well as forwarded. A
  // connected companion app still gets the frame below - this does not replace that
  // path, because an app may be driving its own discovery at the same time.
  if (packet->payload_len >= 6 + PUB_KEY_SIZE
      && (packet->payload[0] & 0xF0) == CTL_TYPE_NODE_DISCOVER_RESP
      && (packet->payload[0] & 0x0F) == ADV_TYPE_REPEATER
      && discover_tag != 0 && !millisHasNowPassed(discover_until)) {
    uint32_t tag;
    memcpy(&tag, &packet->payload[2], 4);
    if (tag == discover_tag) {
      mesh::Identity id(&packet->payload[6]);
      if (!id.matches(self_id)) {
#ifdef RIFT_VERSION
        {
          ContactInfo* c = lookupContactByPubKey(&packet->payload[6], PUB_KEY_SIZE);
          char who[16];
          if (c != NULL && c->name[0]) snprintf(who, sizeof(who), "%s", c->name);
          else snprintf(who, sizeof(who), "%02X%02X%02X..", packet->payload[6], packet->payload[7], packet->payload[8]);
          riftRxLog().annotateLast(RIFT_AIR_K_CTRL, who, "discover reply");
        }
#endif
        // one entry per node: a repeater can answer twice if the request was
        // repeated, and two rows for one node reads as two repeaters
        int slot = -1;
        for (int i = 0; i < discovered_count; i++) {
          if (memcmp(discovered[i].pubkey, &packet->payload[6], PUB_KEY_SIZE) == 0) { slot = i; break; }
        }
        if (slot < 0 && discovered_count < MAX_DISCOVERED_REPEATERS) slot = discovered_count++;
        if (slot >= 0) {
          memcpy(discovered[slot].pubkey, &packet->payload[6], PUB_KEY_SIZE);
          discovered[slot].snr_they_heard_us = (int8_t) packet->payload[1];
          discovered[slot].snr_we_heard_them = (int8_t) (_radio->getLastSNR() * 4);
          discovered[slot].at_millis = millis();
        }
      }
    }
  }

  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_CONTROL_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = packet->path_len;
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onControlDataRecv(), data received while app offline");
  }
}

void MyMesh::onRawDataRecv(mesh::Packet *packet) {
  if (packet->payload_len + 4 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), payload_len too long: %d", packet->payload_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_RAW_DATA;
  out_frame[i++] = (int8_t)(_radio->getLastSNR() * 4);
  out_frame[i++] = (int8_t)(_radio->getLastRSSI());
  out_frame[i++] = 0xFF; // reserved (possibly path_len in future)
  memcpy(&out_frame[i], packet->payload, packet->payload_len);
  i += packet->payload_len;

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onRawDataRecv(), data received while app offline");
  }
}

void MyMesh::onTraceRecv(mesh::Packet *packet, uint32_t tag, uint32_t auth_code, uint8_t flags,
                         const uint8_t *path_snrs, const uint8_t *path_hashes, uint8_t path_len) {
  uint8_t path_sz = flags & 0x03;  // NEW v1.11+
  if (12 + path_len + (path_len >> path_sz) + 1 > sizeof(out_frame)) {
    MESH_DEBUG_PRINTLN("onTraceRecv(), path_len is too long: %d", (uint32_t)path_len);
    return;
  }
  int i = 0;
  out_frame[i++] = PUSH_CODE_TRACE_DATA;
  out_frame[i++] = 0; // reserved
  out_frame[i++] = path_len;
  out_frame[i++] = flags;
  memcpy(&out_frame[i], &tag, 4);
  i += 4;
  memcpy(&out_frame[i], &auth_code, 4);
  i += 4;
  memcpy(&out_frame[i], path_hashes, path_len);
  i += path_len;

  memcpy(&out_frame[i], path_snrs, path_len >> path_sz);
  i += path_len >> path_sz;
  out_frame[i++] = (int8_t)(packet->getSNR() * 4); // extra/final SNR (to this node)

  if (_serial->isConnected()) {
    _serial->writeFrame(out_frame, i);
  } else {
    MESH_DEBUG_PRINTLN("onTraceRecv(), data received while app offline");
  }
}

uint32_t MyMesh::calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const {
  return SEND_TIMEOUT_BASE_MILLIS + (FLOOD_SEND_TIMEOUT_FACTOR * pkt_airtime_millis);
}
uint32_t MyMesh::calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const {
  uint8_t path_hash_count = path_len & 63;
  return SEND_TIMEOUT_BASE_MILLIS +
         ((pkt_airtime_millis * DIRECT_SEND_PERHOP_FACTOR + DIRECT_SEND_PERHOP_EXTRA_MILLIS) *
          (path_hash_count + 1));
}

void MyMesh::onSendTimeout() {}

MyMesh::MyMesh(mesh::Radio &radio, mesh::RNG &rng, mesh::RTCClock &rtc, SimpleMeshTables &tables, DataStore& store, AbstractUITask* ui)
    : BaseChatMesh(radio, *new ArduinoMillis(), rng, rtc, *new StaticPoolPacketManager(16), tables),
      _serial(NULL), telemetry(MAX_PACKET_PAYLOAD - 4), _store(&store), _ui(ui), _iter(0) {
  _iter_started = false;
  _cli_rescue = false;
  offline_queue_len = 0;
  app_target_ver = 0;
  clearPendingReqs();
#ifdef RIFT_VERSION
  // Not covered by clearPendingReqs() on purpose, so it is initialised here.
  // Left uninitialised it starts as whatever was in that memory, and a non-zero
  // kind would have riftMatchResponse claiming the first reply that arrived.
  rift_pending_kind = RIFT_REP_IDLE;
  rift_pending_tag = 0;
  memset(rift_pending_key, 0, sizeof(rift_pending_key));
  memset(rift_login_key, 0, sizeof(rift_login_key));
  rift_login_sent_ms = 0;
#endif
  next_ack_idx = 0;
  // clears ack on every slot, which is what marks one unused - processAck() skips
  // those, and a slot whose ack was left as whatever the memory held would be
  // matched by an incoming hash that happened to equal it
  memset(expected_ack_table, 0, sizeof(expected_ack_table));
  sign_data = NULL;
  dirty_contacts_expiry = 0;
  dirty_contacts_deadline = 0;
  memset(advert_paths, 0, sizeof(advert_paths));   // clears valid on every slot
  path_evictions = 0;
  discovered_count = 0;
  discover_tag = 0;
  discover_until = 0;
  _rx_ever = false;
  _last_rx_millis = 0;
  _rx_count = 0;
  memset(send_scope.key, 0, sizeof(send_scope.key));
  send_unscoped = false;

  // defaults
  _prefs.airtime_factor = 1.0;
  strcpy(_prefs.node_name, "NONAME");
  _prefs.freq = LORA_FREQ;
  _prefs.sf = LORA_SF;
  _prefs.bw = LORA_BW;
  _prefs.cr = LORA_CR;
  _prefs.tx_power_dbm = LORA_TX_POWER;
  _prefs.gps_enabled = 0;       // GPS disabled by default
  _prefs.gps_interval = 0;      // No automatic GPS updates by default
  //_prefs.rx_delay_base = 10.0f;  enable once new algo fixed
  _prefs.setRepeatEn(false);
#if defined(USE_SX1262) || defined(USE_SX1268)
#ifdef SX126X_RX_BOOSTED_GAIN
  _prefs.rx_boosted_gain = SX126X_RX_BOOSTED_GAIN;
#else
  _prefs.rx_boosted_gain = 1; // enabled by default
#endif
#endif
}

void MyMesh::begin(bool has_display) {
  BaseChatMesh::begin();

  if (!_store->loadMainIdentity(self_id)) {
    self_id = radio_new_identity(); // create new random identity
    int count = 0;
    while (count < 10 && (self_id.pub_key[0] == 0x00 || self_id.pub_key[0] == 0xFF)) { // reserved id hashes
      self_id = radio_new_identity();
      count++;
    }
    _store->saveMainIdentity(self_id);
  }

// if name is provided as a build flag, use that as default node name instead
#ifdef ADVERT_NAME
  strcpy(_prefs.node_name, ADVERT_NAME);
#else
  // use hex of first 4 bytes of identity public key as default node name
  char pub_key_hex[10];
  mesh::Utils::toHex(pub_key_hex, self_id.pub_key, 4);
  strcpy(_prefs.node_name, pub_key_hex);
#endif

  // if build provides default-scope, init with that
#ifdef DEFAULT_FLOOD_SCOPE_NAME
  strcpy(_prefs.default_scope_name, DEFAULT_FLOOD_SCOPE_NAME);
  {
    TransportKeyStore temp;
    TransportKey key;
    temp.getAutoKeyFor(0, "#" DEFAULT_FLOOD_SCOPE_NAME, key);
    memcpy(_prefs.default_scope_key, key.key, sizeof(key.key));
  }
#endif

  // load persisted prefs
  _store->loadPrefs(_prefs);
  sensors.node_lat = _prefs.node_lat;
  sensors.node_lon = _prefs.node_lon;

  // sanitise bad pref values
  _prefs.rx_delay_base = constrain(_prefs.rx_delay_base, 0, 20.0f);
  _prefs.airtime_factor = constrain(_prefs.airtime_factor, 0, 9.0f);
  _prefs.freq = constrain(_prefs.freq, 150.0f, 2500.0f);
  _prefs.bw = constrain(_prefs.bw, 7.8f, 500.0f);
  _prefs.sf = constrain(_prefs.sf, 5, 12);
  _prefs.cr = constrain(_prefs.cr, 5, 8);
  _prefs.tx_power_dbm = constrain(_prefs.tx_power_dbm, -9, MAX_LORA_TX_POWER);
  _prefs.gps_enabled = constrain(_prefs.gps_enabled, 0, 1);  // Ensure boolean 0 or 1
  _prefs.gps_interval = constrain(_prefs.gps_interval, 0, 86400);  // Max 24 hours
  _prefs.path_hash_mode = constrain(_prefs.path_hash_mode, 0, 2);   // as CommonCLI; mode 3 reserved for future

#ifdef BLE_PIN_CODE // 123456 by default
  if (_prefs.ble_pin == 0) {
#ifdef DISPLAY_CLASS
    if (has_display && BLE_PIN_CODE == 123456) {
      StdRNG rng;
      _active_ble_pin = rng.nextInt(100000, 999999); // random pin each session
    } else {
      _active_ble_pin = BLE_PIN_CODE; // otherwise static pin
    }
#else
    _active_ble_pin = BLE_PIN_CODE; // otherwise static pin
#endif
  } else {
    _active_ble_pin = _prefs.ble_pin;
  }
#else
  _active_ble_pin = 0;
#endif

  resetContacts();
  _store->loadContacts(this);
  bootstrapRTCfromContacts();
  addChannel("Public", PUBLIC_GROUP_PSK); // pre-configure Andy's public channel
  _store->loadChannels(this);

  radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
  radio_driver.setTxPower(_prefs.tx_power_dbm);
  radio_driver.setRxBoostedGainMode(_prefs.rx_boosted_gain);
  MESH_DEBUG_PRINTLN("RX Boosted Gain Mode: %s",
                     radio_driver.getRxBoostedGainMode() ? "Enabled" : "Disabled");
}

const char *MyMesh::getNodeName() {
  return _prefs.node_name;
}
NodePrefs *MyMesh::getNodePrefs() {
  return &_prefs;
}
uint32_t MyMesh::getBLEPin() {
  return _active_ble_pin;
}

struct FreqRange {
  uint32_t lower_freq, upper_freq;
};

static FreqRange repeat_freq_ranges[] = {
  #ifdef ALLOWED_REPEAT_FREQ_RANGE
  ALLOWED_REPEAT_FREQ_RANGE
  #else
  { 433000, 433000 },
  { 869495, 869495 },
  { 918000, 918000 }
  #endif
};

bool MyMesh::isValidClientRepeatFreq(uint32_t f) const {
  for (int i = 0; i < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]); i++) {
    auto r = &repeat_freq_ranges[i];
    if (f >= r->lower_freq && f <= r->upper_freq) return true;
  }
  return false;
}

void MyMesh::startInterface(BaseSerialInterface &serial) {
  _serial = &serial;
  serial.enable();
}

void MyMesh::handleCmdFrame(size_t len) {
  // One length check ahead of the chain, so a branch cannot be reached without
  // the bytes it consumes. Per-branch guards stay: this is a floor, not a
  // replacement, and the two disagreeing is caught by the table being tested.
  if (len >= 1 && len < companionCmdMinLen(cmd_frame[0])) {
    writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    return;
  }

#ifdef RIFT_VERSION
  // Bench command, RIFT only: hand the composed frame to the host. See
  // ui-rift/RiftScreenDump.h for the format. The UI does the work after its
  // next render, so the answer is the screen as it is drawn, not as it was.
  if (cmd_frame[0] == CMD_RIFT_SCREEN_DUMP && len >= 1) {
    riftRequestScreenDump(len >= 2 ? (int) cmd_frame[1] : 0xFF);
    return;
  }
#ifdef RIFT_TEST_INPUT
  if (cmd_frame[0] == CMD_RIFT_TEST_KEYS && len >= 2) {
    riftInjectKeys(&cmd_frame[1], len - 1);
    return;
  }
  if (cmd_frame[0] == CMD_RIFT_TEST_PERF) {
    out_frame[0] = CMD_RIFT_TEST_PERF;
    int n = riftPerfReport((char*) &out_frame[1], MAX_FRAME_SIZE - 1);
    _serial->writeFrame(out_frame, 1 + n);
    return;
  }
#endif
#endif

  if (cmd_frame[0] == CMD_DEVICE_QUERY && len >= 2) { // sent when app establishes connection
    app_target_ver = cmd_frame[1];                    // which version of protocol does app understand

    int i = 0;
    out_frame[i++] = RESP_CODE_DEVICE_INFO;
    out_frame[i++] = FIRMWARE_VER_CODE;
    out_frame[i++] = MAX_CONTACTS / 2;   // v3+
    out_frame[i++] = MAX_GROUP_CHANNELS; // v3+
    memcpy(&out_frame[i], &_prefs.ble_pin, 4);
    i += 4;
    memset(&out_frame[i], 0, 12);
    strcpy((char *)&out_frame[i], FIRMWARE_BUILD_DATE);
    i += 12;
    StrHelper::strzcpy((char *)&out_frame[i], board.getManufacturerName(), 40);
    i += 40;
    StrHelper::strzcpy((char *)&out_frame[i], FIRMWARE_VERSION, 20);
    i += 20;
    out_frame[i++] = _prefs.isRepeatEn() ? 1 : 0;   // v9+
    out_frame[i++] = _prefs.path_hash_mode;  // v10+
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_APP_START &&
             len >= 8) { // sent when app establishes connection, respond with node ID
    //  cmd_frame[1..7]  reserved future
    char *app_name = (char *)&cmd_frame[8];
    cmd_frame[len] = 0; // make app_name null terminated
    MESH_DEBUG_PRINTLN("App %s connected", app_name);

    _iter_started = false; // stop any left-over ContactsIterator
    int i = 0;
    out_frame[i++] = RESP_CODE_SELF_INFO;
    out_frame[i++] = ADV_TYPE_CHAT; // what this node Advert identifies as (maybe node's pronouns too?? :-)
    out_frame[i++] = _prefs.tx_power_dbm;
    out_frame[i++] = MAX_LORA_TX_POWER;
    memcpy(&out_frame[i], self_id.pub_key, PUB_KEY_SIZE);
    i += PUB_KEY_SIZE;

    int32_t lat, lon;
    lat = (sensors.node_lat * 1000000.0);
    lon = (sensors.node_lon * 1000000.0);
    memcpy(&out_frame[i], &lat, 4);
    i += 4;
    memcpy(&out_frame[i], &lon, 4);
    i += 4;
    out_frame[i++] = _prefs.multi_acks; // new v7+
    out_frame[i++] = _prefs.advert_loc_policy;
    out_frame[i++] = (_prefs.telemetry_mode_env << 4) | (_prefs.telemetry_mode_loc << 2) |
                     (_prefs.telemetry_mode_base); // v5+
    out_frame[i++] = _prefs.manual_add_contacts;

    uint32_t freq = _prefs.freq * 1000;
    memcpy(&out_frame[i], &freq, 4);
    i += 4;
    uint32_t bw = _prefs.bw * 1000;
    memcpy(&out_frame[i], &bw, 4);
    i += 4;
    out_frame[i++] = _prefs.sf;
    out_frame[i++] = _prefs.cr;

    int tlen = strlen(_prefs.node_name); // revisit: UTF_8 ??
    memcpy(&out_frame[i], _prefs.node_name, tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_TXT_MSG && len >= 14) {
    int i = 1;
    uint8_t txt_type = cmd_frame[i++];
    uint8_t attempt = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    uint8_t *pub_key_prefix = &cmd_frame[i];
    i += 6;
    ContactInfo *recipient = lookupContactByPubKey(pub_key_prefix, 6);
    if (recipient && (txt_type == TXT_TYPE_PLAIN || txt_type == TXT_TYPE_CLI_DATA)) {
      char *text = (char *)&cmd_frame[i];
      int tlen = len - i;
      uint32_t est_timeout;
      text[tlen] = 0; // ensure null
      int result;
      uint32_t expected_ack;
      if (txt_type == TXT_TYPE_CLI_DATA) {
        msg_timestamp = getRTCClock()->getCurrentTimeUnique(); // Use node's RTC instead of app timestamp to avoid tripping replay protection
        result = sendCommandData(*recipient, msg_timestamp, attempt, text, est_timeout);
        expected_ack = 0; // no Ack expected
      } else {
        result = sendMessage(*recipient, msg_timestamp, attempt, text, expected_ack, est_timeout);
      }
      // TODO: add expected ACK to table
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        if (expected_ack) {
          expected_ack_table[next_ack_idx].msg_sent = _ms->getMillis(); // add to circular table
          expected_ack_table[next_ack_idx].ack = expected_ack;
          memcpy(expected_ack_table[next_ack_idx].pub_key, recipient->id.pub_key, PUB_KEY_SIZE);
          next_ack_idx = (next_ack_idx + 1) % EXPECTED_ACK_TABLE_SIZE;
        }

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &expected_ack, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(recipient == NULL
                        ? ERR_CODE_NOT_FOUND
                        : ERR_CODE_UNSUPPORTED_CMD); // unknown recipient, or unsupported TXT_TYPE_*
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_TXT_MSG) { // send GroupChannel text msg
    // 1 type + 1 channel + 4 timestamp, and the text may be empty. Without this the
    // text length below is len - 7 computed in size_t, so a six-byte frame passed a
    // value near 2^32 as the message length - not a stale byte but an enormous one.
    if (len < 7) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }
    int i = 1;
    uint8_t txt_type = cmd_frame[i++]; // should be TXT_TYPE_PLAIN
    uint8_t channel_idx = cmd_frame[i++];
    uint32_t msg_timestamp;
    memcpy(&msg_timestamp, &cmd_frame[i], 4);
    i += 4;
    const char *text = (char *)&cmd_frame[i];

    if (txt_type != TXT_TYPE_PLAIN) {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    } else {
      ChannelDetails channel;
      bool success = getChannel(channel_idx, channel);
      if (success && sendGroupMessage(msg_timestamp, channel.channel, _prefs.node_name, text, len - i)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
      }
    }
  } else if (cmd_frame[0] == CMD_SEND_CHANNEL_DATA) { // send GroupChannel datagram
    if (len < 4) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }
    int i = 1;
    uint8_t channel_idx = cmd_frame[i++];
    uint8_t path_len = cmd_frame[i++];

    // validate path len, allowing 0xFF for flood
    if (!mesh::Packet::isValidPathLen(path_len) && path_len != OUT_PATH_UNKNOWN) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA invalid path size: %d", path_len);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      return;
    }

    // parse provided path if not flood
    // The encoded path and the two data-type bytes have to have arrived before
    // they are read. len >= 4 above only covers the command byte, the channel and
    // the path length itself; a frame that stops there still had up to 64 bytes of
    // path and a data type taken from whatever followed in the buffer.
    {
      size_t need = (size_t) i + 2;
      if (path_len != OUT_PATH_UNKNOWN) need += mesh::Packet::pathHashSize(path_len)
                                                * (size_t) mesh::Packet::pathHashCount(path_len);
      if (len < need) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
        return;
      }
    }

    uint8_t path[MAX_PATH_SIZE];
    if (path_len != OUT_PATH_UNKNOWN) {
      i += mesh::Packet::writePath(path, &cmd_frame[i], path_len);
    }

    uint16_t data_type = ((uint16_t)cmd_frame[i]) | (((uint16_t)cmd_frame[i + 1]) << 8);
    i += 2;
    const uint8_t *payload = &cmd_frame[i];
    int payload_len = (len > (size_t)i) ? (int)(len - i) : 0;

    ChannelDetails channel;
    if (!getChannel(channel_idx, channel)) {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    } else if (data_type == DATA_TYPE_RESERVED) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (payload_len > MAX_CHANNEL_DATA_LENGTH) {
      MESH_DEBUG_PRINTLN("CMD_SEND_CHANNEL_DATA payload too long: %d > %d", payload_len, MAX_CHANNEL_DATA_LENGTH);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (sendGroupData(channel.channel, path, path_len, data_type, payload, payload_len)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACTS) { // get Contact list
    if (_iter_started) {
      writeErrFrame(ERR_CODE_BAD_STATE); // iterator is currently busy
    } else {
      if (len >= 5) { // has optional 'since' param
        memcpy(&_iter_filter_since, &cmd_frame[1], 4);
      } else {
        _iter_filter_since = 0;
      }

      uint8_t reply[5];
      reply[0] = RESP_CODE_CONTACTS_START;
      uint32_t count = getNumContacts(); // total, NOT filtered count
      memcpy(&reply[1], &count, 4);
      _serial->writeFrame(reply, 5);

      // start iterator
      _iter = startContactsIterator();
      _iter_started = true;
      _most_recent_lastmod = 0;
    }
  } else if (cmd_frame[0] == CMD_SET_ADVERT_NAME && len >= 2) {
    int nlen = len - 1;
    if (nlen > sizeof(_prefs.node_name) - 1) nlen = sizeof(_prefs.node_name) - 1; // max len
    memcpy(_prefs.node_name, &cmd_frame[1], nlen);
    _prefs.node_name[nlen] = 0; // null terminator
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_ADVERT_LATLON && len >= 9) {
    int32_t lat, lon, alt = 0;
    memcpy(&lat, &cmd_frame[1], 4);
    memcpy(&lon, &cmd_frame[5], 4);
    if (len >= 13) {
      memcpy(&alt, &cmd_frame[9], 4); // for FUTURE support
    }
    if (lat <= 90 * 1E6 && lat >= -90 * 1E6 && lon <= 180 * 1E6 && lon >= -180 * 1E6) {
      sensors.node_lat = ((double)lat) / 1000000.0;
      sensors.node_lon = ((double)lon) / 1000000.0;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid geo coordinate
    }
  } else if (cmd_frame[0] == CMD_GET_DEVICE_TIME) {
    uint8_t reply[5];
    reply[0] = RESP_CODE_CURR_TIME;
    uint32_t now = getRTCClock()->getCurrentTime();
    memcpy(&reply[1], &now, 4);
    _serial->writeFrame(reply, 5);
  } else if (cmd_frame[0] == CMD_SET_DEVICE_TIME && len >= 5) {
    uint32_t secs;
    memcpy(&secs, &cmd_frame[1], 4);
    uint32_t curr = getRTCClock()->getCurrentTime();
    if (secs >= curr) {
#ifdef RIFT_VERSION
      riftSetClock(secs);
#else
      getRTCClock()->setCurrentTime(secs);
#endif
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SEND_SELF_ADVERT) {
    mesh::Packet* pkt;
    if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
      pkt = createSelfAdvert(_prefs.node_name);
    } else {
      pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
    }
    if (pkt) {
      if (len >= 2 && cmd_frame[1] == 1) { // optional param (1 = flood, 0 = zero hop)
        unsigned long delay_millis = 0;
        TransportKey default_scope;
        memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
        sendFloodScoped(default_scope, pkt, delay_millis);
      } else {
        sendZeroHop(pkt);
      }
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_RESET_PATH && len >= 1 + 32) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      // recipient->lastmod = ??   shouldn't be needed, app already has this version of contact
      markContactsDirty();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // unknown contact
    }
    // 1 code + 32 pubkey + type + flags + out_path_len + MAX_PATH_SIZE + 32 name +
    // 4 timestamp. updateContactFromFrame reads all of that unconditionally - the
    // guard used to be 36, so a frame between 36 and 135 bytes filled out_path and
    // name from whatever came before it. The optional gps and lastmod fields at the
    // end are length-checked there and are not required here.
  } else if (cmd_frame[0] == CMD_ADD_UPDATE_CONTACT &&
             len >= 1 + 32 + 1 + 1 + 1 + MAX_PATH_SIZE + 32 + 4) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    uint32_t last_mod = getRTCClock()->getCurrentTime();  // fallback value if not present in cmd_frame
    if (recipient) {
      updateContactFromFrame(*recipient, last_mod, cmd_frame, len);
      recipient->lastmod = last_mod;
      markContactsDirty();
      writeOKFrame();
    } else {
      ContactInfo contact{};   // value-initialised: see updateContactFromFrame
      updateContactFromFrame(contact, last_mod, cmd_frame, len);
      contact.lastmod = last_mod;
      contact.sync_since = 0;
      if (addContact(contact)) {
        markContactsDirty();
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_REMOVE_CONTACT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient && removeContact(*recipient)) {
      _store->deleteBlobByKey(pub_key, PUB_KEY_SIZE);
      markContactsDirty();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found, or unable to remove
    }
  } else if (cmd_frame[0] == CMD_SHARE_CONTACT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      if (shareContactZeroHop(*recipient)) {
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // unable to send
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_CONTACT_BY_KEY && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *contact = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (contact) {
      writeContactRespFrame(RESP_CODE_CONTACT, *contact);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // not found
    }
  } else if (cmd_frame[0] == CMD_EXPORT_CONTACT) {
    if (len < 1 + PUB_KEY_SIZE) {
      // export SELF
      mesh::Packet* pkt;
      if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
        pkt = createSelfAdvert(_prefs.node_name);
      } else {
        pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
      }
      if (pkt) {
        pkt->header |= ROUTE_TYPE_FLOOD; // would normally be sent in this mode

        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        uint8_t out_len = pkt->writeTo(&out_frame[1]);
        releasePacket(pkt); // undo the obtainNewPacket()
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL); // Error
      }
    } else {
      uint8_t *pub_key = &cmd_frame[1];
      ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
      uint8_t out_len;
      if (recipient && (out_len = exportContact(*recipient, &out_frame[1])) > 0) {
        out_frame[0] = RESP_CODE_EXPORT_CONTACT;
        _serial->writeFrame(out_frame, out_len + 1);
      } else {
        writeErrFrame(ERR_CODE_NOT_FOUND); // not found
      }
    }
  } else if (cmd_frame[0] == CMD_IMPORT_CONTACT && len > 2 + 32 + 64) {
    if (importContact(&cmd_frame[1], len - 1)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SYNC_NEXT_MESSAGE) {
    int out_len;
    if ((out_len = getFromOfflineQueue(out_frame)) > 0) {
      _serial->writeFrame(out_frame, out_len);
#ifdef DISPLAY_CLASS
      if (_ui) _ui->msgRead(offline_queue_len);
#endif
    } else {
      out_frame[0] = RESP_CODE_NO_MORE_MESSAGES;
      _serial->writeFrame(out_frame, 1);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_PARAMS) {
    int i = 1;
    uint32_t freq;
    memcpy(&freq, &cmd_frame[i], 4);
    i += 4;
    uint32_t bw;
    memcpy(&bw, &cmd_frame[i], 4);
    i += 4;
    uint8_t sf = cmd_frame[i++];
    uint8_t cr = cmd_frame[i++];
    uint8_t repeat = 0;  // default - false
    if (len > i) {
      repeat = cmd_frame[i++];   // FIRMWARE_VER_CODE  9+
    }

    if (repeat && !isValidClientRepeatFreq(freq)) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (freq >= 150000 && freq <= 2500000 && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7000 &&
        bw <= 500000) {
      _prefs.sf = sf;
      _prefs.cr = cr;
      _prefs.freq = (float)freq / 1000.0;
      _prefs.bw = (float)bw / 1000.0;
      _prefs.setRepeatEn(repeat != 0);
      savePrefs();

      radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      MESH_DEBUG_PRINTLN("OK: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);

      writeOKFrame();
    } else {
      MESH_DEBUG_PRINTLN("Error: CMD_SET_RADIO_PARAMS: f=%d, bw=%d, sf=%d, cr=%d", freq, bw, (uint32_t)sf,
                         (uint32_t)cr);
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SET_RADIO_TX_POWER && len >= 2) {
    int8_t power = (int8_t)cmd_frame[1];
    if (power < -9 || power > MAX_LORA_TX_POWER) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.tx_power_dbm = power;
      savePrefs();
      radio_driver.setTxPower(_prefs.tx_power_dbm);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SET_TUNING_PARAMS) {
    int i = 1;
    uint32_t rx, af;
    memcpy(&rx, &cmd_frame[i], 4);
    i += 4;
    memcpy(&af, &cmd_frame[i], 4);
    i += 4;
    _prefs.rx_delay_base = ((float)rx) / 1000.0f;
    _prefs.airtime_factor = ((float)af) / 1000.0f;
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_TUNING_PARAMS) {
    uint32_t rx = _prefs.rx_delay_base * 1000, af = _prefs.airtime_factor * 1000;
    int i = 0;
    out_frame[i++] = RESP_CODE_TUNING_PARAMS;
    memcpy(&out_frame[i], &rx, 4); i += 4;
    memcpy(&out_frame[i], &af, 4); i += 4;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SET_OTHER_PARAMS && len >= 2) {
    _prefs.manual_add_contacts = cmd_frame[1];
    if (len >= 3) {
      _prefs.telemetry_mode_base = cmd_frame[2] & 0x03; // v5+
      _prefs.telemetry_mode_loc = (cmd_frame[2] >> 2) & 0x03;
      _prefs.telemetry_mode_env = (cmd_frame[2] >> 4) & 0x03;

      if (len >= 4) {
        _prefs.advert_loc_policy = cmd_frame[3];
        if (len >= 5) {
          _prefs.multi_acks = cmd_frame[4];
        }
      }
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_PATH_HASH_MODE && cmd_frame[1] == 0 && len >= 3) {
    if (cmd_frame[2] >= 3) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      _prefs.path_hash_mode = cmd_frame[2];
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_REBOOT && memcmp(&cmd_frame[1], "reboot", 6) == 0) {
    if (dirty_contacts_expiry) { // is there are pending dirty contacts write needed?
      saveContacts();
    }
    board.reboot();
  } else if (cmd_frame[0] == CMD_GET_BATT_AND_STORAGE) {
    uint8_t reply[11];
    int i = 0;
    reply[i++] = RESP_CODE_BATT_AND_STORAGE;
    uint16_t battery_millivolts = board.getBattMilliVolts();
    uint32_t used = _store->getStorageUsedKb();
    uint32_t total = _store->getStorageTotalKb();
    memcpy(&reply[i], &battery_millivolts, 2); i += 2;
    memcpy(&reply[i], &used, 4); i += 4;
    memcpy(&reply[i], &total, 4); i += 4;
    _serial->writeFrame(reply, i);
  } else if (cmd_frame[0] == CMD_EXPORT_PRIVATE_KEY) {
#if ENABLE_PRIVATE_KEY_EXPORT
    uint8_t reply[65];
    reply[0] = RESP_CODE_PRIVATE_KEY;
    self_id.writeTo(&reply[1], 64);
    _serial->writeFrame(reply, 65);
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_IMPORT_PRIVATE_KEY && len >= 65) {
#if ENABLE_PRIVATE_KEY_IMPORT
    if (!mesh::LocalIdentity::validatePrivateKey(&cmd_frame[1])) {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid key
    } else {
        mesh::LocalIdentity identity;
        identity.readFrom(&cmd_frame[1], 64);
        if (_store->saveMainIdentity(identity)) {
          self_id = identity;
          writeOKFrame();
          // re-load contacts, to invalidate ecdh shared_secrets
          resetContacts();
          _store->loadContacts(this);
        } else {
          writeErrFrame(ERR_CODE_FILE_IO_ERROR);
        }
    }
#else
    writeDisabledFrame();
#endif
  } else if (cmd_frame[0] == CMD_SEND_RAW_DATA && len >= 6) {
    int i = 1;
    int8_t path_len = cmd_frame[i++];
    if (path_len >= 0 && i + path_len + 4 <= len) { // minimum 4 byte payload
      uint8_t *path = &cmd_frame[i];
      i += path_len;
      auto pkt = createRawData(&cmd_frame[i], len - i);
      if (pkt) {
        sendDirect(pkt, path, path_len);
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    } else {
      writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // flood, not supported (yet)
    }
  } else if (cmd_frame[0] == CMD_SEND_LOGIN && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    char *password = (char *)&cmd_frame[1 + PUB_KEY_SIZE];
    cmd_frame[len] = 0; // ensure null terminator in password
    if (recipient) {
      uint32_t est_timeout;
      int result = sendLogin(*recipient, password, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        memcpy(&pending_login, recipient->id.pub_key, 4); // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &pending_login, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_ANON_REQ && len > 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    ContactInfo anon;
    if (recipient == NULL) { // FIRMWARE_VER_CODE 13+,  allow non-contact requests
      memset(&anon, 0, sizeof(anon));
      memcpy(anon.id.pub_key, pub_key, PUB_KEY_SIZE);
      anon.out_path_len = 0;   // default to zero-hop direct
      anon.type = ADV_TYPE_NONE;  // unknown
      anon.lastmod = getRTCClock()->getCurrentTime();

      if (addContact(anon)) recipient = &anon;
    }
    uint8_t *data = &cmd_frame[1 + PUB_KEY_SIZE];
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendAnonReq(*recipient, data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this to onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL); // contacts full
    }
  } else if (cmd_frame[0] == CMD_SEND_STATUS_REQ && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_STATUS, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        // FUTURE:  pending_status = tag;  // match this in onContactResponse()
        memcpy(&pending_status, recipient->id.pub_key, 4); // legacy matching scheme
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_PATH_DISCOVERY_REQ && cmd_frame[1] == 0 && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[2];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      // 'Path Discovery' is just a special case of flood + Telemetry req
      uint8_t req_data[9];
      req_data[0] = REQ_TYPE_GET_TELEMETRY_DATA;
      req_data[1] = ~(TELEM_PERM_BASE);  // NEW: inverse permissions mask (ie. we only want BASE telemetry)
      memset(&req_data[2], 0, 3);  // reserved
      getRNG()->random(&req_data[5], 4);   // random blob to help make packet-hash unique
      auto save = recipient->out_path_len;    // temporarily force sendRequest() to flood
      recipient->out_path_len = OUT_PATH_UNKNOWN;
      int result = sendRequest(*recipient, req_data, sizeof(req_data), tag, est_timeout);
      recipient->out_path_len = save;
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_discovery = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len >= 4 + PUB_KEY_SIZE) {  // can deprecate, in favour of CMD_SEND_BINARY_REQ
    uint8_t *pub_key = &cmd_frame[4];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, REQ_TYPE_GET_TELEMETRY_DATA, tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_telemetry = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_SEND_TELEMETRY_REQ && len == 4) {  // 'self' telemetry request
    telemetry.reset();
    telemetry.addVoltage(TELEM_CHANNEL_SELF, (float)board.getBattMilliVolts() / 1000.0f);
    float temperature = board.getMCUTemperature();
    if(!isnan(temperature)) { // Supported boards with built-in temperature sensor. ESP32-C3 may return NAN
      telemetry.addTemperature(TELEM_CHANNEL_SELF, temperature); // Built-in MCU Temperature
    }

    // query other sensors -- target specific
    sensors.querySensors(0xFF, telemetry);

    int i = 0;
    out_frame[i++] = PUSH_CODE_TELEMETRY_RESPONSE;
    out_frame[i++] = 0; // reserved
    memcpy(&out_frame[i], self_id.pub_key, 6);
    i += 6; // pub_key_prefix
    uint8_t tlen = telemetry.getSize();
    memcpy(&out_frame[i], telemetry.getBuffer(), tlen);
    i += tlen;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_BINARY_REQ && len >= 2 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    ContactInfo *recipient = lookupContactByPubKey(pub_key, PUB_KEY_SIZE);
    if (recipient) {
      uint8_t *req_data = &cmd_frame[1 + PUB_KEY_SIZE];
      uint32_t tag, est_timeout;
      int result = sendRequest(*recipient, req_data, len - (1 + PUB_KEY_SIZE), tag, est_timeout);
      if (result == MSG_SEND_FAILED) {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      } else {
        clearPendingReqs();
        pending_req = tag; // match this in onContactResponse()
        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = (result == MSG_SEND_SENT_FLOOD) ? 1 : 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      }
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // contact not found
    }
  } else if (cmd_frame[0] == CMD_HAS_CONNECTION && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    if (hasConnectionTo(pub_key)) {
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_LOGOUT && len >= 1 + PUB_KEY_SIZE) {
    uint8_t *pub_key = &cmd_frame[1];
    stopConnection(pub_key);
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_CHANNEL && len >= 2) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    if (getChannel(channel_idx, channel)) {
      int i = 0;
      out_frame[i++] = RESP_CODE_CHANNEL_INFO;
      out_frame[i++] = channel_idx;
      // The whole 32-byte field is built, not just the string. out_frame is a
      // persistent member and nothing clears it between responses, so a short name
      // left the tail of the previous reply in the padding and sent it - which is
      // a protocol that returns different bytes for the same request depending on
      // what was asked before it. Every fixed-width wire field should be built
      // this way.
      memset(&out_frame[i], 0, 32);
      StrHelper::strncpy((char *)&out_frame[i], channel.name, 32);
      i += 32;
      memcpy(&out_frame[i], channel.channel.secret, 16);
      i += 16; // NOTE: only 128-bit supported
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 32) {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD); // not supported (yet)
  } else if (cmd_frame[0] == CMD_SET_CHANNEL && len >= 2 + 32 + 16) {
    uint8_t channel_idx = cmd_frame[1];
    ChannelDetails channel;
    StrHelper::strncpy(channel.name, (char *)&cmd_frame[2], 32);
    memset(channel.channel.secret, 0, sizeof(channel.channel.secret));
    memcpy(channel.channel.secret, &cmd_frame[2 + 32], 16); // NOTE: only 128-bit supported
    if (setChannel(channel_idx, channel)) {
      saveChannels();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND); // bad channel_idx
    }
  } else if (cmd_frame[0] == CMD_SIGN_START) {
    // Allocated before the capacity is announced, not after.
    //
    // It used to reply "ready, send up to N bytes" and then malloc, so on a
    // fragmented heap the app was told it could proceed and the first SIGN_DATA
    // came back with BAD_STATE. The protocol was describing a state the device did
    // not have - and on this part the heap genuinely moves, with the radar, BLE,
    // Wi-Fi and the display canvas all coming and going.
    if (sign_data) {
      free(sign_data);
      sign_data = NULL;
    }
    sign_data = (uint8_t *)malloc(MAX_SIGN_DATA_LEN);
    sign_data_len = 0;
    if (sign_data == NULL) {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    } else {
      out_frame[0] = RESP_CODE_SIGN_START;
      out_frame[1] = 0; // reserved
      uint32_t cap = MAX_SIGN_DATA_LEN;
      memcpy(&out_frame[2], &cap, 4);
      _serial->writeFrame(out_frame, 6);
    }
  } else if (cmd_frame[0] == CMD_SIGN_DATA && len > 1) {
    if (sign_data == NULL || sign_data_len + (len - 1) > MAX_SIGN_DATA_LEN) {
      writeErrFrame(sign_data == NULL ? ERR_CODE_BAD_STATE : ERR_CODE_TABLE_FULL); // error: too long
    } else {
      memcpy(&sign_data[sign_data_len], &cmd_frame[1], len - 1);
      sign_data_len += (len - 1);
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_SIGN_FINISH) {
    if (sign_data) {
      self_id.sign(&out_frame[1], sign_data, sign_data_len);

      free(sign_data); // don't need sign_data now
      sign_data = NULL;

      out_frame[0] = RESP_CODE_SIGNATURE;
      _serial->writeFrame(out_frame, 1 + SIGNATURE_SIZE);
    } else {
      writeErrFrame(ERR_CODE_BAD_STATE);
    }
  } else if (cmd_frame[0] == CMD_SEND_TRACE_PATH && len > 10 && len - 10 < MAX_PACKET_PAYLOAD-5) {
    uint8_t path_len = len - 10;
    uint8_t flags = cmd_frame[9];
    uint8_t path_sz = flags & 0x03;  // NEW v1.11+
    if ((path_len >> path_sz) > MAX_PATH_SIZE || (path_len % (1 << path_sz)) != 0) { // make sure is multiple of path_sz
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else {
      uint32_t tag, auth;
      memcpy(&tag, &cmd_frame[1], 4);
      memcpy(&auth, &cmd_frame[5], 4);
      auto pkt = createTrace(tag, auth, flags);
      if (pkt) {
        sendDirect(pkt, &cmd_frame[10], path_len);

        uint32_t t = _radio->getEstAirtimeFor(pkt->payload_len + pkt->path_len + 2);
        uint32_t est_timeout = calcDirectTimeoutMillisFor(t, path_len >> path_sz);

        out_frame[0] = RESP_CODE_SENT;
        out_frame[1] = 0;
        memcpy(&out_frame[2], &tag, 4);
        memcpy(&out_frame[6], &est_timeout, 4);
        _serial->writeFrame(out_frame, 10);
      } else {
        writeErrFrame(ERR_CODE_TABLE_FULL);
      }
    }
  } else if (cmd_frame[0] == CMD_SET_DEVICE_PIN && len >= 5) {

    // get pin from command frame
    uint32_t pin;
    memcpy(&pin, &cmd_frame[1], 4);

    // ensure pin is zero, or a valid 6 digit pin
    if (pin == 0 || (pin >= 100000 && pin <= 999999)) {
      _prefs.ble_pin = pin;
      savePrefs();
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_CUSTOM_VARS) {
    // Each field is measured against the room left before it is written.
    //
    // The loop condition checked the position at the top and then wrote a name, a
    // colon and a value with unbounded strcpy - so it held only while every sensor
    // setting happened to be short. A contract that depends on the data being
    // small is not a bound; it is a bug that has not fired.
    out_frame[0] = RESP_CODE_CUSTOM_VARS;
    char *dp = (char *)&out_frame[1];
    const char* limit = (const char *) &out_frame[MAX_FRAME_SIZE];
    for (int i = 0; i < sensors.getNumSettings(); i++) {
      const char* nm = sensors.getSettingName(i);
      const char* vl = sensors.getSettingValue(i);
      if (nm == NULL || vl == NULL) continue;

      // comma if not first, name, colon, value - and the terminator writeFrame
      // does not send but strchr below relies on.
      size_t need = (i > 0 ? 1u : 0u) + strlen(nm) + 1u + strlen(vl) + 1u;
      if (dp + need > limit) break;   // stop cleanly rather than write past the end

      if (i > 0) *dp++ = ',';
      strcpy(dp, nm);
      dp = strchr(dp, 0);
      *dp++ = ':';
      strcpy(dp, vl);
      dp = strchr(dp, 0);
    }
    _serial->writeFrame(out_frame, dp - (char *)out_frame);
  } else if (cmd_frame[0] == CMD_SET_CUSTOM_VAR && len >= 4) {
    cmd_frame[len] = 0;
    char *sp = (char *)&cmd_frame[1];
    char *np = strchr(sp, ':'); // look for separator char
    if (np) {
      *np++ = 0; // modify 'cmd_frame', replace ':' with null
      bool success = sensors.setSettingValue(sp, np);
      if (success) {
        #if ENV_INCLUDE_GPS == 1
        // Update node preferences for GPS settings
        if (strcmp(sp, "gps") == 0) {
          _prefs.gps_enabled = (np[0] == '1') ? 1 : 0;
          savePrefs();
        } else if (strcmp(sp, "gps_interval") == 0) {
          uint32_t interval_seconds = atoi(np);
          _prefs.gps_interval = constrain(interval_seconds, 0, 86400);
          savePrefs();
        }
        #endif
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_GET_ADVERT_PATH && len >= PUB_KEY_SIZE+2) {
    // FUTURE use:  uint8_t reserved = cmd_frame[1];
    uint8_t *pub_key = &cmd_frame[2];
    AdvertPath* found = NULL;
    for (int i = 0; i < ADVERT_PATH_TABLE_SIZE; i++) {
      auto p = &advert_paths[i];
      // An unused slot is all zeroes, so an all-zero query matched it and came
      // back with a path that was never heard. The table has carried an explicit
      // valid flag since the recency work; this lookup was not using it.
      if (!p->valid) continue;
      if (memcmp(p->pubkey_prefix, pub_key, sizeof(p->pubkey_prefix)) == 0) {
        found = p;
        break;
      }
    }
    if (found) {
      int i = 0;
      out_frame[i++] = RESP_CODE_ADVERT_PATH;
      memcpy(&out_frame[i], &found->recv_timestamp, 4); i += 4;
      out_frame[i++] = found->path_len;
      i += mesh::Packet::writePath(&out_frame[i], found->path, found->path_len);
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_NOT_FOUND);
    }
  } else if (cmd_frame[0] == CMD_GET_STATS && len >= 2) {
    uint8_t stats_type = cmd_frame[1];
    if (stats_type == STATS_TYPE_CORE) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_CORE;
      uint16_t battery_mv = board.getBattMilliVolts();
      uint32_t uptime_secs = _ms->getMillis() / 1000;
      uint8_t queue_len = (uint8_t)_mgr->getOutboundTotal();
      memcpy(&out_frame[i], &battery_mv, 2); i += 2;
      memcpy(&out_frame[i], &uptime_secs, 4); i += 4;
      memcpy(&out_frame[i], &_err_flags, 2); i += 2;
      out_frame[i++] = queue_len;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_RADIO) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_RADIO;
      int16_t noise_floor = (int16_t)_radio->getNoiseFloor();
      int8_t last_rssi = (int8_t)radio_driver.getLastRSSI();
      int8_t last_snr = (int8_t)(radio_driver.getLastSNR() * 4); // scaled by 4 for 0.25 dB precision
      uint32_t tx_air_secs = getTotalAirTime() / 1000;
      uint32_t rx_air_secs = getReceiveAirTime() / 1000;
      memcpy(&out_frame[i], &noise_floor, 2); i += 2;
      out_frame[i++] = last_rssi;
      out_frame[i++] = last_snr;
      memcpy(&out_frame[i], &tx_air_secs, 4); i += 4;
      memcpy(&out_frame[i], &rx_air_secs, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else if (stats_type == STATS_TYPE_PACKETS) {
      int i = 0;
      out_frame[i++] = RESP_CODE_STATS;
      out_frame[i++] = STATS_TYPE_PACKETS;
      uint32_t recv = radio_driver.getPacketsRecv();
      uint32_t sent = radio_driver.getPacketsSent();
      uint32_t n_sent_flood = getNumSentFlood();
      uint32_t n_sent_direct = getNumSentDirect();
      uint32_t n_recv_flood = getNumRecvFlood();
      uint32_t n_recv_direct = getNumRecvDirect();
      uint32_t n_recv_errors = radio_driver.getPacketsRecvErrors();
      memcpy(&out_frame[i], &recv, 4); i += 4;
      memcpy(&out_frame[i], &sent, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_sent_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_flood, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_direct, 4); i += 4;
      memcpy(&out_frame[i], &n_recv_errors, 4); i += 4;
      _serial->writeFrame(out_frame, i);
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG); // invalid stats sub-type
    }
  } else if (cmd_frame[0] == CMD_FACTORY_RESET && memcmp(&cmd_frame[1], "reset", 5) == 0) {
    if (_serial) {
      MESH_DEBUG_PRINTLN("Factory reset: disabling serial interface to prevent reconnects (BLE/WiFi)");
      _serial->disable(); // Phone app disconnects before we can send OK frame so it's safe here
    }
    bool success = _store->formatFileSystem();
    if (success) {
      writeOKFrame();
      delay(1000);
      board.reboot();  // doesn't return
    } else {
      writeErrFrame(ERR_CODE_FILE_IO_ERROR);
    }
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 0) {
    // Exact shapes. Two bytes is an explicit reset and eighteen carries a key;
    // everything between is a truncated set frame, and treating it as a reset
    // meant a malformed frame silently cleared the scope override rather than
    // being refused.
    if (len == 2) {
      memset(send_scope.key, 0, sizeof(send_scope.key));  // explicit reset
      send_unscoped = false;
      writeOKFrame();
    } else if (len == 2 + 16) {
      memcpy(send_scope.key, &cmd_frame[2], sizeof(send_scope.key));
      send_unscoped = false;
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    }
  } else if (cmd_frame[0] == CMD_SET_FLOOD_SCOPE_KEY && len >= 2 && cmd_frame[1] == 1) {  // ver 12+
    send_unscoped = true;
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_SET_DEFAULT_FLOOD_SCOPE && len >= 1) {
    // One byte clears, 48 sets, nothing else is either. This mattered more here
    // than for the transient scope: anything short fell into the clear path and
    // wrote a null default scope to flash, so a truncated frame permanently
    // changed how this node floods.
    if (len != 1 && len != 1 + 31 + 16) {
      writeErrFrame(ERR_CODE_ILLEGAL_ARG);
    } else if (len >= 1+31+16) {
      // strnlen, bounded to the field. The name is 31 bytes with no guarantee of a
      // terminator, so strlen ran on into the 16-byte key and past it - the length
      // test below happens after the read, not before it.
      int n = (int) strnlen((char *) &cmd_frame[1], 31);
      if (n > 0 && n < 31) {
        strcpy(_prefs.default_scope_name, (char *) &cmd_frame[1]);
        memcpy(_prefs.default_scope_key, &cmd_frame[1+31], 16);
        savePrefs();
        writeOKFrame();
      } else {
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      memset(_prefs.default_scope_name, 0, sizeof(_prefs.default_scope_name));  // set default scope to null
      memset(_prefs.default_scope_key, 0, sizeof(_prefs.default_scope_key));
      savePrefs();
      writeOKFrame();
    }
  } else if (cmd_frame[0] == CMD_GET_DEFAULT_FLOOD_SCOPE) {
    out_frame[0] = RESP_CODE_DEFAULT_FLOOD_SCOPE;
    if (strlen(_prefs.default_scope_name) > 0) {
      memcpy(&out_frame[1], _prefs.default_scope_name, 31);
      memcpy(&out_frame[1+31], _prefs.default_scope_key, 16);
      _serial->writeFrame(out_frame, 1+31+16);
    } else {
      _serial->writeFrame(out_frame, 1);   // no name or key means null
    }
  } else if (cmd_frame[0] == CMD_SEND_CONTROL_DATA && len >= 2 && (cmd_frame[1] & 0x80) != 0) {
    auto resp = createControlData(&cmd_frame[1], len - 1);
    if (resp) {
      sendZeroHop(resp);
      writeOKFrame();
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else if (cmd_frame[0] == CMD_SET_AUTOADD_CONFIG && len >= 2) {
    _prefs.autoadd_config = cmd_frame[1];
    if (len >= 3) {
      _prefs.autoadd_max_hops = min(cmd_frame[2], (uint8_t)64);
    }
    savePrefs();
    writeOKFrame();
  } else if (cmd_frame[0] == CMD_GET_AUTOADD_CONFIG) {
    int i = 0;
    out_frame[i++] = RESP_CODE_AUTOADD_CONFIG;
    out_frame[i++] = _prefs.autoadd_config;
    out_frame[i++] = _prefs.autoadd_max_hops;
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_GET_ALLOWED_REPEAT_FREQ) {
    int i = 0;
    out_frame[i++] = RESP_ALLOWED_REPEAT_FREQ;
    for (int k = 0; k < sizeof(repeat_freq_ranges)/sizeof(repeat_freq_ranges[0]) && i + 8 < sizeof(out_frame); k++) {
      auto r = &repeat_freq_ranges[k];
      memcpy(&out_frame[i], &r->lower_freq, 4); i += 4;
      memcpy(&out_frame[i], &r->upper_freq, 4); i += 4;
    }
    _serial->writeFrame(out_frame, i);
  } else if (cmd_frame[0] == CMD_SEND_RAW_PACKET && len >= 4) {
    auto pkt = obtainNewPacket();
    if (pkt) {
      uint8_t priority = cmd_frame[1];
      if (tryParsePacket(pkt, &cmd_frame[2], len - 2)) {
        sendPacket(pkt, priority, 0);
        writeOKFrame();
      } else {
        releasePacket(pkt);
        writeErrFrame(ERR_CODE_ILLEGAL_ARG);
      }
    } else {
      writeErrFrame(ERR_CODE_TABLE_FULL);
    }
  } else {
    writeErrFrame(ERR_CODE_UNSUPPORTED_CMD);
    MESH_DEBUG_PRINTLN("ERROR: unknown command: %02X", cmd_frame[0]);
  }
}

static bool save_filter(const ContactInfo& c) {
  return c.type != ADV_TYPE_NONE;   // don't save the transient/anon entries
}

void MyMesh::saveContacts() {
  _store->saveContacts(this, save_filter);
}

void MyMesh::markContactsDirty() {
  // The hard deadline is set only on the clean-to-dirty transition, because it
  // measures from the oldest unsaved change and not from the newest. The debounce
  // below moves on every change, as it always did.
  if (dirty_contacts_expiry == 0) {
    dirty_contacts_deadline = futureMillis(MAX_CONTACTS_WRITE_DELAY);
  }
  dirty_contacts_expiry = futureMillis(LAZY_CONTACTS_WRITE_DELAY);
}

void MyMesh::enterCLIRescue() {
  _cli_rescue = true;
  cli_command[0] = 0;
  Serial.println("========= CLI Rescue =========");
}

void MyMesh::checkCLIRescueCmd() {
  int len = strlen(cli_command);
  while (Serial.available() && len < sizeof(cli_command)-1) {
    char c = Serial.read();
    if (c != '\n') {
      cli_command[len++] = c;
      cli_command[len] = 0;
    }
    Serial.print(c);  // echo
  }
  if (len == sizeof(cli_command)-1) {  // command buffer full
    cli_command[sizeof(cli_command)-1] = '\r';
  }

  if (len > 0 && cli_command[len - 1] == '\r') {  // received complete line
    cli_command[len - 1] = 0;  // replace newline with C string null terminator

    if (memcmp(cli_command, "set ", 4) == 0) {
      const char* config = &cli_command[4];
      if (memcmp(config, "pin ", 4) == 0) {
        _prefs.ble_pin = atoi(&config[4]);
        savePrefs();
        Serial.printf("  > pin is now %06d\n", _prefs.ble_pin);
      } else {
        Serial.printf("  Error: unknown config: %s\n", config);
      }
    } else if (strcmp(cli_command, "rebuild") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        _store->saveMainIdentity(self_id);
        savePrefs();
        saveContacts();
        saveChannels();
        Serial.println("  > erase and rebuild done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (strcmp(cli_command, "erase") == 0) {
      bool success = _store->formatFileSystem();
      if (success) {
        Serial.println("  > erase done");
      } else {
        Serial.println("  Error: erase failed");
      }
    } else if (memcmp(cli_command, "ls", 2) == 0) {

      // get path from command e.g: "ls /adafruit"
      const char *path = &cli_command[3];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }
      Serial.printf("Listing files in %s\n", path);

      // log each file and directory
      File root = _store->openRead(path);
      if (is_fs2 == false) {
        if (root) {
          File file = root.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  UserData%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] UserData%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root.openNextFile();
          }
          root.close();
        }
      }

      if (is_fs2 == true || strlen(path) == 0 || strcmp(path, "/") == 0) {
        if (_store->getSecondaryFS() != nullptr) {
          File root2 = _store->openRead(_store->getSecondaryFS(), path);
          File file = root2.openNextFile();
          while (file) {
            if (file.isDirectory()) {
              Serial.printf("[dir]  ExtraFS%s/%s\n", path, file.name());
            } else {
              Serial.printf("[file] ExtraFS%s/%s (%d bytes)\n", path, file.name(), file.size());
            }
            // move to next file
            file = root2.openNextFile();
          }
          root2.close();
        }
      }
    } else if (memcmp(cli_command, "cat", 3) == 0) {

      // get path from command e.g: "cat /contacts3"
      const char *path = &cli_command[4];

      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      } else {
        Serial.println("Invalid path provided, must start with UserData/ or ExtraFS/");
        cli_command[0] = 0;
        return;
      }

      // log file content as hex
      File file = _store->openRead(path);
      if (is_fs2 == true) {
        file = _store->openRead(_store->getSecondaryFS(), path);
      }
      if(file){

        // Streamed in fixed blocks rather than read whole.
        //
        // This was a variable-length array sized by the file, on the stack, in
        // the one code path that exists for when everything else has failed. A
        // contacts file of any size would take the rescue console down with it,
        // and a stack overflow there is indistinguishable from the fault being
        // rescued. 128 bytes costs nothing and cannot grow.
        uint8_t buffer[128];
        int n;
        while ((n = file.read(buffer, sizeof(buffer))) > 0) {
          mesh::Utils::printHex(Serial, buffer, n);
        }
        Serial.print("\n");

        file.close();

      }

    } else if (memcmp(cli_command, "rm ", 3) == 0) {
      // get path from command e.g: "rm /adv_blobs"
      const char *path = &cli_command[3];
      MESH_DEBUG_PRINTLN("Removing file: %s", path);
      // ensure path is not empty, or root dir
      if(!path || strlen(path) == 0 || strcmp(path, "/") == 0){
        Serial.println("Invalid path provided");
      } else {
      bool is_fs2 = false;
      if (memcmp(path, "UserData/", 9) == 0) {
        path += 8; // skip "UserData"
      } else if (memcmp(path, "ExtraFS/", 8) == 0) {
        path += 7; // skip "ExtraFS"
        is_fs2 = true;
      }

        // remove file
        bool removed;
        if (is_fs2) {
          MESH_DEBUG_PRINTLN("Removing file from ExtraFS: %s", path);
          removed = _store->removeFile(_store->getSecondaryFS(), path);
        } else {
          MESH_DEBUG_PRINTLN("Removing file from UserData: %s", path);
          removed = _store->removeFile(path);
        }
        if(removed){
          Serial.println("File removed");
        } else {
          Serial.println("Failed to remove file");
        }

      }

    } else if (strcmp(cli_command, "reboot") == 0) {
      board.reboot();  // doesn't return
    } else {
      Serial.println("  Error: unknown command");
    }

    cli_command[0] = 0;  // reset command buffer
  }
}

void MyMesh::checkSerialInterface() {
  size_t len = _serial->checkRecvFrame(cmd_frame);
  if (len > 0) {
    // Everything past the frame reads as zero rather than as whatever the previous
    // frame left there. cmd_frame is a persistent member and was never cleared, so a
    // handler that read past its own payload - and several do, because their length
    // guards are looser than their reads - picked up bytes from an earlier command.
    // A short CMD_ADD_UPDATE_CONTACT filled a contact's path and name that way.
    //
    // This is defence in depth and not a substitute for the guards below: it turns an
    // information leak into deterministic zeros, and it gives strlen() something to
    // stop on, but a handler still has to refuse a frame it cannot parse. The two
    // sharp cases are fixed properly.
    if (len <= MAX_FRAME_SIZE) {
      memset(cmd_frame + len, 0, (MAX_FRAME_SIZE + 1) - len);
    }
    handleCmdFrame(len);
  } else if (_iter_started              // check if our ContactsIterator is 'running'
             && !_serial->isWriteBusy() // don't spam the Serial Interface too quickly!
  ) {
    ContactInfo contact;
    if (_iter.hasNext(this, contact)) {
      if (contact.lastmod > _iter_filter_since) { // apply the 'since' filter
        writeContactRespFrame(RESP_CODE_CONTACT, contact);
        if (contact.lastmod > _most_recent_lastmod) {
          _most_recent_lastmod = contact.lastmod; // save for the RESP_CODE_END_OF_CONTACTS frame
        }
      }
    } else { // EOF
      out_frame[0] = RESP_CODE_END_OF_CONTACTS;
      memcpy(&out_frame[1], &_most_recent_lastmod,
             4); // include the most recent lastmod, so app can update their 'since'
      _serial->writeFrame(out_frame, 5);
      _iter_started = false;
    }
  //} else if (!_serial->isWriteBusy()) {
  //  checkConnections();    // TODO - deprecate the 'Connections' stuff
  }
}

void MyMesh::loop() {
  BaseChatMesh::loop();

  if (_cli_rescue) {
    checkCLIRescueCmd();
  } else {
    checkSerialInterface();
  }

  // is there are pending dirty contacts write needed?
  // Either the burst has settled, or it has gone on long enough that waiting for it
  // to settle is the same as never writing. See markContactsDirty().
  if (dirty_contacts_expiry && (millisHasNowPassed(dirty_contacts_expiry)
                                || millisHasNowPassed(dirty_contacts_deadline))) {
    saveContacts();
    dirty_contacts_expiry = 0;
    dirty_contacts_deadline = 0;
  }

#ifdef DISPLAY_CLASS
  if (_ui) _ui->setHasConnection(_serial->isConnected());
#endif
}

bool MyMesh::advertFlood() {
  mesh::Packet* pkt;
  if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = createSelfAdvert(_prefs.node_name);
  } else {
    pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
  }
  if (!pkt) return false;

  // sendFloodScoped() applies path_hash_mode, so the hash size setting affects
  // flooded adverts as well as messages
  TransportKey default_scope;
  memcpy(&default_scope.key, _prefs.default_scope_key, sizeof(default_scope.key));
  sendFloodScoped(default_scope, pkt, 0);
  return true;
}

bool MyMesh::advert() {
  mesh::Packet* pkt;
  if (_prefs.advert_loc_policy == ADVERT_LOC_NONE) {
    pkt = createSelfAdvert(_prefs.node_name);
  } else {
    pkt = createSelfAdvert(_prefs.node_name, sensors.node_lat, sensors.node_lon);
  }
  if (pkt) {
    sendZeroHop(pkt);
    return true;
  } else {
    return false;
  }
}

// To check if there is pending work
bool MyMesh::hasPendingWork() const {
  return _mgr->getOutboundTotal() > 0 || dirty_contacts_expiry != 0;
}
