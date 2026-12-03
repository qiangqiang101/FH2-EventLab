#!/bin/sh
# A sprint as the full race (HORIZON SOLO): record a point to point route in route mode (two stretches and a
# checkpoint), keep the suggested name (A), then start it as MY EVENTS' Full race does: event options (A), car (A),
# the race's menu, the race. With Extra Options' Show All Events off in its settings, EventLab switches it on only
# while the race is set up. Screenshots in C:/tmp/el (sf_*).
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 8
$EL clear >/dev/null
$EL route >/dev/null; sleep 1.5
pad drive 0.6 0 4500; pad press UP; sleep 0.3
pad drive 0.6 0 4500; sleep 0.3; pad press RIGHT; sleep 2; shot sf_name
pad press A; sleep 5
$EL status | head -1
$EL gamerace >/dev/null; sleep 1
$EL gamerace go >/dev/null; sleep 20; shot sf_options
pad press A; sleep 12; shot sf_cars
pad press A; sleep 45; shot sf_menu
pad press A; sleep 14; shot sf_race1
pad drive 0.7 0 5000; shot sf_race2
grep "gamerace\|route: \|world: " D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -v "player's car" | tail -12 | cut -c1-170
grep "EVENTS:" D:/Games/FH2/azimuth-windows/FH2_ExtraOptions.log | tail -4 | cut -c1-120
grep "FAULT in" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -1 | cut -c1-150
