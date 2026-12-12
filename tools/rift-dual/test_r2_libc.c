/*
 * r2_libc.c against the host's own C library, format by format.
 *
 *   tools/rift-dual/test.sh        (builds and runs this with the host compiler)
 *
 * The formatter is compiled here under other names (r2t_*), so both run side by
 * side in one process and every case is checked against what the screens have
 * always seen on the MeshCore engine and the desk simulator. The cases are every
 * conversion RIFT 2's format strings use (grep for them: the list is in
 * r2_libc.c), plus the edges around them: zero, negatives, widths narrower than
 * the value, truncation, a zero-sized buffer.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#define R2_LIBC_TEST
#define R2_LIBC_NAME(n) r2t_##n
#include "../../examples/companion_radio/ui-rift2/umsh/r2_libc.c"

static int fails = 0, checks = 0;

#define SAME(cap, ...) do {                                                        \
    char a[96], b[96];                                                           \
    memset(a, 'Z', sizeof(a)); memset(b, 'Z', sizeof(b));                         \
    int na = snprintf(a, cap, __VA_ARGS__);                                       \
    int nb = r2t_snprintf(b, cap, __VA_ARGS__);                                   \
    checks++;                                                                     \
    if (na != nb || memcmp(a, b, sizeof(a)) != 0) {                               \
      fails++;                                                                    \
      printf("  FAIL line %d: %s\n    libc [%.*s] %d\n    r2   [%.*s] %d\n",        \
             __LINE__, #__VA_ARGS__, (int) (cap ? cap : 1), a, na, (int) (cap ? cap : 1), b, nb); \
    }                                                                             \
  } while (0)

int main(void) {
  /* what the screens use */
  SAME(96, "%s", "Public");
  SAME(96, "%d of %d in use", 3, 40);
  SAME(96, "%u heard, %u sent", 1284u, 77u);
  SAME(96, "%02X%02X%02X", 0x4A, 0x1F, 0x03);
  SAME(96, "%02d:%02d", 9, 5);
  SAME(96, "%lu", 4294967295ul);
  SAME(96, "%02u", 7u);
  SAME(96, "%04d-%02d-%02d", 2026, 12, 12);
  SAME(96, "%.*s", 5, "Hello, mesh");
  SAME(96, "%d%%", 78);
  SAME(96, "%ld", -123456789l);
  SAME(96, "%c", 'X');
  SAME(96, "%05ld", 42l);
  SAME(96, "%05ld", -42l);
  SAME(96, "%.26s", "a name that is longer than twenty-six bytes");
  SAME(96, "%.0f dBm  SNR %.0f", -81.2f, 11.6f);
  SAME(96, "%.3f MHz SF%d %ddBm", 869.618f, 8, 22);
  SAME(96, "%.1f", 3.27);
  SAME(96, "%.24s", "short");
  SAME(96, "%s ago  \x17  %lu heard", "3s", 1284ul);
  /* the edges */
  SAME(96, "%d %d %d", 0, -1, 2147483647);
  SAME(96, "%d", (int) -2147483647 - 1);
  SAME(96, "%5d|%-5d|%05d", 42, 42, -42);
  SAME(96, "%3d", 123456);
  SAME(96, "%x %X %o", 255u, 255u, 8u);
  SAME(96, "%8.3f|%-8.1f|%08.2f", 3.14159, 2.5, -1.25);
  SAME(96, "%.0f %.0f %.0f", 0.4, 1.4, 99.7);
  SAME(96, "%f", 1.0);
  SAME(96, "%.9f", 0.123456789);
  SAME(96, "%+d % d", 5, 5);
  SAME(96, "%*d|%-*d", 6, 7, 6, 7);
  SAME(96, "%lld %llu", -9000000000ll, 18000000000ull);
  SAME(96, "%zu", (size_t) 1234);
  SAME(96, "%s", "");
  SAME(96, "%10s|%-10s|", "ab", "cd");
  /* truncation and the return value */
  SAME(8, "%s", "Rift Deck 2000");
  SAME(1, "%d", 12345);
  SAME(5, "%.3f", 869.618);
  {
    char z[4] = "abc";
    int n = r2t_snprintf(z, 0, "%s", "longer");
    checks++;
    if (n != 6 || strcmp(z, "abc") != 0) { fails++; printf("  FAIL a zero-sized buffer was written\n"); }
  }
  /* the string functions */
  checks++; if (r2t_strlen("mesh") != 4 || r2t_strnlen("mesh", 2) != 2) { fails++; printf("  FAIL strlen\n"); }
  checks++; if (r2t_strcmp("a", "b") >= 0 || r2t_strncmp("abcX", "abcY", 3) != 0) { fails++; printf("  FAIL strcmp\n"); }
  checks++; if (r2t_strstr("RIFT on UMSHNO", "UMSH") == NULL || r2t_strchr("abc", 'c') == NULL) { fails++; printf("  FAIL strstr\n"); }
  {
    char m[8] = "1234567";
    r2t_memmove(m + 1, m, 6);
    checks++; if (strcmp(m, "1123456") != 0) { fails++; printf("  FAIL memmove overlap [%s]\n", m); }
  }
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
