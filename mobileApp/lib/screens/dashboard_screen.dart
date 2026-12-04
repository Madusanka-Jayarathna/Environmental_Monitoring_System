import 'dart:async';
import 'dart:math' as math;

import 'package:fl_chart/fl_chart.dart';
import 'package:flutter/material.dart';

import '../models/reading.dart';
import '../services/api_service.dart';
import 'smoke_test_screen.dart';

enum SensorMetric {
  temp('Temperature', '°C', Colors.deepOrange),
  hum('Humidity', '%', Colors.blue),
  pressure('Pressure', 'hPa', Colors.purple),
  moisture('Soil Moisture', '%', Colors.teal);

  final String label;
  final String unit;
  final Color color;

  const SensorMetric(this.label, this.unit, this.color);

  double extract(Reading r) {
    switch (this) {
      case SensorMetric.temp:
        return r.temp;
      case SensorMetric.hum:
        return r.hum;
      case SensorMetric.pressure:
        return r.pressure;
      case SensorMetric.moisture:
        return r.moisture;
    }
  }
}

class DashboardScreen extends StatefulWidget {
  final ApiService apiService;
  final int historyLimit;

  const DashboardScreen({
    super.key,
    required this.apiService,
    this.historyLimit = 50,
  });

  @override
  State<DashboardScreen> createState() => _DashboardScreenState();
}

class _DashboardScreenState extends State<DashboardScreen> {
  List<Reading> _readingsNewestFirst = [];
  bool _initialLoading = true;
  String? _errorMessage;
  SensorMetric _selectedMetric = SensorMetric.temp;
  bool _autoRefresh = true;
  Timer? _pollTimer;

  @override
  void initState() {
    super.initState();
    _loadReadings();
    _startAutoRefresh();
  }

  @override
  void dispose() {
    _pollTimer?.cancel();
    super.dispose();
  }

  void _startAutoRefresh() {
    _pollTimer?.cancel();
    if (!_autoRefresh) return;
    _pollTimer = Timer.periodic(const Duration(seconds: 3), (_) {
      if (mounted) _loadReadings(silent: true);
    });
  }

  Future<void> _loadReadings({bool silent = false}) async {
    if (!silent) {
      setState(() {
        _errorMessage = null;
      });
    }

    try {
      final rows = await widget.apiService.fetchReadings(
        limit: widget.historyLimit,
      );
      if (!mounted) return;
      setState(() {
        _readingsNewestFirst = rows;
        _initialLoading = false;
        _errorMessage = null;
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _initialLoading = false;
        _errorMessage = 'Failed to fetch readings: $e';
      });
    }
  }

  String _formatTime(DateTime dt) {
    final local = dt.toLocal();
    final hh = local.hour.toString().padLeft(2, '0');
    final mm = local.minute.toString().padLeft(2, '0');
    final ss = local.second.toString().padLeft(2, '0');
    return '$hh:$mm:$ss';
  }

  @override
  Widget build(BuildContext context) {
    final latest = _readingsNewestFirst.isNotEmpty
        ? _readingsNewestFirst.first
        : null;
    // Reverse so chart plots oldest -> newest left-to-right
    final chronological = _readingsNewestFirst.reversed.toList();

    return Scaffold(
      appBar: AppBar(
        title: const Text('Farm Sensor Dashboard'),
        actions: [
          IconButton(
            tooltip: 'API Smoke Test',
            icon: const Icon(Icons.bug_report_outlined),
            onPressed: () {
              Navigator.of(context).push(
                MaterialPageRoute(
                  builder: (_) =>
                      SmokeTestScreen(apiService: widget.apiService),
                ),
              );
            },
          ),
          IconButton(
            tooltip: _autoRefresh ? 'Pause live poll' : 'Resume live poll',
            icon: Icon(_autoRefresh ? Icons.sync : Icons.sync_disabled),
            onPressed: () {
              setState(() {
                _autoRefresh = !_autoRefresh;
              });
              _startAutoRefresh();
            },
          ),
        ],
      ),
      body: RefreshIndicator(
        onRefresh: () => _loadReadings(),
        child: _initialLoading
            ? const Center(child: CircularProgressIndicator())
            : ListView(
                physics: const AlwaysScrollableScrollPhysics(),
                padding: const EdgeInsets.all(16),
                children: [
                  if (_errorMessage != null)
                    Card(
                      color: Theme.of(context).colorScheme.errorContainer,
                      child: Padding(
                        padding: const EdgeInsets.all(12),
                        child: Text(
                          _errorMessage!,
                          style: TextStyle(
                            color: Theme.of(context)
                                .colorScheme
                                .onErrorContainer,
                          ),
                        ),
                      ),
                    ),
                  _buildHeaderRow(latest),
                  const SizedBox(height: 12),
                  _buildLatestCardsGrid(latest),
                  const SizedBox(height: 20),
                  _buildChartSection(chronological),
                ],
              ),
      ),
    );
  }

  Widget _buildHeaderRow(Reading? latest) {
    return Row(
      mainAxisAlignment: MainAxisAlignment.spaceBetween,
      children: [
        Text(
          latest != null
              ? 'Node: ${latest.node} • seq #${latest.seq}'
              : 'No readings yet',
          style: Theme.of(context).textTheme.titleMedium,
        ),
        if (latest != null)
          Text(
            'Updated ${_formatTime(latest.ts)}',
            style: Theme.of(context).textTheme.bodySmall,
          ),
      ],
    );
  }

  Widget _buildLatestCardsGrid(Reading? latest) {
    return GridView.count(
      crossAxisCount: 2,
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      mainAxisSpacing: 10,
      crossAxisSpacing: 10,
      childAspectRatio: 1.55,
      children: [
        _MetricCard(
          title: 'Temperature',
          value: latest != null ? latest.temp.toStringAsFixed(1) : '--',
          unit: '°C',
          icon: Icons.thermostat,
          color: SensorMetric.temp.color,
        ),
        _MetricCard(
          title: 'Humidity',
          value: latest != null ? latest.hum.toStringAsFixed(1) : '--',
          unit: '%',
          icon: Icons.water_drop,
          color: SensorMetric.hum.color,
        ),
        _MetricCard(
          title: 'Pressure',
          value: latest != null ? latest.pressure.toStringAsFixed(1) : '--',
          unit: 'hPa',
          icon: Icons.speed,
          color: SensorMetric.pressure.color,
        ),
        _MetricCard(
          title: 'Soil Moisture',
          value: latest != null ? latest.moisture.toStringAsFixed(1) : '--',
          unit: '%',
          icon: Icons.grass,
          color: SensorMetric.moisture.color,
        ),
      ],
    );
  }

  Widget _buildChartSection(List<Reading> chronological) {
    return Card(
      elevation: 1,
      child: Padding(
        padding: const EdgeInsets.all(14),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(
              'Last ${chronological.length} Readings (${_selectedMetric.label})',
              style: Theme.of(context).textTheme.titleMedium,
            ),
            const SizedBox(height: 8),
            Wrap(
              spacing: 8,
              children: SensorMetric.values.map((metric) {
                return ChoiceChip(
                  label: Text(metric.label),
                  selected: _selectedMetric == metric,
                  onSelected: (_) {
                    setState(() {
                      _selectedMetric = metric;
                    });
                  },
                );
              }).toList(),
            ),
            const SizedBox(height: 16),
            if (chronological.length < 2)
              const SizedBox(
                height: 220,
                child: Center(
                  child: Text('Need at least 2 readings to plot time-series.'),
                ),
              )
            else
              _buildScrollableLineChart(chronological),
          ],
        ),
      ),
    );
  }

  Widget _buildScrollableLineChart(List<Reading> points) {
    final spots = <FlSpot>[];
    double minVal = double.infinity;
    double maxVal = double.negativeInfinity;

    for (int i = 0; i < points.length; i++) {
      final y = _selectedMetric.extract(points[i]);
      spots.add(FlSpot(i.toDouble(), y));
      if (y < minVal) minVal = y;
      if (y > maxVal) maxVal = y;
    }

    final span = (maxVal - minVal).abs();
    final pad = span < 0.5 ? 1.0 : span * 0.15;
    final minY = minVal - pad;
    final maxY = maxVal + pad;

    return LayoutBuilder(
      builder: (context, constraints) {
        // 32 px per sample makes last 50 readings ~1600 px wide so chart scrolls smoothly
        final chartWidth = math.max(constraints.maxWidth, points.length * 32.0);

        return SingleChildScrollView(
          scrollDirection: Axis.horizontal,
          reverse: true, // Start scrolled to the latest readings on the right
          child: SizedBox(
            width: chartWidth,
            height: 240,
            child: Padding(
              padding: const EdgeInsets.only(top: 12, right: 16, bottom: 4),
              child: LineChart(
                LineChartData(
                  minX: 0,
                  maxX: (points.length - 1).toDouble(),
                  minY: minY,
                  maxY: maxY,
                  gridData: const FlGridData(show: true),
                  borderData: FlBorderData(show: true),
                  lineTouchData: LineTouchData(
                    touchTooltipData: LineTouchTooltipData(
                      getTooltipItems: (touchedSpots) {
                        return touchedSpots.map((spot) {
                          final idx = spot.x.toInt();
                          final r = points[idx];
                          return LineTooltipItem(
                            'seq #${r.seq} (${_formatTime(r.ts)})\n'
                            '${spot.y.toStringAsFixed(2)} ${_selectedMetric.unit}',
                            const TextStyle(
                              color: Colors.white,
                              fontWeight: FontWeight.w600,
                              fontSize: 12,
                            ),
                          );
                        }).toList();
                      },
                    ),
                  ),
                  titlesData: FlTitlesData(
                    topTitles: const AxisTitles(
                      sideTitles: SideTitles(showTitles: false),
                    ),
                    rightTitles: const AxisTitles(
                      sideTitles: SideTitles(showTitles: false),
                    ),
                    leftTitles: AxisTitles(
                      sideTitles: SideTitles(
                        showTitles: true,
                        reservedSize: 48,
                        getTitlesWidget: (value, meta) => Text(
                          value.toStringAsFixed(1),
                          style: const TextStyle(fontSize: 11),
                        ),
                      ),
                    ),
                    bottomTitles: AxisTitles(
                      sideTitles: SideTitles(
                        showTitles: true,
                        reservedSize: 28,
                        interval: 5,
                        getTitlesWidget: (value, meta) {
                          final idx = value.toInt();
                          if (idx < 0 || idx >= points.length) {
                            return const SizedBox.shrink();
                          }
                          return Padding(
                            padding: const EdgeInsets.only(top: 6),
                            child: Text(
                              _formatTime(points[idx].ts),
                              style: const TextStyle(fontSize: 10),
                            ),
                          );
                        },
                      ),
                    ),
                  ),
                  lineBarsData: [
                    LineChartBarData(
                      spots: spots,
                      isCurved: true,
                      curveSmoothness: 0.2,
                      color: _selectedMetric.color,
                      barWidth: 2.5,
                      dotData: FlDotData(
                        show: true,
                        getDotPainter: (spot, percent, bar, index) {
                          final isAnomaly = points[index].anomaly;
                          return FlDotCirclePainter(
                            radius: isAnomaly ? 4.5 : 2.5,
                            color: isAnomaly
                                ? Colors.red
                                : _selectedMetric.color,
                            strokeWidth: 1,
                            strokeColor: Colors.white,
                          );
                        },
                      ),
                      belowBarData: BarAreaData(
                        show: true,
                        color: _selectedMetric.color.withValues(alpha: 0.12),
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        );
      },
    );
  }
}

class _MetricCard extends StatelessWidget {
  final String title;
  final String value;
  final String unit;
  final IconData icon;
  final Color color;

  const _MetricCard({
    required this.title,
    required this.value,
    required this.unit,
    required this.icon,
    required this.color,
  });

  @override
  Widget build(BuildContext context) {
    return Card(
      elevation: 1,
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Row(
              children: [
                Icon(icon, size: 18, color: color),
                const SizedBox(width: 6),
                Expanded(
                  child: Text(
                    title,
                    style: Theme.of(context).textTheme.labelLarge,
                    overflow: TextOverflow.ellipsis,
                  ),
                ),
              ],
            ),
            Row(
              crossAxisAlignment: CrossAxisAlignment.baseline,
              textBaseline: TextBaseline.alphabetic,
              children: [
                Text(
                  value,
                  style: Theme.of(context).textTheme.headlineSmall
                      ?.copyWith(fontWeight: FontWeight.bold),
                ),
                const SizedBox(width: 4),
                Text(unit, style: Theme.of(context).textTheme.bodySmall),
              ],
            ),
          ],
        ),
      ),
    );
  }
}
