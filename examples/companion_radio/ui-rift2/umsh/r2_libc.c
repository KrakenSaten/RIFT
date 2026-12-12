/*
 * The C library RIFT 2's screens use, for an image that has none.
 *
 * A UMSHNO engine is bare-metal Rust (esp-hal): no newlib, no ESP-IDF. Compiled for
 * Xtensa, RIFT 2's presentation layer asks for exactly this much of a C library
 * (the undefined symbols of its objects, counted for docs/adr/0001):
 *
 *   snprintf vsnprintf  strlen strnlen strcmp strncmp strcpy strchr strstr
 *   memcmp memcpy memmove memset
 *
 * Every definition is weak: where the image already has one - the ROM's, the
 * Rust compiler-builtins' - that one wins and this is dropped.
 *
 * The formatter covers what the screens' format strings use, checked by
 * tools/rift-dual/test_r2_libc.c against the host's own: flags - 0 + space, width and
 * precision as numbers or *, length h hh l ll z, conversions d i u x X o c s p f %.
 * %f takes up to nine decimals of a value under 1.8e10 exactly; anything larger
 * prints as "big", which no screen draws.
 *
 * Build with -fno-builtin and -fno-tree-loop-distribute-patterns, or the compiler
 * recognises the loops below as memcpy and memset and calls them - from inside
 * themselves.
 */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#ifndef R2_LIBC_NAME
#define R2_LIBC_NAME(n) n
#endif
#ifdef R2_LIBC_TEST
#define R2_WEAK
#else
#define R2_WEAK __attribute__((weak))
#endif

/* ---- strings and memory */

R2_WEAK size_t R2_LIBC_NAME(strlen)(const char* s) { const char* p = s; while (*p) p++; return (size_t) (p - s); }
R2_WEAK size_t R2_LIBC_NAME(strnlen)(const char* s, size_t n) { size_t i = 0; while (i < n && s[i]) i++; return i; }
R2_WEAK int R2_LIBC_NAME(strcmp)(const char* a, const char* b) {
  while (*a && *a == *b) { a++; b++; }
  return (int) (unsigned char) *a - (int) (unsigned char) *b;
}
R2_WEAK int R2_LIBC_NAME(strncmp)(const char* a, const char* b, size_t n) {
  for (; n > 0; n--, a++, b++) {
    if (*a != *b) return (int) (unsigned char) *a - (int) (unsigned char) *b;
    if (*a == 0) return 0;
  }
  return 0;
}
R2_WEAK char* R2_LIBC_NAME(strcpy)(char* d, const char* s) { char* r = d; while ((*d++ = *s++) != 0) {} return r; }
R2_WEAK char* R2_LIBC_NAME(strchr)(const char* s, int c) {
  for (;; s++) { if (*s == (char) c) return (char*) s; if (*s == 0) return NULL; }
}
R2_WEAK char* R2_LIBC_NAME(strstr)(const char* h, const char* n) {
  if (*n == 0) return (char*) h;
  for (; *h; h++) {
    const char* a = h; const char* b = n;
    while (*a && *b && *a == *b) { a++; b++; }
    if (*b == 0) return (char*) h;
  }
  return NULL;
}
R2_WEAK int R2_LIBC_NAME(memcmp)(const void* a, const void* b, size_t n) {
  const unsigned char* x = (const unsigned char*) a; const unsigned char* y = (const unsigned char*) b;
  for (; n > 0; n--, x++, y++) if (*x != *y) return (int) *x - (int) *y;
  return 0;
}
R2_WEAK void* R2_LIBC_NAME(memcpy)(void* d, const void* s, size_t n) {
  unsigned char* x = (unsigned char*) d; const unsigned char* y = (const unsigned char*) s;
  while (n--) *x++ = *y++;
  return d;
}
R2_WEAK void* R2_LIBC_NAME(memmove)(void* d, const void* s, size_t n) {
  unsigned char* x = (unsigned char*) d; const unsigned char* y = (const unsigned char*) s;
  if (x == y || n == 0) return d;
  if (x < y) { while (n--) *x++ = *y++; }
  else { x += n; y += n; while (n--) *--x = *--y; }
  return d;
}
R2_WEAK void* R2_LIBC_NAME(memset)(void* d, int c, size_t n) {
  unsigned char* x = (unsigned char*) d;
  while (n--) *x++ = (unsigned char) c;
  return d;
}

/* ---- formatting */

typedef struct { char* buf; size_t cap; size_t len; } Out;

static void put(Out* o, char c) {
  if (o->cap > 0 && o->len < o->cap - 1) o->buf[o->len] = c;
  o->len++;
}
static void pad(Out* o, char c, int n) { while (n-- > 0) put(o, c); }

enum { F_LEFT = 1, F_ZERO = 2, F_PLUS = 4, F_SPACE = 8 };

/* digits of v in base, most significant first, into tmp; returns the count */
static int digits(uint64_t v, unsigned base, int upper, char* tmp) {
  const char* dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  char rev[24]; int n = 0;
  do { rev[n++] = dig[v % base]; v /= base; } while (v != 0);
  for (int i = 0; i < n; i++) tmp[i] = rev[n - 1 - i];
  return n;
}

/* sign, then a body of nd digits padded to prec with zeros, in a field of width */
static void emit_number(Out* o, char sign, const char* body, int nd, int prec, int width, int flags) {
  int zeros = prec > nd ? prec - nd : 0;
  int len = (sign ? 1 : 0) + zeros + nd;
  if (prec < 0 && (flags & F_ZERO) && !(flags & F_LEFT) && width > len) { zeros += width - len; len = width; }
  if (!(flags & F_LEFT)) pad(o, ' ', width - len);
  if (sign) put(o, sign);
  pad(o, '0', zeros);
  for (int i = 0; i < nd; i++) put(o, body[i]);
  if (flags & F_LEFT) pad(o, ' ', width - len);
}

static void emit_float(Out* o, double v, int prec, int width, int flags) {
  static const uint64_t P10[10] = { 1ull, 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull,
                                    10000000ull, 100000000ull, 1000000000ull };
  char sign = 0;
  if (v != v) { emit_number(o, 0, "nan", 3, -1, width, flags & ~F_ZERO); return; }
  if (v < 0 || (v == 0 && 1.0 / v < 0)) { sign = '-'; v = -v; }
  else if (flags & F_PLUS) sign = '+';
  else if (flags & F_SPACE) sign = ' ';
  if (v > 1.0e300) { emit_number(o, sign, "inf", 3, -1, width, flags & ~F_ZERO); return; }
  if (prec < 0) prec = 6;
  if (prec > 9) prec = 9;
  if (v >= 1.8e10) { emit_number(o, sign, "big", 3, -1, width, flags & ~F_ZERO); return; }
  /* Rounded once, in integers, half away from zero - what a reader expects of
   * "%.0f dBm", and what the host's libc does for every value a screen shows. */
  uint64_t scaled = (uint64_t) (v * (double) P10[prec] + 0.5);
  uint64_t ip = scaled / P10[prec], fp = scaled % P10[prec];
  char body[40]; int n = digits(ip, 10, 0, body);
  if (prec > 0) {
    body[n++] = '.';
    char f[12]; int fn = digits(fp, 10, 0, f);
    for (int i = fn; i < prec; i++) body[n++] = '0';
    for (int i = 0; i < fn; i++) body[n++] = f[i];
  }
  emit_number(o, sign, body, n, -1, width, flags);
}

R2_WEAK int R2_LIBC_NAME(vsnprintf)(char* buf, size_t cap, const char* fmt, va_list ap) {
  Out o = { buf, cap, 0 };
  for (; *fmt; fmt++) {
    if (*fmt != '%') { put(&o, *fmt); continue; }
    fmt++;
    int flags = 0;
    for (;; fmt++) {
      if (*fmt == '-') flags |= F_LEFT;
      else if (*fmt == '0') flags |= F_ZERO;
      else if (*fmt == '+') flags |= F_PLUS;
      else if (*fmt == ' ') flags |= F_SPACE;
      else if (*fmt == '#') {}
      else break;
    }
    int width = 0;
    if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { flags |= F_LEFT; width = -width; } fmt++; }
    else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
    int prec = -1;
    if (*fmt == '.') {
      fmt++; prec = 0;
      if (*fmt == '*') { prec = va_arg(ap, int); if (prec < 0) prec = -1; fmt++; }
      else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
    }
    int lng = 0;   /* 0 int, 1 long, 2 long long, 3 size_t */
    for (;; fmt++) {
      if (*fmt == 'h') {}
      else if (*fmt == 'l') lng = lng == 1 ? 2 : 1;
      else if (*fmt == 'z') lng = 3;
      else break;
    }
    char c = *fmt;
    if (c == 0) break;
    char tmp[24];
    switch (c) {
      case 'd': case 'i': {
        long long v = lng == 2 ? va_arg(ap, long long) : lng == 1 ? va_arg(ap, long)
                    : lng == 3 ? (long long) va_arg(ap, size_t) : va_arg(ap, int);
        char sign = v < 0 ? '-' : (flags & F_PLUS) ? '+' : (flags & F_SPACE) ? ' ' : 0;
        uint64_t m = v < 0 ? (uint64_t) 0 - (uint64_t) v : (uint64_t) v;
        int n = (prec == 0 && m == 0) ? 0 : digits(m, 10, 0, tmp);
        emit_number(&o, sign, tmp, n, prec, width, flags);
        break;
      }
      case 'u': case 'x': case 'X': case 'o': {
        unsigned long long v = lng == 2 ? va_arg(ap, unsigned long long) : lng == 1 ? va_arg(ap, unsigned long)
                             : lng == 3 ? (unsigned long long) va_arg(ap, size_t) : va_arg(ap, unsigned);
        unsigned base = c == 'u' ? 10 : c == 'o' ? 8 : 16;
        int n = (prec == 0 && v == 0) ? 0 : digits(v, base, c == 'X', tmp);
        emit_number(&o, 0, tmp, n, prec, width, flags);
        break;
      }
      case 'p': {
        uintptr_t v = (uintptr_t) va_arg(ap, void*);
        tmp[0] = '0'; tmp[1] = 'x';
        int n = 2 + digits((uint64_t) v, 16, 0, tmp + 2);
        emit_number(&o, 0, tmp, n, -1, width, flags & ~F_ZERO);
        break;
      }
      case 'c': {
        char ch = (char) va_arg(ap, int);
        emit_number(&o, 0, &ch, 1, -1, width, flags & ~F_ZERO);
        break;
      }
      case 's': {
        const char* s = va_arg(ap, const char*);
        if (s == NULL) s = "(null)";
        int n = 0;
        while (s[n] && (prec < 0 || n < prec)) n++;
        emit_number(&o, 0, s, n, -1, width, flags & ~F_ZERO);
        break;
      }
      case 'f': case 'F': emit_float(&o, va_arg(ap, double), prec, width, flags); break;
      case '%': put(&o, '%'); break;
      default: put(&o, '%'); put(&o, c); break;
    }
  }
  if (cap > 0) buf[o.len < cap ? o.len : cap - 1] = 0;
  return (int) o.len;
}

R2_WEAK int R2_LIBC_NAME(snprintf)(char* buf, size_t cap, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = R2_LIBC_NAME(vsnprintf)(buf, cap, fmt, ap);
  va_end(ap);
  return n;
}
