#!/bin/sh
# Checkpoint smoke and gate width: start a route, place checkpoints, widen the last, look back at them.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL route >/dev/null; sleep 2
pad drive 0.5 0 2500; pad press UP; sleep 1
pad press LB; sleep 0.5; pad press LB; sleep 1; shot sm_wide
pad drive 0.5 0 2500; pad press UP; sleep 1
pad hold LT 1 3500; sleep 1.5; shot sm_back
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "smoke\|route\|FAULT\|crash" | tail -10
