#!/bin/sh
# The hub's four screens: EVENT BLUEPRINTS, MY EVENTS, PREFABS, FIND PREFABS.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
pad() { python tools/test/pad.py "$@" >/dev/null; sleep 0.7; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
grep "\[EventLab\].*\(hub\|refus\|XAML\|page\)" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -5
$PS tools/test/input.ps1 focus >/dev/null
pad press START; sleep 2
for i in 1 2 3 4 5 6 7; do pad press RB; done
pad press RIGHT; pad press RIGHT; pad press DOWN
pad press A; sleep 2; shot v0_hub
pad press A; sleep 1.5; shot v1_blueprints                                   # EVENT BLUEPRINTS
pad press RIGHT; shot v1_blueprints2
pad press B; pad press RIGHT; pad press A; sleep 1.5                         # MY EVENTS
pad press RIGHT; sleep 2; shot v2_myevents                                   # its second layout
pad press B; pad press RIGHT; pad press A; sleep 3; shot v3_prefabs          # PREFABS (fewer items)
pad press B; pad press DOWN; pad press A; sleep 3; shot v4_find              # FIND PREFABS
pad press B; sleep 2; shot v0_back
pad press B; sleep 1; pad press B; sleep 2                                   # back to the road
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "\[EventLab\]\|\[MODS\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "hub\|refus\|couldn't be shown\|crash" | tail -8
