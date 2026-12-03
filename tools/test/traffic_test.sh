#!/bin/sh
# No traffic while creating: parked on a road (X, Z) in free roam with traffic passing, then CREATE ROUTE (the traffic
# cleared, none loaded), then route mode cancelled (B, A) and the traffic back. Pictures of each, and the log.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 10
$EL goto ${X:-3500} ${Z:--4500} >/dev/null; sleep 15
for i in 1 2 3; do sleep 10; shot tr_before$i; done
$EL route >/dev/null; sleep 3
for i in 1 2 3; do shot tr_create$i; sleep 10; done
pad press LEFT; sleep 2; shot tr_cancel; pad press A; sleep 3
for i in 1 2 3; do sleep 10; shot tr_after$i; done
grep "\[EventLab\]" $LOG | grep -i "traffic\|ai: \|drivatars\|route" | tail -8 | cut -c1-150
grep "\[TrafficDensity\]" $LOG | tail -4 | cut -c1-150
grep "FAULT in" $LOG | tail -1 | cut -c1-150
