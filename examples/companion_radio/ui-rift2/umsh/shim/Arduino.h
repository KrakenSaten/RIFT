#pragma once
// What RIFT's host-clean service headers want from Arduino, in a UMSHNO engine:
// time from the engine's clock, and the C headers they expect it to pull in.
// The C library behind them is the engine's, or r2_libc.c where it has none.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "../r2_umsh_abi.h"
static inline unsigned long millis() { return r2u_now_ms(); }
static inline unsigned long micros() { return (unsigned long) r2u_now_ms() * 1000ul; }
static inline void delay(unsigned long) { }
