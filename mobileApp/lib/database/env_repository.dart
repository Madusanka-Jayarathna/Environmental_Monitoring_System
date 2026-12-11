import 'dart:async';

import 'package:flutter/foundation.dart';

import '../models/event.dart';
import '../models/reading.dart';
import '../services/api_service.dart';
import 'app_database.dart';

class CachedDashboardData {
  final List<Reading> readings;
  final List<Event> events;
  final DateTime? lastSyncedAt;
  final bool fromCacheOnly;
  final String? syncError;

  const CachedDashboardData({
    required this.readings,
    required this.events,
    required this.lastSyncedAt,
    required this.fromCacheOnly,
    this.syncError,
  });
}

class EnvRepository {
  final ApiService _apiService;
  final AppDatabase _db;

  final List<Reading> _pendingReadings = [];
  final List<Event> _pendingEvents = [];
  Timer? _flushTimer;
  Future<void> _writeChain = Future<void>.value();

  EnvRepository({required ApiService apiService, AppDatabase? db})
    : _apiService = apiService,
      _db = db ?? AppDatabase.instance;

  Future<T> _serializedWrite<T>(Future<T> Function() action) {
    final completer = Completer<T>();
    _writeChain = _writeChain.then((_) async {
      try {
        completer.complete(await action());
      } catch (e, st) {
        completer.completeError(e, st);
      }
    });
    return completer.future;
  }

  /// Pure SQLite read (instant cold-start display before network completes).
  Future<CachedDashboardData> loadCachedState({
    String? node,
    int limit = 50,
  }) async {
    final readings = await _db.getReadings(node: node, limit: limit);
    final events = await _db.getEvents(node: node, limit: limit);
    final lastSyncedAt = await _db.getLastSyncedAt();

    return CachedDashboardData(
      readings: readings,
      events: events,
      lastSyncedAt: lastSyncedAt,
      fromCacheOnly: true,
    );
  }

  /// Fetch-first-then-cache refresh path; UI still reads back from SQLite ONLY.
  Future<CachedDashboardData> refreshFromServer({
    String? node,
    int limit = 50,
  }) async {
    await flushPendingWrites();

    bool networkSucceeded = false;
    String? errorMsg;

    try {
      final remoteReadings = await _apiService.fetchReadings(
        node: node,
        limit: limit,
      );

      List<Event>? remoteEvents;
      List<Event>? derivedEvents;

      // Sync events (fallback to deriving negative-ID events if /events isn't mounted)
      try {
        remoteEvents = await _apiService.fetchEvents(node: node, limit: limit);
      } catch (_) {
        derivedEvents = remoteReadings
            .where((r) => r.anomaly)
            .map(
              (r) => Event(
                id: -r.seq,
                node: r.node,
                ts: r.ts,
                type: 'ANOMALY',
                detail:
                    'Anomaly (score=${r.score.toStringAsFixed(2)}, '
                    'T=${r.temp.toStringAsFixed(1)}°C, '
                    'H=${r.hum.toStringAsFixed(1)}%, '
                    'M=${r.moisture.toStringAsFixed(1)}%)',
              ),
            )
            .toList();
      }

      await _serializedWrite(() async {
        await _db.upsertReadings(remoteReadings);
        if (remoteEvents != null) {
          await _db.upsertEvents(remoteEvents, replaceDerivedEvents: true);
        } else if (derivedEvents != null) {
          await _db.upsertEvents(derivedEvents);
        }
        await _db.setLastSyncedAt(DateTime.now().toUtc());
      });

      networkSucceeded = true;
    } catch (e) {
      debugPrint(
        '[EnvRepository] Network sync failed; serving SQLite cache: $e',
      );
      errorMsg = 'Offline — showing cached data';
    }

    // UI always reads from SQLite ONLY
    final cachedReadings = await _db.getReadings(node: node, limit: limit);
    final cachedEvents = await _db.getEvents(node: node, limit: limit);
    final lastSyncedAt = await _db.getLastSyncedAt();

    return CachedDashboardData(
      readings: cachedReadings,
      events: cachedEvents,
      lastSyncedAt: lastSyncedAt,
      fromCacheOnly: !networkSucceeded,
      syncError: errorMsg,
    );
  }

  /// Queue live WebSocket readings to flush in a single SQLite batch (handles replay bursts).
  void queueLiveReading(Reading reading) {
    _pendingReadings.add(reading);
    _scheduleFlush();
  }

  /// Queue live WebSocket anomaly events to flush in a single SQLite batch.
  void queueLiveEvent(Event event) {
    _pendingEvents.add(event);
    _scheduleFlush();
  }

  void _scheduleFlush() {
    if (_pendingReadings.length + _pendingEvents.length >= 20) {
      _flushTimer?.cancel();
      _flushTimer = null;
      unawaited(
        flushPendingWrites().catchError(
          (Object e) => debugPrint('[EnvRepository] Batch flush failed: $e'),
        ),
      );
      return;
    }
    _flushTimer ??= Timer(const Duration(milliseconds: 500), () {
      _flushTimer = null;
      unawaited(
        flushPendingWrites().catchError(
          (Object e) => debugPrint('[EnvRepository] Timed flush failed: $e'),
        ),
      );
    });
  }

  Future<void> flushPendingWrites() async {
    _flushTimer?.cancel();
    _flushTimer = null;

    if (_pendingReadings.isEmpty && _pendingEvents.isEmpty) {
      return _writeChain;
    }

    final readingsBatch = List<Reading>.from(_pendingReadings);
    final eventsBatch = List<Event>.from(_pendingEvents);
    _pendingReadings.clear();
    _pendingEvents.clear();

    await _serializedWrite(() async {
      await _db.upsertReadings(readingsBatch);
      await _db.upsertEvents(eventsBatch);
      await _db.setLastSyncedAt(DateTime.now().toUtc());
    });
  }

  /// Persist live WebSocket readings into SQLite and read back from SQLite.
  Future<CachedDashboardData> cacheLiveReading(
    Reading reading, {
    String? node,
    int limit = 50,
  }) async {
    await _serializedWrite(() async {
      await _db.upsertReadings([reading]);
      await _db.setLastSyncedAt(DateTime.now().toUtc());
    });
    return loadCachedState(node: node, limit: limit);
  }

  /// Persist live WebSocket anomaly events into SQLite and read back from SQLite.
  Future<CachedDashboardData> cacheLiveEvent(
    Event event, {
    String? node,
    int limit = 50,
  }) async {
    await _serializedWrite(() async {
      await _db.upsertEvents([event]);
      await _db.setLastSyncedAt(DateTime.now().toUtc());
    });
    return loadCachedState(node: node, limit: limit);
  }

  Future<void> clearCachedEvents() {
    _pendingEvents.clear();
    return _serializedWrite(() => _db.clearEvents());
  }

  void dispose() {
    _flushTimer?.cancel();
    _flushTimer = null;
  }
}
