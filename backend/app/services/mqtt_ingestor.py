import json
import logging
from datetime import datetime, timezone
from typing import Any
import paho.mqtt.client as mqtt
from pydantic import ValidationError

from app.core.config import settings
from app.core.database import getDbConnection
from app.models.reading import ReadingPayload
from app.services.ws_manager import ws_manager

logger = logging.getLogger("mqtt_ingestor")


class MQTTIngestor:
    def __init__(self) -> None:
        self._client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id="fastapi_ingestor",)
        self._client.on_connect = self._onConnect
        self._client.on_message = self._onMessage
        self._client.on_disconnect = self._onDisconnect
        self._device_statuses: dict[str, dict[str, Any]] = {}

    def getDeviceStatus(self, node: str = "node1") -> dict[str, Any] | None:
        status = self._device_statuses.get(node)
        if status is None:
            return None
        return dict(status)

    def start(self) -> None:
        logger.info( "Connecting to MQTT broker at %s:%s", settings.mqtt_broker_host, settings.mqtt_broker_port,)
        self._client.connect(settings.mqtt_broker_host, settings.mqtt_broker_port, keepalive=60)
        self._client.loop_start()

    def stop(self) -> None:
        logger.info("Stopping MQTT ingestor loop")
        self._client.loop_stop()
        self._client.disconnect()

    def _onConnect(self, client: mqtt.Client, userdata: Any, flags: mqtt.ConnectFlags, reason_code: mqtt.ReasonCode, properties: Any,) -> None:
        if reason_code.is_failure:
            logger.error("Failed to connect to MQTT broker: %s", reason_code)
            return
        logger.info("Connected to MQTT broker; subscribing to '%s' (QoS 1) and 'farm/+/status' (QoS 0)", settings.mqtt_topic)
        client.subscribe(settings.mqtt_topic, qos=1)
        client.subscribe("farm/+/status", qos=0)

    def _onDisconnect(self, client: mqtt.Client, userdata: Any, disconnect_flags: mqtt.DisconnectFlags, reason_code: mqtt.ReasonCode, properties: Any, ) -> None:
        logger.warning("Disconnected from MQTT broker (reason=%s)", reason_code)

    def _onMessage(self, client: mqtt.Client, userdata: Any, msg: mqtt.MQTTMessage) -> None:
        try:
            rawData = json.loads(msg.payload.decode("utf-8"))

            if msg.topic.endswith("/status"):
                parts = msg.topic.split("/")
                node_name = rawData.get("node") or (parts[1] if len(parts) >= 3 else "unknown")
                rawData["node"] = node_name
                rawData["received_at"] = datetime.now(timezone.utc).isoformat()
                self._device_statuses[node_name] = rawData
                return

            reading = ReadingPayload.model_validate(rawData)

            # Fallback: extract node name from topic 'farm/<node>/readings' if omitted in JSON
            if not reading.node:
                parts = msg.topic.split("/")
                reading.node = parts[1] if len(parts) >= 3 else "unknown"

            self._persistReading(reading)

        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            logger.warning("Dropped malformed JSON on topic '%s': %s", msg.topic, exc)
        except ValidationError as exc:
            logger.warning("Dropped invalid reading payload on topic '%s': %s", msg.topic, exc)
        except Exception as exc:
            logger.exception("Unexpected error ingesting MQTT message: %s", exc)

    def _persistReading(self, reading: ReadingPayload) -> None:
        insert_reading_sql = """
            INSERT INTO readings (node, seq, ts, metrics, anomaly, score)
            VALUES (%s, %s, %s, %s::jsonb, %s, %s)
            ON CONFLICT (node, seq) DO NOTHING
            RETURNING seq;
        """
        insert_event_sql = """
            INSERT INTO events (node, ts, type, detail)
            VALUES (%s, %s, %s, %s)
            RETURNING id;
        """

        eventId: int | None = None
        detail: str | None = None

        with getDbConnection() as conn:
            with conn.cursor() as cur:
                cur.execute(
                    insert_reading_sql,
                    (
                        reading.node,
                        reading.seq,
                        reading.ts,
                        json.dumps(reading.metrics),
                        reading.anomaly,
                        reading.score,
                    ),
                )
                inserted = cur.fetchone()

                # Only log an event if the reading was newly inserted (not a duplicate replay)
                if inserted is not None and reading.anomaly:
                    metrics_str = ", ".join(f"{k}={v:.2f}" for k, v in reading.metrics.items())
                    detail = f"Anomaly detected (score={reading.score:.2f}): {metrics_str}"
                    cur.execute(
                        insert_event_sql, 
                        (
                            reading.node, 
                            reading.ts, 
                            "ANOMALY", 
                            detail
                        ),
                    )
                    eventRow = cur.fetchone()
                    eventId = eventRow[0] if eventRow else None

            conn.commit()

        if inserted is not None:
            logger.info("Inserted reading node=%s seq=%d anomaly=%s", reading.node, reading.seq, reading.anomaly)

            ws_manager.broadcastFromThread(
                {
                    "type": "reading",
                    "data": {
                        "node": reading.node,
                        "seq": reading.seq,
                        "ts": reading.ts.isoformat(),
                        "metrics": reading.metrics,
                        "anomaly": reading.anomaly,
                        "score": reading.score,
                    },
                }
            )

            if eventId is not None:
                ws_manager.broadcastFromThread(
                    {
                        "type": "event",
                        "data": {
                            "id": eventId,
                            "seq": reading.seq,
                            "node": reading.node,
                            "ts": reading.ts.isoformat(),
                            "type": "ANOMALY",
                            "detail": detail,
                        },
                    }
                )
        else:
            logger.info("Duplicate ignored: node=%s seq=%d", reading.node, reading.seq)


mqtt_ingestor = MQTTIngestor()
