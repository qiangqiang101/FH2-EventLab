#!/bin/sh
# The solo race (HORIZON SOLO) on an EventLab route: armed and started as MY EVENTS > Full race does it, then A on EVENT
# OPTIONS, A on the car screen, the race. Needs Extra Options (Show All Events) and [Race] Solo=1 while it's tested.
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
$EL gamerace go >/dev/null; sleep 20; shot so_options
pad press A; sleep 12; shot so_cars
pad press A; sleep 45; shot so_race
$EL status | head -1
grep "EVENTS:" D:/Games/FH2/azimuth-windows/FH2_ExtraOptions.log | tail -6 | cut -c1-140
grep "gamerace" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -v "player's car" | tail -4 | cut -c1-150
grep "FAULT in" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -1 | cut -c1-150
