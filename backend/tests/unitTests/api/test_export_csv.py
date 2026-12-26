from datetime import datetime, timezone
from unittest.mock import MagicMock, patch

from fastapi.testclient import TestClient

from app.main import app


def _make_mock_conn(rows):
    cur = MagicMock()
    cur.fetchmany.side_effect = [rows, []]
    cur.__enter__.return_value = cur
    cur.__exit__.return_value = False

    conn = MagicMock()
    conn.cursor.return_value = cur
    conn.__enter__.return_value = conn
    conn.__exit__.return_value = False
    return conn


def test_export_readings_csv_streams_rows():
    sample_rows = [
        (
            "node1",
            101,
            datetime(2026, 12, 26, 10, 0, 0, tzinfo=timezone.utc),
            {"temp": 25.4, "hum": 60.2, "pressure": 1012.5, "moisture": 42.0},
            False,
            0.01,
        ),
        (
            "node1",
            102,
            datetime(2026, 12, 26, 10, 0, 1, tzinfo=timezone.utc),
            {"temp": 31.8, "hum": 40.0, "pressure": 1011.9, "moisture": 12.3},
            True,
            0.95,
        ),
    ]
    mock_conn = _make_mock_conn(sample_rows)

    with patch("app.main.getDbConnection", return_value=mock_conn):
        client = TestClient(app)
        resp = client.get(
            "/readings/export",
            params={
                "start_ts": "2026-12-26T09:00:00Z",
                "end_ts": "2026-12-26T11:00:00Z",
            },
        )

    assert resp.status_code == 200
    assert resp.headers["content-type"].startswith("text/csv")
    assert "attachment;" in resp.headers["content-disposition"]
    assert "farmsmith_readings_" in resp.headers["content-disposition"]

    lines = [line for line in resp.text.strip().splitlines() if line]
    assert lines[0] == "node,seq,ts,temp,hum,pressure,moisture,anomaly,score"
    assert len(lines) == 3
    assert "node1,101,2026-12-26T10:00:00+00:00,25.4,60.2,1012.5,42.0,False,0.01" == lines[1]
    assert "node1,102,2026-12-26T10:00:01+00:00,31.8,40.0,1011.9,12.3,True,0.95" == lines[2]


def test_export_readings_csv_rejects_inverted_range():
    client = TestClient(app)
    resp = client.get(
        "/readings/export",
        params={
            "start_ts": "2026-12-26T12:00:00Z",
            "end_ts": "2026-12-26T10:00:00Z",
        },
    )
    assert resp.status_code == 400
