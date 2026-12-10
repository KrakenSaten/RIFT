#pragma once
// The few things RIFT's host-clean service headers want from Arduino, for the
// desk simulator. Time is the simulator's own, so a scene renders the same twice.
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
extern uint32_t sim_now_ms;
static inline unsigned long millis() { return sim_now_ms; }
static inline unsigned long micros() { return sim_now_ms * 1000ul; }
static inline void delay(unsigned long) { }
