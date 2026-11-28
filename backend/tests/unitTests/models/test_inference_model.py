import pytest
from pydantic import ValidationError
from app.models.inference import CloudInferenceRequest, CloudInferenceResponse


def test_cloud_inference_request_valid() -> None:
    req = CloudInferenceRequest(window=[[25.0, 60.0, 1013.25, 42.0]])
    assert len(req.window) == 1
    assert len(req.window[0]) == 4


def test_cloud_inference_request_empty_window_rejected() -> None:
    with pytest.raises(ValidationError):
        CloudInferenceRequest(window=[])


def test_cloud_inference_response_model() -> None:
    resp = CloudInferenceResponse(anomaly=True, score=0.85, inference_ms=0.25)
    assert resp.anomaly is True
    assert resp.score == 0.85
    assert resp.inference_ms == 0.25
