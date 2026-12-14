#pragma once

// What the RIFT 2 screens share: settings, the message services, the conversation
// model, and the handful of ways one screen sends you to another.

#include "R2Core.h"
#include "../ui-rift/RiftEventLog.h"
#include "../ui-rift/RiftRxLog.h"
#include "../ui-rift/RiftRepeater.h"
#include "../ui-rift/RiftScopes.h"
#include "../ui-rift/RiftMutes.h"
#include "../ui-rift/RiftClock.h"
#include "../ui-rift/RiftMsgLog.h"

namespace r2 {

// ---- settings
//
// Stored in /rift.cfg, the file the classic UI wrote, in the layout it wrote it:
// flags, radar watches, channel scopes, timezone, mutes, favourites. RIFT 2 appends
// one section of its own after those, so a device upgraded from the classic build
// keeps every setting, and one flashed back loses only what the classic build never
// had. R2App.cpp has the codec; test/test_rift2_logic walks it both ways.
struct Config {
  uint8_t theme = THEME_NIGHT;
  bool always_on = false;       // the screen never sleeps
  bool sound_on = true;
  bool banner_on = true;        // a message arriving elsewhere shows in the strip
  bool legend_on = true;        // the key legend along the bottom
  bool onboarded = false;       // the first-run card has been seen
  int  tz_quarters = 0;         // display only; every stored time is UTC
};
extern Config cfg;

void configLoad();
void configSave();
// The codec, on a buffer: used by configLoad/configSave and by the tests.
int  configEncode(uint8_t* buf, int max);
bool configDecode(const uint8_t* buf, int len);

// ---- time, for a person
uint32_t localTime(uint32_t utc);
// "14:32", or "--:--" when the clock or the stamp is not real.
void clockText(uint32_t utc, char* out, size_t n);
void ageText(uint32_t ms_since, char* out, size_t n);

// ---- services
RiftMsgLog& msgLog();
RiftUnread& unread();
RiftDrafts& drafts();

// ---- conversations
struct Conv {
  RiftConvKey key;
  bool is_channel;
  uint8_t channel_idx;
  uint8_t peer[RIFT_CONV_PEER_LEN];   // the peer's key, as much of it as names the conversation
  char name[32];             // as stored: UTF-8
  bool is_room;
  bool muted;
  bool has_draft;
  bool has_history;
  uint8_t unread;
  uint32_t last_ts;
  char preview[56];          // display bytes: the newest line, ready to draw
};

RiftConvKey channelConv(int idx);
bool convMuted(const RiftConvKey& k);
bool convForChannel(int idx, Conv* out);
bool convForPeer(const uint8_t* key, Conv* out);    // RIFT_CONV_PEER_LEN bytes
// Channels in slot order, then direct conversations by their newest message. With
// a filter, every contact that can take a message and matches is offered too -
// that is how a first message to somebody starts.
int  convList(Conv* dest, int max, const char* filter);
// The conversation with the most recent unread message, for "go to unread".
bool convNewestUnread(Conv* out);

// ---- message rows
// The sender at the head of a channel message, resolved against the contact table
// where the split is ambiguous. Returns bytes to skip, 0 when there is no sender.
int  senderSplit(const char* text, char* out, int out_sz);
// The identity colour for a history row, or 0 for none.
Color entryColour(const RiftMsgLog::Entry* e);
// A route as names: "A > ? > B". *ambiguous counts hops that resolved to several.
void routeText(const uint8_t* path, uint8_t path_len, char* out, size_t n, int* ambiguous);
// A colour that is legible on the current field for an identity hue. The identity
// colours sit at 4.5:1 on both black and white; this is the place to change that.
Color identityInk(Color c);

// ---- going places
void openThread(const Conv& c);
void openNode(const Heard& h, bool heard);
void openNodeActions(const uint8_t* key);           // RIFT_CONV_PEER_LEN bytes
void openRepeater(const uint8_t* key6, bool for_room_login);
void openAirLog();
void openEventLog();
void openDiagnostics();
void openOnboarding();
void openKeysHelp();
void openNordic(Field* f, char base);
void startDiscover();
void flowAddContact();          // CAP_CONTACT_ADD
void flowNewChannel();
void flowRemoveChannel(int idx);
void flowChannelScope(int idx);
void toggleChannelMute(int idx);

// ---- from the task
void drawBoot(Gfx& g, const char* status, const char* version_line);
bool threadShowing(const RiftConvKey& k);
void appBegin(Gfx* g);
// A message arrived. Returns true when it should make noise and light: false for
// a muted channel.
// hops_known false: how far it came is not known, and nothing is said about it
// (path_len 0xFF is MeshCore's "direct message", not "unknown").
bool appIncoming(uint8_t path_len, const char* from_name, const char* text,
                 uint8_t conv_kind, uint8_t channel_idx, const uint8_t* peer, bool hops_known = true);
void appDelivered(uint32_t ack_hash, uint32_t trip_ms);
// The engine gave up on a direct message: it was not acknowledged. Shown as "no
// ack", never as delivered.
void appUnacknowledged(uint32_t ack_hash);
// What became of an announce() (R2Model.h): ANNOUNCED_*.
enum { ANNOUNCED_SENT = 1, ANNOUNCED_NOT_SENT = 2, ANNOUNCED_UNCONFIRMED = 3 };
void appAnnounced(int outcome);
void appNear(const char* name, bool is_wifi);
void appTick();

// ---- views, one instance each (defined beside their classes)
View* homeView();
View* meshView();
View* scanView();
View* systemView();

}  // namespace r2
