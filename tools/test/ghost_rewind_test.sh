#!/bin/sh
# Held objects and rewinding, on the festival's straight (5920, -5942): the Blueprint Builder holding a flag (it shows
# at the crosshair and stays there), then CREATE ROUTE: X shows the checkpoint's two flags while it's moved; driving
# on, Y (the game's rewind) back: the line and the checkpoint after are erased. Pictures C:/tmp/el/gr_*.png.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto 5920 -5942 >/dev/null; sleep 14
$EL select GEN_OBJ_Flag_Sail_Green >/dev/null; $EL editor >/dev/null; sleep 3
look gr_1
look stick:L:0:1:800 gr_2
pad reset
$EL status | tail -1
look B:1000 B:1200 DOWN:400 A:2500 gr_3
$EL route >/dev/null; sleep 2
pad drive 0.4 0 2500; sleep 3
look X:1200 gr_4
look stick:L:1:0:800 trig:RT:1:800 gr_5
pad reset
look A:1000 gr_6
pad drive 0.4 0 5000; sleep 5.5
look gr_7
look Y:2500 Y:2500 Y:2500 gr_8
look A:4000 gr_9
grep "\[EventLab\]" $LOG | grep -i "route:\|ghost" | tail -8 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
