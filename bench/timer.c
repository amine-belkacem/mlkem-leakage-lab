#define _GNU_SOURCE
#include "timer.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(__linux__)
#include <errno.h>
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

const char *timer_name(timer_kind kind)
{
    switch (kind) {
    case TIMER_PERF_CYCLES: return "perf_cycles";
    case TIMER_CNTVCT: return "cntvct";
    case TIMER_CLOCK_NS: return "clock_ns";
    }
    return "unknown";
}

#if defined(__aarch64__)
static inline uint64_t read_cntvct(void)
{
    uint64_t v;
    /* The ISB keeps the read from being hoisted above the code being timed. */
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(v) : : "memory");
    return v;
}

static inline uint64_t read_cntfrq(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
    return v;
}
#endif

static uint64_t read_clock_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

#if defined(__linux__)
static uint64_t read_perf(int fd)
{
    uint64_t v = 0;
    if (read(fd, &v, sizeof v) != (ssize_t)sizeof v) {
        return 0;
    }
    return v;
}

static int try_perf(cycle_timer *t, char *why, unsigned why_len)
{
    struct perf_event_attr pe;
    memset(&pe, 0, sizeof pe);
    pe.type = PERF_TYPE_HARDWARE;
    pe.size = (uint32_t)sizeof pe;
    pe.config = PERF_COUNT_HW_CPU_CYCLES;
    pe.disabled = 1;
    pe.exclude_kernel = 1;
    pe.exclude_hv = 1;

    long fd = syscall(__NR_perf_event_open, &pe, 0, -1, -1, 0);
    if (fd < 0) {
        snprintf(why, why_len, "perf_event_open failed: %s", strerror(errno));
        return -1;
    }
    ioctl((int)fd, PERF_EVENT_IOC_RESET, 0);
    ioctl((int)fd, PERF_EVENT_IOC_ENABLE, 0);

    /* Some environments (QEMU user mode, some VMs) hand back a descriptor
     * that never counts. Burn a little time and check the counter moved. */
    uint64_t a = read_perf((int)fd);
    volatile uint64_t sink = 0;
    for (uint64_t i = 0; i < 200000u; i++) {
        sink += i;
    }
    uint64_t b = read_perf((int)fd);
    if (b <= a) {
        snprintf(why, why_len, "perf counter does not move (%llu -> %llu)",
                 (unsigned long long)a, (unsigned long long)b);
        close((int)fd);
        return -1;
    }
    t->kind = TIMER_PERF_CYCLES;
    t->perf_fd = (int)fd;
    t->hz = 0;
    return 0;
}
#endif

int timer_open(cycle_timer *t, int force_fallback, char *why_not_perf, unsigned why_len)
{
    t->perf_fd = -1;
    if (why_len > 0) {
        why_not_perf[0] = '\0';
    }
#if defined(__linux__)
    if (!force_fallback) {
        if (try_perf(t, why_not_perf, why_len) == 0) {
            return 0;
        }
    } else {
        snprintf(why_not_perf, why_len, "perf skipped on request");
    }
#else
    (void)force_fallback;
    snprintf(why_not_perf, why_len, "not Linux");
#endif
#if defined(__aarch64__)
    t->kind = TIMER_CNTVCT;
    t->hz = read_cntfrq();
    return t->hz ? 0 : -1;
#else
    t->kind = TIMER_CLOCK_NS;
    t->hz = 1000000000u;
    return 0;
#endif
}

uint64_t timer_now(const cycle_timer *t)
{
    switch (t->kind) {
    case TIMER_PERF_CYCLES:
#if defined(__linux__)
        return read_perf(t->perf_fd);
#else
        return 0;
#endif
    case TIMER_CNTVCT:
#if defined(__aarch64__)
        return read_cntvct();
#else
        return 0;
#endif
    case TIMER_CLOCK_NS:
        return read_clock_ns();
    }
    return 0;
}

void timer_close(cycle_timer *t)
{
#if defined(__linux__)
    if (t->perf_fd >= 0) {
        close(t->perf_fd);
    }
#endif
    t->perf_fd = -1;
}
