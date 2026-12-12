#pragma once

// The two-engine contract, in one place: what the MeshCore engine
// (R2ModelDevice.cpp), the UMSHNO engine (which builds ui-rift2/umsh/ into its
// image) and the tests all have to agree on. Constants and pure functions only -
// no Arduino, no ESP-IDF - so it is checked on a desk.
//
// The layout is variants/lilygo_tdeck/partitions_rift_dual.csv. The decision and
// the alternatives it beat are in docs/adr/0001-dual-mesh-engines.md.

#include <stddef.h>
#include <string.h>

// Which OTA app slot holds which engine. Fixed: the slot *is* the protocol, so the
// boot choice in otadata needs no second record saying what it means.
#define RIFT_DUAL_SLOT_MESHCORE 0          // ota_0, at 0x10000: the engine every RIFT device has
#define RIFT_DUAL_SLOT_UMSHNO   1          // ota_1, at 0x650000

// esp_app_desc_t.project_name, which the loader keeps 32 bytes for and either
// engine can read out of the other's slot without starting it.
//
// A UMSHNO image built for this layout confirms its own start to the loader and
// can switch back from its settings.
#define RIFT_DUAL_UMSHNO_DUAL   "umshno-rift"
// UMSHNO's own T-Deck image. It finds its storage by label, so it runs here as it
// is; it never confirms its start, so the loader returns to MeshCore by itself at
// the next restart. Accepted, and said plainly in the confirmation.
#define RIFT_DUAL_UMSHNO_STOCK  "firmware-tdeck"

#define RIFT_DUAL_NAME_LEN 32

enum {
  RIFT_DUAL_ENGINE_NONE  = 0,              // empty slot, or something else entirely
  RIFT_DUAL_ENGINE_STOCK = 1,
  RIFT_DUAL_ENGINE_DUAL  = 2,
};

// What the project name read out of the UMSHNO slot says is there. The field is a
// fixed 32 bytes and need not be terminated, so nothing here reads past it.
static inline int riftDualEngineKind(const char* project_name) {
  if (project_name == NULL) return RIFT_DUAL_ENGINE_NONE;
  size_t n = 0;
  while (n < RIFT_DUAL_NAME_LEN && project_name[n] != 0) n++;
  if (n == sizeof(RIFT_DUAL_UMSHNO_DUAL) - 1 && memcmp(project_name, RIFT_DUAL_UMSHNO_DUAL, n) == 0)
    return RIFT_DUAL_ENGINE_DUAL;
  if (n == sizeof(RIFT_DUAL_UMSHNO_STOCK) - 1 && memcmp(project_name, RIFT_DUAL_UMSHNO_STOCK, n) == 0)
    return RIFT_DUAL_ENGINE_STOCK;
  return RIFT_DUAL_ENGINE_NONE;
}

// The OTA slot the bootloader picks from the two otadata entries, as ESP-IDF's
// bootloader_utility.c does it: the valid entry with the highest sequence number,
// slot (seq - 1) mod the slot count. -1 when neither entry is valid, which the
// loader reads as "the first app slot". `valid` is what the CRC and the image
// state said about each entry. Used by the tests and the install tool's report;
// the engines themselves use their platform's own OTA functions.
static inline int riftDualSelectedSlot(unsigned long seq0, bool valid0, unsigned long seq1, bool valid1,
                                       int slots) {
  const unsigned long ERASED = 0xFFFFFFFFul;
  bool a = valid0 && seq0 != ERASED && seq0 != 0;
  bool b = valid1 && seq1 != ERASED && seq1 != 0;
  if (!a && !b) return -1;
  unsigned long seq = (a && b) ? (seq0 > seq1 ? seq0 : seq1) : (a ? seq0 : seq1);
  return (int) ((seq - 1) % (unsigned long) slots);
}
