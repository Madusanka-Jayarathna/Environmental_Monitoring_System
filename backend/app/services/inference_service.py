import logging
import math
import os
import time
from pathlib import Path
from typing import Any

logger = logging.getLogger("inference_service")

# Agricultural baseline stats for [temp (°C), hum (%), pressure (hPa), moisture (%)]
_DEFAULT_MEAN = (25.0, 62.0, 1013.25, 42.0)
_DEFAULT_STD = (3.5, 10.0, 12.0, 8.0)
_ANOMALY_THRESHOLD = 0.65


class CloudInferenceService:
    def __init__(self, model_path: str | None = None) -> None:
        self._model: Any = None
        self._model_path = model_path or os.getenv(
            "CLOUD_MODEL_PATH",
            str(Path(__file__).resolve().parents[2] / "artifacts" / "anomaly_model.joblib"),
        )
        self._loadModel()

    def _loadModel(self) -> None:
        path = Path(self._model_path)
        if not path.exists():
            logger.info("No serialized model at %s; using calibrated statistical/EWMA baseline", path)
            return
        try:
            import joblib  # optional until F9 model is exported

            self._model = joblib.load(path)
            logger.info("Loaded cloud anomaly model from %s", path)
        except Exception as exc:
            logger.warning("Failed to load model at %s (%s); falling back to baseline", path, exc)
            self._model = None

    def predict(self, window: list[list[float]]) -> tuple[bool, float, float]:
        """Run anomaly inference on a window and return (anomaly, score, server_inference_ms)."""
        t0 = time.perf_counter()

        if self._model is not None:
            score = self._scoreWithModel(window)
        else:
            score = self._scoreBaseline(window)

        anomaly = score >= _ANOMALY_THRESHOLD
        elapsed_ms = (time.perf_counter() - t0) * 1000.0
        return anomaly, round(score, 4), round(elapsed_ms, 4)

    def _scoreWithModel(self, window: list[list[float]]) -> float:
        # Flatten window to 1 x (W * F) for sklearn / autoencoder wrapper
        flat = [[val for row in window for val in row]]
        if hasattr(self._model, "decision_function"):
            raw = float(-self._model.decision_function(flat)[0])
            return max(0.0, min(1.0, 0.5 + raw))
        return float(self._model.predict_proba(flat)[0][1])

    def _scoreBaseline(self, window: list[list[float]]) -> float:
        """Z-score + EWMA step-spike detector over the latest samples in the window."""
        use_pressure = len(window[0]) >= 4
        stat_indices = (0, 1, 2, 3) if use_pressure else (0, 1, 3)
        ewma = [window[0][i] for i in range(len(stat_indices))]
        alpha = 0.3
        max_deviation = 0.0

        for step in window:
            feats = step[:4] if use_pressure else step[:3]
            for j, val in enumerate(feats):
                idx = stat_indices[j]
                z_level = abs(val - _DEFAULT_MEAN[idx]) / _DEFAULT_STD[idx]
                z_spike = abs(val - ewma[j]) / (_DEFAULT_STD[idx] * 0.5)
                ewma[j] = alpha * val + (1.0 - alpha) * ewma[j]
                max_deviation = max(max_deviation, 0.65 * z_level + 0.35 * z_spike)

        # Smooth logistic mapping into [0.0, 1.0] where ~3.0 sigma -> score ~0.73 (>= 0.65 threshold)
        score = 1.0 / (1.0 + math.exp(-(max_deviation - 2.2)))
        return score


inference_service = CloudInferenceService()
