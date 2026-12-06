#!/bin/sh
# Restart the game with the current build and drive it into free roam (virtual pad: python tools/test/pad.py serve).
# Exits 0 once the world is running.
cd "$(dirname "$0")/../.."
LOG=D:/Games/FH2/azimuth-windows/fh2-mods/platform.log
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
# The virtual pad: started here if it isn't running (its presses failed with "connection refused" otherwise, and the game
# stayed at the title), and left running: stopped, the game the pad started showed CONTROLLER DISCONNECTED and paused.
# (Only one runs: it's started only when none answers.) Stop it when the testing's done.
if ! python -c "import socket; socket.create_connection(('127.0.0.1', 47811), timeout=1)" 2>/dev/null; then
    (python tools/test/pad.py serve > /dev/null 2>&1 &); sleep 3
fi
taskkill //IM azimuth.exe //F >/dev/null 2>&1
for i in $(seq 1 30); do tasklist //FI "IMAGENAME eq azimuth.exe" | grep -qi azimuth || break; sleep 1; done
sh tools/deploy.sh --platform >/dev/null 2>&1 || { echo "deploy failed"; exit 1; }
powershell -NoProfile -Command "Start-Process -FilePath 'D:\Games\FH2\azimuth-windows\azimuth.exe' -WorkingDirectory 'D:\Games\FH2\azimuth-windows'"
sleep 8
# The launcher reads the virtual pad too: back out of anything a stray press opened, then Play
$PS tools/test/input.ps1 focus >/dev/null
python tools/test/pad.py press B >/dev/null; sleep 0.7; python tools/test/pad.py press B >/dev/null; sleep 0.7
$PS tools/test/input.ps1 click 151 593 >/dev/null   # Play
started=0
for i in $(seq 1 60); do grep -q "\[EventLab\] props: ready" $LOG 2>/dev/null && { started=1; break; }; sleep 1; done
if [ $started = 0 ]; then                            # Play didn't take: the pad's A on the launcher's Play
    python tools/test/pad.py press A >/dev/null
    for i in $(seq 1 60); do grep -q "\[EventLab\] props: ready" $LOG 2>/dev/null && break; sleep 1; done
fi
sleep 15
$PS tools/test/input.ps1 focus >/dev/null
for try in 1 2 3; do
    python tools/test/pad.py press A >/dev/null
    for i in $(seq 1 60); do build/tools/fh2mod.exe EventLab status 2>/dev/null | grep -q "world update" && { sleep 6; exit 0; }; sleep 1; done
done
echo "the world didn't start"; exit 1
