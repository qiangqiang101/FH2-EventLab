#!/bin/sh
# The Blueprint Builder's actions at the festival's straight: a hay bale from the library placed; A on it picks it up
# (Edit), B puts it back; Y clones it (held), A places the clone; X deletes the one under the crosshair; L3 orbit
# camera and its stick; RB through the library's tabs. Pictures C:/tmp/el/bt_*.png and the layout's list.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto 5920 -5942 >/dev/null; sleep 14
$EL clear >/dev/null
$EL select GEN_OBJ_Haybale_Square >/dev/null; $EL editor >/dev/null; sleep 3
look A:1500 bt_1
$EL list | head -3
look A:1200 bt_2
$EL list | head -3
look B:1500 bt_3
$EL list | head -3
look Y:1200 stick:L:0.6:0:700 bt_4
pad reset
look A:1500 bt_5
$EL list | head -4
look X:1500 bt_6
$EL list | head -4
look LS:1500 bt_7
look stick:R:0.6:0:1200 bt_8
pad reset
look START:1200 RB:800 RB:800 RB:800 bt_9
look B:1000 B:1200 DOWN:400 A:2500 bt_10
grep "\[EventLab\]" $LOG | grep -i "editor:" | tail -8 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
