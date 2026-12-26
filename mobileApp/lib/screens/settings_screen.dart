import 'dart:async';

import 'package:dio/dio.dart';
import 'package:flutter/material.dart';

import '../database/app_database.dart';
import '../services/api_service.dart';
import '../services/ws_service.dart';
import '../sync/sync_engine.dart';
import 'smoke_test_screen.dart';

class SettingsScreen extends StatefulWidget {
  final ApiService apiService;
  final WsService wsService;
  final SyncEngine syncEngine;
  final VoidCallback onOpenInfo;

  const SettingsScreen({
    super.key,
    required this.apiService,
    required this.wsService,
    required this.syncEngine,
    required this.onOpenInfo,
  });

  @override
  State<SettingsScreen> createState() => _SettingsScreenState();
}

class _SettingsScreenState extends State<SettingsScreen> {
  static const Color _headerBg = Color(0xFF5A2A82);
  static const Color _accent = Color(0xFF6D28D9);
  static const Color _textPrimary = Color(0xFF1E1030);
  static const Color _textSecondary = Color(0xFF5E556B);
  static const Color _cardBorder = Color(0xFFE5DDF0);
  static const Color _badgeBg = Color(0xFFF0ECF6);

  late final TextEditingController _backendController;
  final TextEditingController _espController = TextEditingController();
  bool _savingBackend = false;
  bool _savingEsp = false;
  bool _loadingStatus = false;
  Map<String, dynamic>? _deviceStatus;
  String? _statusError;

  @override
  void initState() {
    super.initState();
    _backendController = TextEditingController(text: widget.apiService.baseUrl);
    _loadSavedSettings();
  }

  Future<void> _loadSavedSettings() async {
    final savedUrl = await AppDatabase.instance.getBackendUrl();
    final savedEspHost = await AppDatabase.instance.getEsp32Host();
    if (!mounted) return;
    if (savedUrl != null && savedUrl.isNotEmpty) {
      _backendController.text = savedUrl;
    } else {
      _backendController.text = widget.apiService.baseUrl;
    }
    if (savedEspHost != null) {
      _espController.text = savedEspHost;
    }
  }

  @override
  void dispose() {
    _backendController.dispose();
    _espController.dispose();
    super.dispose();
  }

  Future<void> _saveBackend() async {
    final backendUrl = _backendController.text.trim();
    if (backendUrl.isEmpty) return;

    setState(() => _savingBackend = true);
    try {
      widget.apiService.updateBaseUrl(backendUrl);
      await AppDatabase.instance.setBackendUrl(backendUrl);
      widget.wsService.connect();
      unawaited(widget.syncEngine.syncNow(reason: 'settings_url_change'));

      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Backend updated to $backendUrl')),
        );
      }
    } finally {
      if (mounted) {
        setState(() => _savingBackend = false);
      }
    }
  }

  Future<void> _saveEsp32() async {
    final espHost = _espController.text.trim();
    final backendUrl = _backendController.text.trim().isNotEmpty
        ? _backendController.text.trim()
        : widget.apiService.baseUrl;

    if (espHost.isEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Please enter the ESP32 IP address.')),
      );
      return;
    }

    final brokerHost = Uri.tryParse(backendUrl)?.host ?? '';
    if (brokerHost.isEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Set a valid Backend Base URL first (e.g. http://192.168.1.4:8000).'),
        ),
      );
      return;
    }

    setState(() => _savingEsp = true);
    try {
      await AppDatabase.instance.setEsp32Host(espHost);
      final trimmedEsp = espHost.replaceAll(RegExp(r'/+$'), '');
      final espBase = trimmedEsp.startsWith('http')
          ? trimmedEsp
          : 'http://$trimmedEsp';
      final brokerUri = 'mqtt://$brokerHost:1883';

      await Dio(
        BaseOptions(connectTimeout: const Duration(seconds: 4)),
      ).post<dynamic>('$espBase/config', data: {'broker_uri': brokerUri});

      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Updated ESP32 broker to $brokerUri')),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('ESP32 update failed: $e')),
        );
      }
    } finally {
      if (mounted) {
        setState(() => _savingEsp = false);
      }
    }
  }

  Future<void> _fetchDeviceStatus() async {
    final espHost = _espController.text.trim();
    if (espHost.isEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Please enter the ESP32 IP address first.')),
      );
      return;
    }

    final trimmedEsp = espHost.replaceAll(RegExp(r'/+$'), '');
    final espBase = trimmedEsp.startsWith('http')
        ? trimmedEsp
        : 'http://$trimmedEsp';

    setState(() {
      _loadingStatus = true;
      _statusError = null;
    });

    try {
      final res = await Dio(
        BaseOptions(
          connectTimeout: const Duration(seconds: 4),
          receiveTimeout: const Duration(seconds: 4),
        ),
      ).get<Map<String, dynamic>>('$espBase/status');

      if (!mounted) return;
      setState(() {
        _deviceStatus = res.data;
        _statusError = null;
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _statusError = 'Failed to fetch status: $e';
      });
    } finally {
      if (mounted) {
        setState(() => _loadingStatus = false);
      }
    }
  }

  Widget _buildStatusRow(String label, String value, {Color? valueColor}) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 5),
      child: Row(
        children: [
          SizedBox(
            width: 132,
            child: Text(
              label,
              style: const TextStyle(
                fontSize: 13.5,
                fontWeight: FontWeight.w500,
                color: _textSecondary,
              ),
            ),
          ),
          const Text(
            ':  ',
            style: TextStyle(
              fontSize: 13.5,
              fontWeight: FontWeight.w600,
              color: _textSecondary,
            ),
          ),
          Expanded(
            child: Text(
              value,
              style: TextStyle(
                fontSize: 13.5,
                fontWeight: FontWeight.w700,
                color: valueColor ?? _textPrimary,
              ),
            ),
          ),
        ],
      ),
    );
  }

  Widget _buildDeviceStatusCard() {
    final s = _deviceStatus;
    const okColor = Color(0xFF16A34A);
    const errColor = Color(0xFFDC2626);

    return Container(
      padding: const EdgeInsets.all(16),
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
          Row(
            children: [
              Container(
                width: 34,
                height: 34,
                decoration: const BoxDecoration(
                  color: _badgeBg,
                  shape: BoxShape.circle,
                ),
                child: const Icon(
                  Icons.health_and_safety_outlined,
                  size: 18,
                  color: _accent,
                ),
              ),
              const SizedBox(width: 10),
              const Text(
                'Device Status',
                style: TextStyle(
                  fontSize: 16,
                  fontWeight: FontWeight.bold,
                  color: _textPrimary,
                ),
              ),
            ],
          ),
          const SizedBox(height: 14),
          SizedBox(
            height: 44,
            child: ElevatedButton.icon(
              onPressed: _loadingStatus ? null : _fetchDeviceStatus,
              icon: _loadingStatus
                  ? const SizedBox(
                      width: 16,
                      height: 16,
                      child: CircularProgressIndicator(
                        strokeWidth: 2,
                        color: Colors.white,
                      ),
                    )
                  : const Icon(Icons.refresh, size: 18),
              label: const Text(
                'Get Device Status',
                style: TextStyle(fontWeight: FontWeight.w600, fontSize: 14),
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
          if (_statusError != null) ...[
            const SizedBox(height: 12),
            Text(
              _statusError!,
              style: const TextStyle(fontSize: 12.5, color: errColor),
            ),
          ],
          if (s != null) ...[
            const SizedBox(height: 12),
            const Divider(color: _cardBorder),
            const SizedBox(height: 4),
            _buildStatusRow(
              'Air Sensor',
              (s['air_sensor'] == true) ? 'Ok' : 'Fail',
              valueColor: (s['air_sensor'] == true) ? okColor : errColor,
            ),
            _buildStatusRow(
              'Moisture Sensor',
              (s['moisture_sensor'] == true) ? 'Ok' : 'Fail',
              valueColor: (s['moisture_sensor'] == true) ? okColor : errColor,
            ),
            _buildStatusRow(
              'SD Card',
              (s['sd_card'] == true) ? 'Ok' : 'Fail',
              valueColor: (s['sd_card'] == true) ? okColor : errColor,
            ),
            _buildStatusRow(
              'WiFi',
              (s['wifi'] == true) ? 'Ok' : 'Offline',
              valueColor: (s['wifi'] == true) ? okColor : errColor,
            ),
            _buildStatusRow(
              'Cloud Server',
              (s['cloud_server'] == true) ? 'Ok' : 'Offline',
              valueColor: (s['cloud_server'] == true) ? okColor : errColor,
            ),
            _buildStatusRow(
              'Storage',
              (s['storage'] == 'SPIFFS')
                  ? 'SPIFFS (Internal)'
                  : (s['storage']?.toString() ?? 'Unknown'),
            ),
            _buildStatusRow('Buffered', '${s['buffered'] ?? 0}'),
            _buildStatusRow('Up Time', '${s['uptime_s'] ?? 0}s'),
          ],
        ],
      ),
    );
  }

  InputDecoration _inputDecoration({
    required String label,
    required String hint,
  }) {
    return InputDecoration(
      labelText: label,
      hintText: hint,
      labelStyle: const TextStyle(color: _textSecondary),
      border: OutlineInputBorder(
        borderRadius: BorderRadius.circular(10),
        borderSide: const BorderSide(color: _cardBorder),
      ),
      focusedBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(10),
        borderSide: const BorderSide(color: _accent),
      ),
    );
  }

  Widget _buildCard({
    required IconData icon,
    required String title,
    required String label,
    required String hint,
    required TextEditingController controller,
    required String buttonText,
    required bool loading,
    required VoidCallback onPressed,
  }) {
    return Container(
      padding: const EdgeInsets.all(16),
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
          Row(
            children: [
              Container(
                width: 34,
                height: 34,
                decoration: const BoxDecoration(
                  color: _badgeBg,
                  shape: BoxShape.circle,
                ),
                child: Icon(icon, size: 18, color: _accent),
              ),
              const SizedBox(width: 10),
              Text(
                title,
                style: const TextStyle(
                  fontSize: 16,
                  fontWeight: FontWeight.bold,
                  color: _textPrimary,
                ),
              ),
            ],
          ),
          const SizedBox(height: 16),
          TextField(
            controller: controller,
            decoration: _inputDecoration(label: label, hint: hint),
            keyboardType: TextInputType.url,
          ),
          const SizedBox(height: 14),
          SizedBox(
            height: 44,
            child: ElevatedButton.icon(
              onPressed: loading ? null : onPressed,
              icon: loading
                  ? const SizedBox(
                      width: 16,
                      height: 16,
                      child: CircularProgressIndicator(
                        strokeWidth: 2,
                        color: Colors.white,
                      ),
                    )
                  : const Icon(Icons.save_outlined, size: 18),
              label: Text(
                buttonText,
                style: const TextStyle(
                  fontWeight: FontWeight.w600,
                  fontSize: 14,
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
        ],
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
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
                        'FarmSmith Settings',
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
          child: ListView(
            padding: const EdgeInsets.fromLTRB(16, 16, 16, 24),
            children: [
              _buildCard(
                icon: Icons.dns_outlined,
                title: 'Backend Server',
                label: 'Backend Base URL',
                hint: 'http://192.168.1.4:8000',
                controller: _backendController,
                buttonText: 'Save & Reconnect Backend',
                loading: _savingBackend,
                onPressed: _saveBackend,
              ),
              const SizedBox(height: 16),
              _buildCard(
                icon: Icons.memory_outlined,
                title: 'ESP32 MQTT Config',
                label: 'ESP32 IP Address',
                hint: '192.168.1.7',
                controller: _espController,
                buttonText: 'Save & Reconnect ESP32',
                loading: _savingEsp,
                onPressed: _saveEsp32,
              ),
              const SizedBox(height: 16),
              _buildDeviceStatusCard(),
            ],
          ),
        ),
      ],
    );
  }
}
