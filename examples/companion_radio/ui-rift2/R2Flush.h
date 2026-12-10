#pragma once

// Which rows of the frame changed.
//
// The screens are immediate-mode: every frame is drawn whole, which is what keeps
// them simple and what the classic build did too. What the classic build then did
// was send all 240 rows to the panel - 40.7ms measured, with the SPI bus the
// SX1262 shares held for all of it - about once a second, whether or not a pixel
// had moved. Its own notes name the fix: suppress the unchanged redraw first,
// then shorten the transfer.
//
// This does both without the screens knowing. Each row of the finished frame is
// hashed and compared with the hash of what the panel last received; rows that
// differ are sent, in as few runs as is sensible, and a frame that matches is not
// sent at all. Hashing reads the frame once (it is in PSRAM, about 10ms) and
// touches no bus the radio is on. A second frame buffer to compare against would
// have cost 150KB and twice the reading.
//
// A 32-bit hash can collide: a changed row is then not sent and stays stale until
// it next changes. At 240 rows a frame that is one in eighteen million frames, and
// every wake from sleep forces a full send regardless.
//
// Pure, no hardware: test/test_rift2_logic covers it.

#include <stdint.h>

namespace r2 {

static inline uint32_t rowHash(const uint16_t* row, int w) {
  uint32_t h = 0x811C9DC5u;
  for (int i = 0; i < w; i++) {
    h ^= row[i];
    h *= 0x01000193u;
    h = (h << 5) | (h >> 27);
  }
  return h;
}

struct RowSpan { int16_t y0, y1; };     // rows [y0, y1)

// Compares frame against hashes (h entries), updates them, and writes the runs of
// changed rows to spans. Two runs fewer than merge_gap clean rows apart are sent
// as one: each run costs an address window of its own, and a short gap is cheaper
// to send than to step around. force treats every row as changed. Returns the
// number of spans; *rows gets the total rows they cover.
static inline int flushDiff(const uint16_t* frame, int w, int h, uint32_t* hashes, bool force,
                            int merge_gap, RowSpan* spans, int max_spans, int* rows) {
  int n = 0, total = 0;
  int run_start = -1, last_changed = -1;
  for (int y = 0; y < h; y++) {
    uint32_t hv = rowHash(frame + (long) y * w, w);
    bool changed = force || hv != hashes[y];
    hashes[y] = hv;
    if (!changed) continue;
    if (run_start >= 0 && y - last_changed - 1 >= merge_gap && n < max_spans - 1) {
      spans[n].y0 = (int16_t) run_start; spans[n].y1 = (int16_t) (last_changed + 1);
      total += last_changed + 1 - run_start;
      n++;
      run_start = y;
    } else if (run_start < 0) {
      run_start = y;
    }
    last_changed = y;
  }
  if (run_start >= 0) {
    spans[n].y0 = (int16_t) run_start; spans[n].y1 = (int16_t) (last_changed + 1);
    total += last_changed + 1 - run_start;
    n++;
  }
  if (rows) *rows = total;
  return n;
}

}  // namespace r2
