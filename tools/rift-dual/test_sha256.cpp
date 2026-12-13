// The UMSHNO kit's SHA-256 against FIPS 180-2's published vectors.
#include <stdio.h>
#include <string.h>
#include "../../examples/companion_radio/ui-rift2/umsh/shim/SHA256.h"
static int check(const char* msg, size_t reps, const char* hex) {
  SHA256 s; for (size_t i = 0; i < reps; i++) s.update(msg, strlen(msg));
  unsigned char h[32]; s.finalize(h, 32); char got[65];
  for (int i = 0; i < 32; i++) snprintf(got + 2 * i, 3, "%02x", h[i]);
  int ok = strcmp(got, hex) == 0; if (!ok) printf("  FAIL sha256 [%s]x%u = %s\n", msg, (unsigned) reps, got); return !ok;
}
int main() {
  int f = 0;
  f += check("abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  f += check("", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  f += check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 1, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  f += check("a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  printf("4 checks, %d failed\n", f); return f != 0;
}
