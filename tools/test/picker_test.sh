#!/bin/sh
# The prop picker: the strip of tiles on the PROP row; right steps, holding right runs on; the ghost follows.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; pad stick L 0 1 700; sleep 1; shot pk_1
pad press RIGHT; pad press RIGHT; sleep 0.6; shot pk_2
pad hold RIGHT 1 1500; sleep 0.6; shot pk_3
pad press DOWN; sleep 0.6; shot pk_4                               # off the PROP row: no strip
grep "\[EventLab\]\|HUD canvas" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "canvas\|FAULT\|crash" | tail -5
pad press B; sleep 1
