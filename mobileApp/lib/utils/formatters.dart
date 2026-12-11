String formatHms(DateTime dt) {
  final local = dt.toLocal();
  final hh = local.hour.toString().padLeft(2, '0');
  final mm = local.minute.toString().padLeft(2, '0');
  final ss = local.second.toString().padLeft(2, '0');
  return '$hh:$mm:$ss';
}

String formatHm(DateTime dt) {
  final local = dt.toLocal();
  final hh = local.hour.toString().padLeft(2, '0');
  final mm = local.minute.toString().padLeft(2, '0');
  return '$hh:$mm';
}

String formatDateLabel(DateTime dt) {
  const months = [
    'Jan',
    'Feb',
    'Mar',
    'Apr',
    'May',
    'Jun',
    'Jul',
    'Aug',
    'Sep',
    'Oct',
    'Nov',
    'Dec',
  ];
  final local = dt.toLocal();
  final m = months[local.month - 1];
  final d = local.day.toString().padLeft(2, '0');
  return '$m $d, ${local.year}';
}

String formatRelativeTime(DateTime? dt) {
  if (dt == null) return 'never';
  final diff = DateTime.now().toUtc().difference(dt.toUtc());
  if (diff.isNegative || diff.inSeconds < 5) return 'just now';

  final totalSeconds = diff.inSeconds;
  if (totalSeconds < 60) return '${totalSeconds}s ago';

  final totalMinutes = diff.inMinutes;
  if (totalMinutes < 60) {
    final remSec = totalSeconds % 60;
    return remSec > 0 ? '${totalMinutes}m ${remSec}s ago' : '${totalMinutes}m ago';
  }

  final totalHours = diff.inHours;
  if (totalHours < 24) {
    final remMin = totalMinutes % 60;
    return remMin > 0 ? '${totalHours}hr ${remMin}min ago' : '${totalHours}hr ago';
  }

  final totalDays = diff.inDays;
  if (totalDays < 30) {
    final remHr = totalHours % 24;
    return remHr > 0 ? '${totalDays}d ${remHr}hr ago' : '${totalDays}d ago';
  }

  if (totalDays < 365) {
    final months = totalDays ~/ 30;
    final remDays = totalDays % 30;
    return remDays > 0 ? '${months}m ${remDays}d ago' : '${months}m ago';
  }

  final years = totalDays ~/ 365;
  final remMonths = (totalDays % 365) ~/ 30;
  return remMonths > 0 ? '${years}yr ${remMonths}m ago' : '${years}yr ago';
}

String formatAlertSummary(String? detail) {
  if (detail == null || detail.isEmpty) {
    return 'Abnormal sensor reading detected';
  }
  final t = RegExp(r'temp=([0-9.-]+)|T=([0-9.-]+)').firstMatch(detail);
  final h = RegExp(r'hum=([0-9.-]+)|H=([0-9.-]+)').firstMatch(detail);
  final p = RegExp(r'pressure=([0-9.-]+)|P=([0-9.-]+)').firstMatch(detail);
  final m = RegExp(r'moisture=([0-9.-]+)|M=([0-9.-]+)').firstMatch(detail);

  if (t != null || h != null || p != null || m != null) {
    final parts = <String>[
      if (t != null) 'T: ${t.group(1) ?? t.group(2)}°C',
      if (h != null) 'H: ${h.group(1) ?? h.group(2)}%',
      if (p != null) 'P: ${p.group(1) ?? p.group(2)}hPa',
      if (m != null) 'M: ${m.group(1) ?? m.group(2)}%',
    ];
    return parts.join('  ');
  }
  return detail;
}
