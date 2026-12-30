@TestOn('windows')
library;

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:integration_test/integration_test.dart';
import 'package:wireguard_dart/wireguard_dart.dart';

/// With the real tunnel service and driver, so it takes an administrator. The tunnel leads nowhere.
void main() {
  IntegrationTestWidgetsFlutterBinding.ensureInitialized();

  final wireguard = WireguardDart();
  final events = <String>[];
  late KeyPair keys;

  Future<void> connect() {
    events.clear();
    return wireguard.connect(
      cfg:
          '''
[Interface]
PrivateKey = ${keys.privateKey}
Address = 10.66.0.2/32

[Peer]
PublicKey = ${keys.publicKey}
Endpoint = 127.0.0.1:51899
AllowedIPs = 10.66.0.0/24
''',
    );
  }

  /// Not by the events: those of an earlier tunnel can come late.
  Future<void> until(ConnectionStatus status) async {
    final watch = Stopwatch()..start();
    while (await wireguard.status() != status) {
      if (watch.elapsed > const Duration(seconds: 30)) {
        fail('Not $status, only $events');
      }
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
  }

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
    // The very first start on a machine can fail, and it installs the driver.
    try {
      await connect();
      await until(ConnectionStatus.connected);
    } on Object {
      await connect();
      await until(ConnectionStatus.connected);
    }
    await wireguard.disconnect();
  });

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
}
