# Mobile App — FarmSmith (`mobileApp/`)

Offline-first Flutter Android client for real-time monitoring, anomaly alerting, historical visualization, backend-routed device diagnostics, and raw CSV export.

---

## Code Structure

```text
mobileApp/
├── pubspec.yaml                    # Dependencies: dio, fl_chart, web_socket_channel, sqflite, connectivity_plus
├── icons/                          # Brand icons (AppIcon_header.png, AppIcon.jpeg)
├── android/
│   └── app/src/main/kotlin/com/envmonitor/mobile_app/
│       └── MainActivity.kt         # MethodChannel for MediaStore.Downloads CSV export
├── lib/
│   ├── main.dart                   # App bootstrap, theme, DB/SyncEngine initialization
│   ├── database/
│   │   ├── app_database.dart       # SQLite schema, pruning (500 readings / 200 events), settings persistence
│   │   └── env_repository.dart     # Repository layer abstracting API + SQLite cache
│   ├── models/
│   │   ├── reading.dart            # Reading model (nested metrics JSON parser)
│   │   └── event.dart              # Anomaly Event model
│   ├── screens/
│   │   ├── home_shell.dart         # Persistent 3-tab bottom navigation shell + About dialog
│   │   ├── dashboard_screen.dart   # Live 2x2 sensor grid, backend/ESP32 status pill, anomaly banner & history
│   │   ├── history_screen.dart     # Time-range dropdown, fl_chart trend plot, Fetch & Export CSV buttons
│   │   ├── settings_screen.dart    # Backend URL, ESP32 broker IP helper, backend Device Status card
│   │   └── smoke_test_screen.dart  # Hidden diagnostic screen (long-press page title)
│   ├── services/
│   │   ├── api_service.dart        # Dio REST client (/health, /readings, /readings/history, /readings/export, /device/status)
│   │   └── ws_service.dart         # WebSocket client (/ws) with channel.ready check & auto-reconnect
│   ├── sync/
│   │   └── sync_engine.dart        # Connectivity-aware delta catch-up (GET /readings?since=<seq>)
│   └── utils/
│       └── formatters.dart         # Relative time, HH:mm:ss / date formatting (local timezone)
└── test/
    └── widget_test.dart            # Model parsing unit tests
```

---

## Key Features & Low-Level Behavior

- **Dashboard (`dashboard_screen.dart`):**
  - Displays separate **Backend** (`Online`/`Offline` + `Last Synced`) and **ESP32** (`Online`/`Offline`, marked offline if latest reading is > 15 s old) indicators.
  - `WsService.connect()` awaits `channel.ready` before switching to `Online`, preventing rapid Online/Offline flicker when unreachable.
  - Dismissible red **Anomaly Alert Banner** for live anomalies and scrollable **Alert History** section.
- **History (`history_screen.dart`):**
  - Dropdown windows: `Recent (5m)`, `Last Hour`, `Last Day`, `Last 7 Days`, `Last 30 Days`, and `Custom` date pickers.
  - `fl_chart` line chart with `FlClipData.all()`, 60-bucket downsampling, 1-decimal precision, and `ValueKey` reset to prevent render `RangeError`.
  - **`Fetch Readings`** calls `GET /readings/history` (or falls back to the local 500-row SQLite cache when offline).
  - **`Export CSV`** streams `GET /readings/export` via `dio.download` to a temp file and hands it to Android's native `MethodChannel` (`com.envmonitor.mobile_app/export`) in `MainActivity.kt`, which copies it on a background thread into **`Downloads/`** using `MediaStore.Downloads` (no storage permission prompt on Android 10–15).
- **Settings (`settings_screen.dart`):**
  - Persists `backend_url` and `esp32_host` in SQLite and reloads them on open.
  - **Save & Reconnect Backend:** Updates `ApiService`, reconnects `WsService`, and triggers delta sync immediately.
  - **Save & Reconnect ESP32:** Testing utility that posts `{"broker_uri": "mqtt://<BACKEND_HOST>:1883"}` to `http://<ESP32_IP>/config` and refreshes device status after 2 s.
  - **Get Device Status:** Calls the backend **`GET /device/status`** endpoint (works from any network without direct phone-to-ESP32 access) and displays `Air Sensor`, `Moisture Sensor`, `SD Card`, `WiFi`, `Cloud Server`, `Storage`, `Buffered`, and `Up Time`.
- **SQLite Cache (`app_database.dart`):**
  - Memoized database handle (`_dbFuture`), capped at **500 readings** (~8.3 min at 1 Hz) and **200 events**.
  - Delta sync via `SyncEngine` automatically pulls missed rows (`GET /readings?since=<last_seq>`) on reconnect.

---

## Build, Run & Test

```bash
cd mobileApp
flutter pub get
flutter analyze --no-fatal-infos
flutter test
flutter run
```

> **Note:** After modifying native Android code (`MainActivity.kt`, `AndroidManifest.xml`, icons), perform a full `flutter run` (not hot reload).
