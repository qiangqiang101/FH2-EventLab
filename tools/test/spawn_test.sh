#!/bin/sh
# In-game spawn test: restart the game with the current build, drive into free roam with the virtual pad, put a
# prop ahead of the car, drive into it, and print EventLab's log lines.
# Needs the pad server running (python tools/test/pad.py serve) and ViGEmBus.
cd "$(dirname "$0")/../.."
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
FH2MOD=build/tools/fh2mod.exe
pad() { python tools/test/pad.py "$@" >/dev/null; }

taskkill //IM azimuth.exe //F >/dev/null 2>&1
for i in $(seq 1 30); do tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth || break; sleep 1; done
sh tools/deploy.sh >/dev/null 2>&1 || { echo "deploy failed"; exit 1; }
powershell -NoProfile -Command "Start-Process -FilePath 'D:\Games\FH2\azimuth-windows\azimuth.exe' -WorkingDirectory 'D:\Games\FH2\azimuth-windows'"
sleep 8
$PS tools/test/input.ps1 click 151 593 >/dev/null   # Play
for i in $(seq 1 90); do grep -q "\[EventLab\] props: ready" $LOG 2>/dev/null && break; sleep 1; done
sleep 15
$PS tools/test/input.ps1 focus >/dev/null
for try in 1 2 3; do
    pad press A
    for i in $(seq 1 60); do $FH2MOD EventLab status 2>/dev/null | grep -q "world update" && break 2; sleep 1; done
done
$FH2MOD EventLab status
sleep 6
$PS tools/test/input.ps1 focus >/dev/null
$FH2MOD EventLab survey >/dev/null
$FH2MOD EventLab spawn >/dev/null     # 8 m ahead of the parked car, along the car's own heading
sleep 1
$PS tools/test/screenshot.ps1 'C:\tmp\el\cone.png' >/dev/null
pad drive 0.35 0 3000 &     # into the cone
sleep 1.6
$PS tools/test/screenshot.ps1 'C:\tmp\el\hit.png' >/dev/null
wait
sleep 4
$PS tools/test/screenshot.ps1 'C:\tmp\el\after.png' >/dev/null
echo "--- game: $(tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth && echo running || echo GONE)"
grep "\[EventLab\]" $LOG | grep -v "command: \|survey slot" | tail -40
