import 'package:flutter/foundation.dart';
import 'package:flutter/material.dart';

import 'models/reading.dart';
import 'services/api_service.dart';

void main() {
  runApp(const EnvMonitorApp());
}

class EnvMonitorApp extends StatelessWidget {
  const EnvMonitorApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Environmental Monitor',
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(seedColor: Colors.teal),
        useMaterial3: true,
      ),
      home: const ApiSmokeTestPage(),
    );
  }
}

class ApiSmokeTestPage extends StatefulWidget {
  const ApiSmokeTestPage({super.key});

  @override
  State<ApiSmokeTestPage> createState() => _ApiSmokeTestPageState();
}

class _ApiSmokeTestPageState extends State<ApiSmokeTestPage> {
  final ApiService _apiService = ApiService();
  bool _loading = false;
  String _status = 'Tap the button to fetch 5 rows from /readings';
  List<Reading> _readings = [];

  Future<void> _fetchAndPrintReadings() async {
    setState(() {
      _loading = true;
      _status = 'Fetching from ${_apiService.baseUrl}/readings ...';
    });

    try {
      final rows = await _apiService.fetchReadings(limit: 5);
      debugPrint('=== Fetched ${rows.length} readings from /readings ===');
      for (final row in rows) {
        debugPrint(row.toString());
      }

      setState(() {
        _readings = rows;
        _status = 'Fetched ${rows.length} rows (see debug console)';
      });
    } catch (e, stack) {
      debugPrint('API fetch failed: $e\n$stack');
      setState(() {
        _status = 'Error: $e';
      });
    } finally {
      setState(() {
        _loading = false;
      });
    }
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('M2 API Layer Smoke Test')),
      body: Padding(
        padding: const EdgeInsets.all(16.0),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            ElevatedButton.icon(
              onPressed: _loading ? null : _fetchAndPrintReadings,
              icon: const Icon(Icons.cloud_download),
              label: const Text('Fetch /readings (limit=5)'),
            ),
            const SizedBox(height: 12),
            Text(_status),
            const SizedBox(height: 12),
            Expanded(
              child: ListView.builder(
                itemCount: _readings.length,
                itemBuilder: (context, index) {
                  final r = _readings[index];
                  return ListTile(
                    title: Text('${r.node} • seq #${r.seq}'),
                    subtitle: Text(
                      'T: ${r.temp.toStringAsFixed(1)}°C | '
                      'H: ${r.hum.toStringAsFixed(1)}% | '
                      'P: ${r.pressure.toStringAsFixed(1)} hPa | '
                      'M: ${r.moisture.toStringAsFixed(1)}%',
                    ),
                    trailing: r.anomaly
                        ? const Icon(Icons.warning, color: Colors.red)
                        : const Icon(Icons.check_circle, color: Colors.green),
                  );
                },
              ),
            ),
          ],
        ),
      ),
    );
  }
}
