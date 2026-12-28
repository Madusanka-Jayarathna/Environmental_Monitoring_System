# Backend — Ingestion, API & Storage (`backend/`)

Containerized Python 3.12 backend orchestrating **Eclipse Mosquitto**, **PostgreSQL 16**, and **FastAPI** via Docker Compose.

---

## Code Structure

```text
backend/
├── docker-compose.yml              # mosquitto (:1883), postgres (:5432), api (:8000)
├── Dockerfile                      # Python 3.12-slim image (copies ./app into image)
├── init.sql                        # PostgreSQL schema (readings, events, indexes)
├── mosquitto.conf                  # Mosquitto broker configuration
├── requirements.txt
├── pytest.ini
├── run_tests.sh
├── app/
│   ├── main.py                     # FastAPI app, lifespan hooks, REST endpoints
│   ├── api/
│   │   ├── ws.py                   # WebSocket endpoint (/ws)
│   │   └── inference.py            # POST /inference/cloud endpoint
│   ├── core/
│   │   ├── config.py               # Environment settings (DB URL, MQTT host/port/topic)
│   │   └── database.py             # psycopg3 connection context manager
│   ├── models/
│   │   ├── reading.py              # Pydantic ReadingPayload (optional ts, JSONB metrics)
│   │   └── inference.py            # CloudInferenceRequest / CloudInferenceResponse
│   └── services/
│       ├── mqtt_ingestor.py        # Paho MQTT subscriber, DB upsert, status cache, WS broadcast
│       ├── ws_manager.py           # Thread-safe WebSocket connection manager
│       └── inference_service.py    # Cloud-side anomaly scoring (4 features)
└── tests/
    ├── api/
    ├── integrationTests/
    └── unitTests/                  # Standalone unit tests + run_unittest.sh
```

---

## Database Schema (`init.sql`)

```sql
CREATE TABLE IF NOT EXISTS readings (
    node        TEXT             NOT NULL,
    seq         BIGINT           NOT NULL,
    ts          TIMESTAMPTZ      NOT NULL DEFAULT NOW(),
    metrics     JSONB            NOT NULL,
    anomaly     BOOLEAN          NOT NULL DEFAULT FALSE,
    score       REAL             NOT NULL DEFAULT 0.0,
    PRIMARY KEY (node, seq)
);
CREATE INDEX IF NOT EXISTS idx_readings_node_ts ON readings (node, ts DESC);

CREATE TABLE IF NOT EXISTS events (
    id          BIGSERIAL        PRIMARY KEY,
    node        TEXT             NOT NULL,
    ts          TIMESTAMPTZ      NOT NULL DEFAULT NOW(),
    type        TEXT             NOT NULL,
    detail      TEXT
);
CREATE INDEX IF NOT EXISTS idx_events_node_ts ON events (node, ts DESC);
```

- **Idempotency:** Ingestion uses `INSERT ... ON CONFLICT (node, seq) DO NOTHING RETURNING seq;`. Duplicate replays are silently ignored, and `events` rows are inserted only when a new reading is actually persisted.

---

## MQTT Topics

| Topic | QoS / Retain | Payload & Handling |
| :--- | :--- | :--- |
| `farm/node1/readings` | QoS 1, non-retained | `{node, seq, ts?, metrics, anomaly, score}` → validated by Pydantic, inserted into `readings`, broadcast to `/ws`. |
| `farm/+/status` | QoS 0, retained | `{node, air_sensor, moisture_sensor, sd_card, wifi, cloud_server, storage, buffered, uptime_s}` → cached in memory per node with `received_at` UTC timestamp. |

---

## REST & WebSocket Endpoints

| Endpoint | Method | Description |
| :--- | :--- | :--- |
| `/health` | `GET` | Liveness check (`{"status": "ok"}`). |
| `/readings` | `GET` | Latest readings or delta catch-up (`?node=&since=<seq>&limit=1..500`). |
| `/readings/history` | `GET` | Time-bucketed averaged readings over any range using PostgreSQL `width_bucket` (`?start_ts=&end_ts=&buckets=1..200&node=`). |
| `/readings/export` | `GET` | Streams unlimited raw readings as CSV (`node,seq,ts,temp,hum,pressure,moisture,anomaly,score`) via server-side `psycopg` cursor (`fetchmany(500)`) and `StreamingResponse`. Returns `400` if `end_ts < start_ts`. |
| `/device/status` | `GET` | Latest MQTT-reported node health (`?node=node1`). Marks `stale: true` and `cloud_server: false` if > 30 s since last heartbeat. |
| `/inference/cloud` | `POST` | Runs 4-feature cloud anomaly inference (`temp`, `hum`, `pressure`, `moisture`) for latency benchmarking. |
| `/ws` | `WebSocket` | Broadcasts live `reading` and `event` (anomaly, including `seq`) JSON frames. |

---

## Build, Run & Test

```bash
cd backend
docker compose up -d --build
```

> **Note:** `docker-compose.yml` copies `./app` into the container image (it is not bind-mounted). Whenever you modify Python code under `backend/app/`, rebuild the API container:
> ```bash
> cd backend && docker compose up -d --build api
> ```

Useful checks:
```bash
# View live MQTT traffic through Mosquitto
docker exec -it env_mon_mosquitto mosquitto_sub -h localhost -t 'farm/#' -v

# Check API logs
docker logs -f env_mon_api

# Run unit tests inside the container (or via local pytest)
bash backend/tests/unitTests/run_unittest.sh
```
