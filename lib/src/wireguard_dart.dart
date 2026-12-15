import 'dart:async';

import 'models/models.dart';
import 'wireguard_dart_platform_interface.dart';

class WireguardErrorCodes {
  static const String connectionFailed = 'ERR_WIREGUARD_CONNECTION';
}

class WireguardDart {
  Future<KeyPair> generateKeyPair() {
    return WireguardDartPlatform.instance.generateKeyPair();
  }

  Future<void> nativeInit() {
    return WireguardDartPlatform.instance.nativeInit();
  }

  Future<void> setupTunnel({
    required String bundleId,
    required String tunnelName,
    String? win32ServiceName,
  }) {
    return WireguardDartPlatform.instance.setupTunnel(
      bundleId: bundleId,
      tunnelName: tunnelName,
      win32ServiceName: win32ServiceName,
    );
  }

  Future<void> connect({required String cfg}) {
    return WireguardDartPlatform.instance.connect(cfg: cfg);
  }

  /// Moves the running tunnel to the server in [cfg], a wg-quick config, without taking it down.
  ///
  /// True once the new server has answered a handshake (needs traffic or a PersistentKeepalive).
  /// False where the tunnel cannot be moved in place: disconnect and connect instead.
  /// Throws when the move is refused, fails or takes longer than [timeout] (20 s covers
  /// Apple's 15 s); the tunnel may then carry nothing.
  /// Throws a [StateError] while another switch waits: its handshake would answer both.
  Future<bool> switchServer({
    required String cfg,
    Duration timeout = const Duration(seconds: 20),
  }) async {
    if (_switching) {
      throw StateError('A server switch is already in progress');
    }
    _switching = true;
    try {
      return await _moveAndAwaitHandshake(cfg, timeout);
    } finally {
      _switching = false;
    }
  }

  // Static: every instance drives the same tunnel.
  static bool _switching = false;

  Future<bool> _moveAndAwaitHandshake(String cfg, Duration timeout) {
    final platform = WireguardDartPlatform.instance;
    final waited = Stopwatch()..start();

    Future<bool> attempt() async {
      if (!await platform.switchServer(cfg: cfg)) {
        return false;
      }
      // The switch replaces the peer, so any handshake from here on is the new server's.
      while (waited.elapsed < timeout) {
        final statistics = await platform.getTunnelStatistics();
        if (statistics != null && statistics.latestHandshake > 0) {
          return true;
        }
        await Future<void>.delayed(_handshakePollInterval);
      }
      throw TimeoutException('No handshake with the new server', timeout);
    }

    // Also bounds a platform call that never returns; the loop above stops by itself.
    return attempt().timeout(timeout);
  }

  static const _handshakePollInterval = Duration(milliseconds: 250);

  Future<void> disconnect() {
    return WireguardDartPlatform.instance.disconnect();
  }

  Future<ConnectionStatus> status() {
    return WireguardDartPlatform.instance.status();
  }

  Stream<ConnectionStatus> statusStream() {
    return WireguardDartPlatform.instance.statusStream();
  }

  Future<bool> checkTunnelConfiguration({required String bundleId, required String tunnelName}) {
    return WireguardDartPlatform.instance.checkTunnelConfiguration(
      bundleId: bundleId,
      tunnelName: tunnelName,
    );
  }

  Future<void> removeTunnelConfiguration({required String bundleId, required String tunnelName}) {
    return WireguardDartPlatform.instance.removeTunnelConfiguration(
      bundleId: bundleId,
      tunnelName: tunnelName,
    );
  }

  /// Byte counters and the latest handshake for the running tunnel.
  ///
  /// Null means there was nothing to read — no tunnel, or not connected yet.
  /// A read that *fails* is reported instead of being folded into that same
  /// null: Android and Windows throw a `PlatformException` carrying the
  /// reason, a malformed payload throws a `FormatException`, and a platform
  /// with no implementation throws `MissingPluginException` so a poller can
  /// stop for good. Apple platforms return null and log the reason natively.
  ///
  /// Polling loops therefore need a `catch` — see the README for the rest.
  Future<TunnelStatistics?> getTunnelStatistics() {
    return WireguardDartPlatform.instance.getTunnelStatistics();
  }

  Future<NotificationPermission> checkNotificationPermission() {
    return WireguardDartPlatform.instance.checkNotificationPermission();
  }

  Future<NotificationPermission> requestNotificationPermission() {
    return WireguardDartPlatform.instance.requestNotificationPermission();
  }

  Future<NotificationPermission> openAppNotificationSettings() {
    return WireguardDartPlatform.instance.openAppNotificationSettings();
  }
}
