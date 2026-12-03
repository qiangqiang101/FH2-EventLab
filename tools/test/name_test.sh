#!/bin/sh
# Naming a route's race, then its full race (HORIZON SOLO) showing the name: rename the loaded layout's race with the
# keyboard ("MY TEST" typed, Backspace, "T"), a letter with the d-pad (right, up, up: "B"), A to save; then the
# solo race's options page, car and race menu, where the name should show. Needs Extra Options' Show All Events.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
key() { $PS tools/test/input.ps1 key "$1" >/dev/null; sleep 0.3; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
sleep 10
$EL load ${LAYOUT:-route-20261203-0123} >/dev/null
$EL rename >/dev/null; sleep 2; shot nm_start
# clear the suggested name: Backspace x 20
i=0; while [ $i -lt 20 ]; do key 0x08; i=$((i+1)); done
for k in 0x4D 0x59 0x20 0x54 0x45 0x53 0x54 0x08 0x54; do key $k; done   # M Y space T E S T Backspace T
pad press RIGHT; sleep 0.4; pad press UP; sleep 0.4; pad press UP; sleep 0.4   # a letter: A, then B, then C
shot nm_typed
pad press A; sleep 2; shot nm_saved
grep "route: \(naming\|the race is named\)" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -2 | cut -c1-140
grep -o '"title": "[^"]*"' "D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/layouts/${LAYOUT:-route-20261203-0123}.json"
sleep 4
$EL gamerace >/dev/null; sleep 1
$EL gamerace go >/dev/null; sleep 20; shot nm_options
pad press A; sleep 12
pad press A; sleep 45; shot nm_menu
grep "gamerace" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -v "player's car" | tail -4 | cut -c1-150
grep "FAULT in" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | tail -1 | cut -c1-150
