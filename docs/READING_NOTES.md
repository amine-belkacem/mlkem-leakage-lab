# Reading notes

What I took from the prior work before writing any ML-KEM code, and what each item changes in my plan. The "checked" column says how far I went: **abstract** means the facts below come from the abstract, the advisory or the authors' own summary, and the full paper is still on my list.

| # | Work | Checked | Why it is here |
|---|---|---|---|
| 1 | NIST, FIPS 203, *Module-Lattice-Based Key-Encapsulation Mechanism Standard*, August 2024 | to read in full (J1) | The specification I implement from |
| 2 | Bernstein, Bhargavan, Bhasin et al., *KyberSlash: Exploiting secret-dependent division timings in Kyber implementations*, TCHES 2025(2), 209-234, [ePrint 2024/1049](https://eprint.iacr.org/2024/1049) | abstract | The leak I look for on the Pi 5 |
| 3 | Purnal, *clangover*, CVE-2024-37880, [PoC](https://github.com/antoonpurnal/clangover) and [pqc-forum thread](https://groups.google.com/a/list.nist.gov/g/pqc-forum/c/hqbtIGFKIpU), June 2024 | advisory | A leak the source code does not show |
| 4 | Bos, Gourjon, Renes, Schneider, van Vredendaal, *Masking Kyber: First- and Higher-Order Implementations*, TCHES 2021(4), 173-214, [ePrint 2021/483](https://eprint.iacr.org/2021/483) | abstract | Reference cost of masking |
| 5 | Heinz, Kannwischer, Land, Pöppelmann, Schwabe, Sprenkels, *First-Order Masked Kyber on ARM Cortex-M4*, [ePrint 2022/058](https://eprint.iacr.org/2022/058) | abstract | Second reference cost, open-source code |
| 6 | Reparaz, Balasch, Verbauwhede, *Dude, is my code constant time?* (dudect), DATE 2017 | to check | The timing test of J2 and J3 |
| 7 | Guo, Johansson, Nilsson, timing attack on the Fujisaki-Okamoto re-encryption check, CRYPTO 2020 | to check | Why the FO comparison is on my list of operations |
| 8 | Ravi et al., generic side-channel attacks on CCA-secure lattice KEMs, TCHES 2020 | to check | Message recovery from `poly_frommsg` (J5) |
| 9 | Berzati et al., power-assisted chosen-ciphertext attack building on KyberSlash, [ePrint 2024/2051](https://eprint.iacr.org/2024/2051) | title only | Follow-up of item 2 |
| 10 | NIST ACVP-Server, `gen-val/json-files/ML-KEM-keyGen-FIPS203` and `ML-KEM-encapDecap-FIPS203` | location only | The test vectors of J1 |

## 2. KyberSlash

- Some Kyber code divides by q = 3329 on a numerator that depends on the secret: in `poly_tomsg` (decryption, called "KyberSlash1") and in the ciphertext compression (called "KyberSlash2", which also runs inside decapsulation, because the FO transform re-encrypts).
- Compilers usually turn a division by a constant into a multiplication and a shift, which is constant-time. With `-Os` they often keep the real division instruction.
- If the hardware divider finishes early on some operands, the time leaks the numerator. The authors recover the key on a **Raspberry Pi 2** and on a **Cortex-M4**: minutes for KyberSlash2, a few hours for KyberSlash1.
- They also patched Valgrind to flag variable-time instructions on secret data. That is what I want to reproduce at J3 for the static half of my matrix.

**What it changes for me:** before any attack, I have to know whether the Cortex-A76 divider is variable-time at all. That is the J0 micro-benchmark. If its latency does not depend on the operands, variant B needs another target and I say so.

## 3. clangover

- In `poly_frommsg`, the reference code builds a mask from each message bit with arithmetic, precisely to avoid a branch. Clang 15 to 18 recognised the pattern and put a secret-dependent branch back.
- The proof of concept is on x86 with `-Os`, `-O1`, `-O2 -fno-vectorize` and `-O3 -fno-vectorize`. It recovers an ML-KEM-512 key in about 10 minutes from end-to-end decapsulation timings, on the author's laptop.
- Fixed upstream in pq-crystals/kyber commit `9b8d306`. On the forum, Bernstein pointed out that source-level fixes can break again under LTO and proposed a `volatile` "optimisation blocker".

**What it changes for me:** the reported configurations are x86. Whether the same branch appears on AArch64 with the Clang of my Pi is an open point that the J3 matrix answers directly. It is also the clearest argument for testing binaries rather than source code.

## 4 and 5. Masking cost

- Bos et al.: first completely masked Kyber, first and higher order. Masked one-bit compression by a bit-sliced binary search. First-order decapsulation: **3.1 million cycles on Cortex-M4F**, about **3.5 times** the unprotected pqm4 code. Security checked with scVerif.
- Heinz et al.: first-order masked Kyber on Cortex-M4, open source and liberally licensed. Masked Kyber768 decapsulation: about **2.98 million cycles** including randomness generation, checked with a t-test on 100,000 traces. The figure was about 4.08 million in their 2021 talk, so the numbers moved between versions.

**What it changes for me:** these give the order of magnitude my J6 cost must be compared against. My masked code will be simpler and slower, and the comparison has to say so instead of hiding it. The 100,000-trace t-test is the bar I set for E8.

## 10. ACVP vectors

The files to read are `internalProjection.json` in each of the two directories (that is where the expected outputs are). A forum report says some encapDecap test groups have no `testPassed` field; my loader has to handle that rather than crash.

## Still to read in full

- [ ] FIPS 203: sections on Compress/Decompress, ByteEncode/ByteDecode, the NTT, K-PKE and the FO transform (before J1)
- [ ] KyberSlash: the attack algorithm and the number of queries (before J7)
- [ ] dudect: the cropping of the distributions and the stopping rule (before J2)
- [ ] Bos et al. and Heinz et al.: the masked compression and the masked comparison (before J6)
- [ ] Guo et al. and Ravi et al. (before J5)
