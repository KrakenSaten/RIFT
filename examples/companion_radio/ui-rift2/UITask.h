#pragma once

// RIFT 2's UI task: the piece MeshCore's companion firmware talks to.
//
// It is deliberately thin. Input is read and handed to the shell; the shell and
// the screens (R2*.cpp) decide what it means; the finished frame is diffed and the
// rows that changed are sent. Everything that is a rule about the UI is in the
// shell or a screen, where the desk simulator can run it; what is here is what
// only exists on the device - buttons, the panel's power, the speaker.

#include <MeshCore.h>
#include <helpers/ui/DisplayDriver.h>
#include <helpers/SensorManager.h>
#include <helpers/MultiSerialInterface.h>
#include <Arduino.h>

#include "../AbstractUITask.h"
#include "../NodePrefs.h"

// Boot phase timing. setup() runs with no watchdog and several of its steps can
// block for a long time, so a slow boot gives no clue which step did it. These
// marks record when each phase finished and are shown under Diagnostics.
#define RIFT_BOOT_MARKS 16
struct RiftBootMark { const char* name; uint32_t at_ms; };
extern RiftBootMark rift_boot_marks[RIFT_BOOT_MARKS];
extern uint8_t rift_boot_mark_count;
void riftBootMark(const char* name);
#define RIFT_MARK(n)  riftBootMark(n)

// The boot screen. main.cpp draws it during setup(), before the UI task exists -
// see the filesystem probe there. Pass a status line, or NULL for none. The caller
// owns startFrame/endFrame.
void riftDrawBootScreen(DisplayDriver& display, const char* status);

class UITask : public AbstractUITask {
  DisplayDriver* _display = NULL;
  SensorManager* _sensors = NULL;
  NodePrefs* _node_prefs = NULL;

  // "Due now" is expressed relative to now: under a wrap-safe comparison a small
  // constant stops meaning "already past" once millis() crosses 2^31.
  uint32_t _next_refresh = 0;
  uint32_t _auto_off = 0;
  uint32_t _ui_started_at = 0;
  int _companion_backlog = 0;

  // The settled cell voltage, sampled on a timer rather than per frame.
  uint16_t _batt_mv = 0;
  uint32_t _next_batt_sample = 0;
  bool _batt_external = false;
  int8_t _batt_bucket = -1;
  uint32_t _next_state_check = 0;
  bool _gps_had_fix = false;
  bool _first_loop = true;

  // Finger tracking for drag-to-scroll.
  bool _dragging = false;
  bool _drag_moved = false;
  int _drag_last_y = 0;

  bool _force_flush = true;        // the panel does not hold what the hashes say it does

  void refreshNow() { _next_refresh = (uint32_t) millis(); }
  void stayAwake();
  bool wake();                     // true if the display was off and is now on
  uint8_t readInput();
  void pollTouch();
  void drawFrame(bool dump);
  void logBoot();
  void slowChecks();

 public:
  UITask(mesh::MainBoard* board, MultiSerialInterface* serial) : AbstractUITask(board, serial) { }
  void begin(DisplayDriver* display, SensorManager* sensors, NodePrefs* node_prefs);

  bool hasDisplay() const { return _display != NULL; }
  int  battPercent() const;
  bool battExternal() const { return _batt_external; }
  uint16_t battMilliVolts() const { return _batt_mv; }
  void proximityAlert(const char* name, bool is_wifi);
  void shutdown(bool restart = false);

  // from AbstractUITask
  // RIFT is the client, not a companion to one, and isConnected() is true whenever
  // any host has opened the USB port - including a bench cable.
  bool notifiesWhileConnected() const override { return true; }
  void msgRead(int msgcount) override { _companion_backlog = msgcount; }
  void newMsg(uint8_t path_len, const char* from_name, const char* text, int msgcount) override;
  void newMsgConv(uint8_t path_len, const char* from_name, const char* text, int msgcount,
                  uint8_t conv_kind, uint8_t channel_idx, const uint8_t* peer) override;
  void msgDelivered(uint32_t ack_hash, uint32_t trip_time_millis) override;
  void notify(UIEventType t = UIEventType::none) override;
  bool isChannelMuted(uint8_t channel_idx) const override;
  void loop() override;
};
