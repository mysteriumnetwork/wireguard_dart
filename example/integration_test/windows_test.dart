@TestOn('windows')
library;

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:wireguard_dart/wireguard_dart.dart';

/// With the real tunnel service and driver. Takes an administrator, and Windows 11 24H2 or Windows
/// Server 2025. The tunnels lead nowhere: whether traffic is split is tested where the service is.
void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();

  const curl = r'C:\Windows\System32\curl.exe';
  final wireguard = WireguardDart();
  final events = <String>[];
  late KeyPair keys;

  Future<void> connect([String applications = '']) {
    events.clear();
    return wireguard.connect(
      cfg:
          '''
[Interface]
PrivateKey = ${keys.privateKey}
Address = 10.66.0.2/32
$applications

[Peer]
PublicKey = ${keys.publicKey}
Endpoint = 127.0.0.1:51899
AllowedIPs = 10.66.0.0/24
''',
    );
  }

  Future<void> waitFor(String what, Future<bool> Function() done) async {
    final watch = Stopwatch()..start();
    while (!await done()) {
      if (watch.elapsed > const Duration(seconds: 30)) {
        fail('Not $what, only $events');
      }
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
  }

  /// Not by the events: those of an earlier tunnel can come late.
  Future<void> until(ConnectionStatus status) =>
      waitFor(status.name, () async => await wireguard.status() == status);

  Future<void> untilReported(ConnectionStatus status) =>
      waitFor('${status.name} reported', () async => events.contains(status.name));

  setUpAll(() async {
    wireguard.statusStream().listen(
      (status) => events.add(status.name),
      onError: (Object e) => events.add(e is PlatformException ? '${e.code}, ${e.message}' : '$e'),
    );
    keys = await wireguard.generateKeyPair();
    await wireguard.setupTunnel(
      bundleId: 'network.mysterium.wireguard-dart.example',
      tunnelName: 'example',
      win32ServiceName: 'wireguard_dart_example',
    );
  });

  for (final (name, applications) in [
    ('all programs', ''),
    ('all but some programs', 'ExcludedApplications = $curl'),
    ('some programs', 'IncludedApplications = $curl'),
  ]) {
    testWidgets('a tunnel for $name comes up and goes down', (_) async {
      await connect(applications);
      await untilReported(ConnectionStatus.connected);
      expect(await wireguard.status(), ConnectionStatus.connected);

      events.clear();
      await wireguard.disconnect();
      await untilReported(ConnectionStatus.disconnected);
      expect(events, ['disconnecting', 'disconnected']);
    });
  }

  // The tunnel takes a moment to come up, and Windows refuses a stop until then.
  for (final wait in [0, 50, 150, 300]) {
    testWidgets('a disconnect $wait ms after the connect takes the tunnel down', (_) async {
      await connect();
      await Future<void>.delayed(Duration(milliseconds: wait));
      if (wait == 0) {
        expect(await wireguard.status(), ConnectionStatus.connecting);
      }
      await wireguard.disconnect();
      expect(await wireguard.status(), ConnectionStatus.disconnected);

      // Nor does it come up later.
      await Future<void>.delayed(const Duration(seconds: 2));
      expect(await wireguard.status(), ConnectionStatus.disconnected);
      expect(events.last, 'disconnected');
    });
  }

  testWidgets('a connect right after another one restarts the tunnel', (_) async {
    await connect();
    await connect();
    await until(ConnectionStatus.connected);
    await wireguard.disconnect();
    expect(await wireguard.status(), ConnectionStatus.disconnected);
  });

  testWidgets('a service that gives up says why, each time', (_) async {
    // What the tunnel before still has to report comes first.
    await Future<void>.delayed(const Duration(seconds: 1));
    for (final (applications, code) in [
      ('ExcludedApplications = $curl\nIncludedApplications = $curl', 2),
      (r'IncludedApplications = Q:\missing\tool.exe', 100),
      (r'IncludedApplications = Q:\missing\tool.exe', 100),
    ]) {
      await connect(applications);
      await untilReported(ConnectionStatus.disconnected);
      expect(events.sublist(events.length - 2), [
        'SERVICE_FAILED, The tunnel service stopped with its own error $code',
        'disconnected',
      ]);
    }

    await connect();
    await until(ConnectionStatus.connected);
    await wireguard.disconnect();
    expect(await wireguard.status(), ConnectionStatus.disconnected);
  });
}
