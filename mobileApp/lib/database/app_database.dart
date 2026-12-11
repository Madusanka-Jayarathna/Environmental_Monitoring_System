import 'package:path/path.dart' as p;
import 'package:sqflite/sqflite.dart';

import '../models/event.dart';
import '../models/reading.dart';

class AppDatabase {
  static const String _dbName = 'env_monitor_cache.db';
  static const int _dbVersion = 1;
  static const int maxCachedReadings = 500;
  static const int maxCachedEvents = 200;

  static final AppDatabase instance = AppDatabase._internal();
  AppDatabase._internal();

  Future<Database>? _dbFuture;

  Future<Database> get database {
    return _dbFuture ??= _initDatabase().catchError((Object err) {
      _dbFuture = null;
      throw err;
    });
  }

  Future<Database> _initDatabase() async {
    final dbDir = await getDatabasesPath();
    final dbPath = p.join(dbDir, _dbName);

    return openDatabase(
      dbPath,
      version: _dbVersion,
      onCreate: (db, version) async {
        await db.execute('''
          CREATE TABLE readings (
            node     TEXT    NOT NULL,
            seq      INTEGER NOT NULL,
            ts       TEXT    NOT NULL,
            temp     REAL    NOT NULL,
            hum      REAL    NOT NULL,
            pressure REAL    NOT NULL,
            moisture REAL    NOT NULL,
            anomaly  INTEGER NOT NULL DEFAULT 0,
            score    REAL    NOT NULL DEFAULT 0.0,
            PRIMARY KEY (node, seq)
          )
        ''');

        await db.execute('''
          CREATE INDEX idx_readings_ts ON readings (ts DESC, seq DESC)
        ''');

        await db.execute('''
          CREATE TABLE events (
            id     INTEGER PRIMARY KEY,
            node   TEXT    NOT NULL,
            ts     TEXT    NOT NULL,
            type   TEXT    NOT NULL,
            detail TEXT
          )
        ''');

        await db.execute('''
          CREATE INDEX idx_events_ts ON events (ts DESC, id DESC)
        ''');

        await db.execute('''
          CREATE TABLE sync_meta (
            key   TEXT PRIMARY KEY,
            value TEXT NOT NULL
          )
        ''');
      },
    );
  }

  // --- Readings DAO ---

  Future<void> upsertReadings(List<Reading> readings) async {
    if (readings.isEmpty) return;
    final db = await database;
    final batch = db.batch();
    for (final r in readings) {
      batch.insert('readings', {
        'node': r.node,
        'seq': r.seq,
        'ts': r.ts.toUtc().toIso8601String(),
        'temp': r.temp,
        'hum': r.hum,
        'pressure': r.pressure,
        'moisture': r.moisture,
        'anomaly': r.anomaly ? 1 : 0,
        'score': r.score,
      }, conflictAlgorithm: ConflictAlgorithm.replace);
    }
    batch.rawDelete(
      '''
      DELETE FROM readings
      WHERE rowid NOT IN (
        SELECT rowid FROM readings
        ORDER BY ts DESC, seq DESC
        LIMIT ?
      )
      ''',
      [maxCachedReadings],
    );
    await batch.commit(noResult: true);
  }

  Future<List<Reading>> getReadings({String? node, int limit = 50}) async {
    final db = await database;
    final rows = await db.query(
      'readings',
      where: (node != null && node.isNotEmpty) ? 'node = ?' : null,
      whereArgs: (node != null && node.isNotEmpty) ? [node] : null,
      orderBy: 'ts DESC, seq DESC',
      limit: limit,
    );

    return rows.map((row) {
      return Reading(
        node: row['node'] as String,
        seq: (row['seq'] as num).toInt(),
        ts: DateTime.parse(row['ts'] as String),
        temp: (row['temp'] as num).toDouble(),
        hum: (row['hum'] as num).toDouble(),
        pressure: (row['pressure'] as num).toDouble(),
        moisture: (row['moisture'] as num).toDouble(),
        anomaly: ((row['anomaly'] as num?)?.toInt() ?? 0) == 1,
        score: (row['score'] as num?)?.toDouble() ?? 0.0,
      );
    }).toList();
  }

  Future<int> getLastLocalSeq({String? node}) async {
    final db = await database;
    final hasNode = node != null && node.isNotEmpty;
    final rows = await db.rawQuery(
      hasNode
          ? 'SELECT MAX(seq) AS max_seq FROM readings WHERE node = ?'
          : 'SELECT MAX(seq) AS max_seq FROM readings',
      hasNode ? [node] : null,
    );
    if (rows.isEmpty || rows.first['max_seq'] == null) return 0;
    return (rows.first['max_seq'] as num).toInt();
  }

  Future<int> getReadingsCount({String? node}) async {
    final db = await database;
    final hasNode = node != null && node.isNotEmpty;
    final rows = await db.rawQuery(
      hasNode
          ? 'SELECT COUNT(*) AS cnt FROM readings WHERE node = ?'
          : 'SELECT COUNT(*) AS cnt FROM readings',
      hasNode ? [node] : null,
    );
    if (rows.isEmpty || rows.first['cnt'] == null) return 0;
    return (rows.first['cnt'] as num).toInt();
  }

  Future<int> getLastLocalEventId({String? node}) async {
    final db = await database;
    final hasNode = node != null && node.isNotEmpty;
    final rows = await db.rawQuery(
      hasNode
          ? 'SELECT MAX(id) AS max_id FROM events WHERE node = ?'
          : 'SELECT MAX(id) AS max_id FROM events',
      hasNode ? [node] : null,
    );
    if (rows.isEmpty || rows.first['max_id'] == null) return 0;
    return (rows.first['max_id'] as num).toInt();
  }

  // --- Events DAO ---

  Future<void> upsertEvents(
    List<Event> events, {
    bool replaceDerivedEvents = false,
  }) async {
    if (events.isEmpty && !replaceDerivedEvents) return;
    final db = await database;
    final batch = db.batch();
    if (replaceDerivedEvents) {
      batch.delete('events', where: 'id < 0');
    }
    for (final e in events) {
      batch.insert('events', {
        'id': e.id,
        'node': e.node,
        'ts': e.ts.toUtc().toIso8601String(),
        'type': e.type,
        'detail': e.detail,
      }, conflictAlgorithm: ConflictAlgorithm.replace);
    }
    batch.rawDelete(
      '''
      DELETE FROM events
      WHERE rowid NOT IN (
        SELECT rowid FROM events
        ORDER BY ts DESC, id DESC
        LIMIT ?
      )
      ''',
      [maxCachedEvents],
    );
    await batch.commit(noResult: true);
  }

  Future<List<Event>> getEvents({String? node, int limit = 50}) async {
    final db = await database;
    final rows = await db.query(
      'events',
      where: (node != null && node.isNotEmpty) ? 'node = ?' : null,
      whereArgs: (node != null && node.isNotEmpty) ? [node] : null,
      orderBy: 'ts DESC, id DESC',
      limit: limit,
    );

    return rows.map((row) {
      return Event(
        id: (row['id'] as num).toInt(),
        node: row['node'] as String,
        ts: DateTime.parse(row['ts'] as String),
        type: row['type'] as String,
        detail: row['detail'] as String?,
      );
    }).toList();
  }

  Future<void> clearEvents() async {
    final db = await database;
    await db.delete('events');
  }

  // --- Sync Metadata DAO ---

  Future<void> setLastSyncedAt(DateTime timestamp) async {
    final db = await database;
    await db.insert('sync_meta', {
      'key': 'last_synced_at',
      'value': timestamp.toUtc().toIso8601String(),
    }, conflictAlgorithm: ConflictAlgorithm.replace);
  }

  Future<DateTime?> getLastSyncedAt() async {
    final db = await database;
    final rows = await db.query(
      'sync_meta',
      where: 'key = ?',
      whereArgs: ['last_synced_at'],
      limit: 1,
    );
    if (rows.isEmpty) return null;
    return DateTime.tryParse(rows.first['value'] as String);
  }

  Future<void> setBackendUrl(String url) async {
    final db = await database;
    await db.insert('sync_meta', {
      'key': 'backend_url',
      'value': url.trim(),
    }, conflictAlgorithm: ConflictAlgorithm.replace);
  }

  Future<String?> getBackendUrl() async {
    final db = await database;
    final rows = await db.query(
      'sync_meta',
      where: 'key = ?',
      whereArgs: ['backend_url'],
      limit: 1,
    );
    if (rows.isEmpty) return null;
    return rows.first['value'] as String?;
  }

  Future<void> setEsp32Host(String host) async {
    final db = await database;
    await db.insert('sync_meta', {
      'key': 'esp32_host',
      'value': host.trim(),
    }, conflictAlgorithm: ConflictAlgorithm.replace);
  }

  Future<String?> getEsp32Host() async {
    final db = await database;
    final rows = await db.query(
      'sync_meta',
      where: 'key = ?',
      whereArgs: ['esp32_host'],
      limit: 1,
    );
    if (rows.isEmpty) return null;
    return rows.first['value'] as String?;
  }
}
