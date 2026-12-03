#!/bin/sh
# The EventLab hub: restart the game, open Pause > COMMUNITY > EVENTLAB, screenshot it, and walk its tiles.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
pad() { python tools/test/pad.py "$@" >/dev/null; sleep 0.6; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
pad press START; sleep 2
for i in 1 2 3 4 5 6 7; do pad press RB; done   # HOME -> COMMUNITY
sleep 1; shot community
pad press RIGHT; pad press RIGHT; pad press DOWN  # DESIGNS -> PHOTO GALLERY -> VINYL GROUPS -> EVENTLAB
pad press A; sleep 2; shot hub
pad press RIGHT; shot hub_myevents
build/tools/fh2mod.exe EventLab clear >/dev/null
pad press A; sleep 1.5; shot myevents_box      # the saved layouts
pad press A; sleep 1.5                         # the first one
pad press B; sleep 1; pad press B; sleep 1; pad press START; sleep 3
build/tools/fh2mod.exe EventLab status
shot driving_with_layout
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "ForzaHub tile\|\[EventLab\] hub\|couldn't be shown\|refused" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -5
