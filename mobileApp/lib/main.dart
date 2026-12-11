import 'package:flutter/material.dart';

import 'database/env_repository.dart';
import 'services/api_service.dart';
import 'screens/dashboard_screen.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(const EnvMonitorApp());
}

class EnvMonitorApp extends StatelessWidget {
  const EnvMonitorApp({super.key});

  @override
  Widget build(BuildContext context) {
    final apiService = ApiService();
    final repository = EnvRepository(apiService: apiService);

    return MaterialApp(
      title: 'Environmental Monitor',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(seedColor: Colors.teal),
        useMaterial3: true,
      ),
      home: DashboardScreen(apiService: apiService, repository: repository, historyLimit: 50),
    );
  }
}
