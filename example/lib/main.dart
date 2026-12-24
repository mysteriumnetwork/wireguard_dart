// Temporary, for testing wireguard_dart#80 by hand (not for merge): connects twice without
// disconnecting, which is Windows error 1056 before that PR and a restart of the tunnel after it.
import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:wireguard_dart/wireguard_dart.dart';

const variant = String.fromEnvironment('VARIANT', defaultValue: 'local');
const expectation = String.fromEnvironment('EXPECTATION', defaultValue: 'PASS');
const serviceName = 'Wireguard_Dart_Example';

/// With `--auto <log file>` the test runs by itself, and the app exits with the result's code.
void main(List<String> args) {
  final auto = args.indexOf('--auto');
  runApp(TestApp(autoLog: auto >= 0 && args.length > auto + 1 ? args[auto + 1] : null));
}

enum Outcome {
  pass('PASS', 0),
  alreadyRunning('ERROR 1056', 2),
  failed('FAILED', 1);

  const Outcome(this.label, this.exitCode);

  final String label;
  final int exitCode;
}

class TestApp extends StatefulWidget {
  const TestApp({super.key, this.autoLog});

  final String? autoLog;

  @override
  State<TestApp> createState() => _TestAppState();
}

class _TestAppState extends State<TestApp> {
  final _wireguard = WireguardDart();
  final _clock = Stopwatch()..start();
  final _log = <String>[];
  final _scroll = ScrollController();
  StreamSubscription<ConnectionStatus>? _statuses;
  ConnectionStatus _status = ConnectionStatus.unknown;
  Outcome? _outcome;
  bool _busy = false;
  bool _ready = false;
  int _host = 1;

  @override
  void initState() {
    super.initState();
    _say('wireguard_dart 1056 test, $variant');
    _say('Windows: ${Platform.operatingSystemVersion}');
    _say('Expected result: $expectation');
    final log = widget.autoLog;
    if (log != null) {
      WidgetsBinding.instance.addPostFrameCallback((_) => _auto(log));
    }
  }

  @override
  void dispose() {
    _statuses?.cancel();
    _scroll.dispose();
    super.dispose();
  }

  void _say(String line) {
    final seconds = (_clock.elapsedMilliseconds / 1000).toStringAsFixed(2).padLeft(7);
    if (!mounted) return;
    setState(() => _log.add('$seconds  $line'));
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (_scroll.hasClients) _scroll.jumpTo(_scroll.position.maxScrollExtent);
    });
  }

  Future<void> _setUp() async {
    if (_ready) return;
    _statuses = _wireguard.statusStream().listen((status) {
      _say('  status: ${status.name}');
      if (mounted) setState(() => _status = status);
    });
    await _wireguard.setupTunnel(
      bundleId: serviceName,
      tunnelName: serviceName,
      win32ServiceName: serviceName,
    );
    _ready = true;
  }

  /// A tunnel to nowhere: it routes one private address, so the PC's own traffic is not touched.
  /// Every connect has another address, which shows whether the new config took effect.
  Future<(String, String)> _nextConfig() async {
    final own = await _wireguard.generateKeyPair();
    final peer = await _wireguard.generateKeyPair();
    final address = '10.99.99.${++_host}';
    return (
      address,
      '[Interface]\nPrivateKey = ${own.privateKey}\nAddress = $address/32\n\n'
          '[Peer]\nPublicKey = ${peer.publicKey}\nAllowedIPs = 10.99.99.1/32\n'
          'Endpoint = 192.0.2.1:51820\n',
    );
  }

  /// Returns the tunnel address asked for, and the error if the connect failed.
  Future<(String, Object?)> _connect() async {
    await _setUp();
    final (address, cfg) = await _nextConfig();
    _say('Connect with address $address');
    final took = Stopwatch()..start();
    try {
      await _wireguard.connect(cfg: cfg);
      _say('  connect() returned OK after ${took.elapsedMilliseconds} ms');
      return (address, null);
    } catch (e) {
      _say('  connect() FAILED after ${took.elapsedMilliseconds} ms: $e');
      return (address, e);
    }
  }

  Future<void> _disconnect() async {
    await _setUp();
    _say('Disconnect');
    final took = Stopwatch()..start();
    try {
      await _wireguard.disconnect();
      _say('  disconnect() returned OK after ${took.elapsedMilliseconds} ms');
    } catch (e) {
      _say('  disconnect() FAILED after ${took.elapsedMilliseconds} ms: $e');
    }
  }

  /// Whether the tunnel is up with [address]; the old one keeps its own if the config was ignored.
  Future<bool> _upWith(String address) async {
    final waited = Stopwatch()..start();
    var status = ConnectionStatus.unknown;
    var found = <String>{};
    while (waited.elapsed < const Duration(seconds: 25)) {
      status = await _wireguard.status();
      final ipconfig = await Process.run('ipconfig', const []);
      found = RegExp(r'10\.99\.99\.\d+')
          .allMatches('${ipconfig.stdout}')
          .map((match) => match[0]!)
          .toSet();
      if (status == ConnectionStatus.connected && found.length == 1 && found.first == address) {
        _say('  tunnel is up with $address');
        return true;
      }
      await Future<void>.delayed(const Duration(milliseconds: 250));
    }
    _say('  tunnel is NOT up with $address: status ${status.name}, addresses $found');
    return false;
  }

  Outcome _judge(Object? error, bool up) {
    if (error == null) return up ? Outcome.pass : Outcome.failed;
    return '$error'.contains('1056') ? Outcome.alreadyRunning : Outcome.failed;
  }

  Future<Outcome> _runTest() async {
    _say('--- Step 1: a first connect');
    var (address, error) = await _connect();
    if (error != null || !await _upWith(address)) {
      _say('The first connect did not work, so the test says nothing about 1056.');
      return Outcome.failed;
    }

    _say('--- Step 2: connect again without disconnecting');
    (address, error) = await _connect();
    final again = _judge(error, error == null && await _upWith(address));
    _say('Step 2: ${again.label}');

    _say('--- Step 3: two connects in a row, the second while the tunnel is still starting');
    await _disconnect();
    (_, error) = await _connect();
    if (error == null) (address, error) = await _connect();
    final starting = _judge(error, error == null && await _upWith(address));
    _say('Step 3: ${starting.label}');

    return again != Outcome.pass ? again : starting;
  }

  Future<Outcome> _test() async {
    Outcome outcome;
    try {
      outcome = await _runTest();
    } catch (e, stackTrace) {
      _say('The test itself failed: $e\n$stackTrace');
      outcome = Outcome.failed;
    }
    await _disconnect();
    _say('=== RESULT: ${outcome.label} (expected here: $expectation)');
    if (mounted) setState(() => _outcome = outcome);
    return outcome;
  }

  /// The service entry goes once this process, which watches it, is gone.
  Future<void> _cleanUp() async {
    await _disconnect();
    final deleted = await Process.run('sc.exe', const ['delete', serviceName]);
    _say('sc delete: ${'${deleted.stdout}'.trim()}');
  }

  /// How long restarts take, for judging the plugin's limits. Does not change the result.
  Future<void> _measure() async {
    for (final (name, pauseMs) in const [
      ('while connected', 3000),
      ('right after a connect', 0),
      ('0.5 s after a connect', 500),
      ('1 s after a connect', 1000),
      ('2 s after a connect', 2000),
      ('right after a restart', -1),
    ]) {
      _say('--- Timing: three connects, each $name');
      for (var i = 0; i < (pauseMs < 0 ? 9 : 3); i++) {
        // Connect and let it come up, restart it, then restart that one while it starts.
        if (pauseMs < 0 && i % 3 == 1) await Future<void>.delayed(const Duration(seconds: 3));
        final (address, error) = await _connect();
        if (i % 3 == 2 && error == null) await _upWith(address);
        if (pauseMs > 0) await Future<void>.delayed(Duration(milliseconds: pauseMs));
      }
      await _disconnect();
    }
  }

  Future<void> _auto(String path) async {
    final outcome = await _test();
    if (outcome == Outcome.pass) await _measure();
    await _cleanUp();
    await File(path).writeAsString('${_log.join('\n')}\n', flush: true);
    exit(outcome.exitCode);
  }

  VoidCallback? _button(Future<void> Function() action) => _busy
      ? null
      : () async {
          setState(() => _busy = true);
          try {
            await action();
          } catch (e) {
            _say('FAILED: $e');
          } finally {
            if (mounted) setState(() => _busy = false);
          }
        };

  @override
  Widget build(BuildContext context) {
    final outcome = _outcome;
    final expected = outcome?.label == expectation;
    return MaterialApp(
      title: '1056 test, $variant',
      debugShowCheckedModeBanner: false,
      home: Scaffold(
        appBar: AppBar(title: const Text('1056 test: $variant')),
        body: Padding(
          padding: const EdgeInsets.all(16),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text('Status: ${_status.name}      Expected result: $expectation'),
              const SizedBox(height: 12),
              Wrap(
                spacing: 8,
                runSpacing: 8,
                children: [
                  FilledButton(onPressed: _button(_test), child: const Text('Run the test')),
                  OutlinedButton(onPressed: _button(_connect), child: const Text('Connect')),
                  OutlinedButton(onPressed: _button(_disconnect), child: const Text('Disconnect')),
                  OutlinedButton(
                    onPressed: () => Clipboard.setData(ClipboardData(text: _log.join('\n'))),
                    child: const Text('Copy log'),
                  ),
                  OutlinedButton(
                    onPressed: _button(() async {
                      await _cleanUp();
                      exit(0);
                    }),
                    child: const Text('Clean up and close'),
                  ),
                ],
              ),
              const SizedBox(height: 12),
              if (outcome != null)
                Text(
                  'RESULT: ${outcome.label}${expected ? ' (as expected)' : ' (NOT expected)'}',
                  style: TextStyle(
                    fontSize: 22,
                    fontWeight: FontWeight.bold,
                    color: expected ? Colors.green.shade800 : Colors.red.shade800,
                  ),
                ),
              const Divider(),
              Expanded(
                child: SingleChildScrollView(
                  controller: _scroll,
                  child: SelectableText(
                    _log.join('\n'),
                    style: const TextStyle(fontFamily: 'Consolas', fontSize: 13),
                  ),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
