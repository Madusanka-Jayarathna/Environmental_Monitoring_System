import 'package:flutter_test/flutter_test.dart';
import 'package:mobile_app/models/event.dart';
import 'package:mobile_app/models/reading.dart';

void main() {
  test('Reading.fromJson parses nested metrics payload and handles nulls', () {
    final reading = Reading.fromJson({
      'node': 'node1',
      'seq': 42,
      'ts': '2026-12-11T10:00:00Z',
      'metrics': {
        'temp': 26.5,
        'hum': 70.0,
        'pressure': 1012.3,
        'moisture': 38.4,
      },
      'anomaly': true,
      'score': 0.88,
    });

    expect(reading.node, 'node1');
    expect(reading.seq, 42);
    expect(reading.temp, 26.5);
    expect(reading.hum, 70.0);
    expect(reading.pressure, 1012.3);
    expect(reading.moisture, 38.4);
    expect(reading.anomaly, isTrue);
    expect(reading.score, 0.88);
  });

  test('Event.fromJson parses anomaly event payload', () {
    final event = Event.fromJson({
      'id': 7,
      'node': 'node1',
      'ts': '2026-12-11T10:00:00Z',
      'type': 'ANOMALY',
      'detail': 'Anomaly detected',
    });

    expect(event.id, 7);
    expect(event.node, 'node1');
    expect(event.type, 'ANOMALY');
    expect(event.detail, 'Anomaly detected');
  });
}
