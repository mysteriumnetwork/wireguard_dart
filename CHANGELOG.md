# Changelog

## Unreleased

- `switchServer(cfg:, timeout:)` moves a connected tunnel to another server without taking it down: `true` once the new server has answered a handshake, `false` where the tunnel cannot be moved in place (connect again), and it throws when the move fails or takes longer than `timeout` (20 s by default); a second call while one waits for its handshake throws a `StateError`. See "Switching server in place" in the README
- android/darwin/windows: only the peer is replaced; the routes stay those of the configuration the tunnel was started with
- android/windows: `switchServer` answers `false` when the new configuration's `[Interface]` differs from the running one
- darwin: the switch needs WireGuardKit 0.7.0 in the tunnel extension; an older extension answers nothing, which reads as `false`. The network settings are applied again only when the addresses, DNS or MTU change
- darwin: `NEVPNStatus.reasserting` reports as `connected` instead of `unknown`
- android: the WireGuard library is built from source with `GoBackend.setPeers` added and ships in `android/localmaven`; apps must add that directory as a Maven repository (README, "Android")
- windows: the switch replaces the peer on the running WireGuardNT adapter; the tunnel service keeps the configuration it was started with and sets it again when the adapter is reinitialised, which puts the first server back
- windows: `setupTunnel` picks up a tunnel an earlier run of the app left connected, from the configuration file its service was started with, so `switchServer` can move it and `getTunnelStatistics` reads it; before, they answered `false` and `null` until the next `connect`
- linux: `switchServer` answers `false`
- windows: `connect()` restarts a tunnel service that is still running, starting or stopping, instead of failing with Windows error 1056 (`ERROR_SERVICE_ALREADY_RUNNING`), so the new configuration takes effect; the stop gets about 4 seconds, and is not sent with less than 0.5 seconds left
- windows: a service that stops by itself just before it is told to counts as stopped, instead of failing with Windows error 1061 or 1062
- windows: service control errors carry their message instead of `unknown`, and the failed call's Windows error code once
- windows: service control errors from `nativeInit()`, `status()` and the service setup in `connect()` have the code `SERVICE_EXCEPTION` and the text as the message, as the others from `connect()` and `disconnect()` do; the text was the code before
- windows: a stop that times out reports `Service still stopping when the wait timed out` with Windows error 1460 (`ERROR_TIMEOUT`) instead of `Disconnect timed out`
- windows: the description in an error is sent as UTF-8, so on a Windows in a language such as Russian the error reaches Dart as a `PlatformException` instead of a `FormatException`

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
