"""J0 report: validates every div_latency CSV of a run directory, writes a
summary JSON next to them and draws the figures.

usage: python analysis/report_j0.py RUN_DIR [--figures DIR]
       (RUN_DIR is results/pi/j0 after unpacking the Pi archive)
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import divlat  # noqa: E402

# Colour order of the repository: teal, violet, magenta, yellow, green;
# blue and orange only if everything else is taken; grey for references.
TEAL, VIOLET, MAGENTA, YELLOW, GREEN = "#1baf7a", "#6250d6", "#e87ba4", "#eda100", "#008300"
OP_COLOURS = {"udiv_w": TEAL, "sdiv_w": VIOLET, "udiv_x": MAGENTA}
OP_LABELS = {"udiv_w": "UDIV 32-bit", "sdiv_w": "SDIV 32-bit", "udiv_x": "UDIV 64-bit"}
KYBER_GROUPS = (("kyber_d1", 1), ("kyber_d4", 4), ("kyber_d10", 10), ("kyber_d11", 11))


def summarise(run_dir: Path) -> dict:
    runs = {}
    for path in sorted(run_dir.glob("div_latency_*.csv")):
        run = divlat.load(path)
        divlat.validate(run)
        name = path.stem.removeprefix("div_latency_")
        runs[name] = {"file": path.name, "meta": run.meta, "rows": len(run.rows),
                      "verdicts": divlat.verdicts(run)}
    if not runs:
        raise SystemExit(f"no div_latency_*.csv in {run_dir}")
    return runs


def plot_sweep(run: divlat.Run, out: Path) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    _, unit = divlat.unit_scale(run)
    samples = divlat.group_samples(run)
    fig, ax = plt.subplots(figsize=(7.5, 4.2))
    for op in divlat.OPS:
        pts = sorted((k[2], k[3], v) for k, v in samples.items() if k[0] == "sweep_num" and k[1] == op)
        if not pts:
            continue
        bits = np.array([int(num // den).bit_length() for num, den, _ in pts])
        med = np.array([np.median(v) for *_, v in pts])
        q1 = np.array([np.percentile(v, 25) for *_, v in pts])
        q3 = np.array([np.percentile(v, 75) for *_, v in pts])
        ax.errorbar(bits, med, yerr=[med - q1, q3 - med], fmt="o-", ms=4, lw=1.2, capsize=2,
                    color=OP_COLOURS[op], label=OP_LABELS[op])
    ax.set_xlabel("bits in the quotient (divisor 3329)")
    ax.set_ylabel(f"division latency ({unit}, median, IQR bars)")
    ax.set_title("Division latency against the size of the quotient")
    ax.grid(alpha=0.3)
    ax.legend()
    fig.tight_layout()
    fig.savefig(out, dpi=150)
    plt.close(fig)


def plot_kyber(run: divlat.Run, out: Path) -> None:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    _, unit = divlat.unit_scale(run)
    samples = divlat.group_samples(run)
    fig, axes = plt.subplots(2, 2, figsize=(9, 6), sharey=True)
    for ax, (group, d) in zip(axes.flat, KYBER_GROUPS):
        for op in ("udiv_w", "sdiv_w"):
            pts = sorted((k[2], v) for k, v in samples.items() if k[0] == group and k[1] == op)
            if not pts:
                continue
            coeff = np.array([(num - 1664) >> d for num, _ in pts])
            med = np.array([np.median(v) for _, v in pts])
            ax.plot(coeff, med, "o-", ms=3, lw=1, color=OP_COLOURS[op], label=OP_LABELS[op])
        ax.set_title(f"((t << {d}) + 1664) / 3329")
        ax.set_xlabel("coefficient t")
        ax.grid(alpha=0.3)
    for ax in axes[:, 0]:
        ax.set_ylabel(f"latency ({unit}, median)")
    axes.flat[0].legend()
    fig.suptitle("Latency on the numerators ML-KEM divides")
    fig.tight_layout()
    fig.savefig(out, dpi=150)
    plt.close(fig)


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("run_dir", type=Path)
    p.add_argument("--figures", type=Path, default=None,
                   help="where to write the PNGs (default: no figures)")
    p.add_argument("--figure-run", default="perf", help="which run the figures show")
    args = p.parse_args(argv)

    summary = summarise(args.run_dir)
    out_json = args.run_dir / "summary.json"
    out_json.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(f"summary written to {out_json}")
    for name, info in summary.items():
        print(f"\n[{name}] timer={info['meta'].get('timer')} rows={info['rows']}")
        for v in info["verdicts"]:
            print(f"  {v['group']:<10} {v['op']:<7} median {v['median_min']:8.2f} .. {v['median_max']:8.2f} "
                  f"{v['unit']:<6} t(last vs first) = {v['welch_t_last_vs_first']:9.2f}"
                  f"  {'DIFFERS' if v['differs'] else 'same'}")

    if args.figures is not None:
        csv_path = args.run_dir / f"div_latency_{args.figure_run}.csv"
        run = divlat.load(csv_path)
        args.figures.mkdir(parents=True, exist_ok=True)
        plot_sweep(run, args.figures / "j0_division_latency_vs_quotient.png")
        plot_kyber(run, args.figures / "j0_division_latency_kyber_numerators.png")
        print(f"\nfigures written to {args.figures}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
