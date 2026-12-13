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

#define R2U_ABI_VERSION 2u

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

/* ---- peers: people this node can message directly, most recently heard first */
int      r2u_peer_count(void);
int      r2u_peer_capacity(void);
bool     r2u_peer_at(int index, uint8_t key[32], char* name, size_t cap, uint32_t* last_heard_utc);

enum { R2U_SEND_FAILED = 0, R2U_SEND_QUEUED = 1, R2U_SEND_ROUTED = 2 };
/* *ticket comes back through r2h_delivered() when the peer confirms. */
int      r2u_send_direct(const uint8_t key[32], const char* utf8, size_t len, uint32_t* ticket);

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

/* A message the engine received and has already stored in its own history. */
void     r2h_incoming_channel(int channel_index, const char* sender_utf8, const char* text_utf8, uint8_t hops);
void     r2h_incoming_direct(const uint8_t key[32], const char* sender_utf8, const char* text_utf8);
void     r2h_delivered(uint32_t ticket, uint32_t trip_ms);

/* A short line from the engine to whoever is looking: what became of a request
 * that could not answer at once (a protocol switch). warn: something failed. */
void     r2h_notice(const char* text_utf8, bool warn);

#ifdef __cplusplus
}
#endif

#endif /* R2_UMSH_ABI_H */
