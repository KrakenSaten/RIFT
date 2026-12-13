#pragma once
// RIFT 2, dual mesh: whether this boot of the MeshCore engine came back from a
// UMSHNO start that never confirmed itself (SYSTEM shows "MeshCore (UMSHNO
// failed)").
//
// Asking the loader is not cheap. esp_ota_get_last_invalid_partition() validates
// the whole image of the slot it names - 2.6 MB hashed from flash - whenever an
// aborted record is there, and SYSTEM asks on every frame and every key. The
// answer can only change when otadata is written, which this engine does only
// in protoSwitch() (and a successful switch restarts), so it is taken once and
// kept until forget() says otadata was written.
#include <stdint.h>

namespace r2 {

class FallbackMemo {
 public:
  // probe() asks the loader; it runs only when the answer is not known.
  template <typename Probe>
  bool get(Probe probe) {
    if (_known < 0) _known = probe() ? 1 : 0;
    return _known == 1;
  }
  // otadata was written (or may have been): ask again next time.
  void forget() { _known = -1; }

 private:
  int8_t _known = -1;
};

}  // namespace r2
