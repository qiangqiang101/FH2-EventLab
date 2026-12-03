#!/bin/sh
# A world model copy far from its original, after a restart: its model isn't loaded there until EventLab loads it from
# the original's zone. Copies the festival hall (placement 8150, model 7073), saves a layout with the copy in the hills
# (3654 -4497), restarts the game, goes to the hills, loads the layout: the copy should be drawn. Screenshots
# C:/tmp/el/wf_*.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
if [ "$1" != "--second" ]; then
    rm -f D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/models/542-7073.json
    sh tools/test/start_game.sh >/dev/null 2>&1 || exit 1
    sleep 10
    $EL clear >/dev/null
    $EL wm copy 8150 >/dev/null; sleep 2
    grep "\[EventLab\] wm: pick" $LOG | tail -1 | cut -c1-150
    $EL wm put model:542:7073 3654.4 228.6 -4497.5 140 >/dev/null
    $EL save wm-far-test
fi
sh tools/test/start_game.sh >/dev/null 2>&1 || exit 1
sleep 8
$EL goto 3500 -4500 >/dev/null; sleep 25
$EL wm model 7073 >/dev/null
$EL load wm-far-test; sleep 12
shot wf_far
grep "\[EventLab\] wm:" $LOG | tail -6 | cut -c1-150
grep "FAULT in" $LOG | tail -1 | cut -c1-150
