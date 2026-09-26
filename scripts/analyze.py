#!/usr/bin/env python3
"""
Analyze the six experiment CSVs and produce the tables and plots needed for the report.

Outputs:
  - summary printed to stdout (copy into the report)
  - plots/*.png  (one file per figure)

Usage:
  python3 scripts/analyze.py
Run from the repo root.
"""

import csv
import math
import os
import re
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

RESULTS_DIR = "results"
PLOTS_DIR = "plots"

# Seeding PUTs to drop from every CSV (five workload files).
SEED_ROWS = 5

# Size classes in bytes (from CONTRACT.md section 7).
SMALL_MAX  = 5 * 1024           # < 5 KB
MEDIUM_MAX = 60 * 1024          # 5 KB to 60 KB

# File names considered long-line files (from CONTRACT.md section 7).
LONG_LINE_FILES = {"medium_long.txt", "large_long.txt"}

# The six run names and which are reference-configuration (t4) runs.
ALL_RUNS = ["fcfs_t4", "sjf_t4", "rr_t4", "drr_t4", "fcfs_t1", "rr_t1"]
REF_RUNS = ["fcfs_t4", "sjf_t4", "rr_t4", "drr_t4"]


# ---------------------------------------------------------------------------
# helpers
# ---------------------------------------------------------------------------

def nearest_rank_percentile(sorted_values, p):
    """Nearest-rank percentile: index = ceil(p/100 * N) - 1."""
    n = len(sorted_values)
    if n == 0:
        return float("nan")
    idx = math.ceil(p / 100.0 * n) - 1
    return sorted_values[idx]


def size_class(byte_count):
    if byte_count < SMALL_MAX:
        return "small"
    if byte_count <= MEDIUM_MAX:
        return "medium"
    return "large"


def read_csv(run_name):
    """
    Read results/<run>.csv, drop the first SEED_ROWS data rows, and return
    a list of dicts with numeric fields already converted.
    """
    path = os.path.join(RESULTS_DIR, run_name + ".csv")
    rows = []
    with open(path, newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            rows.append({
                "request_id":     int(row["request_id"]),
                "op":             row["op"].strip(),
                "filename":       row["filename"].strip(),
                "bytes":          int(row["bytes"]),
                "rounds":         int(row["rounds"]),
                "forfeited_bytes":int(row["forfeited_bytes"]),
                "arrival_ns":     int(row["arrival_ns"]),
                "start_ns":       int(row["start_ns"]),
                "finish_ns":      int(row["finish_ns"]),
            })
    # drop the seeding rows (lowest request_ids)
    rows.sort(key=lambda r: r["request_id"])
    return rows[SEED_ROWS:]


def a14_fired(run_name):
    """Read the a14_fired count from the run's .log file."""
    path = os.path.join(RESULTS_DIR, run_name + ".log")
    try:
        with open(path) as f:
            for line in f:
                m = re.search(r"a14_fired:\s*(\d+)", line)
                if m:
                    return int(m.group(1))
    except FileNotFoundError:
        pass
    return None


def throughput(rows):
    """N / (max(finish_ns) - min(arrival_ns)), returned in requests/second."""
    n = len(rows)
    if n == 0:
        return float("nan")
    min_arr = min(r["arrival_ns"] for r in rows)
    max_fin = max(r["finish_ns"] for r in rows)
    window_s = (max_fin - min_arr) / 1e9
    return n / window_s


# ---------------------------------------------------------------------------
# per-run summary (A22, A20)
# ---------------------------------------------------------------------------

def run_summary(run_name):
    rows = read_csv(run_name)
    waiting = sorted(r["start_ns"] - r["arrival_ns"] for r in rows)
    tp = throughput(rows)
    return {
        "run":     run_name,
        "n":       len(rows),
        "w_p50":   nearest_rank_percentile(waiting, 50),
        "w_p99":   nearest_rank_percentile(waiting, 99),
        "tput":    tp,
        "rows":    rows,
    }


# ---------------------------------------------------------------------------
# normalised slowdown table (A21)
# ---------------------------------------------------------------------------

def slowdown_table(rows):
    """
    Return a dict: size_class -> {"med": float, "p99": float}.
    Slowdown = response_ns / bytes (ns/byte).
    Only reference-config rows are passed in by the caller.
    """
    buckets = {"small": [], "medium": [], "large": []}
    for r in rows:
        sc = size_class(r["bytes"])
        sd = (r["finish_ns"] - r["arrival_ns"]) / r["bytes"]
        buckets[sc].append(sd)
    result = {}
    for sc, vals in buckets.items():
        vals.sort()
        result[sc] = {
            "med": nearest_rank_percentile(vals, 50),
            "p99": nearest_rank_percentile(vals, 99),
            "n":   len(vals),
        }
    return result


# ---------------------------------------------------------------------------
# rr vs drr comparison (A29)
# ---------------------------------------------------------------------------

def rr_drr_comparison(rr_rows, drr_rows):
    """
    Returns per-size-class forfeited_bytes totals and long-line slowdown for rr and drr.
    """
    def forfeit_by_class(rows):
        totals = {"small": 0, "medium": 0, "large": 0}
        for r in rows:
            totals[size_class(r["bytes"])] += r["forfeited_bytes"]
        return totals

    def long_line_slowdown(rows):
        vals = []
        for r in rows:
            if r["filename"] in LONG_LINE_FILES:
                vals.append((r["finish_ns"] - r["arrival_ns"]) / r["bytes"])
        vals.sort()
        return {
            "med": nearest_rank_percentile(vals, 50),
            "p99": nearest_rank_percentile(vals, 99),
            "n":   len(vals),
        }

    return {
        "rr_forfeit":  forfeit_by_class(rr_rows),
        "drr_forfeit": forfeit_by_class(drr_rows),
        "rr_long_sd":  long_line_slowdown(rr_rows),
        "drr_long_sd": long_line_slowdown(drr_rows),
    }


# ---------------------------------------------------------------------------
# plotting
# ---------------------------------------------------------------------------

def ns_to_ms(ns):
    return ns / 1e6


def save(fig, name):
    os.makedirs(PLOTS_DIR, exist_ok=True)
    path = os.path.join(PLOTS_DIR, name)
    fig.savefig(path, dpi=150, bbox_inches="tight")
    plt.close(fig)
    print(f"  saved {path}")


def plot_waiting_bars(summaries):
    """Bar chart: waiting p50 and p99 per run."""
    runs  = [s["run"] for s in summaries]
    p50   = [ns_to_ms(s["w_p50"]) for s in summaries]
    p99   = [ns_to_ms(s["w_p99"]) for s in summaries]

    x = np.arange(len(runs))
    width = 0.35

    fig, ax = plt.subplots(figsize=(9, 4))
    ax.bar(x - width/2, p50, width, label="p50", color="#4c72b0")
    ax.bar(x + width/2, p99, width, label="p99", color="#dd8452")
    ax.set_xticks(x)
    ax.set_xticklabels(runs, rotation=15, ha="right")
    ax.set_ylabel("Waiting time (ms)")
    ax.set_title("Waiting time p50 and p99 per run")
    ax.legend()
    fig.tight_layout()
    save(fig, "waiting_p50_p99.png")


def plot_throughput(summaries):
    """Bar chart: throughput per run."""
    runs = [s["run"] for s in summaries]
    tp   = [s["tput"] for s in summaries]

    fig, ax = plt.subplots(figsize=(8, 4))
    ax.bar(runs, tp, color="#55a868")
    ax.set_ylabel("Throughput (req/s)")
    ax.set_title("Throughput per run")
    ax.tick_params(axis="x", rotation=15)
    fig.tight_layout()
    save(fig, "throughput.png")


def plot_slowdown_heatmap(ref_summaries):
    """
    Heatmap of median normalised slowdown (ns/byte) by policy x size class,
    reference-configuration runs only.
    """
    classes = ["small", "medium", "large"]
    runs    = [s["run"] for s in ref_summaries]
    data    = []
    for s in ref_summaries:
        sd = slowdown_table(s["rows"])
        data.append([sd[c]["med"] for c in classes])

    data = np.array(data)

    fig, ax = plt.subplots(figsize=(6, 3.5))
    im = ax.imshow(data, aspect="auto", cmap="YlOrRd")
    ax.set_xticks(range(len(classes)))
    ax.set_xticklabels(classes)
    ax.set_yticks(range(len(runs)))
    ax.set_yticklabels(runs)
    for i in range(len(runs)):
        for j in range(len(classes)):
            ax.text(j, i, f"{data[i,j]:.0f}", ha="center", va="center",
                    color="black", fontsize=8)
    plt.colorbar(im, ax=ax, label="ns/byte")
    ax.set_title("Median normalised slowdown (ns/byte)")
    fig.tight_layout()
    save(fig, "slowdown_heatmap.png")


def plot_rr_drr_forfeit(cmp):
    """Grouped bar: forfeited bytes per size class, rr vs drr."""
    classes = ["small", "medium", "large"]
    rr_vals  = [cmp["rr_forfeit"][c]  for c in classes]
    drr_vals = [cmp["drr_forfeit"][c] for c in classes]

    x = np.arange(len(classes))
    width = 0.35
    fig, ax = plt.subplots(figsize=(7, 4))
    ax.bar(x - width/2, rr_vals,  width, label="rr",  color="#4c72b0")
    ax.bar(x + width/2, drr_vals, width, label="drr", color="#dd8452")
    ax.set_xticks(x)
    ax.set_xticklabels(classes)
    ax.set_ylabel("Total forfeited bytes")
    ax.set_title("Forfeited bytes per size class: rr vs drr")
    ax.legend()
    fig.tight_layout()
    save(fig, "rr_drr_forfeit.png")


def plot_rr_drr_slowdown(cmp):
    """Bar chart: long-line file slowdown (ns/byte) for rr vs drr."""
    labels = ["rr", "drr"]
    med = [cmp["rr_long_sd"]["med"], cmp["drr_long_sd"]["med"]]
    p99 = [cmp["rr_long_sd"]["p99"], cmp["drr_long_sd"]["p99"]]

    x = np.arange(len(labels))
    width = 0.35
    fig, ax = plt.subplots(figsize=(5, 4))
    ax.bar(x - width/2, med, width, label="median", color="#4c72b0")
    ax.bar(x + width/2, p99, width, label="p99",    color="#dd8452")
    ax.set_xticks(x)
    ax.set_xticklabels(labels)
    ax.set_ylabel("Slowdown (ns/byte)")
    ax.set_title("Long-line file slowdown: rr vs drr")
    ax.legend()
    fig.tight_layout()
    save(fig, "rr_drr_slowdown.png")


def plot_waiting_cdf(summaries):
    """CDF of waiting time for all six runs on one plot."""
    fig, ax = plt.subplots(figsize=(9, 5))
    for s in summaries:
        waiting_ms = sorted(ns_to_ms(r["start_ns"] - r["arrival_ns"]) for r in s["rows"])
        n = len(waiting_ms)
        y = [(i + 1) / n for i in range(n)]
        ax.plot(waiting_ms, y, label=s["run"])
    ax.set_xlabel("Waiting time (ms)")
    ax.set_ylabel("CDF")
    ax.set_title("Waiting time CDF per run")
    ax.legend(fontsize=8)
    ax.set_xlim(left=0)
    fig.tight_layout()
    save(fig, "waiting_cdf.png")


# ---------------------------------------------------------------------------
# text output helpers
# ---------------------------------------------------------------------------

def fmt_ms(ns):
    return f"{ns_to_ms(ns):.2f} ms"


def print_run_table(summaries):
    print("\n=== Per-run results (A28) ===")
    print(f"{'Run':<12} {'N':>6} {'W-p50':>12} {'W-p99':>12} {'Throughput':>16}")
    print("-" * 62)
    for s in summaries:
        print(f"{s['run']:<12} {s['n']:>6} {fmt_ms(s['w_p50']):>12} "
              f"{fmt_ms(s['w_p99']):>12} {s['tput']:>14.1f} req/s")


def print_slowdown_table(ref_summaries):
    print("\n=== Normalised slowdown table (A21, reference config only) ===")
    classes = ["small", "medium", "large"]
    header = f"{'Run':<12}" + "".join(f" {'med ':>10}{'p99':>10}" for _ in classes)
    subhdr = f"{'':12}" + "".join(f" {'('+c+')':>10}{'':>10}" for c in classes)
    print(header)
    print(subhdr)
    print("-" * (12 + 20 * len(classes)))
    for s in ref_summaries:
        sd = slowdown_table(s["rows"])
        row = f"{s['run']:<12}"
        for c in classes:
            row += f" {sd[c]['med']:>9.1f} {sd[c]['p99']:>9.1f}"
        print(row)
    print("(values in ns/byte)")


def print_rr_drr(cmp, rr_a14, drr_a14):
    print("\n=== rr vs drr comparison (A29) ===")
    classes = ["small", "medium", "large"]
    print(f"\nForfeited bytes per size class:")
    print(f"{'Class':<10} {'rr':>14} {'drr':>14}")
    for c in classes:
        print(f"{c:<10} {cmp['rr_forfeit'][c]:>14} {cmp['drr_forfeit'][c]:>14}")
    print(f"\na14_fired: rr_t4 = {rr_a14}  drr_t4 = {drr_a14}")
    print(f"\nLong-line file slowdown (ns/byte):")
    print(f"{'':12} {'median':>10} {'p99':>10} {'n':>6}")
    for label, sd in [("rr",  cmp["rr_long_sd"]), ("drr", cmp["drr_long_sd"])]:
        print(f"{label:<12} {sd['med']:>10.1f} {sd['p99']:>10.1f} {sd['n']:>6}")


# ---------------------------------------------------------------------------
# main
# ---------------------------------------------------------------------------

def main():
    missing = [r for r in ALL_RUNS
               if not os.path.exists(os.path.join(RESULTS_DIR, r + ".csv"))]
    if missing:
        print(f"error: missing CSVs for: {', '.join(missing)}", file=sys.stderr)
        sys.exit(1)

    print("Reading CSVs ...")
    summaries = [run_summary(r) for r in ALL_RUNS]
    ref_summaries = [s for s in summaries if s["run"] in REF_RUNS]

    print("Computing statistics ...")
    print_run_table(summaries)
    print_slowdown_table(ref_summaries)

    rr_rows  = next(s["rows"] for s in summaries if s["run"] == "rr_t4")
    drr_rows = next(s["rows"] for s in summaries if s["run"] == "drr_t4")
    cmp = rr_drr_comparison(rr_rows, drr_rows)
    rr_a14  = a14_fired("rr_t4")
    drr_a14 = a14_fired("drr_t4")
    print_rr_drr(cmp, rr_a14, drr_a14)

    print("\nGenerating plots ...")
    plot_waiting_bars(summaries)
    plot_throughput(summaries)
    plot_slowdown_heatmap(ref_summaries)
    plot_rr_drr_forfeit(cmp)
    plot_rr_drr_slowdown(cmp)
    plot_waiting_cdf(summaries)

    print("\nDone. Check plots/ for the figures.")


if __name__ == "__main__":
    main()
