from pathlib import Path
import numpy as np


class SyntheticSensorGenerator:
    def __init__(self, windowSize: int = 60, seed: int = 42) -> None:
        self._windowSize = windowSize
        self._rng = np.random.default_rng(seed)

    def _generateBaseWindow(self) -> np.ndarray:
        t = np.arange(self._windowSize, dtype=np.float32)

        # Baseline operating ranges for farm telemetry
        baseTemp = self._rng.uniform(22.0, 34.0)
        baseHum = self._rng.uniform(40.0, 95.0)
        basePressure = self._rng.uniform(1008.0, 1016.0)
        baseMoisture = self._rng.uniform(15.0, 85.0)

        # Slow linear drift + small sensor noise over 60 seconds
        tempSlope = self._rng.uniform(-0.015, 0.015)
        humSlope = -tempSlope * self._rng.uniform(1.2, 2.0)

        temp = baseTemp + tempSlope * t + self._rng.normal(0.0, 0.08, self._windowSize)
        hum = np.clip(
            baseHum + humSlope * t + self._rng.normal(0.0, 0.25, self._windowSize),
            0.0,
            100.0,
        )
        pressure = basePressure + self._rng.normal(0.0, 0.05, self._windowSize)
        moisture = np.clip(
            baseMoisture - self._rng.uniform(0.0, 0.01) * t + self._rng.normal(0.0, 1.5, self._windowSize),
            0.0,
            100.0,
        )

        # Shape: (60, 4) -> [temp, hum, pressure, moisture]
        return np.stack([temp, hum, pressure, moisture], axis=-1).astype(np.float32)

    def _injectAnomaly(self, window: np.ndarray) -> np.ndarray:
        corrupted = window.copy()
        faultType = self._rng.choice(["hotAirPulse", "sensorDropout", "highNoise", "moistureSpike"])
        startIdx = self._rng.integers(5, self._windowSize - 15)
        duration = self._rng.integers(3, 15)
        endIdx = min(startIdx + duration, self._windowSize)

        if faultType == "hotAirPulse":
            ramp = np.linspace(0.0, self._rng.uniform(6.0, 14.0), endIdx - startIdx)
            corrupted[startIdx:endIdx, 0] += ramp
            corrupted[startIdx:endIdx, 1] = np.clip(corrupted[startIdx:endIdx, 1] - ramp * 2.2, 0.0, 100.0)
        elif faultType == "sensorDropout":
            channel = self._rng.integers(0, 4)
            corrupted[startIdx:endIdx, channel] = 0.0
        elif faultType == "highNoise":
            channel = self._rng.integers(0, 4)
            corrupted[startIdx:endIdx, channel] += self._rng.normal(0.0, 10.0, endIdx - startIdx)
        elif faultType == "moistureSpike":
            delta = self._rng.choice([-35.0, 35.0])
            corrupted[startIdx:, 3] = np.clip(corrupted[startIdx:, 3] + delta, 0.0, 100.0)

        return corrupted

    def buildDataset(self, numNormal: int = 8000, numAnomaly: int = 1000) -> tuple[np.ndarray, np.ndarray]:
        normalData = np.stack([self._generateBaseWindow() for _ in range(numNormal)], axis=0)
        anomalyData = np.stack(
            [self._injectAnomaly(self._generateBaseWindow()) for _ in range(numAnomaly)],
            axis=0,
        )

        self._rng.shuffle(normalData, axis=0)
        return normalData, anomalyData


def main() -> None:
    outputDir = Path(__file__).resolve().parent / "artifacts"
    outputDir.mkdir(parents=True, exist_ok=True)

    generator = SyntheticSensorGenerator(windowSize=60, seed=42)
    xNormRaw, xAnomRaw = generator.buildDataset(numNormal=8000, numAnomaly=1000)

    datasetPath = outputDir / "sensor_windows.npz"
    np.savez_compressed(datasetPath, xNormRaw=xNormRaw, xAnomRaw=xAnomRaw)
    print(f"Saved dataset to {datasetPath} -> xNormRaw: {xNormRaw.shape}, xAnomRaw: {xAnomRaw.shape}")


if __name__ == "__main__":
    main()
