"""Reading, checking and summarising the output of bench/div_latency.

Kept free of plotting so the tests can import it without matplotlib.
"""

from __future__ import annotations

import csv
import math
from dataclasses import dataclass
from pathlib import Path

import numpy as np

COLUMNS = (
    "group", "op", "num", "den", "quotient", "rep",
    "iters", "ticks_chain", "ticks_base", "ticks_per_op",
)
INT_COLUMNS = ("num", "den", "quotient", "rep", "iters", "ticks_chain", "ticks_base")
OPS = ("udiv_w", "sdiv_w", "udiv_x")

# |t| above this is read as "the two classes have different timings", the
# usual threshold of TVLA and dudect. With thousands of samples it corresponds
# to a false-positive rate far below 1e-5 per test.
T_THRESHOLD = 4.5

# Tolerance on the ticks_per_op column, which the C side prints with 6 decimals.
PER_OP_ABS_TOL = 1e-5


@dataclass
class Run:
    meta: dict[str, str]
    rows: list[dict]

    @property
    def timer(self) -> str:
        return self.meta.get("timer", "unknown")

    @property
    def timer_hz(self) -> int:
        return int(self.meta.get("timer_hz", "0"))


def parse_meta(line: str) -> dict[str, str]:
    """'# a=1 b=x' -> {'a': '1', 'b': 'x'}. Words without '=' are ignored."""
    out = {}
    for word in line.lstrip("#").split():
        if "=" in word:
            key, value = word.split("=", 1)
            out[key] = value
    return out


def load(path: str | Path) -> Run:
    meta: dict[str, str] = {}
    data_lines = []
    with open(path, newline="", encoding="utf-8") as f:
        for line in f:
            if line.startswith("#"):
                meta.update(parse_meta(line))
            elif line.strip():
                data_lines.append(line)
    if not data_lines:
        raise ValueError(f"{path}: no CSV header and no rows")
    reader = csv.DictReader(data_lines)
    missing = [c for c in COLUMNS if c not in (reader.fieldnames or [])]
    if missing:
        raise ValueError(f"{path}: missing column(s) {missing}")
    rows = []
    for raw in reader:
        row = dict(raw)
        for c in INT_COLUMNS:
            row[c] = int(row[c])
        row["ticks_per_op"] = float(row["ticks_per_op"])
        rows.append(row)
    return Run(meta=meta, rows=rows)


def expected_quotient(op: str, num: int, den: int) -> int:
    if op not in OPS:
        raise ValueError(f"unknown op {op!r}")
    if den < 2:
        raise ValueError(f"divisor {den} < 2: the chain trick needs q < 2^(width-1)")
    if op == "sdiv_w":
        # Only positive operands are measured, so truncation = floor here.
        if num >= 2**31 or den >= 2**31:
            raise ValueError(f"sdiv_w operands must stay below 2^31 (num={num}, den={den})")
    return num // den


def validate(run: Run) -> None:
    """Every row must carry the right quotient and a consistent ticks_per_op."""
    for i, r in enumerate(run.rows):
        want = expected_quotient(r["op"], r["num"], r["den"])
        if r["quotient"] != want:
            raise ValueError(
                f"ECHEC row {i} ({r['op']} {r['num']}/{r['den']}): "
                f"obtenu={r['quotient']} attendu={want}"
            )
        per_op = (r["ticks_chain"] - r["ticks_base"]) / r["iters"]
        if abs(per_op - r["ticks_per_op"]) > PER_OP_ABS_TOL:
            raise ValueError(
                f"ECHEC row {i}: ticks_per_op obtenu={r['ticks_per_op']} attendu={per_op}"
            )


def unit_scale(run: Run) -> tuple[float, str]:
    """Factor from timer ticks to the unit used in reports, and that unit."""
    if run.timer == "perf_cycles":
        return 1.0, "cycles"
    if run.timer_hz <= 0:
        raise ValueError(f"timer {run.timer!r} without a frequency")
    return 1e9 / run.timer_hz, "ns"


def describe(values) -> dict[str, float]:
    a = np.asarray(values, dtype=float)
    if a.size == 0:
        raise ValueError("no values")
    q1, med, q3 = np.percentile(a, [25, 50, 75])
    return {"n": int(a.size), "median": float(med), "q1": float(q1), "q3": float(q3),
            "mean": float(a.mean()), "std": float(a.std(ddof=1)) if a.size > 1 else 0.0}


def welch_t(a, b) -> tuple[float, float]:
    """Welch's t statistic and its Welch-Satterthwaite degrees of freedom."""
    a = np.asarray(a, dtype=float)
    b = np.asarray(b, dtype=float)
    if a.size < 2 or b.size < 2:
        raise ValueError("Welch's t needs at least 2 values per class")
    va, vb = a.var(ddof=1) / a.size, b.var(ddof=1) / b.size
    se2 = va + vb
    diff = a.mean() - b.mean()
    if se2 == 0.0:
        # Two constant classes: identical means give no evidence, different
        # means are an infinitely clear difference.
        return (0.0 if diff == 0.0 else math.copysign(math.inf, diff)), math.inf
    t = diff / math.sqrt(se2)
    df = se2**2 / (va**2 / (a.size - 1) + vb**2 / (b.size - 1)) if va > 0 and vb > 0 else math.inf
    return float(t), float(df)


def group_samples(run: Run) -> dict[tuple[str, str, int, int], np.ndarray]:
    """(group, op, num, den) -> per-op latencies of every repetition, in report units."""
    scale, _ = unit_scale(run)
    out: dict[tuple[str, str, int, int], list[float]] = {}
    for r in run.rows:
        out.setdefault((r["group"], r["op"], r["num"], r["den"]), []).append(r["ticks_per_op"] * scale)
    return {k: np.asarray(v) for k, v in out.items()}


def verdicts(run: Run) -> list[dict]:
    """For each (group, op): do the operand points of the group time differently?

    The two classes compared are fixed before looking at the data: the first
    and the last point of the group in operand order (smallest and largest
    quotient). Picking the fastest and slowest point after the fact would
    inflate |t| by selection. The spread of the medians over all points is
    reported next to it, as a description, not as a test.

    This is a screening for J0. The real constant-time verdicts come at J2
    with dudect on many more measurements.
    """
    samples = group_samples(run)
    _, unit = unit_scale(run)
    by_group: dict[tuple[str, str], list[tuple[tuple, np.ndarray]]] = {}
    for key, values in samples.items():
        by_group.setdefault((key[0], key[1]), []).append((key, values))
    out = []
    for (group, op), points in sorted(by_group.items()):
        if len(points) < 2:
            continue
        # sweep_den moves the divisor, every other group moves the numerator
        # (and then the quotient grows with it).
        sort_key = (lambda p: p[0][3]) if group == "sweep_den" else (lambda p: p[0][2])
        points.sort(key=sort_key)
        first, last = points[0], points[-1]
        medians = [float(np.median(v)) for _, v in points]
        t, df = welch_t(last[1], first[1])
        out.append({
            "group": group, "op": op, "unit": unit, "points": len(points),
            "first": {"num": first[0][2], "den": first[0][3], **describe(first[1])},
            "last": {"num": last[0][2], "den": last[0][3], **describe(last[1])},
            "median_min": min(medians), "median_max": max(medians),
            "welch_t_last_vs_first": t, "welch_df": df,
            "differs": bool(abs(t) > T_THRESHOLD),
        })
    return out
