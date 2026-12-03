#!/bin/sh
# Snapping: a line of fences, then a copy of one.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
INI=D:/Games/FH2/azimuth-windows/fh2-mods/EventLab.ini
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sed -i 's/^Prop=.*/Prop=GEN_OBJ_Fencing_Basic_Wooden/' $INI
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2
pad stick L -1 0 700; sleep 0.5       # fly left a little
pad press A; sleep 0.5                # the first fence
pad press LS; pad press LS            # snap: grid, then line
pad stick L 1 0 1600; sleep 0.5       # fly right
pad press A; sleep 5                  # fences along the line: do they stand?
shot snap_line
$EL list | head -20
pad press X; sleep 0.3                # the fence at the cursor
pad press BACK; sleep 2               # a copy, 2 m to the right
shot snap_copy
$EL list | tail -3
pad press B; sleep 2
pad drive 0.6 0 4000                  # drive into them
sleep 3; shot snap_hit
$EL list | head -12
sed -i 's/^Prop=.*/Prop=GEN_OBJ_TrafficCone_Medium/' $INI
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "editor:\|FAULT\|crash" | tail -8
