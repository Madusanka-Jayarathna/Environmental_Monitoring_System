#!/usr/bin/env python3
"""Generate grouped bar chart for E3 Resilience CSV."""

from __future__ import annotations

import csv
import os
import statistics
from collections import defaultdict
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt


def main() -> None:
    experiments_dir = Path(__file__).resolve().parent.parent
    csv_path = experiments_dir / "data" / "e3_resilience.csv"
    if not csv_path.exists():
        raise FileNotFoundError(f"{csv_path} not found. Run e3_resilience.py first.")

    groups: dict[str, dict[str, list[float]]] = defaultdict(
        lambda: {"delivery": [], "sync": [], "dups": []}
    )
    with csv_path.open(newline="") as f:
        for row in csv.DictReader(f):
            cond = row["condition"]
            groups[cond]["delivery"].append(float(row["delivery_ratio_pct"]))
            groups[cond]["sync"].append(float(row["sync_time_s"]))
            groups[cond]["dups"].append(float(row["duplicates"]))

    conditions = list(groups.keys())
    x = list(range(len(conditions)))
    width = 0.25

    del_means = [statistics.mean(groups[c]["delivery"]) for c in conditions]
    sync_means = [statistics.mean(groups[c]["sync"]) for c in conditions]
    dup_sums = [sum(groups[c]["dups"]) for c in conditions]

    results_dir = experiments_dir / "results"
    results_dir.mkdir(parents=True, exist_ok=True)
    fig, ax1 = plt.subplots(figsize=(8.5, 5.0), dpi=300)
    fig.patch.set_facecolor("#FFFFFF")
    ax1.set_facecolor("#FAF9FC")

    b1 = ax1.bar([i - width / 2 for i in x], del_means, width, label="Delivery Ratio (%)", color="#6D28D9")
    ax1.set_ylabel("Delivery Ratio (%)", fontsize=11, fontweight="bold", color="#6D28D9")
    ax1.set_ylim(0, 115)
    ax1.set_xticks(x)
    ax1.set_xticklabels(conditions, fontsize=10, fontweight="bold", color="#1E1030")
    ax1.grid(axis="y", linestyle="--", alpha=0.4, color="#94A3B8")
    ax1.set_axisbelow(True)

    ax2 = ax1.twinx()
    b2 = ax2.bar([i + width / 2 for i in x], sync_means, width, label="Mean Sync Time (s)", color="#16A34A")
    ax2.set_ylabel("Mean Sync Time (s)", fontsize=11, fontweight="bold", color="#16A34A")
    ax2.set_ylim(0, max(sync_means + [5.0]) * 1.35)

    for bar, val in zip(b1, del_means):
        ax1.text(bar.get_x() + bar.get_width() / 2, val + 1.5, f"{val:.1f}%", ha="center", fontsize=8.5, fontweight="bold", color="#1E1030")
    for bar, val in zip(b2, sync_means):
        ax2.text(bar.get_x() + bar.get_width() / 2, val + 0.15, f"{val:.2f}s", ha="center", fontsize=8.5, fontweight="bold", color="#1E1030")

    lines_labels = [b1, b2]
    labels = [l.get_label() for l in lines_labels]
    ax1.legend(lines_labels, labels, loc="upper right", frameon=True)

    dup_note = ", ".join(f"{c}: {int(d)} dups" for c, d in zip(conditions, dup_sums))
    ax1.set_title("E3: Resilience — Delivery Ratio & Recovery Sync Time", fontsize=13, fontweight="bold", color="#1E1030", pad=12)
    fig.text(0.5, 0.01, f"Duplicates observed — {dup_note}", ha="center", fontsize=8.5, color="#5E556B", style="italic")

    plt.tight_layout(rect=[0, 0.04, 1, 1])
    out = results_dir / "e3_resilience_chart.png"
    plt.savefig(out, dpi=300)
    print(f"Saved {out}")


if __name__ == "__main__":
    main()
