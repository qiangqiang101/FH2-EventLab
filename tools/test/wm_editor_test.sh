#!/bin/sh
# World models in the editor: L3 copies the world object at the cursor, A puts the copy down (a step to the side).
# Screenshots in C:/tmp/el (we_*).
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 6
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2
pad stick L 0 -1 1500; pad stick R 0 -0.3 300; sleep 0.5; shot we_aim
pad press LS; sleep 2; shot we_copied
grep "\[EventLab\] wm:" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -3 | cut -c1-170
pad stick L -1 0 1500; sleep 0.5          # fly to the side
pad press A; sleep 2; shot we_placed
$EL list
pad press B; sleep 2
grep "FAULT in" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -1 | cut -c1-150
