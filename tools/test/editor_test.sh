#!/bin/sh
# The editor: on, place props, change prop, select, turn, move (LB held), delete, off.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2; shot ed_on
pad stick R 0 -0.6 400; sleep 0.5            # look down a little more
pad press A; sleep 1                         # a cone at the cursor
pad press RIGHT; pad press RIGHT
pad stick L 0.6 0 500; pad press A; sleep 1  # a step right: the next prop
shot ed_placed
$EL list
pad press X; sleep 0.5                       # select the one at the cursor
pad press UP; pad press UP; sleep 1          # turn it 30 degrees
pad press LB 2200 & sleep 0.3; pad stick L 0 1 1200; wait   # move it ahead
sleep 0.3; shot ed_moved
$EL list
pad press Y; sleep 1                         # delete the selection
$EL list
pad press B; sleep 2; shot ed_off
$EL status
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "editor\|FAULT\|FROZEN\|crash" | tail -15
