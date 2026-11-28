from fastapi.testclient import TestClient
from app.main import app
from app.services.ws_manager import ws_manager


def test_websocket_receives_broadcast() -> None:
    with TestClient(app) as client:
        with client.websocket_connect("/ws") as ws:
            # Verify ping/pong keepalive
            ws.send_text("ping")
            assert ws.receive_json() == {"type": "pong"}

            # Simulate MQTT ingestor thread pushing a new reading
            sample = {
                "type": "reading",
                "data": {
                    "node": "test_node_ws",
                    "seq": 1,
                    "temp": 25.4,
                    "hum": 60.1,
                    "pressure": 1031,
                    "moisture": 41.0,
                    "anomaly": False,
                    "score": 0.02,
                },
            }
            ws_manager.broadcastFromThread(sample)

            received = ws.receive_json()
            assert received["type"] == "reading"
            assert received["data"]["node"] == "test_node_ws"
            assert received["data"]["seq"] == 1
