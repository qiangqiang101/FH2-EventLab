#!/bin/sh
# The event page end to end, on the festival's straight (5920, -5942): a short sprint made (a checkpoint, ROUTE OPTIONS >
# PLACE FINISH LINE), named, CREATE EVENT; CUSTOM FLYER (PHOTO, A, back to the page); TEST DRIVE (back to the start,
# driven through); then MY EVENTS' Edit Event (fh2mod command) and PUBLISH. Pictures C:/tmp/el/ev_*.png.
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
$EL goto 5920 -5942 >/dev/null; sleep 14
$EL route >/dev/null; sleep 2
pad drive 0.4 0 2500; sleep 3
look X:1200 stick:L:1:0:700 ev_1
pad reset; sleep 1.2
look ev_2
look A:800 ev_3
pad drive 0.4 0 3000; sleep 3.5
look START:1200 A:1200 A:2500 ev_4
look A:2500 ev_5
for k in 0x50 0x4C 0x41 0x5A 0x41; do key $k; done; key 0x0D; sleep 2.5   # PLAZA
look A:2500 ev_6
look DOWN:400 DOWN:400 DOWN:400 DOWN:400 A:4000 ev_7
look A:4000 ev_8
look DOWN:500 A:4000 ev_9
grep "\[EventLab\]" $LOG | grep -i "route:\|race:\|editor: \(on\|off\|PHOTO\)" | tail -12 | cut -c1-160
grep "FAULT in" $LOG | tail -1 | cut -c1-150
