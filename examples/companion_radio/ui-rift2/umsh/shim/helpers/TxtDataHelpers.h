#pragma once
#include <string.h>
#include <stddef.h>
class StrHelper {
public:
  static void strncpy(char* dest, const char* src, size_t buf_sz) {
    if (buf_sz == 0) return;
    size_t n = strlen(src);
    if (n > buf_sz - 1) n = buf_sz - 1;
    memcpy(dest, src, n);
    dest[n] = 0;
  }
};
