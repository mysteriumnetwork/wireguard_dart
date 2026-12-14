// Driver for the Android switch check, built and run by tool/android_switch_check/run.sh.
//
// It connects to gateway a, switches to gateway b in place, then reconnects
// the old way for comparison. Throughout, it sends UDP probes to a listener on
// the host that only hears them when they leave outside the tunnel, each one
// labelled with what the driver was doing when it was sent.
import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:wireguard_dart/wireguard_dart.dart';

const _cfgA = String.fromEnvironment('E2E_CFG_A');
const _cfgB = String.fromEnvironment('E2E_CFG_B');
const _leakPort = int.fromEnvironment('E2E_LEAK_PORT', defaultValue: 47000);

// The host's loopback as the emulator sees it, and the gateways' inner address.
final _host = InternetAddress('10.0.2.2');
const _inner = '10.9.0.1';

String _phase = 'pre';
int _seq = 0;
final _sent = <String, int>{};
final _sendErrors = <String, int>{};
RawDatagramSocket? _oldSocket;

void _log(String line) {
  // ignore: avoid_print
  print('E2E ${DateTime.now().toIso8601String().substring(11, 23)} $line');
}

void _setPhase(String phase) {
  _phase = phase;
  _log('phase $phase');
}

Future<void> _probe() async {
  final phase = _phase;
  try {
    // A socket from before the tunnel, as a connection that was already open.
    _oldSocket ??= await RawDatagramSocket.bind(InternetAddress.anyIPv4, 0);
    _oldSocket!.send(utf8.encode('phase=$phase kind=old seq=${_seq++}'), _host, _leakPort);

    final fresh = await RawDatagramSocket.bind(InternetAddress.anyIPv4, 0);
    fresh.send(utf8.encode('phase=$phase kind=new seq=${_seq++}'), _host, _leakPort);
    fresh.close();
    _sent[phase] = (_sent[phase] ?? 0) + 2;
  } catch (_) {
    _sendErrors[phase] = (_sendErrors[phase] ?? 0) + 1;
  }
}

Future<String?> _whichGateway() async {
  final client = HttpClient()..connectionTimeout = const Duration(milliseconds: 800);
  try {
    final request = await client
        .getUrl(Uri.parse('http://$_inner/'))
        .timeout(const Duration(seconds: 1));
    final response = await request.close().timeout(const Duration(seconds: 1));
    return await response.transform(utf8.decoder).join().timeout(const Duration(seconds: 1));
  } catch (_) {
    return null;
  } finally {
    client.close(force: true);
  }
}

Future<void> _untilGateway(String name) async {
  final waited = Stopwatch()..start();
  while (await _whichGateway() != name) {
    if (waited.elapsed > const Duration(seconds: 20)) {
      throw TimeoutException('gateway $name never answered');
    }
    await Future<void>.delayed(const Duration(milliseconds: 100));
  }
}

Future<String> _tunnels() async {
  try {
    final interfaces = await NetworkInterface.list(includeLinkLocal: true);
    final tunnels = interfaces.where((i) => i.name.startsWith('tun'));
    return tunnels.map((i) => '${i.name}#${i.index}').join(',');
  } catch (e) {
    return 'unreadable ($e)';
  }
}

Future<void> _run() async {
  final wg = WireguardDart();
  final cfgA = utf8.decode(base64.decode(_cfgA));
  final cfgB = utf8.decode(base64.decode(_cfgB));
  wg.statusStream().listen((status) => _log('status ${status.name}'));

  final prober = Timer.periodic(const Duration(milliseconds: 20), (_) => _probe());

  String? answering;
  var asking = false;
  final watcher = Timer.periodic(const Duration(milliseconds: 100), (_) async {
    if (asking) return;
    asking = true;
    final now = await _whichGateway();
    asking = false;
    if (now != answering) {
      answering = now;
      _log('inner ${now ?? 'none'}');
    }
  });

  try {
    // Outside the tunnel the listener must hear the probes, or it proves nothing.
    _setPhase('pre');
    await Future<void>.delayed(const Duration(seconds: 1));

    final authorised = await wg.checkTunnelConfiguration(bundleId: 'e2e', tunnelName: 'e2e');
    _log('authorised $authorised');
    if (!authorised) throw StateError('the VPN is not authorised for this app');

    _setPhase('connecting');
    await wg.connect(cfg: cfgA);
    await _untilGateway('a');
    _setPhase('up-a');
    _log('tun ${await _tunnels()}');
    await Future<void>.delayed(const Duration(seconds: 3));

    final before = await wg.getTunnelStatistics();
    _log('stats rx=${before?.totalDownload} tx=${before?.totalUpload}');

    _setPhase('switching');
    final clock = Stopwatch()..start();
    Object outcome;
    try {
      outcome = await wg.switchServer(cfg: cfgB);
    } catch (e) {
      outcome = 'error: $e';
    }
    _log('switchServer $outcome after ${clock.elapsedMilliseconds} ms');
    if (outcome == true) {
      await _untilGateway('b');
      _setPhase('up-b');
      _log('tun ${await _tunnels()}');
      final after = await wg.getTunnelStatistics();
      _log('stats rx=${after?.totalDownload} tx=${after?.totalUpload}');
      await Future<void>.delayed(const Duration(seconds: 3));
    }

    // The old way, for comparison: take the tunnel down and connect again.
    _setPhase('reconnecting');
    await wg.disconnect();
    await wg.connect(cfg: cfgA);
    await _untilGateway('a');
    _setPhase('up-again');
    _log('tun ${await _tunnels()}');
    await Future<void>.delayed(const Duration(seconds: 2));

    _setPhase('post');
    await wg.disconnect();
    await Future<void>.delayed(const Duration(seconds: 1));
  } catch (e) {
    _log('failed: $e');
  } finally {
    prober.cancel();
    watcher.cancel();
    _log('sent ${jsonEncode(_sent)}');
    _log('send-errors ${jsonEncode(_sendErrors)}');
    _log('DONE');
  }
}

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(
    const MaterialApp(
      home: Scaffold(body: Center(child: Text('WireGuard switch check'))),
    ),
  );
  unawaited(_run());
}
