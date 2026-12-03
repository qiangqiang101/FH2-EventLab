#!/bin/sh
# The route creator as FH5's: drive, X places a checkpoint (stick slides it, RT widens it, A confirms), drive on, Menu
# ROUTE OPTIONS > PLACE FINISH LINE > YES, SAVE ROUTE (A: the name, typed), ROUTE CREATION COMPLETE > CREATE EVENT,
# the event page, EVENT SETTINGS, then B out. Pictures C:/tmp/el/rt_*.png; the log at the end.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
look() { sh tools/test/look.sh "$@"; }
pad() { python tools/test/pad.py "$@" >/dev/null; }
key() { $PS tools/test/input.ps1 key "$1" >/dev/null; sleep 0.2; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 8
$EL goto ${X:-3500} ${Z:--4500} >/dev/null; sleep 12
$EL route >/dev/null; sleep 2
look rt_1
pad drive 0.6 0 5000; sleep 5.5
look X:1500 rt_2
look stick:L:1:0:1200 trig:RT:1:1200 rt_3
look A:1000 rt_4
pad drive 0.6 0 6000; sleep 6.5
look START:1500 rt_5
look A:1500 rt_6
look A:2500 rt_7
look A:2500 rt_8
for k in 0x54 0x45 0x53 0x54 0x20 0x52 0x55 0x4E; do key $k; done   # TEST RUN
key 0x0D; sleep 2.5
look rt_9
look A:2500 rt_10
look DOWN:400 DOWN:400 DOWN:400 A:1500 rt_11
look RIGHT:800 RIGHT:3000 rt_12
look B:1500 rt_13
look B:2000 rt_14
grep "\[EventLab\]" $LOG | grep -i "route\|dialog\|env:" | tail -20 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
