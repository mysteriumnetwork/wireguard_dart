# Provenance — `tunnel-1.0.20260102-myst.aar`

The WireGuard tunnel library the Android plugin uses. It is the upstream
`com.wireguard.android:tunnel` at the same tag, **built from source** with one addition; this file
is the audit trail.

## Artifact
- **File:** `android/localmaven/network/mysterium/wireguard/tunnel/1.0.20260102-myst/tunnel-1.0.20260102-myst.aar`
- **Coordinate:** `network.mysterium.wireguard:tunnel:1.0.20260102-myst`
- **Size:** ~5.8 MB
- **SHA-256:** `88fe588097c0d8fd59d4960b50dd19e792e87cb5093a383bdcc950c78c530940`
- **Gradle task:** `:tunnel:assembleRelease` (after `:tunnel:testReleaseUnitTest`)

## Modification vs upstream 1.0.20260102
`scripts/wireguard-android-mysterium-1.0.20260102.patch`, the only change:
- **`GoBackend.setPeers(tunnel, peers)`** replaces the peers of the running tunnel. Upstream can
  only change a configuration through `setState`, which takes the tunnel down and brings it up
  again, closing the VPN interface in between. `setPeers` sends `replace_peers=true` and the new
  peers to the running wireguard-go device, and nothing else: a private key would reset the
  device's sessions, and a listen port would reopen the sockets `VpnService.protect` was called on.
  The VPN interface, its addresses, routes and DNS are not touched.
- the native side of it: `wgSetConfig` in `tunnel/tools/libwg-go/api-android.go` (calls
  `device.IpcSet` on the tunnel's device, returns 0 or the UAPI error code) and its JNI binding in
  `jni.c`.
- two `BackendException.Reason` values, `TUNNEL_NOT_RUNNING` and `GO_SET_CONFIG_ERROR_CODE`.
- unit tests for the string sent to the device (`GoBackendTest`).

No other source, native, crypto or manifest change. The Go toolchain is the one upstream's
Makefile downloads and verifies (Go 1.24.3 with upstream's runtime patch); wireguard-go is the
version upstream pins in `go.mod`.

## Source
- **Upstream:** `WireGuard/wireguard-android` (mirror of `git.zx2c4.com/wireguard-android`)
- **Tag:** `1.0.20260102` (commit `09b75c2bd37f749e2a8c85876394854113c74be7`)
- **Submodules (pinned by the tag):**
  | Submodule | Commit |
  |---|---|
  | `tunnel/tools/elf-cleaner` (termux/termux-elf-cleaner) | `7efc05090675ec6161b7def862728086a26c3b1f` |
  | `tunnel/tools/wireguard-tools` (git.zx2c4.com/wireguard-tools) | `e2ecaaa739144997ccff89d6ad6ec81698ea6ced` |

## Build environment
- **Host:** macOS (Apple Silicon)
- **JDK:** 17, **Gradle:** 9.1.0 (upstream wrapper), **AGP:** 8.13.2
- **NDK / CMake:** as the Android Gradle plugin selects them (NDK 27.0.12077973, CMake 3.22.1)

## Verified at build time
- Native libraries (`libwg-go.so`, `libwg.so`, `libwg-quick.so`) for all 4 ABIs: `arm64-v8a`,
  `armeabi-v7a`, `x86`, `x86_64`.
- `Java_com_wireguard_android_backend_GoBackend_wgSetConfig` exported from each `libwg-go.so`;
  `GoBackend.setPeers` in `classes.jar`.
- 16 KB page-size aligned (`LOAD` segment `Align 0x4000`).
- The manifest is identical to the published upstream AAR's.

## How to reproduce
```
scripts/build_android_aar.sh            # clones the tag, applies the patch, tests, builds, stages
```
