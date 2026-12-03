#!/bin/sh
# The game's own race on an EventLab route, started as MY EVENTS > Full race with Drivatars does it: armed, then the
# free-roam race-to-race switch started with stock race 201 under EventLab's route. No race of the save's, no input.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 10
$EL load ${LAYOUT:-route-20261203-0123} >/dev/null
$EL gamerace >/dev/null; sleep 1
$EL gamerace go >/dev/null; sleep 8; shot fr_1_loading
sleep 20; shot fr_2_grid

$EL status | head -1
pad drive 0.7 0 3000; shot fr_3_drive
grep "gamerace" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -v "player's car" | tail -5 | cut -c1-160
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "FAULT\|crash" | grep -v "crash marker\|crash reports" | tail -3
