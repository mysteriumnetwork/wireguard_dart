# wireguard_dart

A Flutter plugin to set up and control a VPN connection over a [WireGuard](https://www.wireguard.com/) tunnel.

It embeds [WireGuard's own implementation for each OS](https://www.wireguard.com/embedding/) —
WireGuardKit on Apple platforms, `com.wireguard.android:tunnel` on Android, and the official
`tunnel.dll` service on Windows — so a host app needs no additional VPN dependency.

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/Flutter-3.44.7-02569B?logo=flutter&logoColor=white" alt="Flutter 3.44.7">
  <img src="https://img.shields.io/badge/platforms-Android%20%7C%20iOS%20%7C%20macOS%20%7C%20Windows-8A2BE2" alt="Platforms">
</p>

## Platform support

| | Android | iOS | macOS | Windows | Linux |
| --- | --- | --- | --- | --- | --- |
| **Minimum version** | API 24 | 15.0 | 12.0 | 10 | — |
| **Engine** | `com.wireguard.android:tunnel` | WireGuardKit | WireGuardKit | `tunnel.dll` + `wireguard.dll` | — |
| Connect / disconnect | ✅ | ✅ | ✅ | ✅ | ❌ |
| Status stream | ✅ | ✅ | ✅ | ✅ | ❌ |
| Key generation | ✅ | ✅ | ✅ | ✅ | ❌ |
| Tunnel configuration check / removal | ✅ | ✅ | ✅ | ✅ | ❌ |
| Tunnel statistics | ✅ | ✅ | ✅ | ✅ | ❌ |
| Split tunneling by app | ✅ | ❌ | ❌ | ✅ from Windows 11 24H2 | ❌ |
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

// Watch the tunnel state. On Windows an error says why a tunnel stopped by itself.
wireguard.statusStream().listen(
  (status) => print('tunnel: $status'),
  onError: (Object error) => print('tunnel failed: $error'),
);

// Connect with a wg-quick style configuration.
await wireguard.connect(cfg: wgQuickConfig);

// Live counters (see "Tunnel statistics" below).
final stats = await wireguard.getTunnelStatistics();
print('rx=${stats?.totalDownload} tx=${stats?.totalUpload}');

await wireguard.disconnect();
```

## Platform setup

### Android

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

Forwarding `handleAppMessage` is **required for tunnel statistics** — that is the channel the
plugin queries.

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

A service that is still starting refuses a stop, and its tunnel comes up. So `disconnect()` repeats
the stop until the service takes it, for up to 15 seconds, and blocks the platform thread meanwhile.
After that it fails with `Service still starting and refused the stop`. The tunnel can still come up
then, so call it again. This can happen while an `Endpoint` is a name and DNS does not answer.

A running service keeps the configuration it was started with, so `connect()` first stops a tunnel
service that is still running, starting or stopping, then starts it with the new configuration.
`connect()` blocks the platform thread meanwhile, so this stop gets about 4 seconds, and a refused one
is repeated until about 3.3. If that is not enough, `connect()` fails with a `SERVICE_EXCEPTION` that
names the reason:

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

If the configuration has `DNS`, Windows looks up names with those servers only while the tunnel is up,
for all programs. See [wireguard_svc](https://github.com/mysteriumnetwork/wireguard_svc#names).

## Split tunneling

A tunnel can be for some apps only. One of two keys in the `[Interface]` section of the
configuration says which; having both is an error:

| Key | The listed apps | All other apps |
| --- | --- | --- |
| `ExcludedApplications` | skip the tunnel | use it |
| `IncludedApplications` | use the tunnel | skip it |

```
[Interface]
PrivateKey = ...
Address = 10.99.0.2/32
DNS = 10.99.0.1
ExcludedApplications = com.example.bank, com.example.tv
```

- **Android** takes package names.
- **Windows** takes the full paths of programs. A path with a `*` at its end covers all that begin
  so, as in `C:\Program Files\Mozilla Firefox\*`. In a path, `,` is written `%2C`, `#` is `%23` and `%`
  is `%25`; `Uri.encodeComponent` takes care of all of that. It needs Windows 11 24H2 or Windows
  Server 2025. Where the service cannot do it, it stops again right after `connect()`, and
  `statusStream()` reports `SERVICE_FAILED` with the service's own error 100.
  [wireguard_svc](https://github.com/mysteriumnetwork/wireguard_svc#split-tunneling) has the details:
  what the listed programs can still reach, how names are looked up, and which entries it refuses.
- **iOS and macOS** refuse a configuration with one of the keys.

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

## API reference

| Method | Purpose |
| --- | --- |
| `nativeInit()` | Per-process native setup; on Windows also disables the conflicting `RemoteAccess` service |
| `generateKeyPair()` | Returns a `KeyPair` (`publicKey`, `privateKey`) |
| `setupTunnel({bundleId, tunnelName, win32ServiceName})` | Creates or loads the platform tunnel configuration |
| `connect({cfg})` | Starts the tunnel from a wg-quick style configuration |
| `disconnect()` | Stops the tunnel |
| `status()` | One-shot `ConnectionStatus` |
| `statusStream()` | Distinct `ConnectionStatus` updates. On Windows also an error `SERVICE_FAILED`, before `disconnected`, if the tunnel service stopped by itself; the stream goes on after it |
| `checkTunnelConfiguration({bundleId, tunnelName})` | Whether a tunnel configuration already exists |
| `removeTunnelConfiguration({bundleId, tunnelName})` | Deletes the tunnel configuration |
| `getTunnelStatistics()` | Live byte counters and last handshake |
| `checkNotificationPermission()` | Android notification permission state |
| `requestNotificationPermission()` | Prompts for the Android notification permission |
| `openAppNotificationSettings()` | Opens the system notification settings |

`ConnectionStatus` is one of `connecting`, `connected`, `disconnecting`, `disconnected`, `unknown`
(the fallback for anything unrecognised).

## Development

All commands go through [FVM](https://fvm.app) so they use the pinned SDK. The `Makefile` wraps
the common ones:

```bash
make init      # flutter pub get
make generate  # build_runner (mockito mocks) + dart format
make analyze   # flutter analyze
make test      # flutter test
make check     # format + analyze + test
```

The Dart test suite covers the platform-interface contract, the method-channel dispatch (including
which errors are swallowed and which propagate), the UAPI parser, and the models. The native code is
compiled and tested through `example/`:

```bash
cd example && flutter build ios --simulator --debug      # compiles the darwin plugin
cd example && flutter build windows --debug              # compiles the Windows plugin
cd example && flutter test integration_test -d windows   # runs it, in an elevated shell
```

The last one starts a real tunnel service. The Kotlin tests are in `android/src/test`, the Swift ones
in `example/ios/RunnerTests` and `example/macos/RunnerTests`.

CI runs all of these tests on every PR, installing the SDK from `.fvmrc` so it matches the exact pin
in `pubspec.yaml`.

`windows/lib/wireguard_svc` has the tunnel service as an executable. The file `SOURCE` beside it says
what it is built from and how; CI builds it again and compares.

## Releasing

- Open a PR with the proposed changes:
  - Add `[major]` to the title for breaking changes
  - Add `[minor]` for new features
  - Otherwise it is a patch release — add nothing
- Once checks pass and the PR is approved, merge it
- Update `CHANGELOG.md` and tag the release manually (semantic-release from the title is disabled)
