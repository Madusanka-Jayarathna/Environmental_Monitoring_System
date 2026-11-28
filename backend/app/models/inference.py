from pydantic import BaseModel, Field


class CloudInferenceRequest(BaseModel):
    window: list[list[float]] = Field(
        ...,
        min_length=1,
        description="Sliding window of sensor readings, e.g. 60 x [temp, hum, pressure, moisture]",
    )


class CloudInferenceResponse(BaseModel):
    anomaly: bool
    score: float
    inference_ms: float
