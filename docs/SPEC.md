# Specification

## Goal

Measure which operations of ML-KEM-768 leak on a real ARM core, find out whether constant-time code is enough, and put numbers on the cost of the protections. If it turns out to be feasible, exploit a timing leak end to end on the Raspberry Pi 5.

## Research questions

| | Question | Tool |
|---|---|---|
| RQ1 | Which operations leak through time, depending on the implementation, the compiler and its options? | Pi 5 timings, dudect, Valgrind |
| RQ2 | Is constant time enough against value leakage? | Simulated Cortex-M4 traces, TVLA |
| RQ3 | What does each protection cost? | Cycles, code size, random bytes |
| RQ4 | Is the division leak exploitable on an out-of-order Cortex-A76? | Chosen-ciphertext timing attack |

## Requirements

| ID | Requirement | Measured by |
|---|---|---|
| E1 | My own C99 ML-KEM (512, 768, 1024), written from FIPS 203 | 100 % of the NIST ACVP vectors (keyGen, encaps, decaps) |
| E2 | Test matrix: 5 implementations x {gcc, clang} x {-O0, -O1, -O2, -O3, -Os} = 50 binaries | Every binary also passes ACVP |
| E3 | A calibrated timing bench | Negative control \|t\| < 4.5 in 5/5 runs, positive control \|t\| > 4.5 |
| E4 | dudect on 9 sensitive operations (fixed vs random class) | >= 10^6 measurements per configuration, 5 runs; t, mean and standard deviation published |
| E5 | Static check: Valgrind with secret bytes marked undefined | Every secret `UDIV`/`SDIV` visible in `objdump` is flagged, and only those |
| E6 | Simulated Cortex-M4 traces over each sensitive function | TVLA on the unprotected code: \|t\| > 4.5, with the number of traces |
| E7 | Single-trace attack on `poly_tomsg` / `poly_frommsg` | Success rate against noise sigma, sigma at 50 % |
| E8 | First-order masked decapsulation | First-order TVLA \|t\| < 4.5 at 10^5 traces; second order expected to show |
| E9 | Cost of the protections | Pi 5 cycles and M4 instruction counts (median, spread), code size, random bytes per decapsulation |
| E10 | End-to-end attack on pre-fix pq-crystals built with `-Os` | Queries and time to recover the key, or a measured failure (SNR, estimated queries) |

Implementations: I0 mine, naive `/ q` as written in FIPS 203 (positive control); I1 mine, constant-time; I2 pq-crystals just before the KyberSlash fix; I3 current pq-crystals; I4 mlkem-native.

Operations: Compress, Decompress, `poly_tomsg`, `poly_frommsg`, ByteDecode, SamplePolyCBD, NTT and inverse NTT, Barrett and Montgomery reduction, FO comparison and `cmov`. SampleNTT is timed too, as a case where variable time is fine: it only touches the public seed.

## Choices

| Choice | Why | Set aside |
|---|---|---|
| My own ML-KEM in C99 | I have to be able to defend every line; the naive version is my positive control | Only liboqs (I would learn nothing); Python (constant time means nothing there) |
| Core cycle counter (`perf_event`) | Cycle-accurate | `clock_gettime` / `CNTVCT` at 54 MHz, about 44 cycles per tick, too coarse for a few-cycle difference |
| dudect, plus positive and negative controls | The reference method; the controls prove the bench can see something | Raw means, which cannot tell noise from leakage |
| Valgrind with marked secrets | Catches the division even when noise hides it | Formal tools (binsec/rel), kept as future work |
| Simulated traces on a **Cortex-M4**, not the A76 | The M4 is the real embedded target (pqm4) and has a believable leakage model; a Hamming model of an out-of-order core would not be physical | ELMO (M0 model), an EM probe on the Pi or a ChipWhisperer (not free) |
| My own Unicorn harness (GPLv2) | I control the leakage model and understand it | Rainbow (LGPL, wraps Unicorn), cited; QEMU plugins, heavier |
| Traces cut to the sensitive function | About 1 s per full decapsulation with Python hooks would mean 28 h for 10^5 traces | Full traces, kept for one illustrative figure |
| First-order masking of the secret part of decapsulation | Covers what leaks with a realistic scope | Full higher-order masking, a thesis topic |
| Attack in the same process, locally | A threat model generous to the attacker, stated as such; a proof of concept first | A remote attack over the network, out of reach because of noise |

## Limits accepted from the start

The power traces are simulated, not measured. The attack threat model is local. The masking is first order only. Linux runs next to the measurements on the Pi, so there is noise, which I measure and publish.
