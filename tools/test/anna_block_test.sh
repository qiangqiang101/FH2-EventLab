#!/bin/sh
# FH2 ANNA blocked while creating a route: hidden, D-pad down doesn't open it; back after.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 2; shot anna_before
$EL route >/dev/null; sleep 2; shot anna_blocked
pad press DOWN 200; sleep 1; shot anna_dpad_down
pad press LEFT 200; sleep 4; shot anna_after
grep "ANNA blocked\|ANNA no longer\|creating \|FH2 ANNA\].*\(menu\|open\)" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -8
