# Firmware — ESP32 Edge Node (`firmware/`)

Modular ESP-IDF v5.5.2 C++ firmware implementing sensor acquisition, on-device INT8 TinyML inference, resilient SD/SPIFFS store-and-forward buffering, OLED status display, SNTP UTC time sync, MQTT telemetry, and a local HTTP configuration server.

---

## Code Structure

```text
firmware/
├── CMakeLists.txt
├── partitions.csv                  # Custom 4 MB flash layout (nvs, phy_init, factory, spiffs)
├── sdkconfig.defaults              # Default ESP-IDF configuration
├── main/
│   └── main.cpp                    # App entry point instantiating ComponentHandler
├── components/
│   ├── libComponentHandler/        # FreeRTOS task orchestration, reading_t, comm state machine
│   │   ├── public/ComponentHandler.h
│   │   └── private/ComponentHandler.cpp
│   ├── libSensors/                 # BME280 (I2C) and capacitive soil moisture (ADC1) drivers
│   │   ├── public/ (BME280Firmware.h, SoilMoistureFirmware.h)
│   │   └── private/ (BME280Firmware.cpp, SoilMoistureFirmware.cpp)
│   ├── libStorage/                 # SD/SPIFFS ring buffers, NVS checkpoints, SSD1306 OLED
│   │   ├── public/ (Storage.h, OledDisplay.h)
│   │   └── private/ (Storage.cpp, OledDisplay.cpp)
│   ├── libNetwork/                 # Wi-Fi manager, SNTP, MQTT client, port-80 HTTP config server
│   │   ├── public/ (WifiManager.h, MqttClient.h, ConfigHttpServer.h)
│   │   └── private/ (WifiManager.cpp, MqttClient.cpp, MqttClientImpl.h, ConfigHttpServer.cpp)
│   ├── libInference/               # TFLite Micro INT8 autoencoder wrapper
│   └── libUtils/                   # Pin defines, I2C/ADC init, TWDT, reset reason logging
└── tests/
    └── unitTests/                  # Standalone host-side Unity-compat tests + run_unittest.sh
```

---

## Hardware Pinout (`libUtils/public/defines.h`)

| Peripheral | Interface | Pins / Address |
| :--- | :--- | :--- |
| **BME280** | I2C (`I2C_NUM_0`, 100 kHz) | SDA: `GPIO 21`, SCL: `GPIO 22`, Addr: `0x76` |
| **SSD1306 OLED (128×64)** | I2C (`I2C_NUM_0`, 100 kHz) | SDA: `GPIO 21`, SCL: `GPIO 22`, Addr: `0x3C` |
| **Capacitive Soil Moisture** | ADC1 | `GPIO 34` (`ADC1_CH6`) |
| **MicroSD Module** | SDSPI (4 MHz) | MISO: `GPIO 19`, MOSI: `GPIO 23`, CLK: `GPIO 18`, CS: `GPIO 5` |
| **Wi-Fi Status LED** | GPIO | `GPIO 2` |

---

## Runtime Architecture & FreeRTOS Tasks

| Task | Purpose | Cadence / Stack |
| :--- | :--- | :--- |
| `sensor_task` | Samples BME280 + soil moisture, assigns monotonic `seq`, attaches SNTP `epoch_s` | 1 Hz (`vTaskDelayUntil`) |
| `inference_task` | Maintains 60-sample 4-feature window and runs INT8 TFLM autoencoder (`~7.2 ms`, `4,232 / 16,384 B` arena) | Driven by `inferenceQueue` |
| `storage_task` | Persists to SD/SPIFFS every `30 s`, updates exact offline `_bufferedRows`, forwards every 1 Hz reading to `publishQueue` | Driven by `sensorQueue` (`6144 B` stack) |
| `comm_task` | Runs `OFFLINE` / `REPLAYING` / `LIVE` state machine, pipelined QoS 1 replay, retained status publish every `10 s` | Event/queue driven (`6144 B` stack) |
| `wifi_task` | Manages Wi-Fi reconnection with exponential backoff (`1 s .. 8 s`) and MQTT backoff helper | `4096 B` stack |
| `display_task` | Refreshes SSD1306 OLED with live `SEQ`, `T`, `H`, `P`, `M`, Wi-Fi/MQTT state, anomaly flag, and `buffered` count | 2 Hz |

---

## Key Low-Level Design Details

- **Generic `reading_t` payload:** Fixed key-value array `metrics[kMaxMetrics]` (`kMaxMetrics = 12`) plus `seq`, `timestamp_ms`, `epoch_s`, `flags`, and `score`. Adding a sensor only requires pushing a new key-value pair.
- **Storage Ring Buffers & Wear Protection (`Storage.cpp`):**
  - **SD card (primary):** `9 × 1 MB = 9 MB` FAT32 8.3 filenames (`/sdcard/buf8.csv` .. `/sdcard/buf1.csv`, `/sdcard/buffer.csv`), holding ~103,600 rows (~32–36 days at 30 s interval).
  - **SPIFFS (fallback):** `3 × 256 KB = 768 KB` (`/spiffs/buf2.csv`, `/spiffs/buf1.csv`, `/spiffs/buffer.csv`), holding ~5,600–8,600 rows (~1.9–3.0 days at 30 s interval).
  - **30 s persist interval (`kPersistIntervalUs`):** Applies to both SD and SPIFFS to reduce wear while live MQTT stays at 1 Hz.
  - **Hot failover & auto-retry:** Write/`fsync` failure immediately switches to SPIFFS without dropping the current reading; retries absent SD every `30 s`.
  - **NVS wear protection (`kNvsPersistIntervalUs = 60 s`):** `last_seq` and `last_ack_seq` update immediately in RAM and checkpoint to NVS at most once per minute (plus clean destructor flush).
  - **Boot recovery:** `recoverMaxSeqFromStorage()` reads the tail 1 KB of active CSV files to prevent `seq` reuse; `recoverBufferedCount()` counts rows with `seq > last_ack_seq` (tail-skipping already-acked files) to restore exact `buf` count across power cycles.
- **Fast Two-Stream Merge Replay:**
  - Independent `fseek()` cursors (`_spiffsCursor`, `_sdCursor`) track exact `lineStart` offsets in RAM using static zero-heap buffers (`kMaxMergeBatch = 16`).
  - Merges SPIFFS and SD in strictly ascending `seq` order and deduplicates equal `seq`s.
  - `MqttClient::publishBatchAndWaitAck()` pipelines up to 16 QoS 1 frames protected by `portMUX_TYPE` spinlock, committing only the contiguously acked prefix.
- **NTP & Backward-Compatible CSV:** Starts `esp_netif_sntp_init("pool.ntp.org")` on `IP_EVENT_STA_GOT_IP`. Appends `;ts=<epoch_s>` inside the existing metrics slot only when synced (`epoch >= 2024-01-01`), keeping older CSV files readable.
- **Wireless Config Server (`ConfigHttpServer`, port 80):**
  - `GET /`: HTML form displaying current broker URI and live `MQTT: OK / OFF` status.
  - `POST /config`: Updates and persists `broker_uri` in NVS (`network`/`broker_uri`) and reconnects MQTT without reflashing.
  - `GET /status`: Local JSON health snapshot.
- **Watchdog & Power-Save:** Task Watchdog (`TWDT`) configured for `10 s`. Wi-Fi modem sleep disabled (`WIFI_PS_NONE`). MQTT `keepalive = 60 s`.

---

## Build, Flash & Test

```bash
source ~/esp/esp-idf/export.sh
cd firmware

idf.py set-target esp32   # first time only
idf.py build
idf.py -p <PORT> flash monitor
```

If you change `partitions.csv` or `sdkconfig.defaults`, remove `sdkconfig` and run `idf.py fullclean build flash`.

Host-side unit tests (no hardware required):
```bash
bash firmware/tests/unitTests/run_unittest.sh
```
