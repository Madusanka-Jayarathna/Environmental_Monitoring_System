#!/usr/bin/env python3
"""
E3 Resilience Experiment Runner (Tailored for 30 s local persist interval firmware).

Automates N trials of:
  1. Record baseline MAX(seq) from PostgreSQL.
  2. Stop env_mon_mosquitto for <outage> seconds (ESP32 buffers locally every 30 s).
  3. Restart env_mon_mosquitto, measure sync_time_s until buffered == 0 and live resumes.
  4. Wait out the remainder of <recovery> seconds.
  5. Query PostgreSQL for total rows, distinct rows, duplicates, and outage-window rows.
  6. Append results immediately to CSV (crash/Ctrl+C safe).

Usage (quick 1-trial dry run):
  python3 experiments/Scripts/e3_resilience.py --trials 1 --outage 60 --recovery 60

Usage (full 20 trials x 5 min outage + 5 min recovery):
  python3 experiments/Scripts/e3_resilience.py --trials 20 --outage 300 --recovery 300
"""

from __future__ import annotations

import argparse
import csv
import json
import os
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from pathlib import Path

EXPERIMENTS_DIR = Path(__file__).resolve().parent.parent
DEFAULT_OUTPUT_CSV = EXPERIMENTS_DIR / "data" / "e3_resilience.csv"
DEFAULT_API_URL = "http://localhost:8000"
DEFAULT_NODE = "node1"
DEFAULT_MOSQUITTO_CONTAINER = "env_mon_mosquitto"
DEFAULT_POSTGRES_CONTAINER = "env_mon_postgres"
DEFAULT_DB_USER = "env_user"
DEFAULT_DB_NAME = "env_monitoring"


def run_cmd(cmd: list[str], check: bool = True) -> str:
    proc = subprocess.run(cmd, capture_output=True, text=True, check=check)
    return proc.stdout.strip()


def psql_query(sql: str, container: str, user: str, db: str) -> str:
    return run_cmd(
        ["docker", "exec", container, "psql", "-U", user, "-d", db, "-t", "-A", "-c", sql]
    )


def get_max_seq(container: str, user: str, db: str) -> int:
    out = psql_query("SELECT COALESCE(MAX(seq), 0) FROM readings;", container, user, db)
    return int(out.strip() or "0")


def get_device_status(api_url: str, node: str) -> dict | None:
    url = f"{api_url.rstrip('/')}/device/status?node={node}"
    try:
        with urllib.request.urlopen(url, timeout=3) as resp:
            if resp.status == 200:
                return json.loads(resp.read().decode("utf-8"))
    except (urllib.error.URLError, TimeoutError, json.JSONDecodeError):
        return None
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description="E3 Resilience experiment runner")
    parser.add_argument("--trials", type=int, default=20, help="Number of trials (default: 20)")
    parser.add_argument("--outage", type=int, default=300, help="Outage duration in seconds (default: 300)")
    parser.add_argument("--recovery", type=int, default=300, help="Recovery duration in seconds (default: 300)")
    parser.add_argument(
        "--persist-interval",
        type=int,
        default=30,
        help="ESP32 local SD/SPIFFS persist interval in seconds (default: 30)",
    )
    parser.add_argument("--condition", default="broker_outage_30s", help="Condition label for plotting")
    parser.add_argument("--api-url", default=DEFAULT_API_URL, help="Backend API base URL")
    parser.add_argument("--node", default=DEFAULT_NODE, help="ESP32 node name")
    parser.add_argument(
        "--output",
        default=str(DEFAULT_OUTPUT_CSV),
        help="Output CSV path",
    )
    args = parser.parse_args()

    out_path = Path(args.output)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    write_header = not out_path.exists() or out_path.stat().st_size == 0

    fieldnames = [
        "timestamp_utc",
        "trial",
        "condition",
        "outage_s",
        "recovery_s",
        "persist_interval_s",
        "seq_before",
        "seq_after",
        "buffered_peak",
        "expected_outage_rows",
        "expected_total_approx",
        "total_rows",
        "distinct_rows",
        "duplicates",
        "delivery_ratio_pct",
        "sync_time_s",
    ]

    expected_outage_rows = max(1, round(args.outage / args.persist_interval))
    expected_total_approx = expected_outage_rows + args.recovery

    sync_times: list[float] = []
    delivery_ratios: list[float] = []
    total_dups = 0

    print(
        f"Starting E3: {args.trials} trial(s) | outage={args.outage}s | recovery={args.recovery}s "
        f"| persist={args.persist_interval}s | expected_outage_rows~{expected_outage_rows} "
        f"| condition={args.condition}"
    )

    mosquitto_stopped = False
    try:
        with out_path.open("a", newline="") as csv_file:
            writer = csv.DictWriter(csv_file, fieldnames=fieldnames)
            if write_header:
                writer.writeheader()
                csv_file.flush()

            for trial in range(1, args.trials + 1):
                print(f"\n=== Trial {trial}/{args.trials} ===")
                seq_before = get_max_seq(DEFAULT_POSTGRES_CONTAINER, DEFAULT_DB_USER, DEFAULT_DB_NAME)
                print(f"Baseline seq_before = {seq_before}")

                # 1. Start outage
                print(f"Stopping {DEFAULT_MOSQUITTO_CONTAINER} for {args.outage}s...")
                run_cmd(["docker", "stop", DEFAULT_MOSQUITTO_CONTAINER])
                mosquitto_stopped = True
                time.sleep(args.outage)

                # 2. Restart broker & measure sync time
                t_start = time.monotonic()
                print(f"Starting {DEFAULT_MOSQUITTO_CONTAINER} and measuring catch-up...")
                run_cmd(["docker", "start", DEFAULT_MOSQUITTO_CONTAINER])
                mosquitto_stopped = False

                buffered_peak = 0
                sync_time_s: float | None = None
                saw_new_seq = False
                last_seq = seq_before
                last_seq_change = t_start

                deadline = t_start + args.recovery
                while time.monotonic() < deadline:
                    now = time.monotonic()
                    cur_seq = get_max_seq(DEFAULT_POSTGRES_CONTAINER, DEFAULT_DB_USER, DEFAULT_DB_NAME)
                    if cur_seq > last_seq:
                        saw_new_seq = True
                        last_seq = cur_seq
                        last_seq_change = now

                    status = get_device_status(args.api_url, args.node)
                    buf = 0
                    stale = True
                    if status is not None:
                        buf = int(status.get("buffered", 0) or 0)
                        stale = bool(status.get("stale", True))
                        if buf > buffered_peak:
                            buffered_peak = buf

                    if sync_time_s is None and saw_new_seq and not stale and buf == 0:
                        sync_time_s = now - t_start
                        print(
                            f"Caught up in {sync_time_s:.2f}s "
                            f"(buffered_peak={buffered_peak}, seq={cur_seq})"
                        )
                        break

                    # Fallback if status endpoint stayed stale while seq kept advancing steadily
                    if sync_time_s is None and saw_new_seq and (now - t_start) > 15 and (now - last_seq_change) < 2.0:
                        sync_time_s = now - t_start
                        print(f"Live flow resumed at {sync_time_s:.2f}s (seq={cur_seq})")
                        break

                    time.sleep(0.5)

                if sync_time_s is None:
                    sync_time_s = float(args.recovery)
                    print(f"WARNING: Catch-up not confirmed within {args.recovery}s recovery window.")

                # 3. Wait out remainder of recovery window
                remaining = deadline - time.monotonic()
                if remaining > 0:
                    print(f"Waiting remaining {remaining:.1f}s of recovery window...")
                    time.sleep(remaining)

                # 4. Query PostgreSQL metrics for this trial
                sql = (
                    "SELECT COUNT(*), COUNT(DISTINCT seq), COALESCE(MAX(seq), 0) "
                    f"FROM readings WHERE node = '{args.node}' AND seq > {seq_before};"
                )
                raw = psql_query(sql, DEFAULT_POSTGRES_CONTAINER, DEFAULT_DB_USER, DEFAULT_DB_NAME)
                parts = raw.split("|")
                total_rows = int(parts[0]) if len(parts) > 0 and parts[0] else 0
                distinct_rows = int(parts[1]) if len(parts) > 1 and parts[1] else 0
                seq_after = int(parts[2]) if len(parts) > 2 and parts[2] else seq_before
                duplicates = total_rows - distinct_rows
                delivery_pct = min(100.0, (distinct_rows / max(1, expected_total_approx)) * 100.0)

                row = {
                    "timestamp_utc": datetime.now(timezone.utc).isoformat(),
                    "trial": trial,
                    "condition": args.condition,
                    "outage_s": args.outage,
                    "recovery_s": args.recovery,
                    "persist_interval_s": args.persist_interval,
                    "seq_before": seq_before,
                    "seq_after": seq_after,
                    "buffered_peak": buffered_peak,
                    "expected_outage_rows": expected_outage_rows,
                    "expected_total_approx": expected_total_approx,
                    "total_rows": total_rows,
                    "distinct_rows": distinct_rows,
                    "duplicates": duplicates,
                    "delivery_ratio_pct": f"{delivery_pct:.2f}",
                    "sync_time_s": f"{sync_time_s:.2f}",
                }
                writer.writerow(row)
                csv_file.flush()

                sync_times.append(sync_time_s)
                delivery_ratios.append(delivery_pct)
                total_dups += duplicates

                print(
                    f"Result: total={total_rows}, distinct={distinct_rows}, "
                    f"dups={duplicates}, delivery={delivery_pct:.2f}%, "
                    f"sync={sync_time_s:.2f}s, buffered_peak={buffered_peak}"
                )

    except KeyboardInterrupt:
        print("\nInterrupted by user.")
    finally:
        if mosquitto_stopped:
            print(f"Ensuring {DEFAULT_MOSQUITTO_CONTAINER} is restarted...")
            subprocess.run(["docker", "start", DEFAULT_MOSQUITTO_CONTAINER], check=False)

    if sync_times:
        print("\n=== E3 Summary ===")
        print(f"Trials completed: {len(sync_times)}")
        print(f"Delivery ratio:   mean={statistics.mean(delivery_ratios):.2f}%")
        print(f"Duplicates total: {total_dups}")
        print(f"Sync time (s):    mean={statistics.mean(sync_times):.2f}s")
        print(f"Saved CSV:        {out_path}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
