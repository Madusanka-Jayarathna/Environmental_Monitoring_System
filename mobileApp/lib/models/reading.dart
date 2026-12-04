class Reading {
  final String node;
  final int seq;
  final DateTime ts;
  final double temp;
  final double hum;
  final double pressure;
  final double moisture;
  final bool anomaly;
  final double score;

  const Reading({
    required this.node,
    required this.seq,
    required this.ts,
    required this.temp,
    required this.hum,
    required this.pressure,
    required this.moisture,
    required this.anomaly,
    required this.score,
  });

  factory Reading.fromJson(Map<String, dynamic> json) {
    final metrics = json['metrics'] as Map<String, dynamic>?;
    double readMetric(String key) =>
        ((metrics?[key] ?? json[key]) as num?)?.toDouble() ?? 0.0;

    return Reading(
      node: json['node'] as String? ?? 'unknown',
      seq: (json['seq'] as num?)?.toInt() ?? 0,
      ts: DateTime.parse(json['ts'] as String),
      temp: readMetric('temp'),
      hum: readMetric('hum'),
      pressure: readMetric('pressure'),
      moisture: readMetric('moisture'),
      anomaly: json['anomaly'] as bool? ?? false,
      score: (json['score'] as num?)?.toDouble() ?? 0.0,
    );
  }

  Map<String, dynamic> toJson() {
    return {
      'node': node,
      'seq': seq,
      'ts': ts.toIso8601String(),
      'temp': temp,
      'hum': hum,
      'pressure': pressure,
      'moisture': moisture,
      'anomaly': anomaly,
      'score': score,
    };
  }

  @override
  String toString() {
    return 'Reading(node: $node, seq: $seq, ts: ${ts.toIso8601String()}, '
        'temp: ${temp.toStringAsFixed(2)}, hum: ${hum.toStringAsFixed(2)}, '
        'pressure: ${pressure.toStringAsFixed(2)}, '
        'moisture: ${moisture.toStringAsFixed(2)}, anomaly: $anomaly, '
        'score: ${score.toStringAsFixed(3)})';
  }
}
