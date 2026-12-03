#!/bin/sh
# Placing a checkpoint as FH5's: X pulls the camera back, the gate spans the road (measured), cones across it while it
# moves (no flares until it's placed), the help bar names the stick and triggers; it can't be wider than the road or
# narrower than a car. Then ROUTE OPTIONS (its transition, caught mid-way, and tilted), QUIT: the world is left as it
# was. At (X, Z) (default the festival's straight). Pictures C:/tmp/el/gt_*.png and the log.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto ${X:-5920} ${Z:--5942} >/dev/null; sleep 14
$EL clear >/dev/null
$EL route >/dev/null; sleep 2
pad drive 0.4 0 2000; sleep 2.5
look X:2000 gt_1
look trig:LT:1:4000 gt_2
look stick:L:1:0:2500 gt_3
look trig:RT:1:4000 gt_4
pad reset
look A:2500 gt_5
$EL place GEN_OBJ_Haybale_Square >/dev/null; sleep 1
pad press START; sleep 0.12; look gt_6
look gt_7
look UP:600 A:400 gt_8
sleep 1; look gt_9
look A:2500 gt_10
$EL status | head -1
grep "\[EventLab\]" $LOG | grep -i "route:\|view only\|world:" | tail -8 | cut -c1-170
grep "FAULT in" $LOG | tail -1 | cut -c1-150
