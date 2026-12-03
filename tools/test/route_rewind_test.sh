#!/bin/sh
# Route creator: a checkpoint placed (ghost flags while it's moved), driving on, then the game's rewind (Y, Rewind
# farther, A resume): the line and the checkpoint after the point rewound to are erased. Then View: the Blueprint
# Builder, B: RESUME ROUTE, YES. Pictures C:/tmp/el/rw_*.png; the log at the end.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto ${X:-3500} ${Z:--4500} >/dev/null; sleep 12
$EL route >/dev/null; sleep 2
pad drive 0.5 0 3000; sleep 3.5
look X:1200 stick:L:1:0:900 rw_1
look A:800 rw_2
pad drive 0.5 0 4000; sleep 4.5
look X:1000 A:800 rw_3
pad drive 0.5 0 3000; sleep 3.5
look rw_4
look Y:2500 Y:2500 rw_5
look A:4000 rw_6
look BACK:3000 rw_7
look B:1500 rw_8
look A:3000 rw_9
grep "\[EventLab\]" $LOG | grep -i "route:\|dialog\|editor: o" | tail -14 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
