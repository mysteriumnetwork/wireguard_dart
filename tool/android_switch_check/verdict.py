"""Reads one run of the Android switch check and says whether the switch was in place.

Usage: verdict.py <run directory>     (gateways.log and logcat.txt, as run.sh leaves them)
"""

import collections
import json
import re
import sys
from pathlib import Path

# Phases in which the tunnel is up, so the host must hear no probe.
PROTECTED = ["up-a", "switching", "up-b", "up-again"]


def main(run: Path) -> int:
    heard = collections.Counter()
    for line in (run / "gateways.log").read_text().splitlines():
        probe = re.search(r" PROBE phase=(\S+) kind=(\S+) seq=", line)
        if probe:
            heard[probe.group(1), probe.group(2)] += 1

    logcat = (run / "logcat.txt").read_text(errors="replace").splitlines()
    driver = []
    for line in logcat:
        entry = re.search(r"flutter\s*:\s*E2E (\S+) (.*)$", line)
        if entry:
            driver.append((entry.group(1), entry.group(2)))

    sent = {}
    outcome = None
    tunnels = []
    during_switch = []
    switching = False
    failure = None
    for _, text in driver:
        if text.startswith("sent "):
            sent = json.loads(text[5:])
        elif text.startswith("switchServer "):
            outcome = text[len("switchServer "):]
            switching = False
        elif text.startswith("tun "):
            tunnels.append(text[4:])
        elif text == "phase switching":
            switching = True
        elif text.startswith("failed: "):
            failure = text
        elif switching and text.startswith(("status ", "inner ")):
            during_switch.append(text)

    # What the library itself logged while the driver was switching.
    backend_during_switch = []
    switching = False
    for line in logcat:
        if "E2E" in line and "phase switching" in line:
            switching = True
        elif "E2E" in line and " switchServer " in line:
            switching = False
        elif switching and re.search(r"Bringing tunnel|Device closed|Attaching to interface", line):
            backend_during_switch.append(line.split(": ", 1)[-1])

    print("driver timeline:")
    for at, text in driver:
        print(f"  {at}  {text}")

    print("\nprobes the host heard, of those sent (outside the tunnel = heard):")
    for phase in ["pre", "connecting", "up-a", "switching", "up-b", "reconnecting", "up-again", "post"]:
        if phase not in sent and not any(p == phase for p, _ in heard):
            continue
        new, old = heard[phase, "new"], heard[phase, "old"]
        print(f"  {phase:<13} sent {sent.get(phase, 0):>4}   heard new-socket {new:>4}  old-socket {old:>4}")

    checks = []

    def check(name, ok, detail=""):
        checks.append(ok)
        print(f"  {'PASS' if ok else 'FAIL'}  {name}{'  (' + detail + ')' if detail else ''}")

    print("\nchecks:")
    check("the driver finished", bool(driver) and driver[-1][1] == "DONE" and failure is None, failure or "")
    check("the probe is heard outside the tunnel (control)", heard["pre", "new"] > 0 and heard["pre", "old"] > 0)
    check("switchServer moved the tunnel in place", outcome is not None and outcome.startswith("true "), str(outcome))
    leaked = {p: heard[p, "new"] + heard[p, "old"] for p in PROTECTED if heard[p, "new"] + heard[p, "old"]}
    check("no probe left outside the tunnel while it was up or switching", not leaked, str(leaked) if leaked else "")
    check("probes were sent while switching", sent.get("switching", 0) > 0, f"{sent.get('switching', 0)} sent")
    # The driver logs "unreadable (...)" when it cannot list interfaces: no evidence either way.
    readable = [t for t in tunnels[:2] if t and not t.startswith("unreadable")]
    same_tun = len(readable) == 2 and readable[0] == readable[1]
    check("same tunnel interface before and after the switch", same_tun, " -> ".join(tunnels[:2]))
    check("no status change while switching", not [t for t in during_switch if t.startswith("status ")],
          ", ".join(during_switch))
    check("the library did not take the tunnel down while switching", not backend_during_switch,
          "; ".join(backend_during_switch))

    gap = heard["reconnecting", "new"] + heard["reconnecting", "old"]
    print(f"\nfor comparison, disconnect + connect let {gap} of {sent.get('reconnecting', 0)} probes out.")
    print("\nVERDICT:", "PASS" if all(checks) else "FAIL")
    return 0 if all(checks) else 1


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1])))
