#!/bin/sh
# Drivatars on a route (prototype): the AI drivers seen, then the nearest given the loaded route; where they go.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 15
$EL load ${LAYOUT:-route-20261202-2011} >/dev/null
$EL ai status >/dev/null; sleep 1
$EL ai ${COUNT:-3} ${PROFILE:--1} >/dev/null; sleep 1
for i in 1 2 3 4 5 6 7 8; do sleep 8; $EL ai status >/dev/null; done
sleep 1
grep "\[EventLab\]" $LOG | grep -A40 "ai:" | grep -v "MODS row\|hotkey\|command:" | tail -60
grep "\[EventLab\]" $LOG | grep -i "FAULT\|crash" | tail -3
