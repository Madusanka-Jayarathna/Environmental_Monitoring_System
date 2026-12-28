# Experiments & Benchmarks (`experiments/`)

Scripts, raw datasets, packet captures, and plots for evaluating the edge-first monitoring architecture across latency (**E1**), bandwidth (**E2**), and intermittent-connectivity resilience (**E3**).

---

## Directory Structure

```text
experiments/
├── README.md
├── Scripts/
│   ├── cloud_latency.py            # E1: Measures POST /inference/cloud RTT & server compute time
│   ├── e2_bandwith_calculation.py  # E2: Parses .pcap files (bytes, packets, start/end, duration)
│   ├── e3_resilience.py            # E3: Runs repeated broker outage/recovery trials and logs CSV
│   ├── plot_e3.py                  # E3: Plots resilience summary charts from CSV
│   ├── ws_probe.py                 # Helper: CLI WebSocket stream inspector
│   └── ws_live.html                # Helper: Browser WebSocket live viewer
├── data/
│   ├── e1_edge_latency.csv         # Measured ESP32 TFLM INT8 latencies (N=33)
│   ├── e1_cloud_latency.csv        # Measured FastAPI cloud RTT & compute latencies (N=30)
│   └── e3_resilience.csv           # Measured outage/recovery trials (N=20, 600 s + 600 s)
└── results/
    ├── e1_latency_boxplot.png      # E1 box plot
    ├── e2_raw_1hz.pcap             # E2 baseline raw 1 Hz capture
    ├── e2_filtered.pcap            # E2 comparison capture
    ├── e2_bandwidth_cumulative.png # E2 cumulative wire bytes chart
    └── e3_resilience_summary.png   # E3 delivery ratio & sync recovery chart
```

---

## Experiment E1 — Latency (Edge vs. Cloud)

Compares on-device INT8 TinyML execution time (`esp_timer` on the ESP32) against cloud inference round-trip time (`POST /inference/cloud` on FastAPI).

```bash
# Cloud RTT (N >= 30) -> saves experiments/data/e1_cloud_latency.csv
python3 experiments/Scripts/cloud_latency.py
```

For edge latency, capture `TinyML seq=... | latency=... us` lines from `idf.py monitor` after the 60-sample warmup window and record at least 30 samples in `experiments/data/e1_edge_latency.csv`.

---

## Experiment E2 — Bandwidth Consumption

Measures total MQTT wire traffic (`MB/hr`) via `tcpdump` on port `1883`.

```bash
# Baseline raw 1 Hz capture
sudo tcpdump -i en0 host <ESP32_IP> and port 1883 -w experiments/results/e2_raw_1hz.pcap

# Comparison capture
sudo tcpdump -i en0 host <ESP32_IP> and port 1883 -w experiments/results/e2_filtered.pcap

# Analyze total bytes and duration
python3 experiments/Scripts/e2_bandwith_calculation.py experiments/results/e2_raw_1hz.pcap
python3 experiments/Scripts/e2_bandwith_calculation.py experiments/results/e2_filtered.pcap
```

Formulas:
- `MB/hr = (total_bytes / (duration_sec / 3600)) / (1024 * 1024)`
- `Reduction % = (1 - filtered_rate / raw_rate) * 100`

> **Note:** In the current firmware build, SD/SPIFFS persistence is throttled to 30 s while live MQTT publishing (`CommState::LIVE`) remains at 1 Hz. To measure an edge-filtered uplink policy, gate `CommState::LIVE` to publish only on anomaly or a periodic heartbeat before capturing `e2_filtered.pcap`.

---

## Experiment E3 — Intermittent Connectivity & Resilience

Evaluates delivery ratio, peak buffered count, recovery sync time, and duplicate count across repeated broker outages (no loss or duplication expected thanks to monotonic `seq` + PostgreSQL `PRIMARY KEY (node, seq)`).

```bash
# Example: 20 trials of 10-min outage + 10-min recovery (30 s persist interval)
python3 experiments/Scripts/e3_resilience.py --trials 20 --outage 600 --recovery 600

# Generate summary plots from experiments/data/e3_resilience.csv
python3 experiments/Scripts/plot_e3.py
```

### Live Monitoring Helpers

```bash
# Terminal WebSocket probe
python3 experiments/Scripts/ws_probe.py
```

Or open `experiments/Scripts/ws_live.html` in a browser while the backend is running.
