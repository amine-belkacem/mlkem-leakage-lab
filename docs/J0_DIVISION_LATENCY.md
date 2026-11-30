# J0: is the Cortex-A76 divider variable-time?

## The question

KyberSlash needs two things at once: a real division instruction on a secret-dependent numerator in the binary, and a divider whose latency depends on its operands. J3 checks the first one on 50 binaries. This note is about the second one, on the Pi 5 itself, before I write a line of ML-KEM.

I have not yet found in Arm's documentation a clear statement on whether the A76 divider terminates early (the latency tables of the Software Optimization Guide are the next thing to check). Either way, a table is not a measurement, so I measure it.

## Method

A dependent chain, timed against the same chain without the division:

```
loop:   udiv w_q, w_x, w_d      // the division being measured
        lsr  w_t, w_q, #31      // 0, because q < 2^31 when d >= 2
        add  w_x, w_n, w_t      // x = num again, but only once q is known
```

The core cannot know that `w_t` is always 0, so each division waits for the previous one: the loop runs at one division latency plus 2 cycles per iteration. The baseline chain is the same `lsr` + `add` on `x` alone. The latency is `(ticks_chain - ticks_base) / iters`, with the baseline timed just before each point. The chain is written in inline assembly so the compiler cannot reorder it or replace the division. CI checks the disassembly to make sure each chain body is the division, `lsr` and `add`, and nothing else.

Points measured (641 in total), each repeated 51 times in a shuffled order, 16,384 iterations per chain:

| Group | What moves | Why |
|---|---|---|
| `sweep_num` | numerator 0, 1000, 3328, 3329 and 2^k - 1 for k = 12 up to the operand width, divisor 3329 | latency against the size of the quotient |
| `sweep_den` | divisor 3, 3329, 2^16 + 1, 2^24 + 1, 2^30 + 1 at numerator 2^31 - 1 | does the divisor matter too |
| `kyber_d1` | ((t << 1) + 1664) / 3329 for 65 coefficients t in [0, 3328] | the `poly_tomsg` division (KyberSlash1) |
| `kyber_d4`, `kyber_d10`, `kyber_d11` | ((t << d) + 1664) / 3329 | the ciphertext compressions (KyberSlash2) |

Each of the three forms is measured: 32-bit `UDIV`, 32-bit `SDIV` (the reference `poly_tomsg` divides `int` values, so the compiler emits a signed division), and 64-bit `UDIV`.

Two timers, and the comparison between them is a check in itself:

- the core cycle counter through `perf_event_open`, user space only;
- the generic timer `CNTVCT_EL0` at 54 MHz, one tick being about 44 cycles at 2.4 GHz. It only works here because each chain lasts tens of thousands of cycles.

If the CPU reports `HWCAP_DIT`, the run is repeated with the DIT bit off and on. DIT is the Armv8.4 bit that asks for data-independent timing; which instructions it covers is something I still have to check in the Arm Architecture Reference Manual before reading anything into the result.

## The statistic

For each (group, operation), Welch's t between the first and the last point of the group in operand order, over their 51 repetitions. The two classes are fixed before the data exists: picking the fastest and the slowest point afterwards would inflate |t| by selection. |t| > 4.5 means "these two operands do not take the same time". This is a screening. The proper constant-time tests come at J2, with dudect and millions of measurements.

## Self-test values, by hand

The benchmark refuses to measure anything unless the assembly gives these quotients:

| Operation | Numerator | Divisor | Quotient | Check |
|---|---|---|---|---|
| UDIV w | 1664 | 3329 | 0 | 1664 < 3329 (t = 0 in `poly_tomsg`) |
| UDIV w | 6657 | 3329 | 1 | 2 x 3329 = 6658 > 6657 |
| UDIV w | 6658 | 3329 | 2 | exactly 2 x 3329 |
| UDIV w | 8320 | 3329 | 2 | (3328 << 1) + 1664 = 8320; 6658 <= 8320 < 9987 |
| UDIV w | 4294967295 | 3329 | 1290167 | 3329 x 1290167 = 4294965943, remainder 1352 |
| SDIV w | 8320 | 3329 | 2 | as above |
| SDIV w | 2147483647 | 3329 | 645083 | 3329 x 645083 = 2147481307, remainder 2340 |
| UDIV x | 10^12 | 3329 | 300390507 | 3329 x 300390507 = 999999997803, remainder 2197 |

Cross-check of the two largest 32-bit values: 2^32 - 1 = 2 (2^31 - 1) + 1, so its quotient is 2 x 645083 plus whatever the doubled remainder brings: 2 x 2340 + 1 = 4681 = 3329 + 1352, hence 1290166 + 1 = 1290167, remainder 1352. Both rows agree.

## Results

Not measured yet. This section gets filled from `results/pi/j0/summary.json` once the Pi run is back.
