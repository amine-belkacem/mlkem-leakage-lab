/*
 * div_latency: does the latency of an integer division on this core depend on
 * its operands?
 *
 * Why it matters here: KyberSlash (Bernstein et al., TCHES 2025) is a division
 * by q = 3329 on a secret-dependent numerator. If the compiler leaves a real
 * UDIV/SDIV in the binary and the hardware divider finishes early on some
 * operands, the decapsulation time depends on the secret. The paper showed it
 * on a Raspberry Pi 2 and a Cortex-M4. Before attacking anything on the Pi 5
 * (Cortex-A76), I want to know whether its divider is variable-time at all.
 *
 * Method: a dependent chain. Each iteration divides x by the divisor, then
 * rebuilds x = num + (q >> 31), which is always num because q < 2^31 when the
 * divisor is at least 2. The core cannot know that, so every division waits
 * for the previous one and the chain time is iters x (division latency + 2).
 * A second chain without the division (just the shift and the add) is timed
 * right before; the difference divided by iters is the division latency.
 *
 * Output: one CSV row per (point, repetition), on stdout or --out.
 */
#define _GNU_SOURCE
#include "timer.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <sched.h>
#endif
#if defined(__linux__) && defined(__aarch64__)
#include <sys/auxv.h>
#ifndef HWCAP_DIT
#define HWCAP_DIT (1UL << 24)
#endif
#endif

#ifndef BUILD_FLAGS
#define BUILD_FLAGS "unknown"
#endif

#define KYBER_Q 3329u
#define KYBER_Q_HALF 1664u        /* q/2 rounded down, the rounding constant of Compress */
#define KYBER_T_STEP 52u          /* 0, 52, ..., 3328: 65 coefficients per d */
#define DEFAULT_ITERS 16384L
#define DEFAULT_REPS 51
#define SMOKE_ITERS 256L
#define SMOKE_REPS 3
#define SMOKE_STRIDE 8            /* smoke mode keeps one point in 8 */
#define WARMUP_POINTS 64
#define MAX_POINTS 2048

typedef enum { OP_UDIV_W = 0, OP_SDIV_W = 1, OP_UDIV_X = 2 } op_kind;

static const char *op_name(op_kind op)
{
    switch (op) {
    case OP_UDIV_W: return "udiv_w";
    case OP_SDIV_W: return "sdiv_w";
    case OP_UDIV_X: return "udiv_x";
    }
    return "unknown";
}

typedef struct {
    const char *group;   /* sweep_num, sweep_den, kyber_d1, ... */
    op_kind op;
    uint64_t num;
    uint64_t den;
} point;

/* ------------------------------------------------------------------------ */
/* The chains                                                                */
/* ------------------------------------------------------------------------ */

#if defined(__aarch64__)
static uint64_t chain_div(op_kind op, uint64_t num, uint64_t den, long iters)
{
    if (op == OP_UDIV_X) {
        uint64_t x = num, q = 0, t;
        for (long i = 0; i < iters; i++) {
            __asm__ volatile("udiv %x[q], %x[x], %x[d]\n\t"
                             "lsr  %x[t], %x[q], #63\n\t"
                             "add  %x[x], %x[n], %x[t]"
                             : [q] "=&r"(q), [t] "=&r"(t), [x] "+r"(x)
                             : [d] "r"(den), [n] "r"(num));
        }
        return q;
    }
    uint32_t x = (uint32_t)num, n = (uint32_t)num, d = (uint32_t)den, q = 0, t;
    if (op == OP_UDIV_W) {
        for (long i = 0; i < iters; i++) {
            __asm__ volatile("udiv %w[q], %w[x], %w[d]\n\t"
                             "lsr  %w[t], %w[q], #31\n\t"
                             "add  %w[x], %w[n], %w[t]"
                             : [q] "=&r"(q), [t] "=&r"(t), [x] "+r"(x)
                             : [d] "r"(d), [n] "r"(n));
        }
    } else {
        for (long i = 0; i < iters; i++) {
            __asm__ volatile("sdiv %w[q], %w[x], %w[d]\n\t"
                             "lsr  %w[t], %w[q], #31\n\t"
                             "add  %w[x], %w[n], %w[t]"
                             : [q] "=&r"(q), [t] "=&r"(t), [x] "+r"(x)
                             : [d] "r"(d), [n] "r"(n));
        }
    }
    return q;
}

/* Same chain without the division: shift and add on x itself. With num below
 * 2^31 (resp. 2^63), x >> 31 is 0 and x stays equal to num. */
static uint64_t chain_base(op_kind op, long iters)
{
    if (op == OP_UDIV_X) {
        uint64_t x = 1, n = 1, t;
        for (long i = 0; i < iters; i++) {
            __asm__ volatile("lsr %x[t], %x[x], #63\n\t"
                             "add %x[x], %x[n], %x[t]"
                             : [t] "=&r"(t), [x] "+r"(x)
                             : [n] "r"(n));
        }
        return x;
    }
    uint32_t x = 1, n = 1, t;
    for (long i = 0; i < iters; i++) {
        __asm__ volatile("lsr %w[t], %w[x], #31\n\t"
                         "add %w[x], %w[n], %w[t]"
                         : [t] "=&r"(t), [x] "+r"(x)
                         : [n] "r"(n));
    }
    return x;
}
#else
/* Portable version for the PC and CI. It only exercises the program logic:
 * the compiler is free to schedule this differently, so its timings mean
 * nothing for the study. */
static uint64_t chain_div(op_kind op, uint64_t num, uint64_t den, long iters)
{
    volatile uint64_t vden = den;
    if (op == OP_UDIV_X) {
        uint64_t x = num, q = 0;
        for (long i = 0; i < iters; i++) {
            q = x / vden;
            x = num + (q >> 63);
        }
        return q;
    }
    if (op == OP_UDIV_W) {
        uint32_t x = (uint32_t)num, q = 0;
        for (long i = 0; i < iters; i++) {
            q = x / (uint32_t)vden;
            x = (uint32_t)num + (q >> 31);
        }
        return q;
    }
    int32_t x = (int32_t)num, q = 0;
    for (long i = 0; i < iters; i++) {
        q = x / (int32_t)vden;
        x = (int32_t)num + (int32_t)((uint32_t)q >> 31);
    }
    return (uint64_t)(uint32_t)q;
}

static uint64_t chain_base(op_kind op, long iters)
{
    volatile uint64_t x = 1;
    for (long i = 0; i < iters; i++) {
        x = 1 + (x >> (op == OP_UDIV_X ? 63 : 31));
    }
    return x;
}
#endif

static uint64_t expected_quotient(op_kind op, uint64_t num, uint64_t den)
{
    switch (op) {
    case OP_UDIV_W: return (uint32_t)num / (uint32_t)den;
    case OP_SDIV_W: return (uint64_t)(uint32_t)((int32_t)num / (int32_t)den);
    case OP_UDIV_X: return num / den;
    }
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Self-test: known quotients, computed by hand in docs/J0_PLATFORM.md        */
/* ------------------------------------------------------------------------ */

typedef struct {
    op_kind op;
    uint64_t num, den, quotient;
} known_case;

static const known_case KNOWN[] = {
    {OP_UDIV_W, 1664u, KYBER_Q, 0u},          /* t = 0 in poly_tomsg: (0 << 1) + 1664 */
    {OP_UDIV_W, 6657u, KYBER_Q, 1u},          /* 2 x 3329 - 1 */
    {OP_UDIV_W, 6658u, KYBER_Q, 2u},          /* exactly 2 x 3329 */
    {OP_UDIV_W, 8320u, KYBER_Q, 2u},          /* t = 3328: (3328 << 1) + 1664 */
    {OP_UDIV_W, 4294967295u, KYBER_Q, 1290167u},
    {OP_SDIV_W, 8320u, KYBER_Q, 2u},
    {OP_SDIV_W, 2147483647u, KYBER_Q, 645083u},
    {OP_UDIV_X, 1000000000000ull, KYBER_Q, 300390507ull},
};

static int self_test(void)
{
    int failures = 0;
    for (size_t i = 0; i < sizeof KNOWN / sizeof KNOWN[0]; i++) {
        const known_case *k = &KNOWN[i];
        uint64_t got = chain_div(k->op, k->num, k->den, 3);
        if (got != k->quotient) {
            fprintf(stderr, "ECHEC self-test %s %" PRIu64 "/%" PRIu64 ": obtenu=%" PRIu64
                    " attendu=%" PRIu64 "\n", op_name(k->op), k->num, k->den, got, k->quotient);
            failures++;
        }
    }
    if (chain_base(OP_UDIV_W, 3) != 1 || chain_base(OP_UDIV_X, 3) != 1) {
        fprintf(stderr, "ECHEC self-test: the baseline chain does not keep x = 1\n");
        failures++;
    }
    return failures;
}

/* ------------------------------------------------------------------------ */
/* The measurement points                                                    */
/* ------------------------------------------------------------------------ */

static size_t add_point(point *pts, size_t n, const char *group, op_kind op, uint64_t num, uint64_t den)
{
    if (n >= MAX_POINTS) {
        fprintf(stderr, "too many points (max %d)\n", MAX_POINTS);
        exit(1);
    }
    pts[n].group = group;
    pts[n].op = op;
    pts[n].num = num;
    pts[n].den = den;
    return n + 1;
}

static size_t build_points(point *pts)
{
    size_t n = 0;
    static const op_kind ops[] = {OP_UDIV_W, OP_SDIV_W, OP_UDIV_X};
    /* Largest k such that 2^k - 1 still fits the operand (sdiv stays positive). */
    static const unsigned max_bits[] = {32, 31, 64};

    /* 1. Numerator sweep at d = q: quotients from 0 to the full width. */
    for (size_t o = 0; o < 3; o++) {
        static const uint64_t small[] = {0u, 1000u, KYBER_Q - 1u, KYBER_Q};
        for (size_t i = 0; i < 4; i++) {
            n = add_point(pts, n, "sweep_num", ops[o], small[i], KYBER_Q);
        }
        for (unsigned k = 12; k <= max_bits[o]; k++) {
            uint64_t num = (k == 64) ? UINT64_MAX : ((1ull << k) - 1u);
            n = add_point(pts, n, "sweep_num", ops[o], num, KYBER_Q);
        }
    }

    /* 2. Divisor sweep at a fixed large numerator. */
    static const uint64_t dens[] = {3u, KYBER_Q, 65537u, 16777217u, 1073741825u};
    for (size_t o = 0; o < 3; o++) {
        for (size_t i = 0; i < 5; i++) {
            n = add_point(pts, n, "sweep_den", ops[o], 2147483647u, dens[i]);
        }
    }

    /* 3. The numerators Kyber actually divides: ((t << d) + q/2) / q for a
     * coefficient t in [0, q-1]. d = 1 is poly_tomsg (KyberSlash1), d = 4 and
     * d = 10/11 are the ciphertext compressions (KyberSlash2). */
    static const struct { const char *group; unsigned d; } kyber[] = {
        {"kyber_d1", 1}, {"kyber_d4", 4}, {"kyber_d10", 10}, {"kyber_d11", 11}};
    static const op_kind kyber_ops[] = {OP_UDIV_W, OP_SDIV_W};
    for (size_t g = 0; g < 4; g++) {
        for (size_t o = 0; o < 2; o++) {
            for (uint32_t t = 0; t < KYBER_Q; t += KYBER_T_STEP) {
                uint64_t num = ((uint64_t)t << kyber[g].d) + KYBER_Q_HALF;
                n = add_point(pts, n, kyber[g].group, kyber_ops[o], num, KYBER_Q);
            }
        }
    }
    return n;
}

/* xorshift64*, enough to shuffle the order of the points between repetitions. */
static uint64_t rng_next(uint64_t *s)
{
    *s ^= *s >> 12;
    *s ^= *s << 25;
    *s ^= *s >> 27;
    return *s * 2685821657736338717ull;
}

static void shuffle(size_t *idx, size_t n, uint64_t *seed)
{
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = (size_t)(rng_next(seed) % (i + 1));
        size_t tmp = idx[i];
        idx[i] = idx[j];
        idx[j] = tmp;
    }
}

/* ------------------------------------------------------------------------ */
/* DIT (Data Independent Timing, Armv8.4)                                    */
/* ------------------------------------------------------------------------ */

#if defined(__linux__) && defined(__aarch64__)
static int dit_supported(void)
{
    return (getauxval(AT_HWCAP) & HWCAP_DIT) != 0;
}

/* DIT is S3_3_C4_C2_5; written by its encoding so any assembler accepts it. */
static uint64_t dit_read(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, S3_3_C4_C2_5" : "=r"(v));
    return (v >> 24) & 1u;
}

static void dit_write(int on)
{
    uint64_t v = on ? (1ull << 24) : 0;
    __asm__ volatile("msr S3_3_C4_C2_5, %0" : : "r"(v) : "memory");
}
#endif

/* ------------------------------------------------------------------------ */

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--out FILE] [--iters N] [--reps N] [--cpu N] [--seed N]\n"
            "          [--smoke] [--fallback-timer] [--dit 0|1] [--dit-probe] [--self-test]\n",
            argv0);
}

static long parse_long(const char *s, const char *what)
{
    char *end = NULL;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < 0) {
        fprintf(stderr, "invalid %s: '%s'\n", what, s);
        exit(1);
    }
    return v;
}

int main(int argc, char **argv)
{
    const char *out_path = NULL;
    long iters = DEFAULT_ITERS;
    long reps = DEFAULT_REPS;
    long cpu = -1;
    long dit = -1;               /* -1: leave DIT as the OS set it */
    uint64_t seed = 0x6d6c6b656d4c4bull;
    int smoke = 0, fallback = 0, only_probe = 0, only_self_test = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const int has_value = (i + 1 < argc);
        if (!strcmp(a, "--out") && has_value) out_path = argv[++i];
        else if (!strcmp(a, "--iters") && has_value) iters = parse_long(argv[++i], "--iters");
        else if (!strcmp(a, "--reps") && has_value) reps = parse_long(argv[++i], "--reps");
        else if (!strcmp(a, "--cpu") && has_value) cpu = parse_long(argv[++i], "--cpu");
        else if (!strcmp(a, "--seed") && has_value) seed = (uint64_t)parse_long(argv[++i], "--seed") | 1u;
        else if (!strcmp(a, "--dit") && has_value) dit = parse_long(argv[++i], "--dit");
        else if (!strcmp(a, "--smoke")) smoke = 1;
        else if (!strcmp(a, "--fallback-timer")) fallback = 1;
        else if (!strcmp(a, "--dit-probe")) only_probe = 1;
        else if (!strcmp(a, "--self-test")) only_self_test = 1;
        else { usage(argv[0]); return 1; }
    }
    if (smoke) {
        iters = SMOKE_ITERS;
        reps = SMOKE_REPS;
    }
    if (iters < 1 || reps < 1 || dit > 1) {
        usage(argv[0]);
        return 1;
    }

    if (only_probe) {
#if defined(__linux__) && defined(__aarch64__)
        if (dit_supported()) {
            printf("dit_hwcap=1 dit_state=%" PRIu64 "\n", dit_read());
        } else {
            printf("dit_hwcap=0 dit_state=na\n");
        }
#else
        printf("dit_hwcap=0 dit_state=na (not aarch64 Linux)\n");
#endif
        return 0;
    }

    int failures = self_test();
    if (failures) {
        fprintf(stderr, "%d self-test failure(s), nothing measured\n", failures);
        return 2;
    }
    if (only_self_test) {
        printf("self-test OK (%zu known quotients)\n", sizeof KNOWN / sizeof KNOWN[0]);
        return 0;
    }

#if defined(__linux__)
    if (cpu >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET((size_t)cpu, &set);
        if (sched_setaffinity(0, sizeof set, &set) != 0) {
            fprintf(stderr, "sched_setaffinity(cpu %ld) failed: %s\n", cpu, strerror(errno));
            return 1;
        }
    }
#endif

    if (dit >= 0) {
#if defined(__linux__) && defined(__aarch64__)
        if (!dit_supported()) {
            fprintf(stderr, "--dit asked but this CPU/kernel does not report HWCAP_DIT\n");
            return 3;
        }
        dit_write((int)dit);
        if (dit_read() != (uint64_t)dit) {
            fprintf(stderr, "DIT did not take the value %ld\n", dit);
            return 3;
        }
#else
        fprintf(stderr, "--dit needs aarch64 Linux\n");
        return 3;
#endif
    }

    static point pts[MAX_POINTS];
    static size_t order[MAX_POINTS];
    size_t n_all = build_points(pts);
    size_t n = 0;
    for (size_t i = 0; i < n_all; i++) {
        if (!smoke || i % SMOKE_STRIDE == 0) {
            pts[n++] = pts[i];
        }
    }

    cycle_timer tm;
    char why[160];
    if (timer_open(&tm, fallback, why, sizeof why) != 0) {
        fprintf(stderr, "no usable timer\n");
        return 1;
    }

    FILE *out = stdout;
    if (out_path) {
        out = fopen(out_path, "w");
        if (!out) {
            fprintf(stderr, "cannot open %s: %s\n", out_path, strerror(errno));
            timer_close(&tm);
            return 1;
        }
    }

    fprintf(out, "# tool=div_latency version=1\n");
    fprintf(out, "# timer=%s timer_hz=%" PRIu64 " why_not_perf=%s\n", timer_name(tm.kind), tm.hz,
            tm.kind == TIMER_PERF_CYCLES ? "-" : why);
    fprintf(out, "# iters=%ld reps=%ld points=%zu cpu=%ld dit=%ld smoke=%d seed=%" PRIu64 "\n",
            iters, reps, n, cpu, dit, smoke, seed);
#if defined(__aarch64__)
    fprintf(out, "# arch=aarch64 asm_chains=1\n");
#else
    fprintf(out, "# arch=other asm_chains=0 (portable C chains: timings not meaningful)\n");
#endif
    fprintf(out, "# compiler=%s flags=%s\n", __VERSION__, BUILD_FLAGS);
    fprintf(out, "group,op,num,den,quotient,rep,iters,ticks_chain,ticks_base,ticks_per_op\n");

    /* Warm-up: wake the core up and fill the caches, nothing recorded. */
    for (size_t i = 0; i < n && i < WARMUP_POINTS; i++) {
        (void)chain_base(pts[i].op, iters);
        (void)chain_div(pts[i].op, pts[i].num, pts[i].den, iters);
    }

    for (size_t i = 0; i < n; i++) {
        order[i] = i;
    }
    int status = 0;
    for (long r = 0; r < reps && status == 0; r++) {
        shuffle(order, n, &seed);
        for (size_t k = 0; k < n; k++) {
            const point *p = &pts[order[k]];
            uint64_t t0 = timer_now(&tm);
            (void)chain_base(p->op, iters);
            uint64_t t1 = timer_now(&tm);
            uint64_t q = chain_div(p->op, p->num, p->den, iters);
            uint64_t t2 = timer_now(&tm);

            uint64_t want = expected_quotient(p->op, p->num, p->den);
            if (q != want) {
                fprintf(stderr, "ECHEC %s %" PRIu64 "/%" PRIu64 ": obtenu=%" PRIu64 " attendu=%" PRIu64 "\n",
                        op_name(p->op), p->num, p->den, q, want);
                status = 2;
                break;
            }
            uint64_t base = t1 - t0, chain = t2 - t1;
            double per_op = ((double)chain - (double)base) / (double)iters;
            fprintf(out, "%s,%s,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%ld,%ld,%" PRIu64 ",%" PRIu64 ",%.6f\n",
                    p->group, op_name(p->op), p->num, p->den, q, r, iters, chain, base, per_op);
        }
    }

    if (out != stdout) {
        fclose(out);
    }
    timer_close(&tm);
    return status;
}
