#!/bin/sh
# Layouts: place a row of props, save, clear, load; knock one over, drive away and check it's put back.
cd "$(dirname "$0")/../.."
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
INI=D:/Games/FH2/azimuth-windows/fh2-mods/EventLab.ini
grep -q "^\[Props\]" $INI || printf '
[Props]
ResetRadius=80
' >> $INI
sed -i 's/^ResetRadius=.*/ResetRadius=12/' $INI           # short, so the test can drive past it
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL catalog cone
$EL place GEN_OBJ_TrafficCone_Medium; sleep 0.3
pad drive 0.3 0 700; pad hold LT 1 500      # a few metres on
$EL place GEN_OBJ_Barrier_Wooden; sleep 0.3
pad drive 0.3 0 700; pad hold LT 1 500
$EL place GEN_OBJ_Haybale_Square; sleep 0.5
pad hold LT 1 1500                          # back up to see them
sleep 1
$EL status; shot placed
$EL save test1
$EL clear; sleep 1; $EL status; shot cleared
$EL load test1; sleep 1; $EL status; shot loaded
$EL list
pad drive 0.4 0 2500 &                      # into them
sleep 1.5; shot hit; wait
$EL list
pad hold LT 1 4000                          # reverse away, past 12 m
sleep 2
$EL list
sed -i 's/^ResetRadius=.*/ResetRadius=80/' $INI
$EL layouts
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "\[EventLab\]" $LOG | grep -v "command: \|MODS row\|hotkey " | tail -25
