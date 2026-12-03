#!/bin/sh
# Solid props: the editor's TYPE row set to Solid, a hay bale placed ahead of the car, driven into: it stays put.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null; sleep 1
$EL select ${PROP:-GEN_OBJ_Haybale_Square} >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; sleep 0.5
pad press DOWN; pad press DOWN; pad press DOWN; pad press DOWN; pad press RIGHT; sleep 0.5; shot so_menu   # TYPE: Solid
pad press A; sleep 1
pad press B; sleep 3
$EL list
pad drive 0.6 0 3000 &
sleep 1.8; shot so_during; wait
sleep 2; shot so_after
$EL list
$EL save solidtest >/dev/null; grep -c '"solid": true' D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/layouts/solidtest.json
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "FAULT\|crash" | tail -3
