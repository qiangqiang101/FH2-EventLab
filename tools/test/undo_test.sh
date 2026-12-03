#!/bin/sh
# Undo (R3) and turning a selection about its middle: two cones 3 m apart, both selected, turned 30 degrees
# (they swing round their middle), then undone twice: the turn, then the second cone.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL select GEN_OBJ_TrafficCone_Medium >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; sleep 0.5
pad press A; sleep 0.8; pad press X; sleep 0.3                 # a cone, selected
pad stick L 0.6 0 500; sleep 0.8; pad press A; sleep 0.8; pad press X; sleep 0.3   # another, selected
echo "--- placed"; $EL list
pad press DOWN; pad press RIGHT; pad press RIGHT; sleep 1.5      # Turn selection: 30 degrees about their middle
echo "--- turned"; $EL list
pad press RS; sleep 1.5
echo "--- undo 1"; $EL list
pad press RS; sleep 1.5
echo "--- undo 2"; $EL list
pad press B; sleep 1
