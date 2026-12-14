#!/usr/bin/env bash
#
# Android check of the WireGuard server switch, on an emulator that is already running.
#
# Starts two local WireGuard gateways and a leak listener on this machine, builds the example app
# with example/lib/switch_check_main.dart as its entry point, runs it, and prints a verdict from
# the logs (verdict.py). The driver connects to gateway a, switches to gateway b in place, then
# disconnects and connects for comparison, while it sends UDP probes that only the listener on
# this machine hears, and only when they leave outside the tunnel.
#
# Needs: adb, JDK 17, go, python3, and the example's Gradle wrapper and local.properties, which
# the first `flutter build apk` in example/ writes.
#
# Usage: run.sh            (SERIAL=<adb serial> to override;
#                           HOLD_B=3s makes gateway b ignore the first handshakes for that long;
#                           MODE=release builds with R8, as an app ships)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PLUGIN="$(cd "$HERE/../.." && pwd)"
SDK="${ANDROID_HOME:-$HOME/Library/Android/sdk}"
ADB="$SDK/platform-tools/adb"
SERIAL="${SERIAL:-emulator-5554}"
MODE="${MODE:-debug}"
VARIANT="$(tr '[:lower:]' '[:upper:]' <<<"${MODE:0:1}")${MODE:1}"
APP="network.mysterium.wireguard_dart_example"
RUN="$HERE/runs/$(date +%Y%m%d-%H%M%S)"

mkdir -p "$RUN" "$HERE/build"
echo "==> run directory: $RUN"

"$ADB" -s "$SERIAL" get-state >/dev/null || { echo "ERROR: no device $SERIAL"; exit 1; }

echo "==> gateways"
(cd "$HERE/gateways" && go build -o "$HERE/build/gateways" .)
"$HERE/build/gateways" -out "$RUN" -hold-b "${HOLD_B:-0}" >"$RUN/gateways.log" 2>&1 &
GATEWAYS=$!
cleanup() {
  kill "$GATEWAYS" 2>/dev/null || true
  # The configs hold the keys of this run only; no reason to keep them.
  rm -f "$RUN/client-a.conf" "$RUN/client-b.conf"
}
trap cleanup EXIT
for _ in $(seq 1 50); do
  grep -q READY "$RUN/gateways.log" && break
  sleep 0.2
done
grep -q READY "$RUN/gateways.log" || { echo "ERROR: gateways did not start"; cat "$RUN/gateways.log"; exit 1; }

echo "==> example app with the driver"
# Through Gradle, not `flutter build apk`: the Flutter tool picks its own JDK, which can be newer
# than the example's Gradle runs on. Each define is base64 once more, as the Flutter tool passes them.
define() { printf '%s=%s' "$1" "$(base64 <"$2" | tr -d '\n')" | base64 | tr -d '\n'; }
(
  cd "$PLUGIN/example/android"
  JAVA_HOME="${JAVA_HOME:-$(/usr/libexec/java_home -v 17)}" ./gradlew "assemble${VARIANT}" --console=plain \
    -Ptarget=lib/switch_check_main.dart -Ptarget-platform=android-arm64 \
    -Pdart-defines="$(define E2E_CFG_A "$RUN/client-a.conf"),$(define E2E_CFG_B "$RUN/client-b.conf")"
) >"$RUN/build.log" 2>&1 || { echo "ERROR: build failed, see $RUN/build.log"; tail -30 "$RUN/build.log"; exit 1; }

echo "==> install and authorise"
"$ADB" -s "$SERIAL" install -r "$PLUGIN/example/build/app/outputs/flutter-apk/app-${MODE}.apk" >"$RUN/install.log" 2>&1
"$ADB" -s "$SERIAL" shell am force-stop "$APP"
# The VPN consent and the notification permission, without their dialogs.
"$ADB" -s "$SERIAL" shell appops set "$APP" ACTIVATE_VPN allow
"$ADB" -s "$SERIAL" shell pm grant "$APP" android.permission.POST_NOTIFICATIONS
"$ADB" -s "$SERIAL" logcat -c

echo "==> run"
"$ADB" -s "$SERIAL" shell am start -n "$APP/.MainActivity" >/dev/null
for _ in $(seq 1 120); do
  "$ADB" -s "$SERIAL" logcat -d -s flutter 2>/dev/null | grep -q "E2E .* DONE" && break
  sleep 1
done
"$ADB" -s "$SERIAL" logcat -d >"$RUN/logcat.txt" 2>&1
"$ADB" -s "$SERIAL" shell am force-stop "$APP"
kill "$GATEWAYS" 2>/dev/null || true

echo "==> verdict"
python3 -I "$HERE/verdict.py" "$RUN"
