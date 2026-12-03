#!/bin/sh
# Loose ends: MORE OPTIONS' rows; two hay bales selected (their markers); ROUTE OPTIONS > VIEW MAP; a prefab from the
# hub's PREFABS held in the Blueprint Builder. Pictures C:/tmp/el/fc_*.png.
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
look BACK:1500 fc_1
look B:800 A:1200 stick:L:0.6:0:500 fc_x
pad reset
look Y:1000 stick:L:-0.5:0:500 fc_y
pad reset
look A:1200 RS:1000 hold:A:2500 fc_2
look fc_3
look B:1000 DOWN:400 A:2500 fc_4
$EL route >/dev/null; sleep 2
look START:1200 DOWN:400 DOWN:400 A:3000 fc_5
look B:1500 B:2500 fc_6
grep "\[EventLab\]" $LOG | grep -i "editor:\|route:\|sphere" | tail -8 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
