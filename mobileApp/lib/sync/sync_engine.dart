import 'dart:async';

import 'package:connectivity_plus/connectivity_plus.dart';
import 'package:flutter/foundation.dart';

import '../database/env_repository.dart';
import '../services/ws_service.dart';

class SyncStatusUpdate {
  final bool isOnline;
  final bool isSyncing;
  final SyncBatchSummary? lastBatch;
  final String? error;

  const SyncStatusUpdate({
    required this.isOnline,
    required this.isSyncing,
    this.lastBatch,
    this.error,
  });
}

class SyncEngine {
  final EnvRepository _repository;
  final Connectivity _connectivity;
  WsService? _wsService;

  final _statusController = StreamController<SyncStatusUpdate>.broadcast();
  StreamSubscription<List<ConnectivityResult>>? _connSub;

  bool _started = false;
  bool _isOnline = true;
  bool _isSyncing = false;

  SyncEngine({required EnvRepository repository, Connectivity? connectivity})
    : _repository = repository,
      _connectivity = connectivity ?? Connectivity();

  Stream<SyncStatusUpdate> get statusStream => _statusController.stream;
  bool get isOnline => _isOnline;
  bool get isSyncing => _isSyncing;

  void attachWebSocket(WsService wsService) {
    _wsService = wsService;
  }

  Future<void> start() async {
    if (_started) return;
    _started = true;

    final initialResults = await _connectivity.checkConnectivity();
    _isOnline = _hasNetwork(initialResults);
    debugPrint('[SyncEngine] Started (initial online=$_isOnline)');
    _emit(SyncStatusUpdate(isOnline: _isOnline, isSyncing: false));

    _connSub = _connectivity.onConnectivityChanged.listen(
      _onConnectivityChanged,
    );

    if (_isOnline) {
      await syncNow(reason: 'startup');
    }
  }

  bool _hasNetwork(List<ConnectivityResult> results) {
    return results.any((r) => r != ConnectivityResult.none);
  }

  Future<void> _onConnectivityChanged(List<ConnectivityResult> results) async {
    final nowOnline = _hasNetwork(results);
    final wasOffline = !_isOnline;
    _isOnline = nowOnline;

    if (!nowOnline) {
      debugPrint('[SyncEngine] Connectivity LOST (offline mode)');
      _emit(SyncStatusUpdate(isOnline: false, isSyncing: false));
      return;
    }

    if (wasOffline && nowOnline) {
      debugPrint(
        '[SyncEngine] Connectivity RESTORED -> triggering delta catch-up sync',
      );
      _wsService?.connect();
      // Brief settle delay (400 ms) so Android DHCP/routing is ready after airplane-mode toggle
      await Future<void>.delayed(const Duration(milliseconds: 400));
      await syncNow(reason: 'reconnect');
    }
  }

  Future<SyncBatchSummary?> syncNow({String reason = 'manual'}) async {
    if (_isSyncing) return null;
    _isSyncing = true;
    _emit(SyncStatusUpdate(isOnline: _isOnline, isSyncing: true));

    try {
      final summary = await _repository.syncDeltaSinceLastSeq();
      _isSyncing = false;
      _emit(
        SyncStatusUpdate(isOnline: true, isSyncing: false, lastBatch: summary),
      );
      return summary;
    } catch (e) {
      debugPrint('[SyncEngine] Sync ($reason) failed: $e');
      _isSyncing = false;
      _emit(
        SyncStatusUpdate(
          isOnline: _isOnline,
          isSyncing: false,
          error: e.toString(),
        ),
      );
      return null;
    }
  }

  void _emit(SyncStatusUpdate update) {
    if (!_statusController.isClosed) {
      _statusController.add(update);
    }
  }

  void dispose() {
    _connSub?.cancel();
    _statusController.close();
  }
}
