from fastapi import APIRouter, Response
from app.models.inference import CloudInferenceRequest, CloudInferenceResponse
from app.services.inference_service import inference_service

router = APIRouter(prefix="/inference", tags=["inference"])


@router.post("/cloud", response_model=CloudInferenceResponse)
async def run_cloud_inference(payload: CloudInferenceRequest, response: Response, ) -> CloudInferenceResponse:
    anomaly, score, inference_ms = inference_service.predict(payload.window)
    response.headers["X-Inference-Time-Ms"] = f"{inference_ms:.4f}"
    return CloudInferenceResponse(
        anomaly=anomaly,
        score=score,
        inference_ms=inference_ms,
    )
