#!/bin/sh
# Racing a route: record a short sprint in route mode, back up to before its start, race it to the finish.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL route >/dev/null; sleep 1.5
pad drive 0.5 0 1500; pad press UP; sleep 0.3
pad drive 0.5 0 1500; sleep 0.3; pad press RIGHT; sleep 7     # finished: point to point
pad hold B 1 400; pad hold LT 0.6 4500; sleep 2; shot rc_backed   # stop, reverse past the start
$EL race >/dev/null; sleep 1; shot rc_armed
pad drive 0.5 0 2500; shot rc_running
pad drive 0.5 0 3000; sleep 0.5; shot rc_done
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "race\|route:\|FAULT\|crash" | tail -8
f=$(ls -t D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/layouts/route-*.json | head -1); grep '"best"' "$f"
