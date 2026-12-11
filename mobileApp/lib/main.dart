import 'dart:async';

import 'package:flutter/material.dart';

import 'database/env_repository.dart';
import 'screens/home_shell.dart';
import 'services/api_service.dart';
import 'sync/sync_engine.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();

  final apiService = ApiService();
  final repository = EnvRepository(apiService: apiService);
  final syncEngine = SyncEngine(repository: repository);

  runApp(
    EnvMonitorApp(
      apiService: apiService,
      repository: repository,
      syncEngine: syncEngine,
    ),
  );

  unawaited(syncEngine.start());
}

class EnvMonitorApp extends StatelessWidget {
  final ApiService apiService;
  final EnvRepository repository;
  final SyncEngine syncEngine;

  const EnvMonitorApp({
    super.key,
    required this.apiService,
    required this.repository,
    required this.syncEngine,
  });

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'Environmental Monitor',
      debugShowCheckedModeBanner: false,
      theme: ThemeData(
        colorScheme: ColorScheme.fromSeed(seedColor: const Color(0xFF95008D)),
        scaffoldBackgroundColor: const Color(0xFFF5F5F7),
        useMaterial3: true,
      ),
      home: HomeShell(
        apiService: apiService,
        repository: repository,
        syncEngine: syncEngine,
        historyLimit: 50,
      ),
    );
  }
}
