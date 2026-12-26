import 'dart:io';

import 'package:fl_chart/fl_chart.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../database/env_repository.dart';
import '../models/reading.dart';
import '../services/api_service.dart';
import '../utils/formatters.dart';
import 'smoke_test_screen.dart';

enum HistoryRange {
  recent('Recent (5m)'),
  lastHour('Last Hour'),
  lastDay('Last Day'),
  last7Days('Last 7 Days'),
  last30Days('Last 30 Days'),
  custom('Custom');

  final String label;
  const HistoryRange(this.label);
}

enum HistoryMetric {
  temp('Temperature', '°C'),
  hum('Humidity', '%'),
  pressure('Pressure', 'hPa'),
  moisture('Soil Moisture', '%');

  final String label;
  final String unit;
  const HistoryMetric(this.label, this.unit);

  double extract(Reading r) {
    switch (this) {
      case HistoryMetric.temp:
        return r.temp;
      case HistoryMetric.hum:
        return r.hum;
      case HistoryMetric.pressure:
        return r.pressure;
      case HistoryMetric.moisture:
        return r.moisture;
    }
  }
}

class HistoryScreen extends StatefulWidget {
  final ApiService apiService;
  final EnvRepository repository;
  final VoidCallback onOpenInfo;

  const HistoryScreen({
    super.key,
    required this.apiService,
    required this.repository,
    required this.onOpenInfo,
  });

  @override
  State<HistoryScreen> createState() => _HistoryScreenState();
}

class _HistoryScreenState extends State<HistoryScreen> {
  static const Color _headerBg = Color(0xFF5A2A82);
  static const Color _accent = Color(0xFF6D28D9);
  static const Color _chartLine = Color(0xFF6D28D9);
  static const Color _cardBorder = Color(0xFFE5DDF0);
  static const Color _badgeBg = Color(0xFFF0ECF6);

  HistoryRange _selectedRange = HistoryRange.last7Days;
  HistoryMetric _selectedMetric = HistoryMetric.temp;

  late DateTime _fromDate;
  late DateTime _toDate;
  bool _fetching = false;
  bool _exporting = false;
  List<Reading> _readingsNewestFirst = [];

  static const MethodChannel _exportChannel = MethodChannel(
    'com.envmonitor.mobile_app/export',
  );

  @override
  void initState() {
    super.initState();
    final now = DateTime.now();
    _toDate = DateTime(now.year, now.month, now.day, 23, 59, 59);
    _fromDate = _toDate.subtract(const Duration(days: 7));
    _loadFromCache();
  }

  Future<void> _loadFromCache() async {
    final cached = await widget.repository.loadCachedState(limit: 500);
    if (!mounted) return;
    setState(() {
      _readingsNewestFirst = _filterByRange(cached.readings);
    });
  }

  ({DateTime start, DateTime end}) _currentBounds() {
    final now = DateTime.now();
    switch (_selectedRange) {
      case HistoryRange.recent:
        return (start: now.subtract(const Duration(minutes: 5)), end: now);
      case HistoryRange.lastHour:
        return (start: now.subtract(const Duration(hours: 1)), end: now);
      case HistoryRange.lastDay:
        return (start: now.subtract(const Duration(days: 1)), end: now);
      case HistoryRange.last7Days:
        return (start: now.subtract(const Duration(days: 7)), end: now);
      case HistoryRange.last30Days:
        return (start: now.subtract(const Duration(days: 30)), end: now);
      case HistoryRange.custom:
        return (
          start: DateTime(_fromDate.year, _fromDate.month, _fromDate.day),
          end: DateTime(_toDate.year, _toDate.month, _toDate.day, 23, 59, 59),
        );
    }
  }

  List<Reading> _filterByRange(List<Reading> all) {
    final bounds = _currentBounds();
    return all.where((r) {
      final local = r.ts.toLocal();
      return !local.isBefore(bounds.start) && !local.isAfter(bounds.end);
    }).toList();
  }

  Future<void> _fetchReadings() async {
    setState(() => _fetching = true);
    try {
      final bounds = _currentBounds();
      final remote = await widget.apiService.fetchHistoryRange(
        start: bounds.start,
        end: bounds.end,
        buckets: 60,
      );
      if (!mounted) return;
      setState(() {
        _readingsNewestFirst = remote.reversed.toList();
      });
    } catch (_) {
      final cached = await widget.repository.loadCachedState(limit: 500);
      if (!mounted) return;
      setState(() {
        _readingsNewestFirst = _filterByRange(cached.readings);
      });
    } finally {
      if (mounted) {
        setState(() => _fetching = false);
      }
    }
  }

  String _exportFileName(DateTime start, DateTime end) {
    String fmt(DateTime dt) {
      final y = dt.year.toString().padLeft(4, '0');
      final m = dt.month.toString().padLeft(2, '0');
      final d = dt.day.toString().padLeft(2, '0');
      final hh = dt.hour.toString().padLeft(2, '0');
      final mm = dt.minute.toString().padLeft(2, '0');
      return '$y$m${d}_$hh$mm';
    }

    return 'farmsmith_readings_${fmt(start)}_to_${fmt(end)}.csv';
  }

  String _formatBytes(int bytes) {
    if (bytes < 1024) return '$bytes B';
    if (bytes < 1024 * 1024) {
      return '${(bytes / 1024).toStringAsFixed(1)} KB';
    }
    return '${(bytes / (1024 * 1024)).toStringAsFixed(2)} MB';
  }

  Future<void> _exportCsv() async {
    if (!Platform.isAndroid) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text(
            'CSV export to Downloads is currently supported on Android only.',
          ),
        ),
      );
      return;
    }

    setState(() => _exporting = true);
    File? tempFile;
    try {
      final bounds = _currentBounds();
      final fileName = _exportFileName(bounds.start, bounds.end);
      final tempPath = '${Directory.systemTemp.path}/$fileName';
      tempFile = File(tempPath);

      await widget.apiService.exportReadingsCsvToFile(
        start: bounds.start,
        end: bounds.end,
        savePath: tempPath,
      );

      final sizeBytes = await tempFile.length();
      final savedLocation = await _exportChannel.invokeMethod<String>(
        'saveCsvToDownloads',
        {'sourcePath': tempPath, 'fileName': fileName},
      );

      if (!mounted) return;
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(
          content: Text(
            'Exported ${_formatBytes(sizeBytes)} to ${savedLocation ?? fileName}',
          ),
        ),
      );
    } catch (e) {
      if (!mounted) return;
      ScaffoldMessenger.of(context)
          .showSnackBar(SnackBar(content: Text('CSV export failed: $e')));
    } finally {
      if (tempFile != null) {
        try {
          if (await tempFile.exists()) {
            await tempFile.delete();
          }
        } catch (_) {}
      }
      if (mounted) {
        setState(() => _exporting = false);
      }
    }
  }

  Future<void> _pickDate({required bool isFrom}) async {
    if (_selectedRange != HistoryRange.custom) return;
    final initial = isFrom ? _fromDate : _toDate;
    final picked = await showDatePicker(
      context: context,
      initialDate: initial,
      firstDate: DateTime(2020),
      lastDate: DateTime.now().add(const Duration(days: 1)),
    );
    if (picked == null || !mounted) return;
    setState(() {
      if (isFrom) {
        _fromDate = picked;
        if (_fromDate.isAfter(_toDate)) {
          _toDate = picked;
        }
      } else {
        _toDate = picked;
        if (_toDate.isBefore(_fromDate)) {
          _fromDate = picked;
        }
      }
    });
  }

  @override
  Widget build(BuildContext context) {
    final chronological = _readingsNewestFirst.reversed.toList();

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Container(
          color: _headerBg,
          child: SafeArea(
            bottom: false,
            child: Container(
              height: 64,
              padding: const EdgeInsets.symmetric(horizontal: 20),
              child: Row(
                children: [
                  ClipRRect(
                    borderRadius: BorderRadius.circular(8),
                    child: Image.asset(
                      'icons/AppIcon_header.png',
                      width: 32,
                      height: 32,
                      fit: BoxFit.cover,
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: GestureDetector(
                      onLongPress: () {
                        Navigator.of(context).push(
                          MaterialPageRoute(
                            builder: (_) =>
                                SmokeTestScreen(apiService: widget.apiService),
                          ),
                        );
                      },
                      child: const Text(
                        'History',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 20,
                          fontWeight: FontWeight.bold,
                          color: Colors.white,
                          letterSpacing: -0.3,
                        ),
                      ),
                    ),
                  ),
                  IconButton(
                    tooltip: 'About',
                    padding: EdgeInsets.zero,
                    constraints: const BoxConstraints(),
                    icon: Icon(
                      Icons.info_outline,
                      size: 22,
                      color: Colors.white.withValues(alpha: 0.9),
                    ),
                    onPressed: widget.onOpenInfo,
                  ),
                ],
              ),
            ),
          ),
        ),
        Expanded(
          child: RefreshIndicator(
            color: _accent,
            onRefresh: _fetchReadings,
            child: ListView(
              physics: const AlwaysScrollableScrollPhysics(),
              padding: const EdgeInsets.fromLTRB(16, 14, 16, 24),
              children: [
                _buildFilterCard(),
                const SizedBox(height: 16),
                _buildChartCard(chronological),
                const SizedBox(height: 20),
                _buildHistoryLogHeader(),
                const SizedBox(height: 8),
                _buildHistoryLogList(),
              ],
            ),
          ),
        ),
      ],
    );
  }

  Widget _buildFilterCard() {
    final isCustom = _selectedRange == HistoryRange.custom;

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.circular(16),
        border: Border.all(color: _cardBorder),
        boxShadow: const [
          BoxShadow(
            color: Color(0x0A5A2A82),
            blurRadius: 12,
            offset: Offset(0, 4),
          ),
        ],
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          DropdownButtonFormField<HistoryRange>(
            initialValue: _selectedRange,
            decoration: InputDecoration(
              labelText: 'Time Range',
              labelStyle: const TextStyle(color: Color(0xFF5E556B)),
              contentPadding: const EdgeInsets.symmetric(
                horizontal: 12,
                vertical: 10,
              ),
              border: OutlineInputBorder(
                borderRadius: BorderRadius.circular(10),
                borderSide: const BorderSide(color: _cardBorder),
              ),
              focusedBorder: OutlineInputBorder(
                borderRadius: BorderRadius.circular(10),
                borderSide: const BorderSide(color: _accent),
              ),
            ),
            items: HistoryRange.values.map((range) {
              return DropdownMenuItem<HistoryRange>(
                value: range,
                child: Text(
                  range.label,
                  style: const TextStyle(
                    fontSize: 14,
                    fontWeight: FontWeight.w500,
                    color: Color(0xFF1E1030),
                  ),
                ),
              );
            }).toList(),
            onChanged: (range) {
              if (range == null) return;
              setState(() {
                _selectedRange = range;
              });
              _loadFromCache();
            },
          ),
          const SizedBox(height: 12),
          Opacity(
            opacity: isCustom ? 1.0 : 0.45,
            child: Row(
              children: [
                const Text(
                  'From:',
                  style: TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.w600,
                    color: Color(0xFF1E1030),
                  ),
                ),
                const SizedBox(width: 6),
                Expanded(
                  child: _DateField(
                    label: formatDateLabel(_fromDate),
                    enabled: isCustom,
                    onTap: () => _pickDate(isFrom: true),
                  ),
                ),
                const SizedBox(width: 10),
                const Text(
                  'To:',
                  style: TextStyle(
                    fontSize: 13,
                    fontWeight: FontWeight.w600,
                    color: Color(0xFF1E1030),
                  ),
                ),
                const SizedBox(width: 6),
                Expanded(
                  child: _DateField(
                    label: formatDateLabel(_toDate),
                    enabled: isCustom,
                    onTap: () => _pickDate(isFrom: false),
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(height: 14),
          Row(
            children: [
              Expanded(
                child: SizedBox(
                  height: 44,
                  child: ElevatedButton.icon(
                    onPressed: _fetching ? null : _fetchReadings,
                    icon: _fetching
                        ? const SizedBox(
                            width: 16,
                            height: 16,
                            child: CircularProgressIndicator(
                              strokeWidth: 2,
                              color: Colors.white,
                            ),
                          )
                        : const Icon(Icons.sync, size: 18),
                    label: const Text(
                      'Fetch',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontWeight: FontWeight.w600,
                        fontSize: 13,
                      ),
                    ),
                    style: ElevatedButton.styleFrom(
                      backgroundColor: _accent,
                      foregroundColor: Colors.white,
                      shape: RoundedRectangleBorder(
                        borderRadius: BorderRadius.circular(10),
                      ),
                      elevation: 0,
                    ),
                  ),
                ),
              ),
              const SizedBox(width: 10),
              Expanded(
                child: SizedBox(
                  height: 44,
                  child: OutlinedButton.icon(
                    onPressed: _exporting ? null : _exportCsv,
                    icon: _exporting
                        ? const SizedBox(
                            width: 16,
                            height: 16,
                            child: CircularProgressIndicator(
                              strokeWidth: 2,
                              color: _accent,
                            ),
                          )
                        : const Icon(Icons.download_rounded, size: 18),
                    label: const Text(
                      'Export',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontWeight: FontWeight.w600,
                        fontSize: 13,
                      ),
                    ),
                    style: OutlinedButton.styleFrom(
                      foregroundColor: _accent,
                      side: const BorderSide(color: _accent),
                      shape: RoundedRectangleBorder(
                        borderRadius: BorderRadius.circular(10),
                      ),
                    ),
                  ),
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _buildChartCard(List<Reading> chronological) {
    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: Colors.white,
        borderRadius: BorderRadius.circular(16),
        border: Border.all(color: _cardBorder),
        boxShadow: const [
          BoxShadow(
            color: Color(0x0A5A2A82),
            blurRadius: 12,
            offset: Offset(0, 4),
          ),
        ],
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(
            'Historical Readings (${_selectedMetric.label})',
            style: const TextStyle(
              fontSize: 16,
              fontWeight: FontWeight.w700,
              color: Color(0xFF1E1030),
            ),
          ),
          const SizedBox(height: 12),
          if (chronological.length < 2)
            const SizedBox(
              height: 180,
              child: Center(
                child: Text(
                  'Need at least 2 readings in this range to plot.',
                  style: TextStyle(color: Color(0xFF5E556B)),
                ),
              ),
            )
          else
            SizedBox(height: 190, child: _buildLineChart(chronological)),
          const SizedBox(height: 12),
          Wrap(
            spacing: 8,
            runSpacing: 8,
            children: HistoryMetric.values.map((metric) {
              final selected = _selectedMetric == metric;
              return ChoiceChip(
                label: Text(
                  metric.label,
                  style: TextStyle(
                    fontSize: 12,
                    fontWeight: FontWeight.w600,
                    color: selected ? _accent : const Color(0xFF1E1030),
                  ),
                ),
                selected: selected,
                showCheckmark: true,
                checkmarkColor: _accent,
                selectedColor: _badgeBg,
                backgroundColor: Colors.white,
                side: BorderSide(color: selected ? _accent : _cardBorder),
                shape: RoundedRectangleBorder(
                  borderRadius: BorderRadius.circular(10),
                ),
                onSelected: (_) {
                  setState(() => _selectedMetric = metric);
                },
              );
            }).toList(),
          ),
        ],
      ),
    );
  }

  List<FlSpot> _downsampleToSpots(
    List<Reading> points,
    double minX,
    double maxX, {
    int maxBuckets = 60,
  }) {
    if (points.length <= maxBuckets) {
      return points
          .map(
            (r) => FlSpot(
              r.ts.toLocal().millisecondsSinceEpoch.toDouble(),
              _selectedMetric.extract(r),
            ),
          )
          .toList();
    }

    final span = (maxX - minX).clamp(1.0, double.infinity);
    final bucketWidth = span / maxBuckets;
    final sums = List<double>.filled(maxBuckets, 0.0);
    final xSums = List<double>.filled(maxBuckets, 0.0);
    final counts = List<int>.filled(maxBuckets, 0);

    for (final r in points) {
      final x = r.ts.toLocal().millisecondsSinceEpoch.toDouble();
      final idx = ((x - minX) / bucketWidth).floor().clamp(0, maxBuckets - 1);
      sums[idx] += _selectedMetric.extract(r);
      xSums[idx] += x;
      counts[idx] += 1;
    }

    final spots = <FlSpot>[];
    for (int i = 0; i < maxBuckets; i++) {
      if (counts[i] > 0) {
        spots.add(FlSpot(xSums[i] / counts[i], sums[i] / counts[i]));
      }
    }
    return spots;
  }

  String _formatAxisTimestamp(double ms, double spanMs) {
    final dt = DateTime.fromMillisecondsSinceEpoch(ms.toInt()).toLocal();
    const oneDayMs = 86400000.0;
    if (spanMs <= 2 * oneDayMs) {
      return formatHm(dt);
    }
    if (spanMs <= 180 * oneDayMs) {
      final mm = dt.month.toString().padLeft(2, '0');
      final dd = dt.day.toString().padLeft(2, '0');
      return '$mm/$dd';
    }
    final mm = dt.month.toString().padLeft(2, '0');
    final yy = (dt.year % 100).toString().padLeft(2, '0');
    return '$mm/$yy';
  }

  Widget _buildLineChart(List<Reading> points) {
    final bounds = _currentBounds();
    final minX = bounds.start.millisecondsSinceEpoch.toDouble();
    final maxX = bounds.end.millisecondsSinceEpoch.toDouble();
    final spanX = (maxX - minX).clamp(1.0, double.infinity);

    final spots = _downsampleToSpots(
      points,
      minX,
      maxX,
    ).where((s) => s.x >= minX && s.x <= maxX).toList();
    if (spots.isEmpty) {
      return const Center(
        child: Text(
          'No readings in this window.',
          style: TextStyle(color: Color(0xFF5E556B)),
        ),
      );
    }
    double minVal = double.infinity;
    double maxVal = double.negativeInfinity;

    for (final s in spots) {
      if (s.y < minVal) minVal = s.y;
      if (s.y > maxVal) maxVal = s.y;
    }

    final spanY = (maxVal - minVal).abs();
    final pad = spanY < 0.5 ? 1.0 : spanY * 0.15;
    final xInterval = spanX / 4.0;

    return LineChart(
      key: ValueKey(
        '${_selectedRange.name}_${_selectedMetric.name}_${spots.length}',
      ),
      LineChartData(
        clipData: const FlClipData.all(),
        minX: minX,
        maxX: maxX,
        minY: minVal - pad,
        maxY: maxVal + pad,
        lineTouchData: LineTouchData(
          touchTooltipData: LineTouchTooltipData(
            getTooltipItems: (touchedSpots) {
              return touchedSpots.map((spot) {
                final dt = DateTime.fromMillisecondsSinceEpoch(spot.x.toInt())
                    .toLocal();
                return LineTooltipItem(
                  '${formatHm(dt)}\n'
                  '${spot.y.toStringAsFixed(1)} ${_selectedMetric.unit}',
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
        gridData: FlGridData(
          show: true,
          drawVerticalLine: true,
          getDrawingHorizontalLine: (_) => const FlLine(
            color: Color(0xFFCBD5E1),
            strokeWidth: 1,
            dashArray: [4, 4],
          ),
          getDrawingVerticalLine: (_) => const FlLine(
            color: Color(0xFFCBD5E1),
            strokeWidth: 1,
            dashArray: [4, 4],
          ),
        ),
        borderData: FlBorderData(
          show: true,
          border: Border.all(color: const Color(0xFF334155), width: 1),
        ),
        titlesData: FlTitlesData(
          topTitles: const AxisTitles(
            sideTitles: SideTitles(showTitles: false),
          ),
          rightTitles: const AxisTitles(
            sideTitles: SideTitles(showTitles: false),
          ),
          leftTitles: const AxisTitles(
            sideTitles: SideTitles(showTitles: false),
          ),
          bottomTitles: AxisTitles(
            sideTitles: SideTitles(
              showTitles: true,
              reservedSize: 24,
              interval: xInterval,
              getTitlesWidget: (value, meta) {
                if (value < minX || value > maxX) {
                  return const SizedBox.shrink();
                }
                return Padding(
                  padding: const EdgeInsets.only(top: 6),
                  child: Text(
                    _formatAxisTimestamp(value, spanX),
                    style: const TextStyle(
                      fontSize: 11,
                      color: Color(0xFF5E556B),
                    ),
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
            curveSmoothness: 0.25,
            color: _chartLine,
            barWidth: 2.5,
            dotData: FlDotData(
              show: spots.length <= 40,
              getDotPainter: (spot, percent, bar, index) => FlDotCirclePainter(
                radius: 3.0,
                color: _chartLine,
                strokeWidth: 1.5,
                strokeColor: Colors.white,
              ),
            ),
            belowBarData: BarAreaData(
              show: true,
              color: _chartLine.withValues(alpha: 0.2),
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildHistoryLogHeader() {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        const Text(
          'History Log',
          style: TextStyle(
            fontSize: 18,
            fontWeight: FontWeight.w700,
            color: Color(0xFF1E1030),
          ),
        ),
        const SizedBox(height: 2),
        Text(
          'Showing ${_readingsNewestFirst.length} readings',
          style: const TextStyle(fontSize: 13, color: Color(0xFF5E556B)),
        ),
      ],
    );
  }

  Widget _buildHistoryLogList() {
    if (_readingsNewestFirst.isEmpty) {
      return const Padding(
        padding: EdgeInsets.symmetric(vertical: 24),
        child: Center(
          child: Text(
            'No readings found for this range.',
            style: TextStyle(color: Color(0xFF5E556B)),
          ),
        ),
      );
    }

    return ListView.separated(
      shrinkWrap: true,
      physics: const NeverScrollableScrollPhysics(),
      itemCount: _readingsNewestFirst.length,
      separatorBuilder: (_, _) => const Divider(height: 16),
      itemBuilder: (context, index) {
        final r = _readingsNewestFirst[index];
        return Row(
          children: [
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    'Sample: #${r.seq} • ${formatHms(r.ts)}',
                    style: const TextStyle(
                      fontSize: 14,
                      fontWeight: FontWeight.w700,
                      color: Color(0xFF1E1030),
                    ),
                  ),
                  const SizedBox(height: 3),
                  Text(
                    'T: ${r.temp.toStringAsFixed(1)}°C | '
                    'H: ${r.hum.toStringAsFixed(1)}% | '
                    'P: ${r.pressure.toStringAsFixed(1)} hPa | '
                    'M: ${r.moisture.toStringAsFixed(1)}%',
                    style: const TextStyle(
                      fontSize: 12,
                      color: Color(0xFF5E556B),
                    ),
                  ),
                ],
              ),
            ),
            const SizedBox(width: 8),
            Container(
              width: 34,
              height: 34,
              decoration: BoxDecoration(
                color: r.anomaly
                    ? const Color(0xFFFEE2E2)
                    : const Color(0xFFDCFCE7),
                shape: BoxShape.circle,
              ),
              child: Icon(
                r.anomaly ? Icons.warning_amber_rounded : Icons.check_rounded,
                color: r.anomaly
                    ? const Color(0xFFC81E1E)
                    : const Color(0xFF16A34A),
                size: 19,
              ),
            ),
          ],
        );
      },
    );
  }
}

class _DateField extends StatelessWidget {
  final String label;
  final bool enabled;
  final VoidCallback onTap;

  const _DateField({
    required this.label,
    required this.enabled,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: enabled ? onTap : null,
      borderRadius: BorderRadius.circular(8),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 8),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(8),
          border: Border.all(color: const Color(0xFF9CA3AF)),
          color: Colors.white,
        ),
        child: Row(
          children: [
            Expanded(
              child: Text(
                label,
                style: const TextStyle(fontSize: 12, color: Color(0xFF1E1030)),
                overflow: TextOverflow.ellipsis,
              ),
            ),
            const Icon(
              Icons.calendar_today_outlined,
              size: 15,
              color: Color(0xFF5E556B),
            ),
          ],
        ),
      ),
    );
  }
}
