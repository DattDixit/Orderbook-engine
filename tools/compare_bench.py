#!/usr/bin/env python3
"""Fail if any benchmark got slower than the base build by more than a threshold.

Usage: compare_bench.py --base B1.json [B2.json ...] --head H1.json [H2.json ...]
                        [--threshold 0.15] [--filter /v1]

Each file is Google Benchmark JSON output produced with --benchmark_repetitions=N. For each
benchmark we take the median real_time of every file, then the best (lowest) of those medians
per side. Shared CI runners are noisy; alternating several base/head runs and keeping the best
filters out slow phases. Prints a Markdown table (append it to $GITHUB_STEP_SUMMARY).
"""
import argparse
import json
import sys


def medians(path, name_filter):
    with open(path) as f:
        data = json.load(f)
    out = {}
    for b in data["benchmarks"]:
        if b.get("run_type") == "aggregate" and b.get("aggregate_name") == "median":
            name = b["run_name"]
            if name_filter in name:
                out[name] = b["real_time"]
    return out


def best_medians(paths, name_filter):
    best = {}
    for path in paths:
        for name, t in medians(path, name_filter).items():
            best[name] = min(t, best.get(name, t))
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", nargs="+", required=True)
    ap.add_argument("--head", nargs="+", required=True)
    ap.add_argument("--threshold", type=float, default=0.15)
    ap.add_argument("--filter", default="")
    args = ap.parse_args()

    base = best_medians(args.base, args.filter)
    head = best_medians(args.head, args.filter)
    if not head:
        print("no benchmarks found in head results", file=sys.stderr)
        return 2

    failed = False
    print("| Benchmark | base (ms) | head (ms) | change |\n|---|---|---|---|")
    for name, t in sorted(head.items()):
        if name not in base:
            print(f"| {name} | (new) | {t:.2f} | |")
            continue
        change = t / base[name] - 1.0
        mark = ""
        if change > args.threshold:
            mark = " :x:"
            failed = True
        print(f"| {name} | {base[name]:.2f} | {t:.2f} | {change:+.1%}{mark} |")
    print(f"\nThreshold: +{args.threshold:.0%} on median real time.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
