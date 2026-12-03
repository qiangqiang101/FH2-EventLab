#!/bin/sh
# Research: triangles of EventLab's own in the world's collision queries. Logs a few of the game's triangle records,
# makes a test ramp (two triangles, 10 m long, 2 m up) 8 m ahead of the car, then drives over it while logging the
# car's height. Screenshots in C:/tmp/el (rp_*).
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 8
$EL wm tris >/dev/null; pad drive 0.3 0 800; sleep 1
$EL wm ramp >/dev/null; sleep 1; shot rp_before
$EL status | head -1 | cut -c1-90
pad drive 0.7 0 3500 &
for i in 1 2 3 4 5 6 7 8 9 10 11 12; do sleep 0.3; $EL status | head -1 | cut -c25-75; done
wait
shot rp_after
grep "\[EventLab\] wm:\|  tri " D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -20 | cut -c1-260
