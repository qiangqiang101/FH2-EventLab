#!/bin/sh
# A layout loaded for a race goes when the race is over: race a saved layout (loaded by the race command, as MY
# EVENTS' Race it), quit it with D-pad left, and the layout's props, gate flags and smoke are gone.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 5
$EL race ${LAYOUT:-route-20261203-0123} >/dev/null; sleep 4; shot ul_armed
$EL status | head -1
pad press LEFT; sleep 4; shot ul_after
$EL status | head -1
grep "\[EventLab\] \(race:\|world: the race\)" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -3 | cut -c1-160
