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
  final int totalCachedReadings;
  final bool fromCacheOnly;
  final String? syncError;

  const CachedDashboardData({
    required this.readings,
    required this.events,
    required this.lastSyncedAt,
    required this.totalCachedReadings,
    required this.fromCacheOnly,
    this.syncError,
  });
}

class SyncBatchSummary {
  final int previousMaxSeq;
  final int newMaxSeq;
  final int fetchedCount;
  final int totalCachedRows;

  const SyncBatchSummary({
    required this.previousMaxSeq,
    required this.newMaxSeq,
    required this.fetchedCount,
    required this.totalCachedRows,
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

  /// Pure SQLite read (UI reads from SQLite ONLY).
  Future<CachedDashboardData> loadCachedState({
    String? node,
    int limit = 50,
  }) async {
    final readings = await _db.getReadings(node: node, limit: limit);
    final events = await _db.getEvents(node: node, limit: limit);
    final lastSyncedAt = await _db.getLastSyncedAt();
    final totalCached = await _db.getReadingsCount(node: node);

    return CachedDashboardData(
      readings: readings,
      events: events,
      lastSyncedAt: lastSyncedAt,
      totalCachedReadings: totalCached,
      fromCacheOnly: true,
    );
  }

  /// Delta catch-up sync: pulls /readings?since=last_local_seq, merges by (node, seq).
  Future<SyncBatchSummary> syncDeltaSinceLastSeq({
    String? node,
    int pageSize = 200,
    int initialBackfillLimit = 50,
  }) async {
    await flushPendingWrites();

    final initialSeq = await _db.getLastLocalSeq(node: node);
    int cursorSeq = initialSeq;
    int totalFetched = 0;
    final fetchedAnomalies = <Reading>[];

    if (initialSeq == 0) {
      // Cold cache: fetch latest `initialBackfillLimit` rows
      final initialRows = await _apiService.fetchReadings(
        node: node,
        limit: initialBackfillLimit,
      );
      if (initialRows.isNotEmpty) {
        await _serializedWrite(() => _db.upsertReadings(initialRows));
        totalFetched = initialRows.length;
        fetchedAnomalies.addAll(initialRows.where((r) => r.anomaly));
        cursorSeq = initialRows.fold<int>(
          0,
          (maxVal, r) => r.seq > maxVal ? r.seq : maxVal,
        );
      }
    } else {
      // Loop pages in case outage accumulated more than pageSize rows
      while (true) {
        final batch = await _apiService.fetchReadings(
          node: node,
          since: cursorSeq,
          limit: pageSize,
        );

        if (batch.isEmpty) break;

        await _serializedWrite(() => _db.upsertReadings(batch));
        totalFetched += batch.length;
        fetchedAnomalies.addAll(batch.where((r) => r.anomaly));

        final batchMaxSeq = batch.fold<int>(
          cursorSeq,
          (maxVal, r) => r.seq > maxVal ? r.seq : maxVal,
        );

        // Guard against infinite loop if backend ignored `since`
        if (batchMaxSeq <= cursorSeq || batch.length < pageSize) {
          cursorSeq = batchMaxSeq;
          break;
        }
        cursorSeq = batchMaxSeq;
      }
    }

    // Also catch up any anomaly events that occurred while offline
    List<Event>? remoteEvents;
    List<Event>? derivedEvents;
    try {
      final lastEventId = await _db.getLastLocalEventId(node: node);
      remoteEvents = await _apiService.fetchEvents(
        node: node,
        sinceId: lastEventId > 0 ? lastEventId : null,
        limit: pageSize,
      );
    } catch (_) {
      // Fallback: synthesize negative-ID events from newly fetched anomalous readings
      derivedEvents = fetchedAnomalies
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
      if (remoteEvents != null) {
        await _db.upsertEvents(remoteEvents, replaceDerivedEvents: true);
      } else if (derivedEvents != null) {
        await _db.upsertEvents(derivedEvents);
      }
      await _db.setLastSyncedAt(DateTime.now().toUtc());
    });

    final totalCached = await _db.getReadingsCount(node: node);

    debugPrint(
      '[SyncEngine] Delta sync complete: since=$initialSeq -> maxSeq=$cursorSeq '
      '(fetched=$totalFetched, totalCachedRows=$totalCached)',
    );

    return SyncBatchSummary(
      previousMaxSeq: initialSeq,
      newMaxSeq: cursorSeq,
      fetchedCount: totalFetched,
      totalCachedRows: totalCached,
    );
  }

  /// Manual pull-to-refresh path: runs delta catch-up and returns updated cache.
  Future<CachedDashboardData> refreshFromServer({
    String? node,
    int limit = 50,
  }) async {
    bool networkSucceeded = false;
    String? errorMsg;

    try {
      await syncDeltaSinceLastSeq(
        node: node,
        initialBackfillLimit: limit,
      );
      networkSucceeded = true;
    } catch (e) {
      debugPrint('[EnvRepository] Refresh failed; serving SQLite cache: $e');
      errorMsg = 'Offline — showing cached data';
    }

    final cached = await loadCachedState(node: node, limit: limit);
    return CachedDashboardData(
      readings: cached.readings,
      events: cached.events,
      lastSyncedAt: cached.lastSyncedAt,
      totalCachedReadings: cached.totalCachedReadings,
      fromCacheOnly: !networkSucceeded,
      syncError: errorMsg,
    );
  }

  /// Queue live WebSocket readings to flush in a single SQLite batch.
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
