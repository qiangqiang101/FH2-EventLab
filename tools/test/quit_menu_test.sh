#!/bin/sh
# From the hub's CREATE ROUTE (the menus close by themselves) at the festival's straight: a checkpoint (its flares
# moved, then placed), ROUTE OPTIONS walked down (a row's focus caught mid-way), QUIT > YES; afterwards no flares,
# flags, traffic or Drivatars left behind, and no crash. Pictures C:/tmp/el/qm_*.png.
cd "$(dirname "$0")/../.."
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto 5920 -5942 >/dev/null; sleep 14
pad press START; sleep 2
for i in 1 2 3 4 5 6 7; do pad press RB; sleep 0.6; done
for b in RIGHT RIGHT DOWN; do pad press $b; sleep 0.6; done
pad press A; sleep 2.5                 # EVENTLAB
look RIGHT:700 RIGHT:700 qm_0           # to CREATE ROUTE
look A:4000 qm_1                        # the menus close, route mode starts
pad drive 0.4 0 2000; sleep 2.5
look X:1500 trig:LT:1:1500 stick:L:-1:0:1200 qm_2
pad reset
look A:2500 qm_3
look START:1200 qm_4
pad press DOWN; sleep 0.1; look qm_5
sleep 0.6; look qm_6
look UP:600 DOWN:300 DOWN:300 DOWN:300 DOWN:300 DOWN:800 A:1500 qm_7   # to QUIT (six rows: no CHECKPOINT TYPE)
look A:5000 qm_8
sleep 5; look qm_9
grep "\[EventLab\]" $LOG | grep -i "world:\|route: \(off\|started\)\|cleared\|are back" | tail -5 | cut -c1-150
tasklist | grep -qi azimuth && echo "game running" || echo "GAME GONE"
grep "FAULT in\|FROZEN" $LOG | tail -1 | cut -c1-150
