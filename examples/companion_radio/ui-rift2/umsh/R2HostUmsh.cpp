// RIFT 2 hosted by a UMSHNO engine: the r2h_* half of r2_umsh_abi.h.
//
// This is what UITask.cpp is to the MeshCore engine - the loop that draws frames,
// works out which rows changed, and hands RIFT 2 its input and its messages - with
// the hardware left to the engine. The engine owns the panel, the keyboard, the
// trackball, the touch controller and the radio; it calls in here from its one
// interface task, and sends the rows this returns to the panel itself.
//
// Nothing here allocates, and nothing runs before r2h_begin(): the presentation
// layer has no static constructors (checked by the engine's build, which links no
// C++ start-up code), and its large state comes from r2u_big_alloc().

#include "R2App.h"
#include "R2Flush.h"
#include "r2_umsh_abi.h"

static_assert(R2H_SCREEN_W == r2::SCREEN_W && R2H_SCREEN_H == r2::SCREEN_H, "canvas size drift");
static_assert((int) R2H_K_UP == (int) r2::K_UP && (int) R2H_K_DOWN == (int) r2::K_DOWN
              && (int) R2H_K_LEFT == (int) r2::K_LEFT && (int) R2H_K_RIGHT == (int) r2::K_RIGHT
              && (int) R2H_K_ENTER == (int) r2::K_ENTER && (int) R2H_K_BACK == (int) r2::K_BACK
              && (int) R2H_K_ESC == (int) r2::K_ESC && (int) R2H_K_MENU == (int) r2::K_MENU
              && (int) R2H_K_HOME == (int) r2::K_HOME,
              "key code drift: r2_umsh_abi.h must match R2Core.h");
static_assert(sizeof(r2h_span) == sizeof(r2::RowSpan), "span layout drift");

static r2::Gfx s_gfx;
static uint32_t s_row_hash[R2H_SCREEN_H];
static bool s_ready = false;
static bool s_force = true;
static uint32_t s_next_ms = 0;

extern "C" bool r2h_begin(uint16_t* canvas) {
  if (s_ready) return true;
  // A struct read with the wrong layout is worse than a blank screen.
  if (canvas == NULL || r2u_abi_version() != R2U_ABI_VERSION) return false;
  s_gfx.attach(canvas, r2::SCREEN_W, r2::SCREEN_H);
  // Settings first, so the theme is right from the first frame.
  r2::appBegin(&s_gfx);
  riftLogf("RIFT 2 on UMSHNO, interface %u", (unsigned) R2U_ABI_VERSION);
  s_ready = true;
  s_force = true;
  return true;
}

extern "C" int r2h_frame(bool force, struct r2h_span* spans, int max, uint32_t* next_ms) {
  if (!s_ready || spans == NULL || max <= 0) return 0;
  const uint32_t now = r2::nowMs();
  const bool due = (int32_t) (now - s_next_ms) >= 0;
  if (!(force || s_force || due || r2::shell().takeDirty())) {
    if (next_ms) *next_ms = s_next_ms - now;
    return 0;
  }
  int wait = r2::shell().render();
  r2::shell().takeDirty();
  if (wait < 16) wait = 16;
  s_next_ms = now + (uint32_t) wait;
  if (next_ms) *next_ms = (uint32_t) wait;

  // The same row diff the MeshCore engine uses: rows whose hash moved, in as few
  // runs as is sensible. The panel shares its bus with the radio on this board too.
  int rows = 0;
  int n = r2::flushDiff(s_gfx.buffer(), r2::SCREEN_W, r2::SCREEN_H, s_row_hash, force || s_force, 6,
                        (r2::RowSpan*) spans, max, &rows);
  s_force = false;
  return n;
}

extern "C" void r2h_key(uint8_t key) { if (s_ready) r2::shell().key(key); }
extern "C" void r2h_tap(int x, int y) { if (s_ready) r2::shell().tap(x, y); }
extern "C" void r2h_drag(int dy) { if (s_ready) r2::shell().drag(dy); }
extern "C" void r2h_tick(void) { if (s_ready) r2::appTick(); }

// ---- what arrives -----------------------------------------------------------
//
// A UMSH message can be ten times what one line of RIFT 2's history holds (1600
// bytes against R2_MAX_TEXT). It is never cut short: a longer one becomes
// consecutive lines marked "(1/3)", "(2/3)"..., split on a character, at a space
// where there is one, each line holding as much as fits beside its sender.

static_assert(R2U_CONV_CHANNEL == RIFT_CONV_CHANNEL && R2U_CONV_DM == RIFT_CONV_DM, "conversation kind drift");
static_assert(R2H_TRIP_UNKNOWN == RIFT_TRIP_UNKNOWN, "unknown trip drift");
static_assert((int) R2U_ANNOUNCE_FAILED == (int) r2::ANNOUNCE_FAILED && (int) R2U_ANNOUNCE_QUEUED == (int) r2::ANNOUNCE_QUEUED
              && (int) R2U_ANNOUNCE_RADIO_OFF == (int) r2::ANNOUNCE_RADIO_OFF && (int) R2U_ANNOUNCE_BUSY == (int) r2::ANNOUNCE_BUSY,
              "announce result drift");
static_assert((int) R2H_ANNOUNCE_SENT == (int) r2::ANNOUNCED_SENT && (int) R2H_ANNOUNCE_NOT_SENT == (int) r2::ANNOUNCED_NOT_SENT
              && (int) R2H_ANNOUNCE_UNCONFIRMED == (int) r2::ANNOUNCED_UNCONFIRMED, "announce outcome drift");
#if defined(__xtensa__)
// The layouts the engine's #[repr(C)] mirrors assert too (rift_abi.rs).
static_assert(sizeof(struct r2u_node) == 80, "r2u_node layout drift");
static_assert(sizeof(struct r2h_stored) == 68, "r2h_stored layout drift");
#endif

// How many bytes of text, from `text`, fit in `room`: on a character boundary, at
// the last space in its second half when there is one. Never 0 while text remains.
static size_t partLen(const char* text, size_t len, size_t room) {
  if (len <= room) return len;
  size_t n = room;
  while (n > 0 && ((uint8_t) text[n] & 0xC0) == 0x80) n--;     // not inside a character
  if (n == 0) {                                                  // a room smaller than one character
    n = 1;
    while (n < len && ((uint8_t) text[n] & 0xC0) == 0x80) n++;
    return n;
  }
  for (size_t i = n; i > room / 2; i--) if (text[i - 1] == ' ') return i;
  return n;
}

static int partCount(const char* text, size_t len, size_t room) {
  int n = 0;
  while (len > 0) { size_t k = partLen(text, len, room); text += k; len -= k; n++; }
  return n > 0 ? n : 1;
}

// The text, stopped at a NUL if one is inside it (a C string cannot carry one).
static size_t textLen(const char* text, size_t len) {
  size_t n = 0;
  while (text != NULL && n < len && text[n] != 0) n++;          // no memchr: the kit's libc has none
  return n;
}

// Calls fn(line) for each line `text` takes: "sender: " ahead of each when sender
// is given, "(k/n) " when there is more than one.
template <class Fn>
static void eachLine(const char* sender, const char* text, size_t len, Fn fn) {
  len = textLen(text, len);
  size_t head = (sender != NULL && sender[0] != 0) ? strlen(sender) + 2 : 0;
  if (head > R2_MAX_TEXT / 2) head = R2_MAX_TEXT / 2;           // a name cannot leave no room
  size_t room = R2_MAX_TEXT - head;
  int parts = len <= room ? 1 : partCount(text, len, room - 8);
  if (parts > 1) room -= 8;                                      // "(99/99) " at most
  char line[R2_MAX_TEXT + 1];
  for (int k = 1; k <= parts; k++) {
    size_t n = partLen(text, len, room);
    int used = 0;
    if (head) used = snprintf(line, sizeof(line), "%.*s: ", (int) (head - 2), sender);
    if (parts > 1) used += snprintf(line + used, sizeof(line) - (size_t) used, "(%d/%d) ", k, parts);
    if ((size_t) used + n > R2_MAX_TEXT) n = R2_MAX_TEXT - (size_t) used;
    memcpy(line + used, text, n);
    line[used + (int) n] = 0;
    fn(line, k == 1);
    text += n; len -= n;
    if (len == 0) break;
  }
}

extern "C" void r2h_incoming_channel(int channel_index, const char* sender, const char* text, size_t len, uint8_t hops) {
  if (!s_ready || text == NULL) return;
  r2::Channel ch;
  if (!r2::channelAt(channel_index, &ch)) return;
  // MeshCore's shape, which the screens read: the channel as the origin, and the
  // sender at the head of the line, where senderSplit() finds it.
  uint8_t path = hops == 0xFF ? 0 : (uint8_t) (hops & 0x3F);
  bool noise = false;
  eachLine(sender, text, len, [&](const char* line, bool first) {
    bool loud = r2::appIncoming(path, ch.name, line, RIFT_CONV_CHANNEL, (uint8_t) channel_index, NULL, hops != 0xFF);
    if (first) noise = loud;
  });
  if (noise) r2::sound(r2::SND_CHANNEL);
}

extern "C" void r2h_incoming_direct(const uint8_t key[32], const char* sender, const char* text, size_t len, uint8_t hops) {
  if (!s_ready || key == NULL || text == NULL) return;
  // Keyed by the whole public key: RIFT_CONV_PEER_LEN is 32 in this build.
  static_assert(RIFT_CONV_PEER_LEN == 32, "a UMSH conversation is named by the whole key");
  const char* who = (sender != NULL && sender[0] != 0) ? sender : "?";
  uint8_t path = hops == 0xFF ? 0 : (uint8_t) (hops & 0x3F);
  bool noise = false;
  eachLine(NULL, text, len, [&](const char* line, bool first) {
    bool loud = r2::appIncoming(path, who, line, RIFT_CONV_DM, 0, key, hops != 0xFF);
    if (first) noise = loud;
  });
  if (noise) r2::sound(r2::SND_DM);
}

extern "C" void r2h_delivery(uint32_t ticket, int outcome, uint32_t trip_ms) {
  if (!s_ready) return;
  // Acknowledged is the only thing ever shown as delivered.
  if (outcome == R2H_DELIVERED || outcome == R2H_DELIVERED_FLOOD) r2::appDelivered(ticket, trip_ms);
  else if (outcome == R2H_UNCONFIRMED || outcome == R2H_UNDELIVERED) r2::appUnacknowledged(ticket);
}

extern "C" void r2h_restore(const struct r2h_stored* m) {
  if (!s_ready || m == NULL || m->text == NULL) return;
  RiftConvKey conv = riftConvUnknown();
  if (m->kind == RIFT_CONV_CHANNEL) conv = r2::channelConv(m->channel_index);
  else if (m->kind == RIFT_CONV_DM) conv = riftConvDM(m->key);
  if (conv.kind == RIFT_CONV_UNKNOWN) return;
  const char* who = (m->sender != NULL && m->sender[0] != 0) ? m->sender : "?";
  char origin[62];
  if (m->outgoing) snprintf(origin, sizeof(origin), "to %s:", who);
  else if (m->kind == RIFT_CONV_CHANNEL) {
    r2::Channel ch;
    if (!r2::channelAt(m->channel_index, &ch)) return;
    if (m->hops == 0xFF) snprintf(origin, sizeof(origin), "%s:", ch.name);
    else snprintf(origin, sizeof(origin), "(%d) %s:", (int) (m->hops & 0x3F), ch.name);
  } else if (m->hops == 0xFF) snprintf(origin, sizeof(origin), "%s:", who);
  else snprintf(origin, sizeof(origin), "(%d) %s:", (int) (m->hops & 0x3F), who);
  // A channel line carries its sender ahead of the text, as one arriving does.
  const char* lead = (!m->outgoing && m->kind == RIFT_CONV_CHANNEL) ? m->sender : NULL;
  eachLine(lead, m->text, m->len, [&](const char* line, bool) {
    RiftMsgLog::Entry* e = r2::msgLog().add(m->utc, conv, origin, line, m->outgoing);
    if (e == NULL || !m->outgoing || m->kind != RIFT_CONV_DM) return;
    // Every line of a long message shares its fate, as they share its ticket.
    e->expected_ack = m->ticket;                                // never 0 from the engine for a direct one
    if (m->state == R2H_DELIVERED || m->state == R2H_DELIVERED_FLOOD) {
      e->delivered = true;
      e->trip_ms = RIFT_TRIP_UNKNOWN;
    } else if (m->state == R2H_UNCONFIRMED || m->state == R2H_UNDELIVERED) {
      e->timeout_ms = 1;
      e->sent_at_ms = r2::nowMs() - 2;
      e->timeout_logged = true;
    } else if (m->state != R2H_PENDING) {
      e->expected_ack = 0;                                      // nothing was asked of the peer
    }
  });
  // Said on every message of an unread conversation; marked once.
  if (m->unread && r2::unread().count(conv) == 0) r2::unread().mark(conv);
  r2::shell().invalidate();
}

extern "C" void r2h_announced(int outcome) {
  if (s_ready) r2::appAnnounced(outcome);
}

extern "C" void r2h_notice(const char* text, bool warn) {
  if (!s_ready || text == NULL) return;
  riftLogf("engine: %s", text);
  r2::shell().toast(text, warn ? 4000 : 2400, warn ? r2::TOAST_WARN : r2::TOAST_OK);
}

// Virtual destructors reference sized delete; nothing in RIFT 2 is ever deleted
// (every view and sheet lives for the life of the device), so it is never called.
// Weak, so a real allocator's wins wherever there is one.
__attribute__((weak)) void operator delete(void*, size_t) noexcept {}
__attribute__((weak)) void operator delete(void*) noexcept {}
