import 'package:flutter/foundation.dart';
import 'package:flutter/material.dart';

import 'models/reading.dart';
import 'services/api_service.dart';
import 'screens/dashboard_screen.dart';

void main() {
  runApp(const EnvMonitorApp());
}

class EnvMonitorApp extends StatelessWidget {
  const EnvMonitorApp({super.key});

  @override
  Widget build(BuildContext context) {
    final apiService = ApiService();
    return MaterialApp(
      title: 'Environmental Monitor',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(seedColor: Colors.teal),
        useMaterial3: true,
      ),
      home: DashboardScreen(apiService: apiService, historyLimit: 50),
    );
  }
}
