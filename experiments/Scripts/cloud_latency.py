#!/usr/bin/env python3
"""Phase B6 / Experiment E1 (Cloud Arm): Measure client RTT vs. server inference time over 30 calls."""

import csv
import json
import statistics
import time
import urllib.request
from pathlib import Path

API_URL = "http://localhost:8000/inference/cloud"
N_TRIALS = 30
OUT_CSV = Path(__file__).resolve().parents[1] / "data" / "e1_cloud_latency.csv"


def post_window(window: list[list[float]]) -> tuple[dict, float]:
    body = json.dumps({"window": window}).encode("utf-8")
    req = urllib.request.Request(
        API_URL,
        data=body,
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    t0 = time.perf_counter()
    with urllib.request.urlopen(req, timeout=10) as resp:
        result = json.loads(resp.read().decode("utf-8"))
    client_rtt_ms = (time.perf_counter() - t0) * 1000.0
    return result, client_rtt_ms


def main() -> None:
    normal_window = [[25.0 + (i % 4) * 0.1, 61.0, 1013.25, 42.0] for i in range(60)]
    anomalous_window = [[25.0, 61.0, 1013.25, 42.0] for _ in range(55)] + [[44.0, 17.0, 975.0, 8.5] for _ in range(5)]

    # Sanity check classification
    norm_res, _ = post_window(normal_window)
    anom_res, _ = post_window(anomalous_window)
    print(f"Known-normal check:    {norm_res}")
    print(f"Known-anomalous check: {anom_res}\n")
    assert norm_res["anomaly"] is False, "Expected normal window -> anomaly=false"
    assert anom_res["anomaly"] is True, "Expected anomalous window -> anomaly=true"

    # Warm-up call (TCP/HTTP handshake)
    post_window(normal_window)

    OUT_CSV.parent.mkdir(parents=True, exist_ok=True)
    client_rtts: list[float] = []
    server_times: list[float] = []

    with OUT_CSV.open("w", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["trial", "anomaly", "score", "server_inference_ms", "client_rtt_ms", "network_overhead_ms"])

        for trial in range(1, N_TRIALS + 1):
            window = anomalous_window if trial % 2 == 0 else normal_window
            res, rtt_ms = post_window(window)
            srv_ms = float(res["inference_ms"])
            net_ms = max(0.0, rtt_ms - srv_ms)

            client_rtts.append(rtt_ms)
            server_times.append(srv_ms)
            writer.writerow([trial, res["anomaly"], res["score"], f"{srv_ms:.4f}", f"{rtt_ms:.4f}", f"{net_ms:.4f}"])

    print(f"Saved {N_TRIALS} trials to {OUT_CSV}")
    print(f"Server compute (ms): mean={statistics.mean(server_times):.3f}, std={statistics.stdev(server_times):.3f}")
    print(f"Client RTT (ms):     mean={statistics.mean(client_rtts):.3f}, std={statistics.stdev(client_rtts):.3f}, "
          f"min={min(client_rtts):.3f}, max={max(client_rtts):.3f}")


if __name__ == "__main__":
    main()
