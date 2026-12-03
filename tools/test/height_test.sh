#!/bin/sh
# The editor's Height row: a cone on the ground, then one 1 m up (floating), side by side.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; sleep 0.5
pad press A; sleep 1                                  # on the ground
pad press DOWN; pad press DOWN; pad press DOWN        # the Height row
pad press RIGHT; pad press RIGHT; pad press RIGHT; pad press RIGHT; sleep 0.5   # 1 m up
pad stick L 0.6 0 500; pad press A; sleep 1.5
shot ht_placed
$EL list
pad press B; sleep 1
