import asyncio
import csv
import io
import logging
from contextlib import asynccontextmanager
from datetime import datetime, timezone
from typing import AsyncIterator, Iterator, Optional
from fastapi import FastAPI, HTTPException, Query
from fastapi.responses import StreamingResponse
from app.api.ws import router as ws_router
from app.services.mqtt_ingestor import mqtt_ingestor
from app.core.database import getDbConnection
from app.services.ws_manager import ws_manager
from app.api.inference import router as inference_router

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
)


@asynccontextmanager
async def lifespan(app: FastAPI) -> AsyncIterator[None]:
    ws_manager.setEventLoop(asyncio.get_running_loop())
    mqtt_ingestor.start()
    yield
    mqtt_ingestor.stop()


app = FastAPI(
    title="Edge-First Environmental Monitoring API",
    version="0.3.0",
    lifespan=lifespan,
)

app.include_router(ws_router)
app.include_router(inference_router)


@app.get("/health")
async def health_check() -> dict[str, str]:
    return {"status": "ok"}


@app.get("/device/status")
async def get_device_status(
    node: str = Query("node1", description="ESP32 node name"),
):
    status = mqtt_ingestor.getDeviceStatus(node)
    if status is None:
        return {
            "node": node,
            "air_sensor": False,
            "moisture_sensor": False,
            "sd_card": False,
            "wifi": False,
            "cloud_server": False,
            "storage": "UNKNOWN",
            "buffered": 0,
            "uptime_s": 0,
            "stale": True,
        }

    received_at_str = status.get("received_at")
    stale = False
    if received_at_str:
        try:
            received_dt = datetime.fromisoformat(received_at_str)
            age_s = (datetime.now(timezone.utc) - received_dt).total_seconds()
            stale = age_s > 30
        except ValueError:
            stale = True

    status["stale"] = stale
    if stale:
        status["cloud_server"] = False
    return status


@app.get("/readings")
async def get_readings(
    node: Optional[str] = Query(None, description="Filter by node name"),
    limit: int = Query(50, ge=1, le=500, description="Max rows to return"),
    since: Optional[int] = Query(None, ge=0, description="Return readings with seq > since"),
):
    with getDbConnection() as conn:
        with conn.cursor() as cur:
            if since is not None:
                if node:
                    cur.execute(
                        "SELECT node, seq, ts, metrics, anomaly, score "
                        "FROM readings WHERE node = %s AND seq > %s ORDER BY seq ASC LIMIT %s",
                        (node, since, limit),
                    )
                else:
                    cur.execute(
                        "SELECT node, seq, ts, metrics, anomaly, score "
                        "FROM readings WHERE seq > %s ORDER BY seq ASC LIMIT %s",
                        (since, limit),
                    )
            else:
                if node:
                    cur.execute(
                        "SELECT node, seq, ts, metrics, anomaly, score "
                        "FROM readings WHERE node = %s ORDER BY ts DESC LIMIT %s",
                        (node, limit),
                    )
                else:
                    cur.execute(
                        "SELECT node, seq, ts, metrics, anomaly, score "
                        "FROM readings ORDER BY ts DESC LIMIT %s",
                        (limit,),
                    )
            cols = [d[0] for d in cur.description]
            return [dict(zip(cols, row)) for row in cur.fetchall()]


@app.get("/readings/history")
async def get_readings_history(
    start_ts: datetime = Query(..., description="Range start (ISO-8601)"),
    end_ts: datetime = Query(..., description="Range end (ISO-8601)"),
    buckets: int = Query(60, ge=1, le=200, description="Max averaged buckets"),
    node: Optional[str] = Query(None, description="Filter by node name"),
):
    """Return time-bucketed averaged readings over any date range."""
    start_epoch = start_ts.timestamp()
    end_epoch = max(end_ts.timestamp(), start_epoch + 1.0)

    sql = """
        SELECT
            MIN(node) AS node,
            MAX(seq) AS seq,
            TO_TIMESTAMP(AVG(EXTRACT(EPOCH FROM ts))) AS ts,
            jsonb_build_object(
                'temp',     ROUND(AVG((metrics->>'temp')::numeric), 1)::float,
                'hum',      ROUND(AVG((metrics->>'hum')::numeric), 1)::float,
                'pressure', ROUND(AVG((metrics->>'pressure')::numeric), 1)::float,
                'moisture', ROUND(AVG((metrics->>'moisture')::numeric), 1)::float
            ) AS metrics,
            BOOL_OR(anomaly) AS anomaly,
            MAX(score) AS score
        FROM readings
        WHERE ts >= %s AND ts <= %s
          AND (%s::text IS NULL OR node = %s)
        GROUP BY width_bucket(EXTRACT(EPOCH FROM ts), %s, %s, %s)
        ORDER BY ts ASC;
    """
    with getDbConnection() as conn:
        with conn.cursor() as cur:
            cur.execute(sql, (start_ts, end_ts, node, node, start_epoch, end_epoch, buckets))
            cols = [d[0] for d in cur.description]
            return [dict(zip(cols, row)) for row in cur.fetchall()]


@app.get("/readings/export")
def export_readings_csv(
    start_ts: datetime = Query(..., description="Range start (ISO-8601)"),
    end_ts: datetime = Query(..., description="Range end (ISO-8601)"),
    node: Optional[str] = Query(None, description="Filter by node name"),
):
    """Stream raw readings as CSV for any date range without row caps."""
    if end_ts < start_ts:
        raise HTTPException(status_code=400, detail="end_ts must be >= start_ts")

    start_tag = start_ts.strftime("%Y%m%d_%H%M")
    end_tag = end_ts.strftime("%Y%m%d_%H%M")
    filename = f"farmsmith_readings_{start_tag}_to_{end_tag}.csv"

    def iter_csv() -> Iterator[str]:
        buf = io.StringIO()
        writer = csv.writer(buf)
        writer.writerow([
            "node", "seq", "ts",
            "temp", "hum", "pressure", "moisture",
            "anomaly", "score",
        ])
        yield buf.getvalue()
        buf.seek(0)
        buf.truncate(0)

        sql = """
            SELECT node, seq, ts, metrics, anomaly, score
            FROM readings
            WHERE ts >= %s AND ts <= %s
              AND (%s::text IS NULL OR node = %s)
            ORDER BY ts ASC, seq ASC
        """
        with getDbConnection() as conn:
            with conn.cursor(name="readings_export_cursor") as cur:
                cur.execute(sql, (start_ts, end_ts, node, node))
                while True:
                    rows = cur.fetchmany(500)
                    if not rows:
                        break
                    for row_node, seq, ts, metrics, anomaly, score in rows:
                        m = metrics or {}
                        writer.writerow([
                            row_node,
                            seq,
                            ts.isoformat() if isinstance(ts, datetime) else ts,
                            m.get("temp", ""),
                            m.get("hum", ""),
                            m.get("pressure", ""),
                            m.get("moisture", ""),
                            anomaly,
                            score,
                        ])
                    yield buf.getvalue()
                    buf.seek(0)
                    buf.truncate(0)

    return StreamingResponse(
        iter_csv(),
        media_type="text/csv; charset=utf-8",
        headers={"Content-Disposition": f'attachment; filename="{filename}"'},
    )
