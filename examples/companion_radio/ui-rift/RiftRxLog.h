#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <string.h>
#ifdef RIFT_UMSH
#include <new>
#endif

#include "RiftLogic.h"   // RiftTropo, fed from the same path byte

// Every packet the radio hears, and every packet it sends.
//
// Receive-only until now, which left the most basic field question unanswerable on the
// device: did my advert actually go out. A transmit that failed before reaching the air
// was invisible entirely - and that is a different fault from one that was sent and
// never acknowledged, which the message log already distinguishes.
//
// Both directions come from hooks upstream already declares and leaves empty:
// Dispatcher::logTx() and logTxFail(). Nothing here diverges from upstream to get them.
//
// The event log records things worth a sentence. This records traffic, which is a
// different volume by orders of magnitude - a busy mesh would push everything else
// out of a shared ring within seconds - so it gets its own, and a much smaller
// record per entry.
//
// Nothing is formatted here. The capture runs inside logRxRaw(), on the packet path,
// and there is no watchdog on the main loop: a snprintf per packet is work that does
// not need to happen until somebody is looking. Six fields are copied and the
// rendering does the rest.
//
// Deliberately not persisted. It describes the last few minutes of radio activity,
// which is worth nothing after a reboot, and writing to flash on the packet path is
// the opposite of what this is for.

// Sixty-four entries, down from ninety-six, to pay for the text field growing from
// forty-eight bytes to the whole message: the ring is about ten kilobytes either
// way, and a message the screen can show in full is worth more than another
// thirty rows of adverts nobody scrolls back to.
// The activity counters the home screen's strip is drawn from. Declared here and
// defined below, so RiftRxLog::add() can feed them: the strip used to be derived by
// walking this ring, and deriving it is what made it wrong once the ring turned over.
// Feeding it from inside add() rather than beside the one call site means a second
// call site cannot be added that forgets to.
inline RiftActivity& riftActivity();

#define RIFT_RX_LOG_LINES 64
#define RIFT_AIR_TEXT_MAX 144   // MAX_TEXT_LEN is 160; a channel message also carries "sender: "
#define RIFT_AIR_SCOPE_MAX 12

// Direction, and for a transmit whether it reached the air.
#define RIFT_AIR_RX     0
#define RIFT_AIR_TX     1
#define RIFT_AIR_TXFAIL 2

// What a received packet was, once decoded. Set by MyMesh's handlers.
#define RIFT_AIR_K_NONE    0   // not decoded: someone else's traffic, or a type we do not read
#define RIFT_AIR_K_ADVERT  1   // who: the node
#define RIFT_AIR_K_CHAN    2   // who: the channel, text: "sender: text"
#define RIFT_AIR_K_DM      3   // who: the sender, text: the message
#define RIFT_AIR_K_ACK     4   // who: the node whose ack it was
#define RIFT_AIR_K_PATH    5   // who: the node whose route came back
#define RIFT_AIR_K_CTRL    6   // who: the responder, text: what it answered
#define RIFT_AIR_K_CLI     7   // who: the repeater, text: its reply
#define RIFT_AIR_K_TRACE   8

// How many packets can be in flight between being logged and being decoded. The
// Dispatcher holds a flood packet for up to 32 seconds before handing it up, and
// every packet it holds came from the same fixed pool - so one association per
// pool slot is exactly enough, and the pool is 16.
#define RIFT_AIR_INFLIGHT 16

struct RiftRxLog {
  struct Entry {
    uint32_t at_ms;
    // Which packet this row is. Assigned in ring order and never reused, so a row
    // can be named after it has been overwritten and the naming still fails
    // safely - see rowForSeq(). Starts at 1; 0 means "no row".
    uint32_t seq;
    // Signal on a receive; air time in milliseconds on a transmit.
    //
    // Reused rather than widened. RSSI and SNR describe a signal arriving and mean
    // nothing about one leaving, so a transmit row would have carried two dead
    // columns - and air time is the thing a transmit row should say instead, since it
    // is what the duty cycle is spent on. Two bytes hold 65 seconds, and no packet on
    // any spreading factor comes close.
    union {
      struct {
        int8_t snr4;     // SNR * 4, as the radio reports it
        int8_t rssi;
      } rx;
      uint16_t air_ms;
    };
    uint8_t  header;     // route type in bits 0-1, payload type in bits 2-5
    uint8_t  path_len;   // Packet's encoding: hash count and hash size
    uint8_t  len;        // whole packet, capped at 255 which no packet exceeds
    uint8_t  dir;        // RIFT_AIR_*
    // What the packet turned out to be, filled in after the fact by whichever
    // handler decoded it: an advert has a name, a message a sender and its text,
    // an ack the node it came from. A packet nobody could decode keeps kind 0
    // and is what the raw fields say it is. About 180 bytes an entry - eleven
    // kilobytes for the ring - so the air log can show the whole of "Per:
    // Godmorgon, er noen på lufta?" where it used to say "GRP F 3h 42".
    uint8_t  kind;       // RIFT_AIR_K_*
    // The first payload byte of a group packet is the channel hash - the one byte
    // of a channel's identity that travels in clear. Recorded on the packet path
    // for every GRP packet, decoded or not, so the air log can say which channel
    // a message nobody here can read was on, and put the same code beside the
    // ones it can. Valid when has_hash is set.
    uint8_t  chan_hash;
    uint8_t  has_hash;
    char     who[16];
    // The flood scope the packet came under. Empty when it carried no transport
    // codes, which is an unscoped flood or a direct packet; "?" when it was
    // scoped but under a key this node does not hold; else the scope's name.
    // Filled in by the handler, which is the one place both the packet and the
    // keys are to hand.
    char     scope[RIFT_AIR_SCOPE_MAX];
    char     text[RIFT_AIR_TEXT_MAX];
  };
  Entry lines[RIFT_RX_LOG_LINES];
  int head = RIFT_RX_LOG_LINES - 1;
  int count = 0;
  uint32_t total = 0;    // every packet ever heard, not just the ones still in the ring

  // Counted separately, because "how much have I heard" and "how much have I said"
  // are different questions and a combined figure answers neither. A node that has
  // heard 4000 packets and sent 3 is in a very different situation from one that has
  // sent 400.
  uint32_t total_tx = 0;

  // The next row number to hand out. Never 0, which is the "no row" value.
  uint32_t next_seq = 1;

  // Which row the packet currently being decoded belongs to, or 0 for "whatever is
  // newest" - the answer for a packet decoded in the same breath as it was logged,
  // and for anything the Dispatcher never logged at all, such as a loopback.
  uint32_t decoding_seq = 0;

  // Packets logged but not yet decoded. With no receive delay configured an entry
  // lives for a few statements - the Dispatcher logs the frame and decodes it
  // inside the same call - and the table is empty again by the time anything could
  // look at it. A receive delay is what makes entries outlive their call.
  struct InFlight {
    const void* pkt;
    uint32_t seq;
  };
  InFlight inflight[RIFT_AIR_INFLIGHT] = {};

  Entry* alloc(uint8_t dir, uint8_t header, uint8_t path_len, int len) {
    head = (head + 1) % RIFT_RX_LOG_LINES;
    if (count < RIFT_RX_LOG_LINES) count++;
    if (dir == RIFT_AIR_RX) {
      if (total < 0xFFFFFFFFu) total++;
    } else if (total_tx < 0xFFFFFFFFu) {
      total_tx++;
    }
    Entry* e = &lines[head];
    e->seq = next_seq++;
    if (next_seq == 0) next_seq = 1;   // 0 is reserved for "no row"
    e->at_ms = (uint32_t) millis();
    e->dir = dir;
    e->header = header;
    e->path_len = path_len;
    e->len = (uint8_t) (len > 255 ? 255 : (len < 0 ? 0 : len));
    e->kind = RIFT_AIR_K_NONE;
    e->chan_hash = 0;
    e->has_hash = 0;
    e->who[0] = 0;
    e->scope[0] = 0;
    e->text[0] = 0;
    return e;
  }

  // The channel hash of the packet most recently logged, either direction. Passed
  // separately from add()/addTx() because only a group packet has one, and the
  // caller has already worked out where the payload starts.
  void setLastHash(uint8_t hash) {
    if (count == 0) return;
    lines[head].chan_hash = hash;
    lines[head].has_hash = 1;
  }

  // The row carrying this number, or NULL once it has been overwritten.
  //
  // Row numbers are handed out in ring order, so how far back a row sits is the
  // difference between its number and the newest - no search, and the row that has
  // been overwritten is exactly the one whose distance has grown past count. The
  // subtraction is unsigned so it survives next_seq wrapping.
  Entry* rowForSeq(uint32_t seq) {
    if (count == 0 || seq == 0) return NULL;
    uint32_t back = lines[head].seq - seq;
    if (back >= (uint32_t) count) return NULL;   // aged out of the ring
    return &lines[(head - (int) back + RIFT_RX_LOG_LINES * 2) % RIFT_RX_LOG_LINES];
  }

  // Remember that this packet is the one just logged. Called for every received
  // packet the Dispatcher parses, whether or not it will be held before decoding,
  // because at that moment the newest row is still the right one and later it is
  // not.
  void bindPacket(const void* pkt) {
    if (pkt == NULL || count == 0) return;
    int free_idx = -1;
    for (int i = 0; i < RIFT_AIR_INFLIGHT; i++) {
      if (inflight[i].pkt == pkt) { inflight[i].seq = lines[head].seq; return; }
      if (inflight[i].pkt == NULL && free_idx < 0) free_idx = i;
    }
    // A pool slot reused without its packet ever being decoded leaves its old entry
    // behind; the branch above overwrites it, so the table cannot hold more distinct
    // pointers than the pool has packets and free_idx cannot run out in practice.
    if (free_idx >= 0) {
      inflight[free_idx].pkt = pkt;
      inflight[free_idx].seq = lines[head].seq;
    }
  }

  // Point the annotators at this packet's row for the duration of its decode, and
  // release the association. An unknown packet leaves decoding_seq at 0, which is
  // the old behaviour: annotate whatever is newest.
  void beginDecode(const void* pkt) {
    decoding_seq = 0;
    if (pkt == NULL) return;
    for (int i = 0; i < RIFT_AIR_INFLIGHT; i++) {
      if (inflight[i].pkt == pkt) {
        decoding_seq = inflight[i].seq;
        inflight[i].pkt = NULL;
        inflight[i].seq = 0;
        return;
      }
    }
  }

  void endDecode() { decoding_seq = 0; }

  // The row the annotators below write to: the packet being decoded, or the newest
  // row when nothing is being decoded.
  //
  // It used to be the newest row unconditionally, on the reasoning that the
  // Dispatcher logs a frame and hands it up inside the same call. That holds only
  // when nothing is held in between: with a receive delay configured, packet A is
  // logged and queued, packet B arrives and takes the newest row, and A's decode
  // then wrote A's sender and text onto B's signal measurements and timestamp. A
  // stayed blank, and if B had been a transmit the annotation was dropped entirely.
  Entry* annotationRow() {
    if (decoding_seq != 0) return rowForSeq(decoding_seq);   // NULL if it aged out
    return count == 0 ? NULL : &lines[head];
  }

  // The scope the receive came under. NULL or empty leaves it as unscoped; the
  // handler passes "?" for a scope it could not name.
  void setLastScope(const char* name) {
    if (name == NULL || name[0] == 0) return;
    Entry* e = annotationRow();
    if (e == NULL || e->dir != RIFT_AIR_RX) return;
    snprintf(e->scope, sizeof(e->scope), "%s", name);
  }

  // Called by the handler that decoded a packet. Only a receive is annotated; a
  // transmit's row says what was sent from its header, and nothing decodes it
  // afterwards.
  void annotateLast(uint8_t kind, const char* who, const char* text) {
    Entry* e = annotationRow();
    if (e == NULL || e->dir != RIFT_AIR_RX) return;
    e->kind = kind;
    if (who != NULL)  snprintf(e->who, sizeof(e->who), "%s", who);
    if (text != NULL) snprintf(e->text, sizeof(e->text), "%s", text);
  }

  void add(float snr, float rssi, uint8_t header, uint8_t path_len, int len,
           int activity_class = RIFT_ACT_UNKNOWN) {
    // Counted before the entry is filled in, and counted whatever happens to the
    // entry afterwards: this number is the twenty-minute strip, and it must not
    // depend on the row surviving in the ring.
    // Metadata alone cannot establish a well-formed envelope. The raw receive
    // hook supplies its read-only classification; other callers default UNKNOWN.
    riftActivityNote(&riftActivity(), (uint32_t) millis(), activity_class);

    Entry* e = alloc(RIFT_AIR_RX, header, path_len, len);
    // clamped rather than cast: a bad reading should not wrap into a plausible one
    int s4 = (int) (snr * 4.0f);
    e->rx.snr4 = (int8_t) (s4 < -128 ? -128 : (s4 > 127 ? 127 : s4));
    int r = (int) rssi;
    e->rx.rssi = (int8_t) (r < -128 ? -128 : (r > 127 ? 127 : r));
  }

  // A failed transmit still records its air time, and that number means something
  // different: how long the radio was held, not how long it was transmitting. The
  // send-timeout path in Dispatcher never adds to the air-time total at all, so a
  // timed-out row reads 0 rather than an invented figure.
  void addTx(bool ok, uint32_t air_ms, uint8_t header, uint8_t path_len, int len) {
    Entry* e = alloc(ok ? RIFT_AIR_TX : RIFT_AIR_TXFAIL, header, path_len, len);
    e->air_ms = (uint16_t) (air_ms > 65535u ? 65535u : air_ms);
  }

  // back == 0 is the newest
  const Entry* peek(int back) const {
    if (back < 0 || back >= count) return NULL;
    return &lines[(head - back + RIFT_RX_LOG_LINES * 2) % RIFT_RX_LOG_LINES];
  }
};

// One instance across both translation units: MyMesh writes it from the packet path,
// the UI reads it. A function-local static in an inline function is a single object,
// which a file-scope definition in a header would not be.
#ifdef RIFT_UMSH
// On a UMSHNO engine (ui-rift2/umsh/) every byte of zeroed internal RAM comes out
// of the engine's main stack, so the air log lives in PSRAM there, from the engine's
// never-freed allocator - one object, as below, built on first use.
extern "C" void* r2u_big_alloc(size_t bytes);
inline RiftRxLog& riftRxLog() {
  static RiftRxLog* log = new (r2u_big_alloc(sizeof(RiftRxLog))) RiftRxLog();
  return *log;
}
#else
inline RiftRxLog& riftRxLog() {
  static RiftRxLog log;
  return log;
}
#endif

// Same reasoning as riftRxLog(): the packet path writes it, the UI reads it, and a
// function-local static in an inline function is one object across both.
inline RiftActivity& riftActivity() {
  static RiftActivity act;
  return act;
}

// Tropo state lives beside the RX log because it is derived from the same thing:
// the path byte of every packet heard. Same single-object guarantee, same reason.
//
// Fed from the packet path and read from the UI, and deliberately nothing else -
// riftTropoStep is a mask, a compare and a counter, which is all that belongs on
// a path with no watchdog behind it. Announcing is the UI's job.
inline RiftTropo& riftTropoState() {
  static RiftTropo t = {};   // every field zero, however many the struct has
  return t;
}
