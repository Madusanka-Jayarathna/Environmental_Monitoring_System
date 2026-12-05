import 'dart:async';
import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

import '../models/event.dart';
import '../models/reading.dart';

class WsService {
  final String Function() _httpBaseUrlProvider;

  final _readingController = StreamController<Reading>.broadcast();
  final _eventController = StreamController<Event>.broadcast();
  final _connectionController = StreamController<bool>.broadcast();

  WebSocketChannel? _channel;
  StreamSubscription? _subscription;
  Timer? _pingTimer;
  Timer? _reconnectTimer;

  bool _disposed = false;
  bool _isConnected = false;
  int _backoffSeconds = 1;

  WsService({required String Function() httpBaseUrlProvider})
    : _httpBaseUrlProvider = httpBaseUrlProvider;

  Stream<Reading> get readings => _readingController.stream;
  Stream<Event> get events => _eventController.stream;
  Stream<bool> get connectionState => _connectionController.stream;
  bool get isConnected => _isConnected;

  Uri _buildWsUri() {
    final httpUri = Uri.parse(_httpBaseUrlProvider());
    final wsScheme = httpUri.scheme == 'https' ? 'wss' : 'ws';
    return httpUri.replace(scheme: wsScheme, path: '/ws');
  }

  void connect() {
    if (_disposed) return;
    _cleanupSocket();

    final wsUri = _buildWsUri();
    debugPrint('[WsService] Connecting to $wsUri ...');

    try {
      _channel = WebSocketChannel.connect(wsUri);
      _setConnected(true);
      _backoffSeconds = 1;

      _pingTimer = Timer.periodic(const Duration(seconds: 20), (_) {
        try {
          _channel?.sink.add('ping');
        } catch (_) {}
      });

      _subscription = _channel!.stream.listen(
        _handleMessage,
        onError: (Object error) {
          debugPrint('[WsService] Stream error: $error');
          _handleDisconnect();
        },
        onDone: () {
          debugPrint('[WsService] Connection closed');
          _handleDisconnect();
        },
        cancelOnError: true,
      );
    } catch (e) {
      debugPrint('[WsService] Connect exception: $e');
      _handleDisconnect();
    }
  }

  void _handleMessage(dynamic raw) {
    if (raw is! String) return;
    try {
      final decoded = jsonDecode(raw) as Map<String, dynamic>;
      final msgType = decoded['type'] as String?;

      if (msgType == 'pong') return;

      final payload = decoded['data'];
      if (payload is! Map<String, dynamic>) return;

      if (msgType == 'reading') {
        final reading = Reading.fromJson(payload);
        _readingController.add(reading);

        // Fallback: if an anomalous reading arrives without a separate event frame
        if (reading.anomaly) {
          _eventController.add(
            Event(
              id: reading.seq,
              node: reading.node,
              ts: reading.ts,
              type: 'ANOMALY',
              detail:
                  'Anomaly (score=${reading.score.toStringAsFixed(2)}, '
                  'T=${reading.temp.toStringAsFixed(1)}°C, '
                  'H=${reading.hum.toStringAsFixed(1)}%, '
                  'M=${reading.moisture.toStringAsFixed(1)}%)',
            ),
          );
        }
      } else if (msgType == 'event') {
        final event = Event.fromJson(payload);
        _eventController.add(event);
      }
    } catch (e) {
      debugPrint('[WsService] Failed to parse frame: $e | raw=$raw');
    }
  }

  void _handleDisconnect() {
    _cleanupSocket();
    _setConnected(false);
    if (_disposed) return;

    _reconnectTimer?.cancel();
    debugPrint('[WsService] Reconnecting in ${_backoffSeconds}s ...');
    _reconnectTimer = Timer(Duration(seconds: _backoffSeconds), connect);
    _backoffSeconds = (_backoffSeconds * 2).clamp(1, 8);
  }

  void _setConnected(bool value) {
    if (_isConnected == value) return;
    _isConnected = value;
    if (!_connectionController.isClosed) {
      _connectionController.add(value);
    }
  }

  void _cleanupSocket() {
    _pingTimer?.cancel();
    _pingTimer = null;
    _subscription?.cancel();
    _subscription = null;
    try {
      _channel?.sink.close();
    } catch (_) {}
    _channel = null;
  }

  void dispose() {
    _disposed = true;
    _reconnectTimer?.cancel();
    _cleanupSocket();
    _readingController.close();
    _eventController.close();
    _connectionController.close();
  }
}
