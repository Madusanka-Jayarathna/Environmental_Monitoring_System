import pytest
from pydantic import ValidationError
from app.models.reading import ReadingPayload


def test_valid_reading_payload_with_defaults() -> None:
    payload = ReadingPayload(
        seq=42,
        metrics={"temp": 25.4, "hum": 60.1, "pressure": 1014.0, "moisture": 41.2},
    )
    assert payload.node is None
    assert payload.seq == 42
    assert payload.metrics["temp"] == 25.4
    assert payload.anomaly is False
    assert payload.score == 0.0
    assert payload.ts.tzinfo is not None


def test_negative_sequence_number_rejected() -> None:
    with pytest.raises(ValidationError):
        ReadingPayload(
            seq=-1,
            metrics={"temp": 25.0, "hum": 60.0, "pressure": 1014.0, "moisture": 40.0},
        )


def test_missing_sensor_fields_rejected() -> None:
    with pytest.raises(ValidationError):
        ReadingPayload(seq=1, metrics={})  # empty metrics dict
