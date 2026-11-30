/*
 * Cycle timer for the micro-benchmarks.
 *
 * Three sources, tried in this order:
 *   perf_cycles : the core's cycle counter through perf_event_open (Linux).
 *                 This is the one I want on the Pi: one unit = one core cycle.
 *   cntvct      : the AArch64 generic timer (CNTVCT_EL0). On the Pi 5 it ticks
 *                 at 54 MHz, about 44 core cycles per tick at 2.4 GHz, so it is
 *                 only usable over long chains. Fallback when perf is refused.
 *   clock_ns    : clock_gettime(CLOCK_MONOTONIC) in nanoseconds. Used on the
 *                 PC and in CI, where only the logic is being checked.
 */
#ifndef MLKL_TIMER_H
#define MLKL_TIMER_H

#include <stdint.h>

typedef enum {
    TIMER_PERF_CYCLES = 0,
    TIMER_CNTVCT = 1,
    TIMER_CLOCK_NS = 2
} timer_kind;

typedef struct {
    timer_kind kind;
    int perf_fd;       /* -1 unless kind == TIMER_PERF_CYCLES */
    uint64_t hz;       /* units per second; 0 means "core cycles" */
} cycle_timer;

/*
 * Opens the best available source. With force_fallback set, perf is skipped
 * (useful to compare the two sources on the Pi). Returns 0 on success.
 * `why_not_perf` receives a short reason when perf could not be used.
 */
int timer_open(cycle_timer *t, int force_fallback, char *why_not_perf, unsigned why_len);
uint64_t timer_now(const cycle_timer *t);
void timer_close(cycle_timer *t);
const char *timer_name(timer_kind kind);

#endif
