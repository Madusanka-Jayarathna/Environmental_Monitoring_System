class Event {
  final int id;
  final String node;
  final DateTime ts;
  final String type;
  final String? detail;

  const Event({
    required this.id,
    required this.node,
    required this.ts,
    required this.type,
    this.detail,
  });

  factory Event.fromJson(Map<String, dynamic> json) {
    return Event(
      id:
          (json['id'] as num?)?.toInt() ??
          DateTime.now().millisecondsSinceEpoch,
      node: json['node'] as String? ?? 'unknown',
      ts: json['ts'] != null
          ? DateTime.parse(json['ts'] as String)
          : DateTime.now().toUtc(),
      type: json['type'] as String? ?? 'ANOMALY',
      detail: json['detail'] as String?,
    );
  }

  Map<String, dynamic> toJson() {
    return {
      'id': id,
      'node': node,
      'ts': ts.toIso8601String(),
      'type': type,
      'detail': detail,
    };
  }

  @override
  String toString() {
    return 'Event(id: $id, node: $node, ts: ${ts.toIso8601String()}, '
        'type: $type, detail: $detail)';
  }
}
