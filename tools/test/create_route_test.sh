#!/bin/sh
# CREATE ROUTE in the hub: back on the road, the editor starts.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
pad() { python tools/test/pad.py "$@" >/dev/null; sleep 0.7; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
pad press START; sleep 2
for i in 1 2 3 4 5 6 7; do pad press RB; done
pad press RIGHT; pad press RIGHT; pad press DOWN
python tools/test/pad.py press A >/dev/null; sleep 0.05; shot cr_opening; sleep 2
pad press RIGHT; pad press DOWN; shot cr_hub          # MY EVENTS, then CREATE ROUTE under it
pad press A; sleep 1.5; shot cr_box
pad press A; sleep 1                        # OK
pad press B; pad press B; sleep 3; shot cr_editor   # back to the road
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "hub\|editor:\|refus" | tail -5
