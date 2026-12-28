# FarmSmith — Edge-First Environmental Monitoring System

An offline-resilient, three-tier IoT platform for remote agricultural monitoring. An ESP32 edge node samples environmental conditions continuously, detects anomalies locally using TinyML, stores data safely across SD card and internal flash ring buffers during outages, and synchronizes reliably with a containerized FastAPI + PostgreSQL backend and a Flutter Android mobile app.

---

## Key Features

- **Real-time Sensing & Display:** 1 Hz sampling of temperature, humidity, barometric pressure (BME280), and soil moisture (capacitive ADC probe) with live SSD1306 OLED status output.
- **On-Device Anomaly Detection:** Quantized INT8 TensorFlow Lite Micro autoencoder running locally in ESP32 SRAM (independent of network availability).
- **Offline-Resilient Storage:**
  - Primary SD card ring buffer (`9 × 1 MB` = `9 MB`, ~32–36 days at 30 s persistence).
  - Automatic hot-failover to internal SPIFFS (`3 × 256 KB` = `768 KB`, ~1.9–3.0 days at 30 s persistence) with periodic SD remount retries.
  - Low-wear NVS checkpointing (60 s interval) with boot-time CSV tail recovery and exact buffered-row count recovery.
- **Store-and-Forward MQTT Sync:**
  - Live 1 Hz telemetry over MQTT QoS 1 (`farm/node1/readings`) and retained device-health status every 10 s (`farm/node1/status`).
  - Independent `fseek()` replay cursors, two-pointer merge sort across SPIFFS and SD, and pipelined QoS 1 replay (up to 16 messages in flight).
  - Background SNTP UTC timestamps (`pool.ntp.org`) so replayed records preserve their original measurement time.
  - Wireless broker IP reconfiguration via built-in HTTP server (`http://<ESP32_IP>/`).
- **Backend & Storage:** Docker Compose stack running Eclipse Mosquitto, FastAPI, and PostgreSQL 16 with idempotent ingestion (`PRIMARY KEY (node, seq)` + `ON CONFLICT DO NOTHING`), WebSocket live broadcasting (`/ws`), time-bucketed history aggregation (`/readings/history`), backend-routed device status (`/device/status`), and streaming CSV export (`/readings/export`).
- **Offline-First Mobile App (FarmSmith):** Flutter Android app with live dashboard, anomaly alert banner, historical `fl_chart` graphs, bounded SQLite offline cache, automatic delta sync, backend device health diagnostics, and native Android `Downloads/` CSV export.

---

## Repository Layout

```text
├── firmware/       # ESP32-IDF C++ firmware, TinyML, storage, networking & unit tests
├── backend/        # Docker Compose stack (Mosquitto, PostgreSQL 16, FastAPI) & tests
├── mobileApp/      # Flutter Android application (FarmSmith)
├── experiments/    # Benchmark scripts, raw CSV/PCAP data, and generated plots
├── scripts/        # Model training utilities and TFLite artifacts
└── docs/           # Project notes and run instructions
```

See each tier's own README for low-level structure and details:
- [firmware/README.md](firmware/README.md)
- [backend/README.md](backend/README.md)
- [mobileApp/README.md](mobileApp/README.md)
- [experiments/README.md](experiments/README.md)

---

## How to Build & Run Each Tier

### 1. Backend (`backend/`)
Requires Docker Desktop (or Docker Engine + Compose).

```bash
cd backend
docker compose up -d --build
```

Verify services are running:
```bash
docker ps
curl http://localhost:8000/health
```

Run backend unit tests:
```bash
bash backend/tests/unitTests/run_unittest.sh
```

Stop services:
```bash
cd backend
docker compose stop
```

---

### 2. Firmware (`firmware/`)
Requires ESP-IDF v5.5.2.

```bash
source ~/esp/esp-idf/export.sh
cd firmware

# Optional clean / target setup (first build only)
idf.py set-target esp32
idf.py fullclean

# Build
idf.py build

# Flash & open serial monitor (replace PORT with your serial device, e.g. /dev/cu.usbserial-0001)
idf.py -p <PORT> flash monitor
```

Run host unit tests (standalone, no ESP32 hardware required):
```bash
bash firmware/tests/unitTests/run_unittest.sh
```

---

### 3. Mobile App (`mobileApp/`)
Requires Flutter SDK and an Android emulator or physical device.

```bash
cd mobileApp
flutter pub get
flutter analyze --no-fatal-infos
flutter test

# Run on connected Android device/emulator
flutter run
```

To build a debug APK:
```bash
cd mobileApp
flutter build apk --debug
```

Once launched, open the **Settings** tab in FarmSmith to set your **Backend Base URL** (e.g., `http://<HOST_IP>:8000`) and optionally update the ESP32 MQTT broker IP over Wi-Fi.

---

### Run All Unit Tests Across the Repo

```bash
bash run_all_unittests.sh
```
