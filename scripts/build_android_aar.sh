#!/usr/bin/env bash
#
# Builds the WireGuard tunnel library the Android plugin uses, FROM SOURCE, and stages it into
# android/localmaven/.
#
# Why this exists: the published library (com.wireguard.android:tunnel) takes the tunnel down and
# brings it up again to change a peer. The patch beside this script adds GoBackend.setPeers(), which
# swaps the peers of the running tunnel, so a server switch keeps the VPN interface up. See
# android/localmaven/PROVENANCE.md.
#
# Prerequisites (build host):
#   - Android SDK (ANDROID_HOME or ~/Library/Android/sdk); the Android Gradle plugin fetches the
#     NDK and CMake it wants if they are missing
#   - JDK 17, git, curl, make, patch
#   - macOS only: python3 (stands in for flock, which the library's Makefile calls)
#
# Usage:
#   scripts/build_android_aar.sh [<aar-version>]
#   e.g. scripts/build_android_aar.sh 1.0.20260102-myst
#
# After it runs: update the coordinate in android/build.gradle and the SHA-256 in
# android/localmaven/PROVENANCE.md (the script prints both).
set -euo pipefail

# --- Config (keep in sync with PROVENANCE.md) ---------------------------------------------------
WG_TAG="1.0.20260102"
AAR_VERSION="${1:-${WG_TAG}-myst}"
GROUP_PATH="network/mysterium/wireguard/tunnel"

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PATCH="${REPO_ROOT}/scripts/wireguard-android-mysterium-${WG_TAG}.patch"
BUILD_DIR="${BUILD_DIR:-/tmp/wireguard-android-aar-build}"
SRC="${BUILD_DIR}/src"
SHIMS="${BUILD_DIR}/shims"
OUT_DIR="${REPO_ROOT}/android/localmaven/${GROUP_PATH}/${AAR_VERSION}"

echo "==> wireguard_dart WireGuard tunnel AAR build"
echo "    tag=${WG_TAG}  version=${AAR_VERSION}"

# --- Prerequisite checks ------------------------------------------------------------------------
for tool in git curl make patch; do
  command -v "$tool" >/dev/null || { echo "ERROR: $tool not found"; exit 1; }
done
[ -f "$PATCH" ] || { echo "ERROR: patch not found: $PATCH"; exit 1; }
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
[ -d "$SDK" ] || { echo "ERROR: Android SDK not found at $SDK (set ANDROID_HOME)"; exit 1; }
if [ -z "${JAVA_HOME:-}" ] && [ -x /usr/libexec/java_home ]; then
  JAVA_HOME="$(/usr/libexec/java_home -v 17)" && export JAVA_HOME
fi

# --- Stand-ins for the two GNU tools the library's Makefile calls -------------------------------
# It guards its Go download with `flock <file> -c <command>` and checks it with
# `echo "<hash>  <file>" | sha256sum -c`. macOS has no flock, and its sha256sum cannot read the
# list from standard input. Both stand-ins do the real thing: the lock is held, the hash is checked.
rm -rf "$SHIMS"
mkdir -p "$SHIMS"
if ! command -v flock >/dev/null; then
  command -v python3 >/dev/null || { echo "ERROR: flock not found, and no python3 to stand in"; exit 1; }
  cat >"$SHIMS/flock" <<'SHIM'
#!/usr/bin/env python3
import fcntl
import subprocess
import sys

if len(sys.argv) != 4 or sys.argv[2] != "-c":
    sys.exit("usage: flock <file> -c <command>")
with open(sys.argv[1], "a") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    sys.exit(subprocess.call(["/bin/sh", "-c", sys.argv[3]]))
SHIM
  chmod +x "$SHIMS/flock"
fi
# The hash is that of empty input.
EMPTY_SHA256="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
if ! echo "${EMPTY_SHA256}  /dev/null" | sha256sum -c >/dev/null 2>&1; then
  cat >"$SHIMS/sha256sum" <<'SHIM'
#!/bin/sh
exec shasum -a 256 "$@"
SHIM
  chmod +x "$SHIMS/sha256sum"
fi
export PATH="${SHIMS}:${PATH}"

# --- Clone pinned source + submodules -----------------------------------------------------------
rm -rf "$SRC"
mkdir -p "$BUILD_DIR"
echo "==> Cloning WireGuard/wireguard-android@${WG_TAG} + submodules (shallow)…"
git clone --depth 1 --branch "$WG_TAG" --recurse-submodules --shallow-submodules \
  https://github.com/WireGuard/wireguard-android.git "$SRC"
echo "    commit:     $(git -C "$SRC" rev-parse HEAD)"
git -C "$SRC" submodule status | sed 's/^/    submodule: /'

# --- Apply the Mysterium patch ------------------------------------------------------------------
echo "==> Applying patch…"
git -C "$SRC" apply "$PATCH"
echo "sdk.dir=${SDK}" >"$SRC/local.properties"

# --- Build ---------------------------------------------------------------------------------------
# --no-daemon: a running daemon would keep the PATH it was started with, without the stand-ins.
echo "==> Testing and building :tunnel (downloads Go on the first run)…"
( cd "$SRC" && ./gradlew --no-daemon :tunnel:testReleaseUnitTest :tunnel:assembleRelease --console=plain )
AAR_SRC="$SRC/tunnel/build/outputs/aar/tunnel-release.aar"
[ -f "$AAR_SRC" ] || { echo "ERROR: AAR not produced at $AAR_SRC"; exit 1; }

# --- Verify --------------------------------------------------------------------------------------
echo "==> Verifying AAR…"
CHECK="${BUILD_DIR}/check"
rm -rf "$CHECK"
mkdir -p "$CHECK"
unzip -q "$AAR_SRC" -d "$CHECK"
for abi in arm64-v8a armeabi-v7a x86 x86_64; do
  for lib in libwg-go.so libwg.so libwg-quick.so; do
    [ -f "$CHECK/jni/${abi}/${lib}" ] || { echo "ERROR: missing ${abi}/${lib}"; exit 1; }
  done
  # -a: the library is binary. Counted, not -q, which dies of SIGPIPE under pipefail.
  [ "$(grep -a -c "Java_com_wireguard_android_backend_GoBackend_wgSetConfig" "$CHECK/jni/${abi}/libwg-go.so")" -gt 0 ] \
    || { echo "ERROR: ${abi}/libwg-go.so has no wgSetConfig"; exit 1; }
done
unzip -q "$CHECK/classes.jar" -d "$CHECK/classes"
[ "$(grep -a -c "setPeers" "$CHECK/classes/com/wireguard/android/backend/GoBackend.class")" -gt 0 ] \
  || { echo "ERROR: GoBackend has no setPeers"; exit 1; }
echo "    ABIs present, wgSetConfig exported in each, GoBackend.setPeers present."

# --- Stage into localmaven -----------------------------------------------------------------------
echo "==> Staging into ${OUT_DIR}"
mkdir -p "$OUT_DIR"
cp "$AAR_SRC" "${OUT_DIR}/tunnel-${AAR_VERSION}.aar"
# The dependencies are the ones the upstream build declares (tunnel/build.gradle.kts).
cat >"${OUT_DIR}/tunnel-${AAR_VERSION}.pom" <<POM
<?xml version="1.0" encoding="UTF-8"?>
<project xmlns="http://maven.apache.org/POM/4.0.0"
         xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"
         xsi:schemaLocation="http://maven.apache.org/POM/4.0.0 http://maven.apache.org/xsd/maven-4.0.0.xsd">
    <modelVersion>4.0.0</modelVersion>
    <groupId>network.mysterium.wireguard</groupId>
    <artifactId>tunnel</artifactId>
    <version>${AAR_VERSION}</version>
    <packaging>aar</packaging>
    <description>WireGuard tunnel library (built from source, ${WG_TAG}, with GoBackend.setPeers). See PROVENANCE.md.</description>
    <licenses>
        <license>
            <name>The Apache Software License, Version 2.0</name>
            <url>http://www.apache.org/licenses/LICENSE-2.0.txt</url>
        </license>
    </licenses>
    <dependencies>
        <dependency>
            <groupId>androidx.annotation</groupId>
            <artifactId>annotation</artifactId>
            <version>1.9.1</version>
            <scope>runtime</scope>
        </dependency>
        <dependency>
            <groupId>androidx.collection</groupId>
            <artifactId>collection</artifactId>
            <version>1.5.0</version>
            <scope>runtime</scope>
        </dependency>
    </dependencies>
</project>
POM

SHA="$(shasum -a 256 "${OUT_DIR}/tunnel-${AAR_VERSION}.aar" | awk '{print $1}')"
echo ""
echo "==> DONE."
echo "    AAR:    android/localmaven/${GROUP_PATH}/${AAR_VERSION}/tunnel-${AAR_VERSION}.aar"
echo "    SHA256: ${SHA}"
echo ""
echo "    Next: set the coordinate in android/build.gradle to"
echo "      implementation \"network.mysterium.wireguard:tunnel:${AAR_VERSION}\""
echo "    and update the SHA-256 + version in android/localmaven/PROVENANCE.md."
