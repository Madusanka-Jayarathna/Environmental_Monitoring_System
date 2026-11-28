from app.core.config import Settings


def test_settings_defaults() -> None:
    s = Settings()
    assert s.mqtt_broker_port == 1883
    assert s.mqtt_topic == "farm/+/readings"
    assert "postgresql://" in s.database_url
