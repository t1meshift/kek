#include "platform_dos_clock.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Whether CPUID exists, by whether the ID bit of EFLAGS (bit 21) can be
   flipped, and then whether leaf 1 says TSC (EDX bit 4). A 486 without
   CPUID keeps the bit as it was. */
static int dos_clock_has_tsc_(void) {
    uint32_t before, after, a, b, c, d;

    __asm__ __volatile__(
        "pushfl\n\t"
        "popl %0\n\t"
        "movl %0, %1\n\t"
        "xorl $0x200000, %1\n\t"
        "pushl %1\n\t"
        "popfl\n\t"
        "pushfl\n\t"
        "popl %1\n\t"
        "pushl %0\n\t"
        "popfl"
        : "=&r"(before), "=&r"(after)
        :
        : "cc");
    if (((before ^ after) & 0x200000u) == 0) {
        return 0;
    }
    a = 0;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    if (a < 1) {
        return 0;
    }
    a = 1;
    __asm__ __volatile__("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (d & 0x10u) != 0;
}

/* The low half of the time-stamp counter: a frame is far short of 2^32
   cycles, and the engine takes only differences. */
static uint32_t dos_clock_rdtsc_(void* context) {
    uint32_t lo, hi;

    (void)context;
    __asm__ __volatile__("rdtsc" : "=a"(lo), "=d"(hi));
    (void)hi;
    return lo;
}

static uint32_t dos_clock_uclock_(void* context) {
    (void)context;
    return (uint32_t)uclock();
}

int dos_clock_install(KEK_engine* engine, DosClock* out) {
    const char* forced = getenv("KEKCLOCK");
    KEK_ProfileClock read;
    uint32_t start, end;
    int i;

    memset(out, 0, sizeof *out);
    if (!kek_profile_enabled()) {
        return 0;
    }
    out->rdtsc = (!forced || strcmp(forced, "uclock") != 0) && dos_clock_has_tsc_();
    if (out->rdtsc) {
        /* An eighth of a second of uclock() against the counter. */
        uclock_t u0 = uclock(), u1;
        uint32_t t0 = dos_clock_rdtsc_(NULL), t1;

        do {
            u1 = uclock();
        } while (u1 - u0 < UCLOCKS_PER_SEC / 8);
        t1 = dos_clock_rdtsc_(NULL);
        out->ticks_per_second = (float)((double)(t1 - t0) * (double)UCLOCKS_PER_SEC / (double)(u1 - u0));
        read = dos_clock_rdtsc_;
    } else {
        out->ticks_per_second = (float)UCLOCKS_PER_SEC;
        read = dos_clock_uclock_;
    }
    /* A thousand reads timed by the clock itself. */
    start = read(NULL);
    for (i = 0; i < 1000; ++i) {
        (void)read(NULL);
    }
    end = read(NULL);
    out->read_us = (float)(end - start) / 1001.f / out->ticks_per_second * 1.e6f;
    kek_profile_set_clock(engine, read, NULL, out->ticks_per_second);
    return 1;
}

void dos_clock_describe(const DosClock* clock, char* text, unsigned size) {
    if (clock->rdtsc) {
        (void)snprintf(text, size, "clock rdtsc %.1f MHz, a read %.2f us", (double)clock->ticks_per_second / 1.e6,
                       (double)clock->read_us);
    } else {
        (void)snprintf(text, size, "clock uclock 1.19 MHz, a read %.2f us", (double)clock->read_us);
    }
}
