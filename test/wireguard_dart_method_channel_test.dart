import 'dart:convert';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:wireguard_dart/src/wireguard_dart_method_channel.dart';

void main() {
  final MethodChannelWireguardDart platform = MethodChannelWireguardDart();
  const MethodChannel channel = MethodChannel('wireguard_dart');

  TestWidgetsFlutterBinding.ensureInitialized();

  Object? statisticsResponse;
  var throwPlatformException = false;
  Object? configurationResponse;
  var throwConfigurationError = false;
  Future<Object?> Function() switchResponse = () async => null;
  final switchCalls = <MethodCall>[];

  void mockChannel({bool implemented = true}) {
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger.setMockMethodCallHandler(
      channel,
      (call) async {
        if (call.method == 'tunnelStatistics') {
          if (!implemented) {
            throw MissingPluginException();
          }
          if (throwPlatformException) {
            throw PlatformException(code: 'NATIVE_ERR', message: 'not connected');
          }
          return statisticsResponse;
        }
        if (call.method == 'checkTunnelConfiguration') {
          if (throwConfigurationError) {
            throw PlatformException(code: 'err_native', message: 'lookup failed');
          }
          return configurationResponse;
        }
        if (call.method == 'switchServer') {
          switchCalls.add(call);
          return switchResponse();
        }
        return null;
      },
    );
  }

  setUp(() {
    statisticsResponse = null;
    throwPlatformException = false;
    configurationResponse = null;
    throwConfigurationError = false;
    switchResponse = () async => null;
    switchCalls.clear();
    mockChannel();
  });

  tearDown(() {
    debugDefaultTargetPlatformOverride = null;
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger.setMockMethodCallHandler(
      channel,
      null,
    );
  });

  test('disconnect passes through', () async {
    await platform.disconnect();
  });

  group('getTunnelStatistics', () {
    test('parses JSON on Android', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.android;
      statisticsResponse = jsonEncode({
        'totalDownload': 300,
        'totalUpload': 200,
        'latestHandshake': 1756000000000,
      });

      final stats = await platform.getTunnelStatistics();

      expect(stats!.totalDownload, 300);
      expect(stats.totalUpload, 200);
      expect(stats.latestHandshake, 1756000000000);
    });

    test('parses UAPI on iOS', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.iOS;
      statisticsResponse =
          'public_key=aa\nlast_handshake_time_sec=1756000000\n'
          'rx_bytes=300\ntx_bytes=200\nerrno=0\n\n';

      final stats = await platform.getTunnelStatistics();

      expect(stats!.totalDownload, 300);
      expect(stats.totalUpload, 200);
      expect(stats.latestHandshake, 1756000000 * 1000);
    });

    test('parses UAPI on Windows', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.windows;
      statisticsResponse = 'public_key=aa\nrx_bytes=1\ntx_bytes=2\nerrno=0\n\n';

      expect((await platform.getTunnelStatistics())!.totalUpload, 2);
    });

    test('returns null when the platform returns null', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.macOS;

      expect(await platform.getTunnelStatistics(), isNull);
    });

    // Swallowing this into a null is what hid a total failure of the Android
    // counters: an unreadable tunnel looked exactly like an idle one.
    test('throws when the platform reports an error', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.macOS;
      throwPlatformException = true;

      expect(platform.getTunnelStatistics(), throwsA(isA<PlatformException>()));
    });

    test('returns null when Android sends a null snapshot', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.android;
      // What Klaxon produces for a null, which decodes to null, not a map.
      statisticsResponse = 'null';

      expect(await platform.getTunnelStatistics(), isNull);
    });

    test('propagates MissingPluginException so callers can stop polling', () async {
      debugDefaultTargetPlatformOverride = TargetPlatform.linux;
      mockChannel(implemented: false);

      expect(platform.getTunnelStatistics(), throwsA(isA<MissingPluginException>()));
    });
  });

  group('checkTunnelConfiguration', () {
    Future<bool> check() =>
        platform.checkTunnelConfiguration(bundleId: 'bundleId', tunnelName: 'tunnelName');

    test('passes a true result through', () async {
      configurationResponse = true;

      expect(await check(), isTrue);
    });

    test('passes a false result through', () async {
      configurationResponse = false;

      expect(await check(), isFalse);
    });

    test('reports a null response as NATIVE_ERR rather than a TypeError', () async {
      // A platform that answered with nothing has not said the tunnel is
      // missing. A bare cast here would throw a TypeError, which callers
      // catching PlatformException never see.
      await expectLater(
        check(),
        throwsA(isA<PlatformException>().having((e) => e.code, 'code', 'NATIVE_ERR')),
      );
    });

    test('propagates a native PlatformException unchanged', () async {
      throwConfigurationError = true;

      await expectLater(
        check(),
        throwsA(isA<PlatformException>().having((e) => e.code, 'code', 'err_native')),
      );
    });
  });

  group('switchServer', () {
    test('sends the configuration and reports the move', () async {
      switchResponse = () async => true;

      expect(await platform.switchServer(cfg: 'wg-quick config'), isTrue);

      expect(switchCalls.single.arguments, {'cfg': 'wg-quick config'});
    });

    test('is false when the tunnel extension does not know the message', () async {
      switchResponse = () async => false;

      expect(await platform.switchServer(cfg: 'wg-quick config'), isFalse);
    });

    test('is false on a platform that cannot move a tunnel', () async {
      switchResponse = () async => throw MissingPluginException();

      expect(await platform.switchServer(cfg: 'wg-quick config'), isFalse);
    });

    test('is false when the platform answers nothing', () async {
      expect(await platform.switchServer(cfg: 'wg-quick config'), isFalse);
    });

    test('throws when the move was tried and failed', () async {
      switchResponse = () async =>
          throw PlatformException(code: 'NATIVE_ERR', message: 'could not switch server');

      await expectLater(
        platform.switchServer(cfg: 'wg-quick config'),
        throwsA(isA<PlatformException>().having((e) => e.code, 'code', 'NATIVE_ERR')),
      );
    });
  });
}
