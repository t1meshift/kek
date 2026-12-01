#ifndef PLATFORM_DOS_CLOCK_H
#define PLATFORM_DOS_CLOCK_H

/* The profiler's clock on DOS (kek_profile.h). rdtsc where the CPU has a
   time-stamp counter, which every Pentium does and no 486 does: read in a
   few dozen cycles, at the core's clock, calibrated here against uclock().
   Otherwise uclock() itself: the timer chip latched and read through its I/O
   ports, 1.19 MHz, microseconds a read on an ISA bus, which the engine's own
   stages (a few dozen reads a frame) can afford and the per-triangle RASTER
   timing cannot. The CPU is asked with CPUID, and the environment variable
   KEKCLOCK=uclock forces the timer chip on a Pentium too, to compare.

   Not part of kek: a copy of it goes with the rest of platform/dos/. */

#include <kek.h>

typedef struct DosClock {
    int rdtsc;              /* 1: the time-stamp counter; 0: uclock() */
    float ticks_per_second;
    float read_us;          /* what one read cost, measured at install */
} DosClock;

/* Picks the clock, calibrates it, measures a read, and hands it to the
   engine. Takes a fraction of a second. Does nothing, and returns 0, when
   kek was built without KEK_PROFILE; 1 otherwise. */
int dos_clock_install(KEK_engine* engine, DosClock* out);

/* "rdtsc 99.9 MHz, a read 0.30 us": the line a report starts with. */
void dos_clock_describe(const DosClock* clock, char* text, unsigned size);

#endif // PLATFORM_DOS_CLOCK_H
