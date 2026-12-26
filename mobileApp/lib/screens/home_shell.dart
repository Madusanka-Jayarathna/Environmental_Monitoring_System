import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../database/app_database.dart';
import '../database/env_repository.dart';
import '../models/event.dart';
import '../models/reading.dart';
import '../services/api_service.dart';
import '../services/ws_service.dart';
import '../sync/sync_engine.dart';
import 'dashboard_screen.dart';
import 'history_screen.dart';
import 'settings_screen.dart';

class HomeShell extends StatefulWidget {
  final ApiService apiService;
  final EnvRepository repository;
  final SyncEngine syncEngine;
  final int historyLimit;

  const HomeShell({
    super.key,
    required this.apiService,
    required this.repository,
    required this.syncEngine,
    this.historyLimit = 50,
  });

  @override
  State<HomeShell> createState() => _HomeShellState();
}

class _HomeShellState extends State<HomeShell> {
  static const Color _accent = Color(0xFF6D28D9);
  static const Color _inactive = Color(0xFF5E556B);

  int _selectedIndex = 0;

  List<Reading> _readingsNewestFirst = [];
  List<Event> _alertHistory = [];
  Event? _activeAnomalyBanner;
  Reading? _activeAnomalyReading;
  DateTime? _lastSyncedAt;
  bool _initialLoading = true;
  bool _wsConnected = false;

  late final WsService _wsService;
  StreamSubscription<Reading>? _wsReadingSub;
  StreamSubscription<Event>? _wsEventSub;
  StreamSubscription<bool>? _wsConnSub;
  StreamSubscription<SyncStatusUpdate>? _syncSub;

  @override
  void initState() {
    super.initState();
    _bootstrapFromCache();
    _initWebSocket();
    widget.syncEngine.attachWebSocket(_wsService);

    _syncSub = widget.syncEngine.statusStream.listen((status) async {
      if (!mounted || status.isSyncing) return;

      final cached = await widget.repository.loadCachedState(
        limit: widget.historyLimit,
      );
      if (!mounted) return;
      setState(() {
        _readingsNewestFirst = cached.readings;
        _alertHistory = cached.events;
        _lastSyncedAt = cached.lastSyncedAt;
        _initialLoading = false;
      });

      final batch = status.lastBatch;
      if (batch != null && batch.fetchedCount > 0) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text(
              'Synced ${batch.fetchedCount} missed readings '
              '(seq ${batch.previousMaxSeq + 1}..${batch.newMaxSeq}, '
              'total cached: ${batch.totalCachedRows})',
            ),
            duration: const Duration(seconds: 3),
          ),
        );
      }
    });
  }

  @override
  void dispose() {
    _syncSub?.cancel();
    unawaited(
      widget.repository.flushPendingWrites().catchError(
        (Object e) => debugPrint('[HomeShell] Final flush failed: $e'),
      ),
    );
    widget.repository.dispose();
    _wsReadingSub?.cancel();
    _wsEventSub?.cancel();
    _wsConnSub?.cancel();
    _wsService.dispose();
    super.dispose();
  }

  Future<void> _bootstrapFromCache() async {
    final savedUrl = await AppDatabase.instance.getBackendUrl();
    if (savedUrl != null && savedUrl.isNotEmpty) {
      widget.apiService.updateBaseUrl(savedUrl);
      _wsService.connect();
    }

    final cached = await widget.repository.loadCachedState(
      limit: widget.historyLimit,
    );
    if (!mounted) return;
    setState(() {
      _readingsNewestFirst = cached.readings;
      _alertHistory = cached.events;
      _lastSyncedAt = cached.lastSyncedAt;
      if (cached.readings.isNotEmpty || !widget.syncEngine.isSyncing) {
        _initialLoading = false;
      }
    });
  }

  Future<void> _refreshFromRepository() async {
    await widget.syncEngine.syncNow(reason: 'manual');
    final cached = await widget.repository.loadCachedState(
      limit: widget.historyLimit,
    );
    if (!mounted) return;
    setState(() {
      _readingsNewestFirst = cached.readings;
      _alertHistory = cached.events;
      _lastSyncedAt = cached.lastSyncedAt;
      _initialLoading = false;
    });
  }

  void _initWebSocket() {
    _wsService = WsService(
      httpBaseUrlProvider: () => widget.apiService.baseUrl,
    );

    _wsConnSub = _wsService.connectionState.listen((connected) {
      if (!mounted) return;
      setState(() {
        _wsConnected = connected;
      });
    });

    _wsReadingSub = _wsService.readings.listen((reading) {
      widget.repository.queueLiveReading(reading);
      if (!mounted) return;
      setState(() {
        _readingsNewestFirst.removeWhere(
          (r) => r.node == reading.node && r.seq == reading.seq,
        );
        _readingsNewestFirst.insert(0, reading);
        _readingsNewestFirst.sort((a, b) {
          final tsCmp = b.ts.compareTo(a.ts);
          return tsCmp != 0 ? tsCmp : b.seq.compareTo(a.seq);
        });
        if (_readingsNewestFirst.length > widget.historyLimit) {
          _readingsNewestFirst.removeRange(
            widget.historyLimit,
            _readingsNewestFirst.length,
          );
        }
        if (reading.anomaly) {
          _activeAnomalyReading = reading;
        }
        _lastSyncedAt = DateTime.now().toUtc();
        _initialLoading = false;
      });
    });

    _wsEventSub = _wsService.events.listen((event) {
      widget.repository.queueLiveEvent(event);
      if (!mounted) return;
      SystemSound.play(SystemSoundType.alert);
      HapticFeedback.heavyImpact();

      setState(() {
        _activeAnomalyBanner = event;
        _alertHistory.removeWhere((e) => e.id == event.id);
        _alertHistory.insert(0, event);
        _alertHistory.sort((a, b) {
          final tsCmp = b.ts.compareTo(a.ts);
          return tsCmp != 0 ? tsCmp : b.id.compareTo(a.id);
        });
        if (_alertHistory.length > widget.historyLimit) {
          _alertHistory.removeRange(widget.historyLimit, _alertHistory.length);
        }
        _lastSyncedAt = DateTime.now().toUtc();
      });
    });

    _wsService.connect();
  }

  Future<void> _showAboutDialog() async {
    await showDialog<void>(
      context: context,
      builder: (ctx) => AlertDialog(
        backgroundColor: Colors.white,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(18),
          side: const BorderSide(color: Color(0xFFE5DDF0)),
        ),
        title: Row(
          children: [
            ClipRRect(
              borderRadius: BorderRadius.circular(8),
              child: Image.asset(
                'icons/AppIcon_header.png',
                width: 34,
                height: 34,
                fit: BoxFit.cover,
              ),
            ),
            const SizedBox(width: 10),
            const Text(
              'FarmSmith',
              style: TextStyle(
                color: Color(0xFF1E1030),
                fontWeight: FontWeight.bold,
                fontSize: 18,
              ),
            ),
          ],
        ),
        content: const Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(
              'FarmSmith Environmental Monitoring System',
              style: TextStyle(
                color: Color(0xFF1E1030),
                fontWeight: FontWeight.w600,
                fontSize: 14,
              ),
            ),
            SizedBox(height: 8),
            Text(
              'Developed by Madusanka Jayarathna.\n\n'
              'Edge-first IoT monitoring platform powered by ESP32, '
              'TinyML anomaly detection, MQTT, FastAPI, PostgreSQL, and Flutter.',
              style: TextStyle(
                color: Color(0xFF5E556B),
                fontSize: 13,
                height: 1.4,
              ),
            ),
          ],
        ),
        actions: [
          ElevatedButton(
            style: ElevatedButton.styleFrom(
              backgroundColor: _accent,
              foregroundColor: Colors.white,
            ),
            onPressed: () => Navigator.of(ctx).pop(),
            child: const Text('Close'),
          ),
        ],
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      body: IndexedStack(
        index: _selectedIndex,
        children: [
          DashboardScreen(
            apiService: widget.apiService,
            readingsNewestFirst: _readingsNewestFirst,
            alertHistory: _alertHistory,
            activeAnomalyBanner: _activeAnomalyBanner,
            activeAnomalyReading: _activeAnomalyReading,
            lastSyncedAt: _lastSyncedAt,
            isOnline: _wsConnected,
            initialLoading: _initialLoading,
            onRefresh: _refreshFromRepository,
            onDismissBanner: () {
              setState(() => _activeAnomalyBanner = null);
            },
            onClearAlerts: () async {
              await widget.repository.clearCachedEvents();
              if (!mounted) return;
              setState(() => _alertHistory = []);
            },
            onOpenInfo: _showAboutDialog,
          ),
          HistoryScreen(
            apiService: widget.apiService,
            repository: widget.repository,
            onOpenInfo: _showAboutDialog,
          ),
          SettingsScreen(
            apiService: widget.apiService,
            wsService: _wsService,
            syncEngine: widget.syncEngine,
            onOpenInfo: _showAboutDialog,
          ),
        ],
      ),
      bottomNavigationBar: Container(
        decoration: const BoxDecoration(
          color: Colors.white,
          border: Border(top: BorderSide(color: Color(0xFFE5DDF0))),
        ),
        child: SafeArea(
          top: false,
          child: SizedBox(
            height: 62,
            child: Row(
              children: [
                _NavTab(
                  icon: Icons.home,
                  outlinedIcon: Icons.home_outlined,
                  label: 'Dashboard',
                  selected: _selectedIndex == 0,
                  accentColor: _accent,
                  inactiveColor: _inactive,
                  onTap: () => setState(() => _selectedIndex = 0),
                ),
                _NavTab(
                  icon: Icons.history,
                  outlinedIcon: Icons.history,
                  label: 'History',
                  selected: _selectedIndex == 1,
                  accentColor: _accent,
                  inactiveColor: _inactive,
                  onTap: () => setState(() => _selectedIndex = 1),
                ),
                _NavTab(
                  icon: Icons.settings,
                  outlinedIcon: Icons.settings_outlined,
                  label: 'Settings',
                  selected: _selectedIndex == 2,
                  accentColor: _accent,
                  inactiveColor: _inactive,
                  onTap: () => setState(() => _selectedIndex = 2),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

class _NavTab extends StatelessWidget {
  final IconData icon;
  final IconData outlinedIcon;
  final String label;
  final bool selected;
  final Color accentColor;
  final Color inactiveColor;
  final VoidCallback onTap;

  const _NavTab({
    required this.icon,
    required this.outlinedIcon,
    required this.label,
    required this.selected,
    required this.accentColor,
    required this.inactiveColor,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    final color = selected ? accentColor : inactiveColor;

    return Expanded(
      child: InkWell(
        onTap: onTap,
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Icon(selected ? icon : outlinedIcon, color: color, size: 24),
            const SizedBox(height: 2),
            Text(
              label,
              style: TextStyle(
                fontSize: 12,
                fontWeight: selected ? FontWeight.w700 : FontWeight.w500,
                color: color,
              ),
            ),
            const SizedBox(height: 3),
            AnimatedContainer(
              duration: const Duration(milliseconds: 180),
              height: 3,
              width: selected ? 32 : 0,
              decoration: BoxDecoration(
                color: accentColor,
                borderRadius: BorderRadius.circular(2),
              ),
            ),
          ],
        ),
      ),
    );
  }
}
