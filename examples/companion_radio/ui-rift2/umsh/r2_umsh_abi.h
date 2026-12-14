#ifndef R2_UMSH_ABI_H
#define R2_UMSH_ABI_H

/*
 * RIFT 2 over UMSHNO: the line between RIFT's screens and a UMSHNO engine.
 *
 * The UMSHNO engine is UMSHNO's own ESP32-S3 firmware - its protocol, its
 * cryptography, its entropy, its frame counters, its storage - built with RIFT 2's
 * presentation layer linked in where its own interface would be. Everything that
 * crosses is below. It is C so that either side can be written in anything that
 * can call C, and so that neither side's types leak into the other.
 *
 *   r2u_*  the engine provides; RIFT 2 calls (R2ModelUmsh.cpp, and r2u_big_alloc
 *          from the event and air logs' accessors in ui-rift/)
 *   r2h_*  RIFT 2 provides (R2HostUmsh.cpp); the engine's interface task calls
 *
 * Rules both sides keep:
 *
 * - Nothing secret crosses. No private key, channel key, frame counter or entropy
 *   ever appears in a parameter. A channel is an index and a fingerprint; a peer
 *   is its public key. A screen cannot leak what it never held.
 * - Strings are UTF-8, terminated, and copied by the callee before it returns.
 *   No pointer is kept across a call.
 * - Every r2h_* call is made from one task, the engine's interface task, never
 *   from an interrupt and never concurrently. RIFT 2 is single-threaded.
 * - r2u_* calls do not block on the radio: a send queues and returns.
 * - R2U_ABI_VERSION changes whenever any declaration here does. The engine reports
 *   the version it was built against, and RIFT 2 refuses to start on a mismatch
 *   rather than misread a struct.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define R2U_ABI_VERSION 3u

/* ======================================================================== *
 * The engine (UMSHNO), called by RIFT 2
 * ======================================================================== */

uint32_t r2u_abi_version(void);

/* ---- time and memory */
uint32_t r2u_now_ms(void);                       /* monotonic */
uint32_t r2u_now_utc(void);                      /* seconds; 0 while the wall clock is unset */
bool     r2u_set_utc(uint32_t secs);             /* a person typed the time */
void*    r2u_big_alloc(size_t bytes);            /* zeroed, PSRAM, never freed; NULL if none */
uint32_t r2u_free_heap_kb(void);

/* ---- this node */
size_t   r2u_node_name(char* out, size_t cap);   /* returns the length written */
bool     r2u_set_node_name(const char* utf8);
bool     r2u_self_key(uint8_t out[32]);          /* the node's Ed25519 public key */
size_t   r2u_engine_version(char* out, size_t cap);

struct r2u_radio {
  float   freq_mhz;
  float   bw_khz;
  uint8_t sf;
  uint8_t cr;                                    /* 5..8, as 4/5..4/8 */
  int8_t  tx_dbm;
  char    region[16];                            /* the regulatory region in force; "" if none */
  bool    enabled;                               /* the radio sends and listens */
};
bool     r2u_radio(struct r2u_radio* out);
/* The engine's vetted radio profiles, by index; changing one is the engine's
 * own setting and it refuses what it does not allow. */
int      r2u_profile_count(void);
bool     r2u_profile_name(int index, char* out, size_t cap);
int      r2u_profile_current(void);              /* -1 when the settings match none */
bool     r2u_set_profile(int index);
bool     r2u_set_radio_enabled(bool on);

/* ---- what the radio has heard */
uint32_t r2u_rx_count(void);
uint32_t r2u_last_rx_ms(void);                   /* r2u_now_ms() at the last frame; 0 if none */
float    r2u_last_rssi(void);
float    r2u_last_snr(void);

/* ---- channels, in the engine's order, which must not change while it runs */
int      r2u_channel_count(void);
/* fingerprint: stable and non-zero for the life of the channel, and not derived in
 * any way a key could be recovered from - it only tells two channels apart. */
bool     r2u_channel_at(int index, char* name, size_t cap, uint32_t* fingerprint);
bool     r2u_send_channel(int index, const char* utf8, size_t len);

/* ---- nodes: every UMSH node this one knows, saved as a contact or only heard
 *
 * A node is named by its whole 32-byte public key, everywhere: nothing is looked
 * up, matched or sent on a prefix of it. A shortened key is for a person to read
 * and is made on RIFT 2's side. The list is the engine's snapshot, most recently
 * heard first, refreshed by the engine between r2h_* calls; an index is good only
 * until the next r2h_* call, a key for as long as the node is known. */
#define R2U_NODE_NAME 32
#define R2U_UNKNOWN_I16 (-32768)
struct r2u_node {
  uint8_t  key[32];
  char     name[R2U_NODE_NAME];  /* its alias here, else what it says it is called; "" when unnamed */
  bool     contact;              /* saved: kept as a contact, in the engine's own storage */
  bool     verified;             /* its name and identity came signed by its key */
  bool     forwards;             /* it says it repeats others' frames */
  uint8_t  hops;                 /* radio links its last frame crossed, 1 = heard directly; 0 unknown */
  uint8_t  route;                /* repeaters on the learned route back to it; 0xFF none learned */
  uint8_t  reserved[3];
  int16_t  rssi_dbm;             /* its last frame, when heard directly; R2U_UNKNOWN_I16 otherwise */
  int16_t  snr_cb;               /* the same frame's SNR in centibels; R2U_UNKNOWN_I16 otherwise */
  uint32_t heard_ago_s;          /* seconds since it was last heard; UINT32_MAX never */
};
int      r2u_node_count(void);
bool     r2u_node_at(int index, struct r2u_node* out);
bool     r2u_node_find(const uint8_t key[32], struct r2u_node* out);
/* The address a person reads and types: the key in UMSH's base58, whole. */
size_t   r2u_address(const uint8_t key[32], char* out, size_t cap);

/* Contacts: the nodes kept, in UMSHNO's storage; they outlast a restart and a
 * switch to MeshCore and back. */
enum {
  R2U_CONTACT_OK = 0,          /* saved (or already was) */
  R2U_CONTACT_INVALID = 1,     /* not an address or a node link */
  R2U_CONTACT_SELF = 2,        /* this node's own address */
  R2U_CONTACT_FULL = 3,        /* as many contacts as the engine keeps */
  R2U_CONTACT_FAILED = 4,      /* the engine refused, or its storage did */
};
int      r2u_contact_capacity(void);
int      r2u_contact_count(void);
/* text: a node's whole base58 address, or its umsh:n: link. *key_out (32 bytes)
 * is the node saved, on R2U_CONTACT_OK. */
int      r2u_contact_add(const char* text, uint8_t key_out[32]);
int      r2u_contact_save(const uint8_t key[32]);    /* a node already known */
bool     r2u_contact_forget(const uint8_t key[32]);  /* stays known as heard; its conversation stays */

/* ---- announcing: UMSH's advertisement, this node's signed identity, sent when
 * a person asks and never on a schedule of RIFT's. Near: no flood hops, heard by
 * the nodes in range. Mesh: UMSHNO's own introduction, five flood hops with a
 * trace. What became of it comes back through r2h_announced(). */
enum { R2U_ANNOUNCE_NEAR = 0, R2U_ANNOUNCE_MESH = 1 };
enum {
  R2U_ANNOUNCE_FAILED = 0,     /* refused for another reason: nothing will be sent */
  R2U_ANNOUNCE_QUEUED = 1,     /* handed to the node; r2h_announced() follows */
  R2U_ANNOUNCE_RADIO_OFF = 2,  /* the radio is switched off: nothing will be sent */
  R2U_ANNOUNCE_BUSY = 3,       /* an announcement is already waiting to go */
};
int      r2u_announce(int scope);

/* ---- direct messages, to a node's whole key. The engine picks the route and
 * makes the retries; *ticket names the message in r2h_delivery(). */
enum { R2U_SEND_FAILED = 0, R2U_SEND_QUEUED = 1 };
int      r2u_send_direct(const uint8_t key[32], const char* utf8, size_t len, uint32_t* ticket);

/* Conversation kinds, as RIFT 2 numbers them (asserted in R2HostUmsh.cpp). */
#define R2U_CONV_CHANNEL 1
#define R2U_CONV_DM      2

/* A conversation was read on the panel: the engine keeps it read. kind is
 * R2U_CONV_CHANNEL (channel_index) or R2U_CONV_DM (key). */
void     r2u_conversation_read(int kind, int channel_index, const uint8_t key[32]);

/* ---- the board */
int      r2u_batt_percent(void);                 /* -1 when unknown */
bool     r2u_batt_external(void);                /* powered from outside */
uint16_t r2u_batt_mv(void);
enum { R2U_GPS_ABSENT = 0, R2U_GPS_OFF = 1, R2U_GPS_ON = 2 };
int      r2u_gps_state(void);
void     r2u_gps_set(bool on);
bool     r2u_gps_fix(int32_t* lat_e6, int32_t* lon_e6, int* sats);
bool     r2u_sound_available(void);
void     r2u_sound(int which);                   /* 0 direct, 1 channel, 2 near */

/* RIFT's own display settings (theme, banners, time zone...), which the engine
 * keeps in its storage as one opaque record. Not protocol state. */
int      r2u_settings_read(uint8_t* buf, int max);
bool     r2u_settings_write(const uint8_t* buf, int len);

void     r2u_reboot(void);

/* ---- the other engine */
/* True when a MeshCore engine is in the first app slot; its version in *version. */
bool     r2u_meshcore_info(char* version, size_t cap);
/* Asks the engine to restart into MeshCore. false: refused, nothing changed.
 * true: accepted - the engine flushes what it must (its frame counters, which
 * takes awaiting and so cannot happen inside this call), quiets the radio,
 * chooses MeshCore in otadata and restarts, shortly after this returns.
 * Accepted is not done: should a step fail after this returns, the engine says
 * so through r2h_notice() - and, if the radio was already stopped, restarts
 * into UMSHNO rather than MeshCore. */
bool     r2u_switch_to_meshcore(void);


/* ======================================================================== *
 * RIFT 2, called by the engine's interface task
 * ======================================================================== */

#define R2H_SCREEN_W 320
#define R2H_SCREEN_H 240

/* Key codes. Printable Latin-1 bytes are themselves; these are the rest. They are
 * RIFT 2's own (R2Core.h), asserted equal in R2HostUmsh.cpp. */
enum {
  R2H_K_LEFT = 0xB4, R2H_K_UP = 0xB5, R2H_K_DOWN = 0xB6, R2H_K_RIGHT = 0xB7,
  R2H_K_ENTER = 0x0D, R2H_K_BACK = 0x08, R2H_K_ESC = 0x1B, R2H_K_MENU = 0xF3, R2H_K_HOME = 0xF0,
};

/* The frame RIFT 2 draws into: R2H_SCREEN_W x R2H_SCREEN_H RGB565 pixels in native
 * byte order, owned by the engine, valid for the life of the device. Returns false
 * (and draws nothing, ever) on an ABI version mismatch. */
bool     r2h_begin(uint16_t* canvas);

/* Draws a frame if one is due or anything changed, and says which rows of the
 * canvas the panel now needs: up to max spans of rows [y0, y1). 0 means nothing to
 * send. *next_ms is how long until it wants calling again without input. */
struct r2h_span { int16_t y0, y1; };
int      r2h_frame(bool force, struct r2h_span* spans, int max, uint32_t* next_ms);

void     r2h_key(uint8_t key);
void     r2h_tap(int x, int y);
void     r2h_drag(int dy);
void     r2h_tick(void);                         /* at least once a second */

/* A message the engine received and has already stored in its own history.
 * text is len bytes of UTF-8, whole: RIFT 2 shows all of it. hops counts the
 * repeaters between, 0 heard directly, 0xFF unknown. */
void     r2h_incoming_channel(int channel_index, const char* sender_utf8, const char* text_utf8, size_t len, uint8_t hops);
void     r2h_incoming_direct(const uint8_t key[32], const char* sender_utf8, const char* text_utf8, size_t len, uint8_t hops);

/* What became of a direct message sent, by its ticket. Only the peer's
 * acknowledgment is DELIVERED; nothing else is ever shown as delivered.
 * trip_ms is R2H_TRIP_UNKNOWN when the send was not timed (one made before a
 * restart). */
enum {
  R2H_DELIVERED = 1,           /* the peer's radio acknowledged every fragment */
  R2H_DELIVERED_FLOOD = 2,     /* acknowledged, after a flood replaced the route */
  R2H_UNCONFIRMED = 3,         /* not acknowledged: it may not have arrived */
  R2H_UNDELIVERED = 4,         /* it did not go where the peer could read it */
};
#define R2H_TRIP_UNKNOWN 0xFFFFFFFFu
void     r2h_delivery(uint32_t ticket, int outcome, uint32_t trip_ms);

/* The engine's history, at start: after r2h_begin and before any r2h_incoming_*,
 * every stored message to be shown, oldest first, once. state is 0 for a message
 * that takes no acknowledgment (received, or sent on a channel), R2H_PENDING for
 * a direct one still waiting - its ticket comes back through r2h_delivery() -
 * or one of the outcomes above. */
#define R2H_PENDING 5
struct r2h_stored {
  int         kind;             /* R2U_CONV_CHANNEL or R2U_CONV_DM */
  int         channel_index;
  uint8_t     key[32];          /* R2U_CONV_DM: the peer */
  bool        outgoing;
  bool        unread;           /* the conversation holds unread messages: said once, on any of its messages */
  uint8_t     hops;             /* as for r2h_incoming_*; received only */
  const char* sender;           /* received: who; sent: the conversation's name */
  const char* text;
  size_t      len;
  uint32_t    utc;              /* 0 when the clock was unknown */
  int         state;
  uint32_t    ticket;
};
void     r2h_restore(const struct r2h_stored* message);

/* What became of an announcement r2u_announce() queued. */
enum {
  R2H_ANNOUNCE_SENT = 1,       /* the radio transmitted it */
  R2H_ANNOUNCE_NOT_SENT = 2,   /* the node or the radio gave it up before it went */
  R2H_ANNOUNCE_UNCONFIRMED = 3,/* no word from the radio within a minute */
};
void     r2h_announced(int outcome);

/* A short line from the engine to whoever is looking: what became of a request
 * that could not answer at once (a protocol switch). warn: something failed. */
void     r2h_notice(const char* text_utf8, bool warn);

#ifdef __cplusplus
}
#endif

#endif /* R2_UMSH_ABI_H */
