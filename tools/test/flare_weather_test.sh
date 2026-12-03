#!/bin/sh
# Checkpoint types and weather: CREATE ROUTE at the festival's straight, a checkpoint, then ROUTE OPTIONS > CHECKPOINT
# TYPE > BLUE FLARE (and FLAG); then the Blueprint Builder's MORE OPTIONS > WEATHER > Storm, and B (it goes back).
# Pictures C:/tmp/el/fw_*.png.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto 5920 -5942 >/dev/null; sleep 14
$EL route >/dev/null; sleep 2
pad drive 0.3 0 2000; sleep 2.5
look X:1500 A:1500 fw_1
pad drive -0.4 0 1500; sleep 2
look START:1200 DOWN:500 A:1200 DOWN:500 DOWN:500 A:3500 fw_2
look START:1200 DOWN:500 A:1200 A:3500 fw_3
look START:1200 DOWN:500 A:1200 DOWN:500 A:2500 fw_4
look BACK:3000 BACK:1500 UP:400 A:400 hold:RIGHT:200 fw_5
look RIGHT:600 RIGHT:600 RIGHT:600 RIGHT:6000 fw_6
look B:1500 fw_7
grep "\[EventLab\]" $LOG | grep -i "env:\|smoke" | tail -8 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
