#!/bin/sh
# World models as props: copy a festival floodlight (model 7205, at 6163 -5873 near the festival's start), put the
# copy ahead of the car, and drive into it: the car should stop at it (it collides through EventLab's triangles).
# PICK="x y z" and MODEL=<track>:<number> pick another. Screenshots in C:/tmp/el (wm_*).
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 8
$EL clear >/dev/null
$EL wm pick ${PICK:-6163.0 121.0 -5872.8}; sleep 2
grep "\[EventLab\] wm:" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -3 | cut -c1-170
$EL place model:${MODEL:-542:7205} >/dev/null; sleep 3; shot wm_placed
$EL wm
$EL status | head -1 | cut -c1-100
pad drive 0.5 0 4000 &
for i in 1 2 3 4 5 6 7 8; do sleep 0.5; $EL status | head -1 | cut -c25-60; done
wait
shot wm_hit
grep "FAULT in" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -1 | cut -c1-150
