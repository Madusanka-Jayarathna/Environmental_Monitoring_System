import 'package:dio/dio.dart';

import '../models/event.dart';
import '../models/reading.dart';

class ApiService {
  /// From the Android emulator, 10.0.2.2 maps to the host laptop's localhost.
  static const String defaultEmulatorBaseUrl = 'http://192.168.1.4:8000';
  //static const String defaultEmulatorBaseUrl = 'http://10.0.2.2:8000';

  final Dio _dio;

  ApiService({String baseUrl = defaultEmulatorBaseUrl, Dio? dio})
    : _dio =
          dio ??
          Dio(
            BaseOptions(
              baseUrl: baseUrl,
              connectTimeout: const Duration(seconds: 5),
              receiveTimeout: const Duration(seconds: 10),
              headers: {'Accept': 'application/json'},
            ),
          );

  String get baseUrl => _dio.options.baseUrl;

  void updateBaseUrl(String newBaseUrl) {
    _dio.options.baseUrl = newBaseUrl;
  }

  Future<bool> checkHealth() async {
    final response = await _dio.get('/health');
    return response.statusCode == 200 && response.data?['status'] == 'ok';
  }

  Future<Map<String, dynamic>> fetchDeviceStatus({
    String node = 'node1',
  }) async {
    final response = await _dio.get<Map<String, dynamic>>(
      '/device/status',
      queryParameters: {'node': node},
    );
    return response.data ?? <String, dynamic>{};
  }

  Future<List<Reading>> fetchReadings({
    String? node,
    int limit = 100,
    int? since,
  }) async {
    final queryParams = <String, dynamic>{
      'limit': limit,
      if (node != null && node.isNotEmpty) 'node': node,
      if (since != null) 'since': since,
    };

    final response = await _dio.get<List<dynamic>>(
      '/readings',
      queryParameters: queryParams,
    );

    final data = response.data ?? <dynamic>[];
    return data
        .map((item) => Reading.fromJson(item as Map<String, dynamic>))
        .toList();
  }

  Future<List<Event>> fetchEvents({
    String? node,
    int limit = 100,
    int? sinceId,
  }) async {
    final queryParams = <String, dynamic>{
      'limit': limit,
      if (node != null && node.isNotEmpty) 'node': node,
      if (sinceId != null) 'since_id': sinceId,
    };

    final response = await _dio.get<List<dynamic>>(
      '/events',
      queryParameters: queryParams,
    );

    final data = response.data ?? <dynamic>[];
    return data
        .map((item) => Event.fromJson(item as Map<String, dynamic>))
        .toList();
  }

  Future<List<Reading>> fetchHistoryRange({
    required DateTime start,
    required DateTime end,
    int buckets = 60,
    String? node,
  }) async {
    final queryParams = <String, dynamic>{
      'start_ts': start.toUtc().toIso8601String(),
      'end_ts': end.toUtc().toIso8601String(),
      'buckets': buckets,
      if (node != null && node.isNotEmpty) 'node': node,
    };

    final response = await _dio.get<List<dynamic>>(
      '/readings/history',
      queryParameters: queryParams,
    );

    final data = response.data ?? <dynamic>[];
    return data
        .map((item) => Reading.fromJson(item as Map<String, dynamic>))
        .toList();
  }

  /// Streams raw CSV readings directly to [savePath] via the dedicated export endpoint.
  /// Leaves /readings and /readings/history behavior untouched.
  Future<void> exportReadingsCsvToFile({
    required DateTime start,
    required DateTime end,
    required String savePath,
    String? node,
    void Function(int received, int total)? onProgress,
  }) async {
    final queryParams = <String, dynamic>{
      'start_ts': start.toUtc().toIso8601String(),
      'end_ts': end.toUtc().toIso8601String(),
      if (node != null && node.isNotEmpty) 'node': node,
    };

    await _dio.download(
      '/readings/export',
      savePath,
      queryParameters: queryParams,
      onReceiveProgress: onProgress,
      options: Options(
        receiveTimeout: const Duration(minutes: 5),
        headers: {'Accept': 'text/csv'},
      ),
    );
  }
}
