#include "UITask.h"
#include "R2App.h"
#include "R2Flush.h"
#include "../ui-rift/RiftScreenDump.h"
#include "../MyMesh.h"
#include "target.h"
#include <stdarg.h>

#ifndef RIFT_DISPLAY
  #error "ui-rift2 draws into ST7789NativeDisplay's canvas; build it with RIFT_DISPLAY"
#endif

#ifndef RIFT_VERSION
  #define RIFT_VERSION "2.0.0-dev"
#endif
#ifndef AUTO_OFF_MILLIS
  #define AUTO_OFF_MILLIS 15000
#endif

#ifdef RIFT_SPEAKER
  #include <helpers/ui/TDeckSpeaker.h>
  static TDeckSpeaker rift_speaker;
  // Three patterns, meant to be told apart without looking, and not equally
  // insistent. A message is a thing to deal with when you look; a watched device
  // arriving is the one thing here worth acting on now. So the rising three notes
  // are the device, and the messages sit an octave lower at under half the gain.
  // No sound for an acknowledgement: you are looking at the screen when you send.
  static const TDeckSpeaker::Step SND_PAT_DM[]   = { {523, 70}, {659, 90} };
  static const TDeckSpeaker::Step SND_PAT_CHAN[] = { {440, 130} };
  static const TDeckSpeaker::Step SND_PAT_NEAR[] = { {880, 70}, {1175, 70}, {1568, 110} };
  #define SND_GAIN_MSG   45
  #define SND_GAIN_NEAR 100
#endif

static UITask* s_task = NULL;
static r2::Gfx s_gfx;
static uint32_t s_row_hash[r2::SCREEN_H];
static int s_last_key = 0;
static int s_touch_x = -1, s_touch_y = -1;

// ---- measurements --------------------------------------------------------------
//
// LOOP is how long the radio waits between services: one turn of the main loop.
// FLUSH is how long the bus it shares with the panel was held for a frame, and
// ROWS is how much of what was drawn actually had to be sent. The maxima are the
// numbers that matter - a mean hides the one frame that cost a packet.
static uint32_t s_loop_prev_us = 0, s_loop_max_us = 0, s_loop_count = 0, s_loop_skipped = 0;
static uint64_t s_loop_total_us = 0;
static bool s_loop_seen = false, s_loop_perturbed = false;
static uint32_t s_frames = 0, s_frames_sent = 0, s_flush_max_us = 0, s_draw_max_us = 0;
static uint64_t s_flush_total_us = 0, s_rows_sent = 0;
static uint16_t s_msg_wakes = 0;
static uint32_t s_last_wake_ms = 0;

RiftBootMark rift_boot_marks[RIFT_BOOT_MARKS];
uint8_t rift_boot_mark_count = 0;

void riftBootMark(const char* name) {
  if (rift_boot_mark_count >= RIFT_BOOT_MARKS) return;
  rift_boot_marks[rift_boot_mark_count].name = name;
  rift_boot_marks[rift_boot_mark_count].at_ms = millis();
  rift_boot_mark_count++;
}

static void versionLine(char* out, size_t n) {
  // our version, and the MeshCore it is built on - a fork should say both
  const char* ver = FIRMWARE_VERSION;
  const char* dash = strchr(ver, '-');
  int len = dash ? (int) (dash - ver) : (int) strlen(ver);
  snprintf(out, n, "RIFT %s  " R2_S_BULLET "  MeshCore %.*s", RIFT_VERSION, len, ver);
}

void riftDrawBootScreen(DisplayDriver& disp, const char* status) {
  uint16_t* fb = display.canvasBuffer();
  if (fb == NULL) {
    // No canvas: the driver is drawing straight to the panel. Say something
    // rather than nothing.
    disp.setTextSize(3);
    disp.drawTextLeftAlign(28, 80, "RIFT");
    disp.setTextSize(1);
    if (status != NULL) disp.drawTextLeftAlign(28, 180, status);
    return;
  }
  r2::Gfx g;
  g.attach(fb, r2::SCREEN_W, r2::SCREEN_H);
  char ver[56];
  versionLine(ver, sizeof(ver));
  r2::drawBoot(g, status, ver);
}

// ---- screen dump, see ../ui-rift/RiftScreenDump.h --------------------------------
//
// Recorded here and acted on from loop(): the parser runs inside the mesh loop,
// and the frame it wants does not exist until the UI has drawn it.
static volatile bool s_dump_pending = false;
static volatile int  s_dump_nav = -1;

void riftRequestScreenDump(int nav) {
  s_dump_nav = nav;
  s_dump_pending = true;
}

#ifdef RIFT_TEST_INPUT
// Keys from the bench (CMD_RIFT_TEST_KEYS), pressed one per loop from loop().
static volatile uint8_t s_test_keys[64];
static volatile uint32_t s_test_at[64];  // micros() when each key arrived
static volatile uint8_t s_test_head = 0, s_test_tail = 0;

// Responsiveness, as the UMSHNO engine's rift-qual measures it: from a key
// reaching the firmware to the end of the transfer of the first frame drawn
// after it, and what each frame cost. Read and reset by CMD_RIFT_TEST_PERF.
struct PerfStat {
  uint32_t n, max; uint64_t sum;
  void add(uint32_t us) { n++; sum += us; if (us > max) max = us; }
  uint32_t mean() const { return n ? (uint32_t) (sum / n) : 0; }
};
static PerfStat s_perf_lat, s_perf_render, s_perf_xfer;
static uint32_t s_perf_rows = 0, s_perf_calls = 0;
static uint32_t s_perf_pending = 0;  // micros() of the oldest key not yet drawn; 0 none

void riftInjectKeys(const uint8_t* keys, int n) {
  uint32_t now = micros() | 1;
  for (int i = 0; i < n; i++) {
    uint8_t next = (uint8_t) ((s_test_tail + 1) % sizeof(s_test_keys));
    if (next == s_test_head) break;
    s_test_keys[s_test_tail] = keys[i];
    s_test_at[s_test_tail] = now;
    s_test_tail = next;
  }
}

static uint8_t nextTestKey() {
  if (s_test_head == s_test_tail) return 0;
  uint8_t k = s_test_keys[s_test_head];
  if (s_perf_pending == 0) s_perf_pending = s_test_at[s_test_head];
  s_test_head = (uint8_t) ((s_test_head + 1) % sizeof(s_test_keys));
  return k;
}

static void perfFrame(uint32_t render_us, uint32_t xfer_us, int spans, int rows) {
  s_perf_calls++;
  s_perf_render.add(render_us);
  if (spans > 0) { s_perf_xfer.add(xfer_us); s_perf_rows += (uint32_t) rows; }
  if (s_perf_pending != 0) { s_perf_lat.add(micros() - s_perf_pending); s_perf_pending = 0; }
}

int riftPerfReport(char* out, int max) {
  int n = snprintf(out, (size_t) max,
                   "RIFTPERF k=%u lm=%u lx=%u d=%u rm=%u rx=%u s=%u r=%u cm=0 cx=0 xm=%u xx=%u c=%u f=%u",
                   (unsigned) s_perf_lat.n, (unsigned) s_perf_lat.mean(), (unsigned) s_perf_lat.max,
                   (unsigned) s_perf_render.n, (unsigned) s_perf_render.mean(), (unsigned) s_perf_render.max,
                   (unsigned) s_perf_xfer.n, (unsigned) s_perf_rows, (unsigned) s_perf_xfer.mean(),
                   (unsigned) s_perf_xfer.max, (unsigned) s_perf_calls, (unsigned) getCpuFrequencyMhz());
  s_perf_lat = PerfStat(); s_perf_render = PerfStat(); s_perf_xfer = PerfStat();
  s_perf_rows = 0; s_perf_calls = 0;
  return n < max ? n : max - 1;
}
#endif

static void streamFrame() {
  const uint16_t* fb = display.frameBuffer();
  if (fb == NULL) return;
  const uint16_t w = r2::SCREEN_W, h = r2::SCREEN_H;
  const uint8_t hdr[8] = { (uint8_t) (w & 0xFF), (uint8_t) (w >> 8), (uint8_t) (h & 0xFF), (uint8_t) (h >> 8), 16, 0, 0, 0 };
  Serial.write((const uint8_t*) "RIFTSCRN", 8);
  Serial.write(hdr, sizeof(hdr));
  Serial.write((const uint8_t*) fb, (size_t) w * h * 2);
  // A tail of zeros: one capture in four used to arrive a USB packet short, the
  // last one waiting in the peripheral for more data behind it. This is that data.
  static const uint8_t pad[64] = { 0 };
  for (int i = 0; i < 8; i++) Serial.write(pad, sizeof(pad));
  Serial.flush();
}

// ---- the device half of R2Model.h that needs this task --------------------------
namespace r2 {

void deviceRadarService();
void deviceRadarAttach(void (*near_fn)(const char*, bool));

int  battPercent() { return s_task ? s_task->battPercent() : 0; }
bool battCharging() { return s_task ? s_task->battExternal() : false; }
uint16_t battMv() { return s_task ? s_task->battMilliVolts() : 0; }
void reboot() { if (s_task) s_task->shutdown(true); }

bool soundAvailable() {
#ifdef RIFT_SPEAKER
  return true;
#else
  return false;
#endif
}

void sound(int which) {
#ifdef RIFT_SPEAKER
  switch (which) {
    case SND_DM:      rift_speaker.play(SND_PAT_DM, 2, SND_GAIN_MSG); break;
    case SND_CHANNEL: rift_speaker.play(SND_PAT_CHAN, 1, SND_GAIN_MSG); break;
    case SND_NEAR:    rift_speaker.play(SND_PAT_NEAR, 3, SND_GAIN_NEAR); break;
    default: break;
  }
#else
  (void) which;
#endif
}

static const char* resetReason(bool* bad) {
  esp_reset_reason_t r = esp_reset_reason();
  if (bad) *bad = (r == ESP_RST_PANIC || r == ESP_RST_BROWNOUT);
  switch (r) {
    case ESP_RST_POWERON:   return "power on";
    case ESP_RST_SW:        return "sw restart";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "int wdt";
    case ESP_RST_TASK_WDT:  return "task wdt";
    case ESP_RST_WDT:       return "wdt";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT:       return "ext reset";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    default:                return "unknown";
  }
}

static void slowestPhase(int* worst, uint32_t* worst_ms) {
  *worst = 0; *worst_ms = 0;
  for (int i = 0; i < rift_boot_mark_count; i++) {
    uint32_t prev = (i == 0) ? 0 : rift_boot_marks[i - 1].at_ms;
    uint32_t gap = rift_boot_marks[i].at_ms - prev;
    if (gap > *worst_ms) { *worst = i; *worst_ms = gap; }
  }
}

void diagRows(DiagFn fn, void* ctx) {
  char t[72];
  const char* group = "DEVICE";
  #define ROW(label, value, tone) do { fn(ctx, group, label, value, tone); group = NULL; } while (0)

#ifdef RIFT_SPEAKER
  {
    // A verdict, not a number to interpret: the times the DMA engine ran dry while
    // a tone was still playing is the stutter itself.
    uint32_t mp = rift_speaker.maxPasses(), un = rift_speaker.underruns();
    if (!rift_speaker.isPresent()) snprintf(t, sizeof(t), "driver not started");
    else if (un > 0) snprintf(t, sizeof(t), "%u underruns", (unsigned) un);
    else if (mp > 2) snprintf(t, sizeof(t), "%u passes worst", (unsigned) mp);
    else snprintf(t, sizeof(t), "ok, %u frames", (unsigned) rift_speaker.framesWritten());
    ROW("Audio", t, (!rift_speaker.isPresent() || mp > 2 || un > 0) ? 2 : 1);
  }
#endif
#ifdef RIFT_INPUT_KEYBOARD
  // "lost" and "not found" are different faults: one was never there, the other
  // stopped answering and is being re-probed.
  ROW("Keyboard", rift_keyboard.isPresent() ? "ok" : (rift_keyboard.wasLost() ? "lost, retrying" : "not found"),
      rift_keyboard.isPresent() ? 1 : 2);
  // What the UI received, then the raw byte the co-processor sent. The two
  // differing is a key being discarded, not a key that does not exist.
  snprintf(t, sizeof(t), "%d / %d", s_last_key, (int) rift_keyboard.lastSeen());
  ROW("Last key", t, 0);
  t[0] = 0;
  for (int i = 0; i < rift_keyboard.seenCount() && i < 4; i++) {
    char hex[6];
    snprintf(hex, sizeof(hex), "%s%02X", i ? " " : "", rift_keyboard.seenAddr(i));
    strcat(t, hex);
  }
  if (rift_keyboard.seenCount() == 0) strcpy(t, "empty");
  ROW("I2C bus", t, 0);
#endif
#ifdef RIFT_INPUT_TOUCH
  if (rift_touch.isPresent()) {
    // mapped, then the raw pair it came from: touch each corner and read it here
    snprintf(t, sizeof(t), "%d,%d (%d,%d) @%02X", s_touch_x, s_touch_y, rift_touch.rawX(), rift_touch.rawY(), rift_touch.address());
    ROW("Touch", t, 0);
  } else {
    snprintf(t, sizeof(t), "none @%02X/%02X", TOUCH_I2C_ADDR, TOUCH_I2C_ADDR_ALT);
    ROW("Touch", t, 2);
  }
#endif
  if (gpsPresent()) {
    int sats = 0;
    if (gpsFix(NULL, NULL, &sats)) snprintf(t, sizeof(t), "%s, %d sat", gpsEnabled() ? "on" : "off", sats);
    else snprintf(t, sizeof(t), "%s, no fix", gpsEnabled() ? "on" : "off");
    ROW("GPS", t, 0);
  } else {
    ROW("GPS", "not found", 2);
  }
  snprintf(t, sizeof(t), "%s, %umV", board.isExternalPowered() ? "usb host" : "none seen", (unsigned) (s_task ? s_task->getBattMilliVolts() : 0));
  ROW("External power", t, 0);
#ifdef PIN_USER_BTN
  {
    // The raw level, not the debounced state: the raw level is what was wrong the
    // time the I2S clock held this pin down and every boot became a rescue boot.
    int level = digitalRead(PIN_USER_BTN);
    snprintf(t, sizeof(t), "%s gpio%d=%d", level == LOW ? "DOWN" : "up", (int) PIN_USER_BTN, level);
    ROW("Trackball button", t, level == LOW ? 2 : 0);
  }
#endif
  if (s_msg_wakes == 0) snprintf(t, sizeof(t), "none yet");
  else {
    char age[RIFT_AGE_BUF_LEN];
    riftFormatAge((uint32_t) millis() - s_last_wake_ms, age, sizeof(age));
    snprintf(t, sizeof(t), "%u, last %s ago", (unsigned) s_msg_wakes, age);
  }
  ROW("Woken by a message", t, 0);

  group = "RUNTIME";
  snprintf(t, sizeof(t), "%uK", (unsigned) freeHeapKb());
  ROW("Free heap", t, 0);
  if (s_frames == 0) { ROW("Frames", "none drawn yet", 0); }
  else {
    // How many frames were drawn, and how many differed from the one before and
    // so had to be sent at all.
    snprintf(t, sizeof(t), "%u drawn, %u sent", (unsigned) s_frames, (unsigned) s_frames_sent);
    ROW("Frames", t, 0);
    unsigned pct = (unsigned) ((s_rows_sent * 100u) / ((uint64_t) s_frames * SCREEN_H));
    snprintf(t, sizeof(t), "%u%% of rows drawn", pct);
    ROW("Rows sent", t, pct <= 40 ? 1 : 0);
    char mean_s[RIFT_MS_BUF_LEN], max_s[RIFT_MS_BUF_LEN], draw_s[RIFT_MS_BUF_LEN];
    riftFormatMicrosMs(s_frames_sent ? (uint32_t) (s_flush_total_us / s_frames_sent) : 0, mean_s, sizeof(mean_s));
    riftFormatMicrosMs(s_flush_max_us, max_s, sizeof(max_s));
    snprintf(t, sizeof(t), "%s mean, %s max ms", mean_s, max_s);
    // 50ms is clear of the 40.7ms a whole frame costs: above it something
    // interrupted the transfer.
    ROW("Bus held per frame", t, s_flush_max_us > 50000 ? 2 : 0);
    riftFormatMicrosMs(s_draw_max_us, draw_s, sizeof(draw_s));
    snprintf(t, sizeof(t), "%s ms worst", draw_s);
    ROW("Draw and compare", t, 0);
  }
  if (s_loop_count == 0) { ROW("Loop", "no turn yet", 0); }
  else {
    char mean_s[RIFT_MS_BUF_LEN], max_s[RIFT_MS_BUF_LEN];
    riftFormatMicrosMs((uint32_t) (s_loop_total_us / s_loop_count), mean_s, sizeof(mean_s));
    riftFormatMicrosMs(s_loop_max_us, max_s, sizeof(max_s));
    // "x2" is two turns dropped because a screen dump ran in them: shown, so the
    // row is read knowing what it leaves out.
    if (s_loop_skipped > 0) snprintf(t, sizeof(t), "%s mean, %s max ms x%u", mean_s, max_s, (unsigned) s_loop_skipped);
    else snprintf(t, sizeof(t), "%s mean, %s max ms", mean_s, max_s);
    ROW("Loop", t, s_loop_max_us > 100000 ? 2 : 0);
  }
  bool bad = false;
  const char* rr = resetReason(&bad);
  ROW("Last reset", rr, bad ? 2 : 0);
  if (rift_boot_mark_count > 0) {
    snprintf(t, sizeof(t), "%ums", (unsigned) rift_boot_marks[rift_boot_mark_count - 1].at_ms);
    ROW("Boot", t, 0);
    int worst; uint32_t worst_ms;
    slowestPhase(&worst, &worst_ms);
    snprintf(t, sizeof(t), "%s %ums", rift_boot_marks[worst].name, (unsigned) worst_ms);
    ROW("Slowest phase", t, 0);
  }
  #undef ROW
}

}  // namespace r2

// ---- UITask ----------------------------------------------------------------------
int UITask::battPercent() const { return riftBattPercent((int) _batt_mv); }

void UITask::begin(DisplayDriver* disp, SensorManager* sensors, NodePrefs* node_prefs) {
  s_task = this;
  _display = disp;
  _sensors = sensors;
  _node_prefs = node_prefs;
  _auto_off = (uint32_t) millis() + AUTO_OFF_MILLIS;

#if defined(PIN_USER_BTN)
  user_btn.begin();
#endif
#ifdef RIFT_INPUT_TRACKBALL
  RIFT_MARK("ui0");
  rift_trackball.begin();
#endif
#ifdef RIFT_INPUT_KEYBOARD
  RIFT_MARK("ball");
  rift_keyboard.begin();
#endif
#ifdef RIFT_INPUT_TOUCH
  RIFT_MARK("kbd");
  rift_touch.begin();
#endif
#ifdef RIFT_SPEAKER
  // begin() failing is reported under Diagnostics rather than ignored: "no sound"
  // has two very different causes and only one is worth debugging in the driver.
  rift_speaker.begin(PIN_SPK_BCLK, PIN_SPK_LRCLK, PIN_SPK_DOUT);
  RIFT_MARK("spk");
#endif

  if (_display != NULL) _display->turnOn();
  _ui_started_at = (uint32_t) millis();

  s_gfx.attach(display.canvasBuffer(), r2::SCREEN_W, r2::SCREEN_H);
  // Settings and the message history before the first frame, so the theme is
  // right and the conversations are there from the first one drawn.
  r2::appBegin(&s_gfx);
#if defined(ESP32)
  // Builds before 0.5.0 saved through a temporary; one interrupted mid-save still
  // has it, on a filesystem that also holds the identity and has little to spare.
  if (SPIFFS.exists(RIFT_MSGLOG_TMP)) SPIFFS.remove(RIFT_MSGLOG_TMP);
#endif
  RIFT_MARK("msgs");

  r2::deviceRadarAttach([](const char* name, bool is_wifi) { if (s_task) s_task->proximityAlert(name, is_wifi); });
  _force_flush = true;
  refreshNow();
}

void UITask::logBoot() {
  RIFT_MARK("home");
  int worst; uint32_t worst_ms;
  r2::slowestPhase(&worst, &worst_ms);
  if (rift_boot_mark_count > 0) {
    riftLogf("boot %ums, slowest %s +%ums", (unsigned) rift_boot_marks[rift_boot_mark_count - 1].at_ms,
             rift_boot_marks[worst].name, (unsigned) worst_ms);
  }
  // In the log the reset reason survives the next one, which is what makes a
  // repeating fault legible.
  riftLogf("last reset: %s", r2::resetReason(NULL));
  uint32_t clk = r2::nowUtc();
  if (!riftClockPlausible(clk)) riftLogf("clock unset (%u)", (unsigned) clk);
  else { char t[8]; r2::clockText(clk, t, sizeof(t)); riftLogf("clock %s", t); }
  riftLogf("RIFT %s", RIFT_VERSION);
}

void UITask::stayAwake() { _auto_off = (uint32_t) millis() + AUTO_OFF_MILLIS; }

bool UITask::wake() {
  if (_display == NULL || _display->isOn()) return false;
  _display->turnOn();
  // turnOn() re-initialises the panel, which leaves it black: what the row hashes
  // say it is showing is no longer true.
  _force_flush = true;
  refreshNow();
  return true;
}

void UITask::notify(UIEventType t) {
  if (!r2::cfg.sound_on) return;
  switch (t) {
    case UIEventType::contactMessage:
    case UIEventType::newContactMessage: r2::sound(r2::SND_DM); break;
    case UIEventType::channelMessage:    r2::sound(r2::SND_CHANNEL); break;
    default: break;
  }
}

bool UITask::isChannelMuted(uint8_t channel_idx) const {
  // Asked before the sound, because a sound cannot be taken back. Only a channel
  // can be muted, and a slot that cannot name its channel is not a muted one.
  return r2::convMuted(r2::channelConv(channel_idx));
}

void UITask::newMsg(uint8_t path_len, const char* from_name, const char* text, int msgcount) {
  newMsgConv(path_len, from_name, text, msgcount, RIFT_CONV_UNKNOWN, 0, NULL);
}

void UITask::newMsgConv(uint8_t path_len, const char* from_name, const char* text, int msgcount,
                        uint8_t conv_kind, uint8_t channel_idx, const uint8_t* peer) {
  // offline_queue_len: how far behind a connected companion app is. It is not
  // the device's unread count, and driving UI state from it lets a phone
  // navigate the terminal.
  _companion_backlog = msgcount;
  const bool loud = r2::appIncoming(path_len, from_name, text, conv_kind, channel_idx, peer);

  if (_display == NULL) return;
  // The screen coming on is half of the notification, and all of it when the
  // sound is off. It is not suppressed while a serial link is up: hasConnection()
  // is true as soon as any host opens the USB port, and a wake that was needed
  // and withheld costs the message, where one that was not costs a lit screen.
  // A muted channel is the case that does not wake - the user said so, per channel.
  if (loud && !_display->isOn()) {
    wake();
    if (s_msg_wakes < 0xFFFF) s_msg_wakes++;
    s_last_wake_ms = (uint32_t) millis();
    riftLogf("wake: screen on%s", hasConnection() ? " (link up)" : "");
  }
  if (_display->isOn()) {
    // A muted channel does not hold the screen on either, but it still repaints:
    // mute is about not interrupting, not about not updating.
    if (loud) stayAwake();
    refreshNow();
  }
}

void UITask::msgDelivered(uint32_t ack_hash, uint32_t trip_time_millis) {
  r2::appDelivered(ack_hash, trip_time_millis);
  refreshNow();
}

void UITask::proximityAlert(const char* name, bool is_wifi) {
  r2::appNear(name, is_wifi);
  if (_display != NULL) { wake(); stayAwake(); refreshNow(); }
}

void UITask::shutdown(bool restart) {
  // A clean shutdown has no reason to lose the last few messages, so the debounce
  // is skipped; the loss window then applies only to power being pulled.
  if (r2::msgLog().dirty) r2::msgLog().save();
  if (restart) _board->reboot();
  else _board->powerOff();
}

uint8_t UITask::readInput() {
  uint8_t k = 0;
#if defined(PIN_USER_BTN)
  int ev = user_btn.check();
  if (ev == BUTTON_EVENT_CLICK) k = r2::K_ENTER;             // the ball's click selects, like ENTER
  else if (ev == BUTTON_EVENT_DOUBLE_CLICK) k = r2::K_HOME;
  else if (ev == BUTTON_EVENT_LONG_PRESS) {
    if ((uint32_t) millis() - _ui_started_at < 8000) {
      // Held through boot: the way into the serial rescue CLI. Logged with its
      // age, which says whether a finger did it or the pin was already down.
      riftLogf("CLI rescue: long press %lums after UI start", (unsigned long) ((uint32_t) millis() - _ui_started_at));
      the_mesh.enterCLIRescue();
    } else {
      k = r2::K_MENU;                                        // the menu, with no keyboard
    }
  }
#endif
#ifdef RIFT_INPUT_TRACKBALL
  if (k == 0) { char tb = rift_trackball.poll(); if (tb != 0) k = (uint8_t) tb; }
#endif
#ifdef RIFT_INPUT_KEYBOARD
  if (k == 0) { char key = rift_keyboard.poll(); if (key != 0) k = (uint8_t) key; }
#endif
  if (k != 0) {
    s_last_key = (int) k;
    // The press that wakes a dark screen does only that: it was aimed at a
    // screen nobody could see.
    if (wake()) k = 0;
    stayAwake();
  }
  return k;
}

void UITask::pollTouch() {
#ifdef RIFT_INPUT_TOUCH
  // Whether the screen can be seen decides what a touch means, so it is read once
  // and used by both halves below.
  const bool dark = (_display != NULL && !_display->isOn());

  // Drag first: the driver tracks the finger continuously and reports a tap only
  // on release, so movement is read from the live position.
  if (rift_touch.isDown()) {
    if (!_dragging) {
      _dragging = true;
      _drag_moved = false;
      _drag_last_y = rift_touch.lastY();
      rift_touch.dragReset();
    } else if (!dark) {
      // Movement is not applied to a screen nobody can see.
      int dy = rift_touch.lastY() - _drag_last_y;
      if (dy != 0) {
        if (r2::shell().drag(dy)) { _drag_moved = true; stayAwake(); refreshNow(); }
        _drag_last_y = rift_touch.lastY();
      }
    }
  } else {
    _dragging = false;
  }

  int tx, ty;
  if (rift_touch.poll(tx, ty)) {
    // A drag must not also arrive as a tap. The finger's own travel decides, with
    // a few pixels of slop for one that does not lift straight up; _drag_moved is
    // the other half, for a view that scrolls by the pixel and consumed less than
    // the slop. The rules are riftDragIsMove() and riftTouchRelease(), with tests.
    const bool was_drag = _drag_moved || riftDragIsMove(rift_touch.dragTravel(), RIFT_TAP_SLOP_PX);
    _drag_moved = false;
    const int action = riftTouchRelease(dark, was_drag);
    if (action == RIFT_TOUCH_WAKE) { wake(); stayAwake(); }
    else if (action == RIFT_TOUCH_TAP) {
      s_touch_x = tx; s_touch_y = ty;
      r2::shell().tap(tx, ty);
      stayAwake();
      refreshNow();
    }
  }
#endif
}

void UITask::slowChecks() {
  // State whose changes are worth a line: a fix that came and went, or a battery
  // that was nearly flat an hour before an unexplained restart.
  if (r2::gpsPresent()) {
    int sats = 0;
    bool fix = r2::gpsFix(NULL, NULL, &sats);
    if (fix != _gps_had_fix) {
      _gps_had_fix = fix;
      if (fix) riftLogf("GPS fix, %d sat", sats); else riftLogf("GPS fix lost");
    }
  }
  if (_batt_mv > 0) {
    // Buckets, and only downward: a line every four seconds would bury the ring.
    int pct = riftBattPercent((int) _batt_mv);
    int8_t bucket = (pct <= 5) ? 0 : ((pct <= 10) ? 1 : ((pct <= 20) ? 2 : 3));
    if (_batt_bucket < 0) _batt_bucket = bucket;
    else if (bucket != _batt_bucket) {
      bool falling = bucket < _batt_bucket;
      _batt_bucket = bucket;
      if (falling) riftLogf("battery %d%% (%umV)", pct < 0 ? 0 : pct, (unsigned) _batt_mv);
    }
  }
}

void UITask::drawFrame(bool dump) {
  uint32_t t0 = micros();
  int next_ms = r2::shell().render();
  r2::shell().takeDirty();

  r2::RowSpan spans[12];
  int rows = 0;
  int n = r2::flushDiff(s_gfx.buffer(), r2::SCREEN_W, r2::SCREEN_H, s_row_hash, _force_flush, 6, spans, 12, &rows);
  _force_flush = false;
  uint32_t draw_us = micros() - t0;
  if (draw_us > s_draw_max_us) s_draw_max_us = draw_us;

  uint32_t held = 0;
  for (int i = 0; i < n; i++) held += display.flushRows(spans[i].y0, spans[i].y1);
  s_frames++;
  if (n > 0) {
    s_frames_sent++;
    s_rows_sent += (uint32_t) rows;
    s_flush_total_us += held;
    if (held > s_flush_max_us) s_flush_max_us = held;
  }
  _next_refresh = (uint32_t) millis() + (uint32_t) next_ms;
#ifdef RIFT_TEST_INPUT
  perfFrame(draw_us, held, n, rows);
#endif

  if (dump) {
    streamFrame();
    // 153,600 bytes on the serial port, inside this turn: the next entry drops
    // the interval rather than reporting the host's own read as the worst the
    // radio ever waited.
    s_loop_perturbed = true;
  }
}

void UITask::loop() {
  // First statement, so the interval spans a whole turn of the main loop.
  {
    uint32_t now_us = micros();
    if (s_loop_perturbed) { s_loop_skipped++; s_loop_perturbed = false; }
    else if (s_loop_seen) {
      uint32_t dt = now_us - s_loop_prev_us;
      if (dt > s_loop_max_us) s_loop_max_us = dt;
      s_loop_total_us += dt;
      s_loop_count++;
    }
    s_loop_prev_us = now_us;
    s_loop_seen = true;
  }
  if (_first_loop) { _first_loop = false; logBoot(); }

  // The battery, every two seconds: far slower than the frame rate, far faster
  // than a cell changes, and off the frame path - the conversion is eight samples
  // on a bus the radio uses.
  if (riftDue((uint32_t) millis(), _next_batt_sample)) {
    uint16_t mv = getBattMilliVolts();
    if (mv > 0) {
      // Frozen while something else drives the pin. With USB attached this reads
      // the system rail, so the last reading on the cell is kept and the strip
      // says so with a bolt.
      const bool ext = riftBattIsExternal(mv, board.isExternalPowered());
      if (!ext) _batt_mv = _batt_external ? mv : riftBattSmooth(_batt_mv, mv);
      _batt_external = ext;
    }
    _next_batt_sample = (uint32_t) millis() + 2000;
  }

  // Keys are acted on before touch is read. The classic loop read both and then
  // dispatched, and had to guard against a tap navigating out from under a key.
  uint8_t k = readInput();
#ifdef RIFT_TEST_INPUT
  if (k == 0 && (k = nextTestKey()) != 0) { wake(); stayAwake(); }
#endif
  if (k != 0) { r2::shell().key(k); refreshNow(); }
  pollTouch();

  r2::appTick();
  r2::deviceRadarService();
#ifdef RIFT_SPEAKER
  rift_speaker.loop();
#endif

  if (riftDue((uint32_t) millis(), _next_state_check)) {
    _next_state_check = (uint32_t) millis() + 4000;
    slowChecks();
  }

  // A screen dump was asked for: put the requested screen up, wake the panel, and
  // force a frame. The numbers are the classic build's, so tools/rift-screenshot.py
  // is unchanged: 0 home, 1 mesh, 2 scan, 3 the newest conversation, 4 system,
  // 0x10 air log, 0x11 event log, 0x12 diagnostics, 0xFF whatever is showing.
  bool dump_now = false;
  if (s_dump_pending && _display != NULL) {
    int nav = s_dump_nav;
    if (nav == 0) r2::shell().go(r2::SPACE_HOME);
    else if (nav == 1) r2::shell().go(r2::SPACE_MESH);
    else if (nav == 2) r2::shell().go(r2::SPACE_SCAN);
    else if (nav == 3) { r2::Conv c; if (r2::convForChannel(0, &c)) r2::openThread(c); }
    else if (nav == 4) r2::shell().go(r2::SPACE_SYSTEM);
    else if (nav == 0x10) { r2::shell().go(r2::SPACE_HOME); r2::openAirLog(); }
    else if (nav == 0x11) { r2::shell().go(r2::SPACE_SYSTEM); r2::openEventLog(); }
    else if (nav == 0x12) { r2::shell().go(r2::SPACE_SYSTEM); r2::openDiagnostics(); }
    wake();
    stayAwake();
    dump_now = true;
    s_dump_pending = false;
  }

  if (_display != NULL && _display->isOn()) {
    const bool due = riftDue((uint32_t) millis(), _next_refresh);
    if (s_gfx.ready()) {
      if (dump_now || due || r2::shell().takeDirty()) drawFrame(dump_now);
    } else if (due) {
      // No canvas could be allocated, so there is nothing to draw into. Said on
      // the panel, once a second, rather than leaving it black.
      _display->startFrame();
      _display->setTextSize(1);
      _display->drawTextLeftAlign(8, 100, "RIFT: no memory for the display buffer");
      _display->endFrame();
      _next_refresh = (uint32_t) millis() + 1000;
    }

#if AUTO_OFF_MILLIS > 0
  #ifdef KEEP_DISPLAY_ON_USB
    if (board.isExternalPowered()) stayAwake();
  #endif
    // isExternalPowered() reports a USB *host*. A charger that never enumerates
    // reads as battery, and this is the setting for exactly that case.
    if (r2::cfg.always_on) stayAwake();
    if (riftDue((uint32_t) millis(), _auto_off)) {
      riftLogf("screen off (idle)");
      _display->turnOff();
    }
#endif
  }

#ifdef AUTO_SHUTDOWN_MILLIVOLTS
  {
    static uint32_t next_batt_check = 0;
    if (riftDue((uint32_t) millis(), next_batt_check)) {
      // The smoothed reading: a transmit sagging the rail for the length of a
      // packet is not a flat battery, and shutting down cannot be undone.
      if (_batt_mv > 0 && _batt_mv < AUTO_SHUTDOWN_MILLIVOLTS && !board.isExternalPowered()) {
        riftLogf("battery flat (%umV): shutting down", (unsigned) _batt_mv);
        if (_display != NULL && s_gfx.ready()) {
          wake();
          r2::shell().toast("Battery flat - shutting down", 4000, r2::TOAST_WARN);
          drawFrame(false);
          delay(3000);
        }
        shutdown();
      }
      next_batt_check = (uint32_t) millis() + 8000;
    }
  }
#endif
}
