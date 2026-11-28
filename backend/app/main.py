import asyncio
import logging
from contextlib import asynccontextmanager
from typing import AsyncIterator, Optional
from fastapi import FastAPI, Query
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


@app.get("/readings")
async def get_readings(
    node: Optional[str] = Query(None, description="Filter by node name"),
    limit: int = Query(20, ge=1, le=500, description="Max rows to return"),
):
    """Return the latest readings, newest first. Optionally filter by node."""
    with getDbConnection() as conn:
        with conn.cursor() as cur:
            if node:
                cur.execute(
                    "SELECT node, seq, ts, temp, hum, pressure, moisture, anomaly, score "
                    "FROM readings WHERE node = %s ORDER BY ts DESC LIMIT %s",
                    (node, limit),
                )
            else:
                cur.execute(
                    "SELECT node, seq, ts, temp, hum, pressure, moisture, anomaly, score "
                    "FROM readings ORDER BY ts DESC LIMIT %s",
                    (limit,),
                )
            cols = [d[0] for d in cur.description]
            return [dict(zip(cols, row)) for row in cur.fetchall()]
