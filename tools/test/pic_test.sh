#!/bin/sh
# Pictures of layouts in the hub: take pictures of the view for the first two layouts (as saving one does), then open
# MY EVENTS: their pictures should be there. Screenshots C:/tmp/el/pc_*.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; sleep 0.7; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
open_myevents() {
    pad press START; sleep 2
    for i in 1 2 3 4 5 6 7; do pad press RB; done
    pad press RIGHT; pad press RIGHT; pad press DOWN; pad press A; sleep 2
    pad press RIGHT; pad press A; sleep 2.5
}
[ "$1" = "--running" ] || sh tools/test/start_game.sh >/dev/null 2>&1 || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 3; shot pc_view
$EL pic layouts ${A:-event-20261202-1711}; sleep 2
pad drive 0.5 0.4 2500; sleep 1
$EL pic layouts ${B:-racetest}; sleep 2
grep "pictures:" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -4 | cut -c1-150
open_myevents; shot pc_first
pad press RIGHT; sleep 1.5; shot pc_second
pad press B; pad press B; pad press B; sleep 2
