#pragma once

// What only a UMSHNO engine has, for the screens only it builds (R2MeshUmsh.cpp):
// its nodes and contacts by whole key, and the address a person reads and types.
// Implemented in R2ModelUmsh.cpp over r2_umsh_abi.h, like the rest of the model.

#include <stddef.h>
#include <stdint.h>
#include "r2_umsh_abi.h"

namespace r2 {

typedef struct r2u_node UNode;

// Every node the engine knows, most recently heard first. An index is good until
// the next frame; the key for as long as the node is known.
int  unodeCount();
bool unodeAt(int i, UNode* out);
bool unodeFind(const uint8_t* key32, UNode* out);
// How a node is called on the panel: its name, or the first bytes of its key in
// hex when it has none. Display only - nothing is ever matched on this.
void unodeLabel(const UNode& n, char* out, size_t cap);
// The key's first bytes in hex, for a person to read: "A1B2C3D4".
void shortKey(const uint8_t* key32, char* out, size_t cap);
// UMSH's base58 address, whole.
void addressText(const uint8_t* key32, char* out, size_t cap);

enum { CONTACT_OK = 0, CONTACT_INVALID = 1, CONTACT_SELF = 2, CONTACT_FULL = 3, CONTACT_FAILED = 4 };
int  contactAdd(const char* text, uint8_t* key32_out);
int  contactSave(const uint8_t* key32);
bool contactForget(const uint8_t* key32);

}  // namespace r2
