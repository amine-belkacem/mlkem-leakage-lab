"""Tests of analysis/divlat.py. Every expected value is worked out by hand in
the comment next to it."""

import math
import shutil
from pathlib import Path

import pytest

import divlat

DATA = Path(__file__).parent / "data"


def check(name, got, want, tol=0.0):
    ok = (got == want) if tol == 0.0 else abs(got - want) <= tol
    assert ok, f"ECHEC {name}: obtenu={got!r} attendu={want!r}"


def test_welch_t_hand_values():
    # a: mean 3, sample variance 2.5 ; b: mean 6, sample variance 10.
    # t  = (3 - 6) / sqrt(2.5/5 + 10/5) = -3 / sqrt(2.5) = -1.897367
    # df = (0.5 + 2)^2 / (0.5^2/4 + 2^2/4) = 6.25 / 1.0625 = 5.882353
    t, df = divlat.welch_t([1, 2, 3, 4, 5], [2, 4, 6, 8, 10])
    check("t", t, -1.897367, tol=1e-6)
    check("df", df, 5.882353, tol=1e-6)


def test_welch_t_constant_classes():
    check("same constants", divlat.welch_t([7, 7], [7, 7])[0], 0.0)
    check("different constants", divlat.welch_t([8, 8], [7, 7])[0], math.inf)


def test_describe_hand_values():
    # Sorted 1 2 3 4 100: median 3; numpy's linear quartiles fall on 2 and 4.
    d = divlat.describe([100, 1, 2, 3, 4])
    check("median", d["median"], 3.0)
    check("q1", d["q1"], 2.0)
    check("q3", d["q3"], 4.0)
    check("n", d["n"], 5)


def test_expected_quotient_hand_values():
    check("8320/3329", divlat.expected_quotient("udiv_w", 8320, 3329), 2)          # 2*3329 = 6658 <= 8320 < 9987
    check("1664/3329", divlat.expected_quotient("udiv_w", 1664, 3329), 0)
    check("(2^31-1)/3329", divlat.expected_quotient("sdiv_w", 2**31 - 1, 3329), 645083)  # 645083*3329 = 2147481307
    with pytest.raises(ValueError):
        divlat.expected_quotient("sdiv_w", 2**31, 3329)
    with pytest.raises(ValueError):
        divlat.expected_quotient("udiv_w", 10, 1)


def test_load_and_validate_fixture():
    run = divlat.load(DATA / "tiny.csv")
    check("timer", run.timer, "cntvct")
    check("timer_hz", run.timer_hz, 54_000_000)
    check("rows", len(run.rows), 4)
    divlat.validate(run)   # (1500-300)/100 = 12, (1400-300)/100 = 11, (800-300)/100 = 5, (900-300)/100 = 6


def test_unit_scale_cntvct():
    # 54 MHz: one tick = 1e9 / 54e6 = 18.518519 ns
    scale, unit = divlat.unit_scale(divlat.load(DATA / "tiny.csv"))
    check("unit", unit, "ns")
    check("scale", scale, 18.518519, tol=1e-6)


def test_verdict_on_fixture():
    # first = 1664 (5, 6 ticks), last = 8320 (12, 11 ticks).
    # Means 5.5 and 11.5, both variances 0.5, so se^2 = 0.5/2 + 0.5/2 = 0.5:
    # t = 6 / sqrt(0.5) = 8.485281, the same in ns since the scale cancels.
    # df = 0.5^2 / (0.25^2/1 + 0.25^2/1) = 2.
    (v,) = divlat.verdicts(divlat.load(DATA / "tiny.csv"))
    check("t", v["welch_t_last_vs_first"], 8.485281, tol=1e-6)
    check("df", v["welch_df"], 2.0, tol=1e-9)
    check("differs", v["differs"], True)
    check("first num", v["first"]["num"], 1664)
    check("median_min ns", v["median_min"], 5.5 * 1e9 / 54e6, tol=1e-9)


def test_wrong_quotient_is_caught(tmp_path):
    bad = tmp_path / "bad.csv"
    bad.write_text((DATA / "tiny.csv").read_text().replace("8320,3329,2,0", "8320,3329,3,0"))
    with pytest.raises(ValueError, match="obtenu=3 attendu=2"):
        divlat.validate(divlat.load(bad))


def test_inconsistent_per_op_is_caught(tmp_path):
    bad = tmp_path / "bad.csv"
    bad.write_text((DATA / "tiny.csv").read_text().replace("1500,300,12.000000", "1500,300,13.000000"))
    with pytest.raises(ValueError, match="ticks_per_op"):
        divlat.validate(divlat.load(bad))


def test_missing_column_is_caught(tmp_path):
    bad = tmp_path / "bad.csv"
    bad.write_text("group,op,num\nsweep_num,udiv_w,1\n")
    with pytest.raises(ValueError, match="missing column"):
        divlat.load(bad)


def test_report_runs_on_fixture(tmp_path):
    import report_j0
    shutil.copy(DATA / "tiny.csv", tmp_path / "div_latency_fixture.csv")
    check("exit code", report_j0.main([str(tmp_path)]), 0)
    check("summary written", (tmp_path / "summary.json").exists(), True)
