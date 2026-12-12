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

extern "C" void r2h_incoming_channel(int channel_index, const char* sender, const char* text, uint8_t hops) {
  if (!s_ready || text == NULL) return;
  r2::Channel ch;
  if (!r2::channelAt(channel_index, &ch)) return;
  // MeshCore's shape, which the screens read: the channel as the origin, and the
  // sender at the head of the line, where senderSplit() finds it.
  char line[R2_MAX_TEXT + 40];
  if (sender != NULL && sender[0] != 0) snprintf(line, sizeof(line), "%s: %s", sender, text);
  else snprintf(line, sizeof(line), "%s", text);
  uint8_t path = hops == 0xFF ? 0 : (uint8_t) (hops & 0x3F);
  if (r2::appIncoming(path, ch.name, line, RIFT_CONV_CHANNEL, (uint8_t) channel_index, NULL)) r2::sound(r2::SND_CHANNEL);
}

extern "C" void r2h_incoming_direct(const uint8_t key[32], const char* sender, const char* text) {
  if (!s_ready || key == NULL || text == NULL) return;
  // Keyed by the first six bytes of the public key, as every RIFT conversation is.
  if (r2::appIncoming(RIFT_PATH_UNKNOWN, sender ? sender : "?", text, RIFT_CONV_DM, 0, key)) r2::sound(r2::SND_DM);
}

extern "C" void r2h_delivered(uint32_t ticket, uint32_t trip_ms) {
  if (s_ready) r2::appDelivered(ticket, trip_ms);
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
