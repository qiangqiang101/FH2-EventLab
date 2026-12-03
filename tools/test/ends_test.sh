#!/bin/sh
# ENDS snapping: a wire fence, then two more against its end: three in a line, the same way round.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL select ${PROP:-FRA_OBJ_WireFence} >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; pad stick L 0 1 700; sleep 1
pad press A; sleep 1                                              # the first
pad press DOWN; pad press DOWN; pad press RIGHT; pad press RIGHT; pad press RIGHT; sleep 0.5   # SNAP: Ends
pad stick L 0 0.6 250; sleep 0.8                                   # the cursor a little past its middle
pad press A; sleep 1; pad press A; sleep 1.5                       # two more against its end (the second against the first's)
shot ends
$EL list
pad press B; sleep 1
