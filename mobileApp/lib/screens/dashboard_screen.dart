import 'dart:async';

import 'package:flutter/material.dart';

import '../models/event.dart';
import '../models/reading.dart';
import '../services/api_service.dart';
import '../utils/formatters.dart';
import 'smoke_test_screen.dart';

class DashboardScreen extends StatelessWidget {
  final ApiService apiService;
  final List<Reading> readingsNewestFirst;
  final List<Event> alertHistory;
  final Event? activeAnomalyBanner;
  final Reading? activeAnomalyReading;
  final DateTime? lastSyncedAt;
  final bool isOnline;
  final bool initialLoading;
  final Future<void> Function() onRefresh;
  final VoidCallback onDismissBanner;
  final Future<void> Function() onClearAlerts;
  final VoidCallback onOpenSettings;

  const DashboardScreen({
    super.key,
    required this.apiService,
    required this.readingsNewestFirst,
    required this.alertHistory,
    required this.activeAnomalyBanner,
    required this.activeAnomalyReading,
    required this.lastSyncedAt,
    required this.isOnline,
    required this.initialLoading,
    required this.onRefresh,
    required this.onDismissBanner,
    required this.onClearAlerts,
    required this.onOpenSettings,
  });

  static const Color _accent = Color(0xFF95008D);

  @override
  Widget build(BuildContext context) {
    final latest = readingsNewestFirst.isNotEmpty
        ? readingsNewestFirst.first
        : null;

    return SafeArea(
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 16, 16, 8),
            child: Row(
              children: [
                Expanded(
                  child: GestureDetector(
                    onLongPress: () {
                      Navigator.of(context).push(
                        MaterialPageRoute(
                          builder: (_) =>
                              SmokeTestScreen(apiService: apiService),
                        ),
                      );
                    },
                    child: const FittedBox(
                      fit: BoxFit.scaleDown,
                      alignment: Alignment.centerLeft,
                      child: Text(
                        'Farm Sensor Dashboard',
                        maxLines: 1,
                        style: TextStyle(
                          fontSize: 25,
                          fontWeight: FontWeight.bold,
                          color: Color(0xFF111111),
                          letterSpacing: -0.5,
                        ),
                      ),
                    ),
                  ),
                ),
                IconButton(
                  tooltip: 'Settings',
                  icon: const Icon(
                    Icons.settings_outlined,
                    color: Color(0xFF555555),
                  ),
                  onPressed: onOpenSettings,
                ),
              ],
            ),
          ),
          Expanded(
            child: RefreshIndicator(
              color: _accent,
              onRefresh: onRefresh,
              child: initialLoading
                  ? const Center(child: CircularProgressIndicator())
                  : SingleChildScrollView(
                      physics: const AlwaysScrollableScrollPhysics(),
                      padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          if (activeAnomalyBanner != null) ...[
                            _AnomalyBannerCard(
                              alert: activeAnomalyBanner!,
                              reading: activeAnomalyReading ?? latest,
                              onDismiss: onDismissBanner,
                            ),
                            const SizedBox(height: 14),
                          ],
                          _SyncStatusPill(
                            isOnline: isOnline,
                            lastSyncedAt: lastSyncedAt,
                          ),
                          const SizedBox(height: 14),
                          _SampleMetadataRow(latest: latest),
                          const SizedBox(height: 14),
                          _SensorGrid(latest: latest),
                          const SizedBox(height: 22),
                          _AlertHistorySection(
                            alerts: alertHistory,
                            onClear: onClearAlerts,
                          ),
                        ],
                      ),
                    ),
            ),
          ),
        ],
      ),
    );
  }
}

class _SyncStatusPill extends StatefulWidget {
  final bool isOnline;
  final DateTime? lastSyncedAt;

  const _SyncStatusPill({
    required this.isOnline,
    required this.lastSyncedAt,
  });

  @override
  State<_SyncStatusPill> createState() => _SyncStatusPillState();
}

class _SyncStatusPillState extends State<_SyncStatusPill> {
  Timer? _ticker;

  @override
  void initState() {
    super.initState();
    _ticker = Timer.periodic(const Duration(seconds: 1), (_) {
      if (mounted && widget.lastSyncedAt != null) {
        setState(() {});
      }
    });
  }

  @override
  void dispose() {
    _ticker?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final statusColor = widget.isOnline
        ? const Color(0xFF16A34A)
        : const Color(0xFFDC2626);

    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
      decoration: BoxDecoration(
        color: const Color(0xFFECECEF),
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: const Color(0xFFDCDCE0)),
      ),
      child: Row(
        children: [
          Container(
            width: 9,
            height: 9,
            decoration: BoxDecoration(
              color: statusColor,
              shape: BoxShape.circle,
            ),
          ),
          const SizedBox(width: 8),
          Text(
            widget.isOnline ? 'Online' : 'Offline',
            style: TextStyle(
              fontSize: 14,
              fontWeight: FontWeight.w600,
              color: statusColor,
            ),
          ),
          const Spacer(),
          Text(
            'Last Synced: ${formatRelativeTime(widget.lastSyncedAt)}',
            style: const TextStyle(
              fontSize: 13,
              fontWeight: FontWeight.w500,
              color: Color(0xFF111111),
            ),
          ),
        ],
      ),
    );
  }
}

class _SampleMetadataRow extends StatelessWidget {
  final Reading? latest;

  const _SampleMetadataRow({required this.latest});

  @override
  Widget build(BuildContext context) {
    return Row(
      children: [
        const Icon(
          Icons.calendar_today_outlined,
          size: 16,
          color: Color(0xFF666666),
        ),
        const SizedBox(width: 6),
        Expanded(
          child: Text(
            latest != null ? 'Sample: #${latest!.seq}' : 'Sample: --',
            style: const TextStyle(
              fontSize: 14,
              fontWeight: FontWeight.w500,
              color: Color(0xFF111111),
            ),
            overflow: TextOverflow.ellipsis,
          ),
        ),
        const Icon(
          Icons.access_time,
          size: 16,
          color: Color(0xFF666666),
        ),
        const SizedBox(width: 6),
        Text(
          latest != null ? 'Time: ${formatHms(latest!.ts)}' : 'Time: --:--:--',
          style: const TextStyle(
            fontSize: 14,
            fontWeight: FontWeight.w500,
            color: Color(0xFF111111),
          ),
        ),
      ],
    );
  }
}

class _SensorGrid extends StatelessWidget {
  final Reading? latest;

  const _SensorGrid({required this.latest});

  @override
  Widget build(BuildContext context) {
    return GridView.count(
      crossAxisCount: 2,
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      mainAxisSpacing: 12,
      crossAxisSpacing: 12,
      childAspectRatio: 1.48,
      children: [
        _MetricCard(
          title: 'Temperature',
          value: latest != null ? latest!.temp.toStringAsFixed(1) : '--',
          unit: '°C',
          icon: Icons.thermostat_outlined,
        ),
        _MetricCard(
          title: 'Humidity',
          value: latest != null ? latest!.hum.toStringAsFixed(1) : '--',
          unit: '%',
          icon: Icons.water_drop_outlined,
        ),
        _MetricCard(
          title: 'Pressure',
          value: latest != null ? latest!.pressure.toStringAsFixed(1) : '--',
          unit: 'hPa',
          icon: Icons.speed_outlined,
        ),
        _MetricCard(
          title: 'Soil Moisture',
          value: latest != null ? latest!.moisture.toStringAsFixed(1) : '--',
          unit: '%',
          icon: Icons.eco_outlined,
        ),
      ],
    );
  }
}

class _MetricCard extends StatelessWidget {
  final String title;
  final String value;
  final String unit;
  final IconData icon;

  const _MetricCard({
    required this.title,
    required this.value,
    required this.unit,
    required this.icon,
  });

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.circular(16),
        border: Border.all(color: const Color(0xFFE5E7EB)),
        boxShadow: const [
          BoxShadow(
            color: Color(0x0A000000),
            blurRadius: 8,
            offset: Offset(0, 2),
          ),
        ],
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        children: [
          Row(
            children: [
              Icon(icon, size: 20, color: DashboardScreen._accent),
              const SizedBox(width: 6),
              Expanded(
                child: Text(
                  title,
                  maxLines: 1,
                  style: const TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.w600,
                    color: Color(0xFF111111),
                  ),
                ),
              ),
            ],
          ),
          FittedBox(
            fit: BoxFit.scaleDown,
            alignment: Alignment.centerLeft,
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.baseline,
              textBaseline: TextBaseline.alphabetic,
              children: [
                Text(
                  value,
                  style: const TextStyle(
                    fontSize: 25,
                    fontWeight: FontWeight.bold,
                    color: Color(0xFF111111),
                    letterSpacing: -0.5,
                  ),
                ),
                const SizedBox(width: 4),
                Text(
                  unit,
                  style: const TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.w500,
                    color: Color(0xFF666666),
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _AnomalyBannerCard extends StatelessWidget {
  final Event alert;
  final Reading? reading;
  final VoidCallback onDismiss;

  const _AnomalyBannerCard({
    required this.alert,
    required this.reading,
    required this.onDismiss,
  });

  @override
  Widget build(BuildContext context) {
    final scorePct = reading != null
        ? (reading!.score * 100).round().clamp(0, 100)
        : 100;

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: const Color(0xFFC81E1E),
        borderRadius: BorderRadius.circular(16),
        boxShadow: const [
          BoxShadow(
            color: Color(0x28000000),
            blurRadius: 10,
            offset: Offset(0, 4),
          ),
        ],
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Row(
            crossAxisAlignment: CrossAxisAlignment.center,
            children: [
              Container(
                width: 38,
                height: 38,
                decoration: BoxDecoration(
                  color: Colors.white.withValues(alpha: 0.16),
                  borderRadius: BorderRadius.circular(10),
                ),
                child: const Icon(
                  Icons.warning_rounded,
                  color: Colors.white,
                  size: 22,
                ),
              ),
              const SizedBox(width: 10),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    const FittedBox(
                      fit: BoxFit.scaleDown,
                      alignment: Alignment.centerLeft,
                      child: Text(
                        'ANOMALY DETECTED',
                        maxLines: 1,
                        style: TextStyle(
                          color: Colors.white,
                          fontWeight: FontWeight.bold,
                          fontSize: 15,
                        ),
                      ),
                    ),
                    Text(
                      '(${formatHms(alert.ts)})',
                      style: const TextStyle(
                        color: Colors.white70,
                        fontSize: 12,
                      ),
                    ),
                  ],
                ),
              ),
              const SizedBox(width: 8),
              OutlinedButton(
                onPressed: onDismiss,
                style: OutlinedButton.styleFrom(
                  foregroundColor: Colors.white,
                  side: const BorderSide(color: Colors.white, width: 1.5),
                  shape: RoundedRectangleBorder(
                    borderRadius: BorderRadius.circular(24),
                  ),
                  padding: const EdgeInsets.symmetric(
                    horizontal: 14,
                    vertical: 6,
                  ),
                  minimumSize: Size.zero,
                  tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                ),
                child: const Text(
                  'DISMISS',
                  style: TextStyle(fontWeight: FontWeight.w700, fontSize: 12),
                ),
              ),
            ],
          ),
          const SizedBox(height: 10),
          if (reading != null) ...[
            _BannerReadingLine(
              icon: Icons.thermostat,
              text: 'T: ${reading!.temp.toStringAsFixed(2)} °C',
            ),
            const SizedBox(height: 3),
            _BannerReadingLine(
              icon: Icons.water_drop_outlined,
              text: 'H: ${reading!.hum.toStringAsFixed(2)} %',
            ),
            const SizedBox(height: 3),
            _BannerReadingLine(
              icon: Icons.speed,
              text: 'P: ${reading!.pressure.toStringAsFixed(2)} hPa',
            ),
            const SizedBox(height: 3),
            _BannerReadingLine(
              icon: Icons.eco_outlined,
              text: 'M: ${reading!.moisture.toStringAsFixed(2)} %',
            ),
            const SizedBox(height: 6),
          ] else if (alert.detail != null) ...[
            Text(
              alert.detail!,
              style: const TextStyle(color: Colors.white, fontSize: 12),
            ),
            const SizedBox(height: 6),
          ],
          Text(
            'score: $scorePct%',
            style: const TextStyle(
              color: Colors.white,
              fontWeight: FontWeight.w600,
              fontSize: 12.5,
            ),
          ),
        ],
      ),
    );
  }
}

class _BannerReadingLine extends StatelessWidget {
  final IconData icon;
  final String text;

  const _BannerReadingLine({required this.icon, required this.text});

  @override
  Widget build(BuildContext context) {
    return Row(
      children: [
        Icon(icon, color: Colors.white, size: 14),
        const SizedBox(width: 6),
        Text(
          text,
          style: const TextStyle(color: Colors.white, fontSize: 12.5),
        ),
      ],
    );
  }
}

class _AlertHistorySection extends StatelessWidget {
  final List<Event> alerts;
  final Future<void> Function() onClear;

  const _AlertHistorySection({
    required this.alerts,
    required this.onClear,
  });

  List<Widget> _buildAlertMetricLines(String? detail) {
    if (detail == null || detail.isEmpty) {
      return [
        const Text(
          'Abnormal sensor reading detected',
          style: TextStyle(fontSize: 12, color: Color(0xFF666666)),
        ),
      ];
    }
    final t = RegExp(r'temp=([0-9.-]+)|T=([0-9.-]+)').firstMatch(detail);
    final h = RegExp(r'hum=([0-9.-]+)|H=([0-9.-]+)').firstMatch(detail);
    final p = RegExp(r'pressure=([0-9.-]+)|P=([0-9.-]+)').firstMatch(detail);
    final m = RegExp(r'moisture=([0-9.-]+)|M=([0-9.-]+)').firstMatch(detail);

    if (t != null || h != null || p != null || m != null) {
      final line1 = <String>[
        if (t != null) 'T: ${t.group(1) ?? t.group(2)}°C',
        if (h != null) 'H: ${h.group(1) ?? h.group(2)}%',
      ].join('   ');
      final line2 = <String>[
        if (p != null) 'P: ${p.group(1) ?? p.group(2)}hPa',
        if (m != null) 'M: ${m.group(1) ?? m.group(2)}%',
      ].join('   ');

      return [
        if (line1.isNotEmpty)
          Text(
            line1,
            style: const TextStyle(fontSize: 12, color: Color(0xFF666666)),
          ),
        if (line2.isNotEmpty)
          Text(
            line2,
            style: const TextStyle(fontSize: 12, color: Color(0xFF666666)),
          ),
      ];
    }

    return [
      Text(
        detail,
        style: const TextStyle(fontSize: 12, color: Color(0xFF666666)),
        maxLines: 2,
        overflow: TextOverflow.ellipsis,
      ),
    ];
  }

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            const Text(
              'Alert History',
              style: TextStyle(
                fontSize: 18,
                fontWeight: FontWeight.w700,
                color: Color(0xFF111111),
              ),
            ),
            if (alerts.isNotEmpty)
              TextButton(
                onPressed: onClear,
                style: TextButton.styleFrom(
                  foregroundColor: DashboardScreen._accent,
                ),
                child: const Text(
                  'Clear',
                  style: TextStyle(fontWeight: FontWeight.w600, fontSize: 14),
                ),
              ),
          ],
        ),
        const SizedBox(height: 4),
        if (alerts.isEmpty)
          const Padding(
            padding: EdgeInsets.symmetric(vertical: 16),
            child: Center(
              child: Text(
                'No anomalies detected yet.',
                style: TextStyle(color: Color(0xFF666666)),
              ),
            ),
          )
        else
          ListView.separated(
            shrinkWrap: true,
            physics: const NeverScrollableScrollPhysics(),
            itemCount: alerts.length,
            separatorBuilder: (_, _) => const Divider(height: 16),
            itemBuilder: (context, index) {
              final alert = alerts[index];
              final scoreMatch = RegExp(
                r'score=([0-9.]+)',
              ).firstMatch(alert.detail ?? '');
              final scorePct = scoreMatch != null
                  ? (double.tryParse(scoreMatch.group(1)!) ?? 0.0) * 100
                  : null;

              return Row(
                children: [
                  Container(
                    width: 36,
                    height: 36,
                    decoration: BoxDecoration(
                      color: const Color(0xFFECECEF),
                      borderRadius: BorderRadius.circular(8),
                    ),
                    child: const Icon(
                      Icons.warning_amber_rounded,
                      color: Color(0xFFDC2626),
                      size: 20,
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Row(
                          mainAxisAlignment: MainAxisAlignment.spaceBetween,
                          children: [
                            const Text(
                              'Anomaly Detected',
                              style: TextStyle(
                                fontSize: 14,
                                fontWeight: FontWeight.w700,
                                color: Color(0xFF111111),
                              ),
                            ),
                            if (scorePct != null)
                              Text(
                                'Score: ${scorePct.round()}%',
                                style: const TextStyle(
                                  fontSize: 12,
                                  fontWeight: FontWeight.w600,
                                  color: Color(0xFF666666),
                                ),
                              ),
                          ],
                        ),
                        const SizedBox(height: 2),
                        Text(
                          formatRelativeTime(alert.ts),
                          style: const TextStyle(
                            fontSize: 12,
                            color: Color(0xFF666666),
                          ),
                        ),
                        const SizedBox(height: 4),
                        ..._buildAlertMetricLines(alert.detail),
                      ],
                    ),
                  ),
                ],
              );
            },
          ),
      ],
    );
  }
}
