from app.services.inference_service import CloudInferenceService


def test_inference_service_baseline_normal_and_anomaly() -> None:
    svc = CloudInferenceService(model_path="/nonexistent/model.joblib")

    normal = [[25.0, 62.0, 1013.25, 42.0] for _ in range(10)]
    anomaly, score, ms = svc.predict(normal)
    assert anomaly is False
    assert 0.0 <= score < 0.65
    assert ms >= 0.0

    spiked = [[25.0, 62.0, 1013.25, 42.0] for _ in range(8)] + [
        [45.0, 15.0, 970.0, 5.0] for _ in range(2)
    ]
    anomaly2, score2, _ = svc.predict(spiked)
    assert anomaly2 is True
    assert score2 >= 0.65
