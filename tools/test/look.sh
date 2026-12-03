#!/bin/sh
# Research helper: pad steps, then a screenshot. Steps are "BUTTON" or "BUTTON:ms_after" or "hold:BUTTON:ms" or
# "stick:L:x:y:ms" or "trig:LT:v:ms"; the last argument is the screenshot's name (C:/tmp/el/<name>.png).
#   sh tools/test/look.sh START:2000 RIGHT A:3000 shot1
cd "$(dirname "$0")/../.."
n=$#
i=0
for a in "$@"; do
    i=$((i + 1))
    if [ $i -eq $n ]; then
        powershell -NoProfile -ExecutionPolicy Bypass -File tools/test/screenshot.ps1 "C:/tmp/el/$a.png" >/dev/null
        break
    fi
    case "$a" in
        hold:*) b=$(echo "$a" | cut -d: -f2); ms=$(echo "$a" | cut -d: -f3); python tools/test/pad.py press "$b" "$ms" >/dev/null ;;
        stick:*) IFS=: read -r _ s x y ms <<EOF
$a
EOF
            python tools/test/pad.py stick "$s" "$x" "$y" "$ms" >/dev/null; sleep "$(python -c "print($ms/1000)")" ;;
        trig:*) IFS=: read -r _ t v ms <<EOF
$a
EOF
            python tools/test/pad.py hold "$t" "$v" "$ms" >/dev/null; sleep "$(python -c "print($ms/1000)")" ;;
        *:*) b=${a%%:*}; ms=${a#*:}; python tools/test/pad.py press "$b" >/dev/null; sleep "$(python -c "print($ms/1000)")" ;;
        *) python tools/test/pad.py press "$a" >/dev/null; sleep 0.8 ;;
    esac
done
