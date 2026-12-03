#!/bin/sh
# The editor's ghost: a blinking copy of the cone at the cursor; it follows the cursor, and goes with the editor.
cd "$(dirname "$0")/../.."
PS="powershell -NoProfile -ExecutionPolicy Bypass -File"
EL="build/tools/fh2mod.exe EventLab"
pad() { python tools/test/pad.py "$@" >/dev/null; }
shot() { $PS tools/test/screenshot.ps1 "C:/tmp/el/$1.png" >/dev/null; }
[ "$1" = "--running" ] || sh tools/test/start_game.sh || exit 1
$PS tools/test/input.ps1 focus >/dev/null
$EL clear >/dev/null
$EL select GEN_OBJ_TrafficCone_Medium >/dev/null
$EL editor >/dev/null; sleep 2
pad stick R 0 -0.6 400; pad stick L 0 1 700; sleep 1
for i in 1 2 3 4 5 6; do shot gh_$i; sleep 0.15; done        # some shown, some in the blink's dark part
$EL status | tail -1
pad press A; sleep 1; pad stick L 0.6 0 500; sleep 1; shot gh_moved
pad press B; sleep 1.5; $EL status | tail -1                  # no ghost line once the editor's off
python -c "
from PIL import Image
out=Image.new('RGB',(180*7,240))
for i,f in enumerate(['gh_1','gh_2','gh_3','gh_4','gh_5','gh_6','gh_moved']):
    im=Image.open(rf'C:\tmp\el\{f}.png'); w,h=im.size
    out.paste(im.crop((w//2-60,h//2-70,w//2+60,h//2+90)).resize((180,240)),(i*180,0))
out.save(r'C:\tmp\el\gh_all.png')"
