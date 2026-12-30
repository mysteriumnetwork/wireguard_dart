# Changelog

## Unreleased

- windows: split tunneling. `ExcludedApplications` and `IncludedApplications` in the `[Interface]` section name programs that skip the tunnel, or that alone use it. It needs Windows 11 24H2 or Windows Server 2025 and no driver
- windows: a tunnel with `DNS` looks up names with those servers only, whatever is in `AllowedIPs`. Before, only one with a `/0` there did. Names that only a server in the local network knows are not found meanwhile, and none while the tunnel has no connection
- windows: `statusStream()` reports an error `SERVICE_FAILED` with the service's exit code before `disconnected` if the tunnel service stopped by itself; the stream goes on after it. Listen with an `onError`
- windows: the first `connect()` on a machine no longer fails now and then with Windows error 1053. The tunnel service gave up when Windows refused it the event log
- windows: `connect()` recreates the tunnel service when Windows still lists it but its registry key is gone, instead of failing with `Failed to re-configure the service (2)` on every attempt until a reboot
- windows: the status observer lets go of a service when it is deleted, and starting it again after it stopped by itself no longer aborts the app
- windows: `connect()` restarts a tunnel service that is still running, starting or stopping, instead of failing with Windows error 1056 (`ERROR_SERVICE_ALREADY_RUNNING`), so the new configuration takes effect; the stop gets about 4 seconds, and is not sent with less than 0.5 seconds left
- windows: `disconnect()` while the tunnel is still starting takes it down, instead of failing with Windows error 1052 or 1061 and letting it come up
- windows: a service that stops by itself just before it is told to counts as stopped, instead of failing with Windows error 1061 or 1062
- windows: service control errors carry their message instead of `unknown`, and the failed call's Windows error code once
- windows: service control errors from `nativeInit()`, `status()` and the service setup in `connect()` have the code `SERVICE_EXCEPTION` and the text as the message, as the others from `connect()` and `disconnect()` do; the text was the code before
- windows: a stop that times out reports `Service still stopping when the wait timed out` with Windows error 1460 (`ERROR_TIMEOUT`) instead of `Disconnect timed out`
- windows: the description in an error is sent as UTF-8, so on a Windows in a language such as Russian the error reaches Dart as a `PlatformException` instead of a `FormatException`
- android: a VPN consent result answers `setupTunnel()` once; a second result, from a second dialog or from the one `connect()` opens, crashed the app with `IllegalStateException: Reply already submitted`
- android: `setupTunnel()` fails with `err_setup_tunnel` instead of never answering when its consent dialog cannot be opened, no activity is attached, or the activity is detached during the dialog, a configuration change included; one called while a dialog is open fails the same way instead of opening a second, and leaves the waiting call's tunnel as it is
- android: `setupTunnel()` completes when consent is already granted; it never answered before. Notification permission results still arrive after the activity is recreated for a configuration change

## [0.6.1](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.6.0) (2024-02-12)

- android/darwin: Fix first connect failing

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.6.0...0.6.1)

## [0.6.0](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.6.0) (2024-02-05)

- android: Update API to match darwin implementation
- windows: Implement connection status streaming via event channel
- windows: minor fixes

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.5.0...0.6.0)

## [0.5.0](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.5.0) (2024-01-18)

- darwin: Fix connection status streaming. Two available methods are `.status()` and `.statusStream()`
- `.status()` now returns an unwrapped status instead of a map
- Add a required `tunnelName` option in addition to `bundleId`

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.5...0.5.0)

## [0.4.5](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.5) (2023-08-04)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.4...0.4.5)

**Merged pull requests:**

- 10 tunnel status [\#30](https://github.com/mysteriumnetwork/wireguard_dart/pull/30) ([tadaskay](https://github.com/tadaskay))

## [0.4.4](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.4) (2023-07-21)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.3...0.4.4)

**Merged pull requests:**

- Windows wireguard service support [\#29](https://github.com/mysteriumnetwork/wireguard_dart/pull/29) ([tadaskay](https://github.com/tadaskay))

## [0.4.3](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.3) (2023-07-11)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.2...0.4.3)

**Merged pull requests:**

- Setup cmake; generate keypair on windows \[minor\] [\#27](https://github.com/mysteriumnetwork/wireguard_dart/pull/27) ([tadaskay](https://github.com/tadaskay))

## [0.4.2](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.2) (2023-06-14)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.1...0.4.2)

**Merged pull requests:**

- Android bugs fixes and improvements [\#26](https://github.com/mysteriumnetwork/wireguard_dart/pull/26) ([KristijanMitrik](https://github.com/KristijanMitrik))

## [0.4.1](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.1) (2023-06-13)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.4.0...0.4.1)

**Merged pull requests:**

- Document min android version [\#24](https://github.com/mysteriumnetwork/wireguard_dart/pull/24) ([tadaskay](https://github.com/tadaskay))
- Fix action cache flutter [\#15](https://github.com/mysteriumnetwork/wireguard_dart/pull/15) ([KristijanMitrik](https://github.com/KristijanMitrik))
- Update action [\#14](https://github.com/mysteriumnetwork/wireguard_dart/pull/14) ([KristijanMitrik](https://github.com/KristijanMitrik))
- Fix release action [\#13](https://github.com/mysteriumnetwork/wireguard_dart/pull/13) ([KristijanMitrik](https://github.com/KristijanMitrik))
- Android network extension [\#12](https://github.com/mysteriumnetwork/wireguard_dart/pull/12) ([KristijanMitrik](https://github.com/KristijanMitrik))
- Test [\#8](https://github.com/mysteriumnetwork/wireguard_dart/pull/8) ([tadaskay](https://github.com/tadaskay))
- Test [\#7](https://github.com/mysteriumnetwork/wireguard_dart/pull/7) ([tadaskay](https://github.com/tadaskay))
- Rewrite using pull\_request\_target [\#6](https://github.com/mysteriumnetwork/wireguard_dart/pull/6) ([tadaskay](https://github.com/tadaskay))
- Remove comments [\#5](https://github.com/mysteriumnetwork/wireguard_dart/pull/5) ([tadaskay](https://github.com/tadaskay))
- Setup automated release w/ changelog [\#4](https://github.com/mysteriumnetwork/wireguard_dart/pull/4) ([tadaskay](https://github.com/tadaskay))

## [0.4.0](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.4.0) (2023-03-29)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.3.1...0.4.0)

**Merged pull requests:**

- Fix generate key method [\#3](https://github.com/mysteriumnetwork/wireguard_dart/pull/3) ([KristijanMitrik](https://github.com/KristijanMitrik))

## [0.3.1](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.3.1) (2023-03-28)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.3.0...0.3.1)

**Merged pull requests:**

- Fetch WireGuardKit from cocoapods trunk [\#2](https://github.com/mysteriumnetwork/wireguard_dart/pull/2) ([tadaskay](https://github.com/tadaskay))

## [0.3.0](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.3.0) (2023-03-28)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/0.2.0...0.3.0)

**Merged pull requests:**

- Generate private key [\#1](https://github.com/mysteriumnetwork/wireguard_dart/pull/1) ([tadaskay](https://github.com/tadaskay))

## [0.2.0](https://github.com/mysteriumnetwork/wireguard_dart/tree/0.2.0) (2023-03-28)

[Full Changelog](https://github.com/mysteriumnetwork/wireguard_dart/compare/5d119fbd55a82c3a776bcc39e0bf58a78a881c51...0.2.0)



\* *This Changelog was automatically generated by [github_changelog_generator](https://github.com/github-changelog-generator/github-changelog-generator)*
