#!/bin/sh
# Props asleep: they stand still, and a car still knocks them over.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null; sleep 1
$EL place GEN_OBJ_TrafficCone_Medium >/dev/null; sleep 0.3
$EL place GEN_OBJ_Barrier_Wooden >/dev/null; sleep 3
shot hit_before
$EL list
pad drive 0.5 0 3000 &
sleep 1.6; shot hit_during; wait
sleep 2
$EL list
