# wireguard_dart

A Flutter plugin to set up and control a VPN connection over a [WireGuard](https://www.wireguard.com/) tunnel.

It embeds [WireGuard's own implementation for each OS](https://www.wireguard.com/embedding/) —
WireGuardKit on Apple platforms, `com.wireguard.android:tunnel` on Android (built from source with
one addition, see below), and the official `tunnel.dll` service on Windows — so a host app needs no
additional VPN dependency.

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/Flutter-3.44.7-02569B?logo=flutter&logoColor=white" alt="Flutter 3.44.7">
  <img src="https://img.shields.io/badge/platforms-Android%20%7C%20iOS%20%7C%20macOS%20%7C%20Windows-8A2BE2" alt="Platforms">
</p>

## Platform support

| | Android | iOS | macOS | Windows | Linux |
| --- | --- | --- | --- | --- | --- |
| **Minimum version** | API 24 | 15.0 | 12.0 | 10 | — |
| **Engine** | `com.wireguard.android:tunnel` (from source) | WireGuardKit | WireGuardKit | `tunnel.dll` + `wireguard.dll` | — |
| Connect / disconnect | ✅ | ✅ | ✅ | ✅ | ❌ |
| Status stream | ✅ | ✅ | ✅ | ✅ | ❌ |
| Key generation | ✅ | ✅ | ✅ | ✅ | ❌ |
| Tunnel configuration check / removal | ✅ | ✅ | ✅ | ✅ | ❌ |
| Tunnel statistics | ✅ | ✅ | ✅ | ✅ | ❌ |
| Switch server in place | ✅ | ✅ | ✅ | ✅ | ❌ |
| Notification permission helpers | ✅ | n/a | n/a | n/a | ❌ |

Linux ships a stub plugin that answers only `getPlatformVersion`; every other method throws
`MissingPluginException`.

## Installation

The plugin is not published to pub.dev. Depend on a tagged ref:

```yaml
dependencies:
  wireguard_dart:
    git:
      url: https://github.com/mysteriumnetwork/wireguard_dart.git
      ref: 0.9.13
```

The Flutter SDK version is pinned **exactly** (`environment: flutter: 3.44.7`), so a consuming app
must build on that version. It is also recorded in `.fvmrc` for [FVM](https://fvm.app).

## Usage

```dart
final wireguard = WireguardDart();

// Once per process, before anything else.
await wireguard.nativeInit();

// Generate the client keypair (persist the private key yourself).
final keys = await wireguard.generateKeyPair();

// Create/load the platform tunnel. `win32ServiceName` is Windows-only.
await wireguard.setupTunnel(
  bundleId: 'com.example.app.tun', // the packet-tunnel extension's bundle id
  tunnelName: 'Example VPN',
  win32ServiceName: 'ExampleVPNTunnel',
);

// Watch the tunnel state.
wireguard.statusStream().listen((status) => print('tunnel: $status'));

// Connect with a wg-quick style configuration.
await wireguard.connect(cfg: wgQuickConfig);

// Live counters (see "Tunnel statistics" below).
final stats = await wireguard.getTunnelStatistics();
print('rx=${stats?.totalDownload} tx=${stats?.totalUpload}');

await wireguard.disconnect();
```

## Platform setup

### Android

The WireGuard library is built from source and committed under `android/localmaven/`, a local
Maven repository inside the plugin (coordinate `network.mysterium.wireguard:tunnel`), so the app
has to expose that repository too, in `allprojects { repositories { … } }` of its root
`android/build.gradle`:

```groovy
def wireguardDart = rootProject.findProject(':wireguard_dart')
if (wireguardDart != null) {
    maven { url = uri("${wireguardDart.projectDir}/localmaven") }
}
```

It is the upstream library at the same tag with `GoBackend.setPeers` added, which `switchServer`
needs; [`android/localmaven/PROVENANCE.md`](android/localmaven/PROVENANCE.md) records the source,
the patch and the checksum, and `scripts/build_android_aar.sh` rebuilds it.

The library manifest declares `android.permission.POST_NOTIFICATIONS`, needed for the foreground
service notification on Android 13+ (API 33+). `connect()` does **not** hard-fail without it, but
the tunnel notification will be invisible. Use the helpers to prompt:

```dart
if (await wireguard.checkNotificationPermission() != NotificationPermission.granted) {
  final result = await wireguard.requestNotificationPermission();
  if (result == NotificationPermission.permanentlyDenied) {
    await wireguard.openAppNotificationSettings();
  }
}
```

### iOS and macOS

The host app must ship a **Packet Tunnel Provider** extension target whose principal class
subclasses `WireGuardTunnelProvider` (from WireGuardKit) and forwards the base
implementations:

```swift
class PacketTunnelProvider: WireGuardTunnelProvider {
    override func handleAppMessage(_ messageData: Data, completionHandler: ((Data?) -> Void)?) {
        super.handleAppMessage(messageData, completionHandler: completionHandler)
    }
}
```

Forwarding `handleAppMessage` is **required for tunnel statistics and for `switchServer`** — that
is the channel the plugin uses for both.

The extension target also needs WireGuardKit itself, and how you supply it depends on whether the
host app uses Swift Package Manager (the default since Flutter 3.44).

**Swift Package Manager.** Add `https://github.com/mysteriumnetwork/wireguard-apple.git` to the
Xcode project's package dependencies and attach the `WireGuardKit` product to the **extension**
target — the app target receives it transitively through this plugin, but extension targets are
never covered by `FlutterGeneratedPluginSwiftPackage` and must be wired explicitly.

**Do not also declare the pod.** SwiftPM builds WireGuardKit as three modules (`WireGuardKit`,
`WireGuardKitC`, `WireGuardKitGo`) while CocoaPods builds one flat module. An extension that sees
the SwiftPM-built `WireGuardKit.swiftmodule` but reaches WireGuardKit through pod search paths
fails with:

```
error: Unable to resolve module dependency: 'WireGuardKitC' (in target 'tun')
```

**CocoaPods** (only if SwiftPM is disabled in the host app). Declare the pod on the app target and
let the extension inherit search paths from it:

```ruby
target 'Runner' do
  use_frameworks!
  use_modular_headers!

  pod 'WireGuardKit', :podspec => "https://raw.githubusercontent.com/mysteriumnetwork/wireguard-apple/0.6.0/WireGuardKit.podspec"

  target 'tun' do
    inherit! :search_paths
  end
end
```

The extension target needs the Network Extensions capability with `packet-tunnel-provider` in its
entitlements. The `bundleId` passed to `setupTunnel` is written to
`NETunnelProviderProtocol.providerBundleIdentifier`, so it must be the **extension's** bundle
identifier — it is also the key the plugin matches on when looking up an existing tunnel.

### Windows

The plugin starts the WireGuard tunnel as a **Windows service**, so the host process must be
elevated — `connect()` calls `CreateService`. `wireguard_svc.exe`, `tunnel.dll` and `wireguard.dll`
are bundled and copied next to the app executable at build time. `nativeInit()` also stops and
disables the `RemoteAccess` service, which conflicts with WireGuard routing.

A running service keeps the configuration it was started with, so `connect()` first stops a tunnel
service that is still running, starting or stopping, then starts it with the new configuration.
`connect()` blocks the platform thread meanwhile, so this stop gets about 4 seconds. A service that
is still starting after 2 of them is sent the stop anyway, and if it refuses, again until about 3.4
seconds. If that is not enough, `connect()` fails with a `SERVICE_EXCEPTION` that names the reason:

- `Service still stopping when the wait timed out`: the stop was sent and keeps going, so a later
  `connect()` usually succeeds.
- `Too little time left to stop the service`: less than 0.5 seconds were left, so no stop was sent
  and the service was left as it was.
- `Service still starting and refused the stop`: Windows passes a stop to a starting service only if
  the service accepts one, and WireGuard's does not until it has set up the adapter. A later
  `connect()` works once the service gets that far or exits; the plugin cannot force it.
- `Stop service command failed`: any other error from Windows, with its code in the message.

The limit covers only that stop. Writing the config, configuring the service and `StartService`,
which waits for the service process to register with Windows, come on top. Windows can also hold a
single `StartService` or `ControlService` call for up to 30 seconds while any service, this one
included, is slow to answer a control. So on a slow machine or with a hung service `connect()` can
still block for longer than the 5 seconds after which Windows marks the window Not Responding.

## Tunnel statistics

`getTunnelStatistics()` returns `TunnelStatistics?` — `totalDownload` (rx), `totalUpload` (tx) and
`latestHandshake` in epoch milliseconds. Counters are cumulative for the session; `latestHandshake`
is `0` until the first handshake completes.

How each platform sources them:

| Platform | Mechanism | Wire format |
| --- | --- | --- |
| Android | `Backend.getStatistics(tunnel)` | JSON |
| iOS / macOS | `sendProviderMessage` to the extension, answered by `wgGetConfig` | UAPI text |
| Windows | `WireGuardGetConfiguration` on the WireGuardNT adapter | UAPI text |

UAPI text is parsed in Dart by `TunnelStatistics.fromUapi`, shared by both platforms that use it,
including the seconds + nanoseconds handshake fields. Notes worth knowing:

- **Contract.** `null` means there was nothing to read — no tunnel, or not connected. A read that
  *fails* is reported rather than folded into that same `null`: Android and Windows throw a
  `PlatformException` carrying the reason, while Apple platforms return `null` and log it through
  `Logger.main`. A malformed payload throws a `FormatException`. A platform with no implementation
  at all throws `MissingPluginException`, so a poller can stop permanently instead of retrying
  forever.
- **Wrap the call.** Because a failed read throws on Android and Windows, a polling loop needs a
  `catch`. Folding failures into `null` is what once hid a total loss of the Android and Windows
  counters: an unreadable tunnel was indistinguishable from an idle one.
- **Cost.** On Apple platforms each call is an IPC round-trip that wakes the network extension; on
  Windows it opens the adapter and reads its configuration. Poll no faster than you need, and stop
  when disconnected.
- **Windows has no UAPI socket.** The bundled tunnel service is built on the WireGuardNT driver,
  which replaced wireguard-go and its `get=1` pipe. The counters come from the driver instead and
  are rendered as UAPI text so one Dart parser still covers every platform.
- **Windows elevation.** Opening the adapter needs the same elevation `connect()` already
  requires.

## Switching server in place

`switchServer(cfg:)` gives a connected tunnel a new wg-quick configuration without taking the
interface down. It is meant for a location change that lands on another server: the routes stay up,
so traffic is held back for a moment instead of leaving by the device's own address.

```dart
final switched = await wireguard.switchServer(cfg: newConfig);
if (!switched) {
  // Not supported here: fall back to disconnect + connect.
}
```

- **Result.** `true` once the new server has answered a handshake. `false` where the tunnel cannot
  be moved in place: no tunnel is connected, Linux, an Apple extension built against a WireGuardKit
  older than 0.7.0, or on Android and Windows a new configuration whose `[Interface]` differs from
  the running one.
  A move that was tried and failed throws — a `PlatformException`, or a `TimeoutException` when the
  move and the handshake take longer than `timeout` (20 s by default). The tunnel may then carry
  nothing, so disconnect or connect again.
- **One at a time.** A second `switchServer` while one is still waiting for its handshake throws a
  `StateError`, from any `WireguardDart` instance: the next handshake would answer both.
- **What changes.** On Apple platforms the extension replaces the WireGuard peers and leaves the
  routes as they are, so nothing goes around the tunnel during the switch. The system network
  settings are applied again only when the new configuration changes the addresses, DNS or MTU;
  that takes the routes away for a moment (0.2 s measured on macOS), and puts the same routes back.
  The status stays `connected` either way.
- **Windows.** The plugin replaces the peers on the WireGuardNT adapter with
  `WireGuardSetConfiguration`. The tunnel service, the adapter and its addresses, DNS and routes
  are not touched, and the driver finds its own way to the new server past the tunnel's routes.
  Only the `[Peer]` is applied, which is why a configuration with another `[Interface]` answers
  `false`. Addresses are compared as addresses, so `10.0.0.2` and `10.0.0.2/32` are the same; DNS
  servers are compared in order. The endpoint has to be an IP address. A tunnel an earlier run of
  the app left connected is picked up by `setupTunnel`, from the configuration file its service was
  started with, so it can be moved and read after the app restarts.
- **Android.** The plugin hands the new peers to the running wireguard-go device
  (`GoBackend.setPeers`, which the stock library lacks: it takes the tunnel down and up again for
  any change). The VPN interface Android gave the app, its routes, DNS and the sockets the
  `VpnService` protects stay as they are. As on Windows, only the `[Peer]` is applied, so a
  configuration with another `[Interface]` answers `false`; DNS servers and search domains are
  compared in order.
- **Routes.** They stay those of the configuration the tunnel was started with. An address only
  the new configuration leaves out of `AllowedIPs` still enters the tunnel and is dropped there;
  one only the old configuration left out stays outside the tunnel.
- **Handshake.** WireGuard starts a handshake when it has something to send. A configuration with
  `PersistentKeepalive` starts one as soon as it is applied; without it the first outgoing packet
  does.
- **Counters.** The byte counters in `getTunnelStatistics` belong to the peer, so they start again
  from zero with the new server.
- **Not saved.** The configuration lives in the running extension only, as it does for `connect`.
  On Windows it lives in the driver, while the tunnel service keeps the configuration it was
  started with. The service sets that one again when the adapter is reinitialised (disabled and
  enabled, for instance), which puts the first server back.

## API reference

| Method | Purpose |
| --- | --- |
| `nativeInit()` | Per-process native setup; on Windows also disables the conflicting `RemoteAccess` service |
| `generateKeyPair()` | Returns a `KeyPair` (`publicKey`, `privateKey`) |
| `setupTunnel({bundleId, tunnelName, win32ServiceName})` | Creates or loads the platform tunnel configuration |
| `connect({cfg})` | Starts the tunnel from a wg-quick style configuration |
| `switchServer({cfg, timeout})` | Moves a connected tunnel to another server without taking it down |
| `disconnect()` | Stops the tunnel |
| `status()` | One-shot `ConnectionStatus` |
| `statusStream()` | Distinct `ConnectionStatus` updates |
| `checkTunnelConfiguration({bundleId, tunnelName})` | Whether a tunnel configuration already exists |
| `removeTunnelConfiguration({bundleId, tunnelName})` | Deletes the tunnel configuration |
| `getTunnelStatistics()` | Live byte counters and last handshake |
| `checkNotificationPermission()` | Android notification permission state |
| `requestNotificationPermission()` | Prompts for the Android notification permission |
| `openAppNotificationSettings()` | Opens the system notification settings |

`ConnectionStatus` is one of `connecting`, `connected`, `disconnecting`, `disconnected`, `unknown`
(the fallback for anything unrecognised). On Apple platforms a tunnel stays `connected` while it
takes new network settings during `switchServer` (`NEVPNStatus.reasserting`).

## Development

All commands go through [FVM](https://fvm.app) so they use the pinned SDK. The `Makefile` wraps
the common ones:

```bash
make init      # flutter pub get
make generate  # build_runner (mockito mocks) + dart format
make analyze   # flutter analyze
make test      # flutter test
make check     # format + analyze + test, as CI runs it
```

The Dart test suite covers the platform-interface contract, the method-channel dispatch (including
which errors are swallowed and which propagate), the UAPI parser, and the models. Swift has no test
target, so Swift changes are verified by building `example/`:

```bash
cd example && flutter build ios --simulator --debug   # compiles the darwin plugin
cd example && flutter build windows --debug           # compiles the Windows plugin and its tests
```

The Android plugin has JVM unit tests for the switch rule (`android/src/test`). `make
test-android` builds the example first, which also writes the Gradle wrapper, and needs JDK 17:

```bash
make test-android    # or, once built: cd example/android && ./gradlew :wireguard_dart:testDebugUnitTest
```

`tool/android_switch_check/run.sh` checks the Android switch end to end on a running emulator:
it starts two WireGuard gateways on the development machine, connects the example app to one,
switches to the other in place, then disconnects and connects for comparison. Meanwhile the app
sends UDP probes that reach a listener on the machine only when they leave outside the tunnel,
and the script fails if one does while the tunnel is up or switching. `HOLD_B=3s` makes the second
gateway slow to answer, so the switch has to wait for a handshake; `MODE=release` builds with R8.

The Windows build of `example/` also builds `wireguard_dart_test.exe`, a gtest runner for the peer
swap: reading the `[Peer]` of a configuration, what is handed to the driver, and reading back the
tunnel a service is running. Run it from the
plugin's build directory, or with `ctest`.

CI runs `pub get`, codegen and the test suite on every PR, plus the Android build with its Kotlin
tests and the Windows build with its tests, installing the SDK from `.fvmrc` so it matches the
exact pin in `pubspec.yaml`.

## Releasing

- Open a PR with the proposed changes:
  - Add `[major]` to the title for breaking changes
  - Add `[minor]` for new features
  - Otherwise it is a patch release — add nothing
- Once checks pass and the PR is approved, merge it
- Update `CHANGELOG.md` and tag the release manually (semantic-release from the title is disabled)
