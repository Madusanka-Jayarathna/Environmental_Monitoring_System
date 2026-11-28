from fastapi.testclient import TestClient
from app.main import app


def test_inference_cloud_endpoint_returns_header_and_body() -> None:
    client = TestClient(app)
    payload = {"window": [[25.0, 62.0, 1013.25, 42.0] for _ in range(5)]}
    res = client.post("/inference/cloud", json=payload)
    assert res.status_code == 200
    assert "X-Inference-Time-Ms" in res.headers
    body = res.json()
    assert body["anomaly"] is False
    assert 0.0 <= body["score"] <= 1.0
