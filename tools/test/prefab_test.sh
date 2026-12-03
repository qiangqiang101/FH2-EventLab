#!/bin/sh
# Prefabs: two props selected and saved (RB + View), deleted, then the prefab put down elsewhere.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2
pad press A; sleep 0.5; pad press X                     # a cone, selected
pad stick L 1 0 400; sleep 0.5
pad press RIGHT; pad press A; sleep 0.5; pad press X    # the next prop, selected too
$EL list
python tools/test/pad.py press RB 900 >/dev/null & sleep 0.3; pad press BACK; wait   # RB + View: save the prefab
sleep 0.5; pad press Y; sleep 1                         # delete the two
$EL list
P=$($EL prefabs | tail -1); echo "prefab: $P"
pad press B; sleep 1.5
$EL select "prefab:$P" >/dev/null
$EL editor >/dev/null; sleep 2
pad stick L 0 1 800; sleep 0.5
pad press A; sleep 2                                    # the prefab, at the cursor
shot prefab_placed
$EL list
pad press B; sleep 1
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "prefab\|FAULT\|crash" | tail -5
