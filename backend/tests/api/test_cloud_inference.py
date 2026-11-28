from fastapi.testclient import TestClient
from app.main import app


def test_cloud_inference_normal_and_anomalous_windows() -> None:
    client = TestClient(app)

    # 60-step normal window: temp ~25 C, hum ~60 %, pressure ~1013.25 hPa, moisture ~42 %
    normal_window = [[25.0 + (i % 3) * 0.1, 60.0, 1013.25, 42.0] for i in range(60)]
    res_norm = client.post("/inference/cloud", json={"window": normal_window})
    assert res_norm.status_code == 200
    body_norm = res_norm.json()
    assert body_norm["anomaly"] is False
    assert 0.0 <= body_norm["score"] < 0.65
    assert body_norm["inference_ms"] >= 0.0

    # 60-step anomalous window: sudden heatwave + pressure drop + dry-soil spike at the tail
    anomalous_window = [[25.0, 60.0, 1013.25, 42.0] for _ in range(55)] + [
        [43.5, 18.0, 975.0, 9.0] for _ in range(5)
    ]
    res_anom = client.post("/inference/cloud", json={"window": anomalous_window})
    assert res_anom.status_code == 200
    body_anom = res_anom.json()
    assert body_anom["anomaly"] is True
    assert body_anom["score"] >= 0.65