#!/bin/sh
# CREATE ROUTE: drive, two checkpoints, finish point to point; the route saved with the layout.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL route >/dev/null; sleep 2; shot rt_start
pad drive 0.5 0 2000; pad press UP; sleep 1; shot rt_cp1
pad drive 0.5 0.3 1500; pad press UP; sleep 1
pad drive 0.4 0 1200; sleep 0.5; shot rt_before_finish
pad press RIGHT; sleep 2; shot rt_saved
pad hold LT 1 2500; sleep 1; shot rt_flags        # back up to see the flags
$EL status
f=$(ls -t D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/layouts/route-*.json 2>/dev/null | head -1); [ -n "$f" ] && head -12 "$f"
grep "\[EventLab\]" D:/Games/FH2/azimuth-windows/fh2-mods/platform.log | grep -i "route\|pad\|layer\|FAULT\|crash" | tail -10
