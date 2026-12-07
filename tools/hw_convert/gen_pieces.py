# Adds every full-detail FH3 Hot Wheels track run to pieces.tsv (make_pack.py builds them).
#
#   python gen_pieces.py <lods.tsv> <unused slots.txt>
#
# lods.tsv: every track model of FH3's island GeoChunk0, a line each: entry, name, min LOD, max LOD, triangles, box
# (min x y z, max x y z) -- FH3 keeps each detail level as its own model at the same spot, so only level 0 is taken.
# unused slots.txt: FH2 model numbers no placement or zone uses (fh2mod EventLab wm unused), one a line.
# Each candidate is converted (--align), its ends found (ends.py) and measured: length, turn, climb; one with no ends
# isn't track and is left out, as is one the same shape as a piece already listed (same kind, length, turn and
# climb within a little). The rest get a free slot and a name from what they are: "Orange 88m Bend L 20 Up 5m".
import math
import os
import subprocess
import sys

import numpy as np

from ends import find_ends, load_obj

HERE = os.path.dirname(os.path.abspath(__file__))
FH3 = r"D:\Games\DUMPDUMP\Microsoft.ForzaHorizon3HotWheels\Media\Tracks\island\GeoChunk0.minizip"
WORK = os.path.join(os.environ.get("TEMP", HERE), "eventlab_hw")
EXE = os.path.join(HERE, "bin", "Debug", "net9.0", "hw_convert.exe")
KINDS = {"trackpiece_orange": "Orange", "trackpiece_orange_10m": "Orange Narrow", "trackpiece_13m": "Orange Wide",
         "trackpiece_onesided": "One-Sided", "trackpiece_flat": "Flat", "trackpiece_blue": "Blue", "cyan_track": "Cyan"}


def measure(obj):
    V, F = load_obj(obj)
    ends = find_ends(V, F)
    if len(ends) != 2:
        return None, len(ends)
    a, b = ends
    length = float(np.linalg.norm(b["point"][[0, 2]] - a["point"][[0, 2]]))
    # the turn: from end a's heading (inward) to end b's (outward); + right
    ha = -a["out"][[0, 2]]
    hb = b["out"][[0, 2]]
    turn = math.degrees(math.atan2(ha[0] * hb[1] - ha[1] * hb[0], ha @ hb))
    climb = float(b["point"][1] - a["point"][1])
    return (round(length), turn, climb), 2


def name_of(kind, sig):
    if sig[0] == "box":   # its size: across x long, and a junction if it has more than two ends
        _, n, w, h, l = sig
        return f"{kind} {'Junction ' if n > 2 else 'Curve '}{max(w, l)}x{min(w, l)}m"
    length, turn, climb = sig
    n = f"{kind} {length}m"
    if abs(turn) >= 3:
        n += f" Bend {'R' if turn < 0 else 'L'} {abs(turn):.0f}"
    if abs(climb) >= 1.5:
        n += f" {'Up' if climb > 0 else 'Down'} {abs(climb):.0f}m"
    return n


def main():
    rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1])]
    free = [int(l) for l in open(sys.argv[2]) if l.strip()]
    pieces_path = os.path.join(HERE, "pieces.tsv")
    lines = open(pieces_path).read().rstrip("\n").split("\n")
    listed = [l.split("\t") for l in lines if l.strip() and not l.startswith("#")]
    used_slots = {int(f[1]) for f in listed}
    used_entries = {int(f[0]) for f in listed}
    free = [s for s in free if s not in used_slots]
    # the listed pieces' shapes (their converted objs, from make_pack)
    sigs = []
    for f in listed:
        obj = os.path.join(WORK, f"slot{f[1]}.obj")
        if os.path.exists(obj) and "--mirror" not in (f[4] if len(f) > 4 else ""):
            s, _ = measure(obj)
            if s:
                sigs.append((None, s))
    tpl = os.path.join(WORK, "template.modelbin")
    added = 0
    for r in rows:
        kind = KINDS.get(r[1].lower())
        if not kind or r[2] != "0" or int(r[0]) in used_entries:
            continue
        entry = int(r[0])
        src = os.path.join(WORK, f"{entry}.modelbin")
        if not os.path.exists(src):
            subprocess.run([EXE, "extract", FH3, str(entry), src], capture_output=True)
        obj = os.path.join(WORK, f"cand{entry}.obj")
        out = subprocess.run([EXE, tpl, src, os.path.join(WORK, "cand.modelbin"), obj, "--align"], capture_output=True, text=True)
        if out.returncode or not os.path.exists(obj):
            print(f"{entry} {r[1]}: didn't convert")
            continue
        sig, n = measure(obj)
        if not sig:
            # not two ends found (a run curling round past a right angle, a junction, a split): kept, named and told
            # apart by its size (and its ends, where it has any, still snap)
            V, _ = load_obj(obj)
            size = np.ptp(V, axis=0)
            sig = ("box", n, round(float(size[0])), round(float(size[1])), round(float(size[2])))
            same = [k for k, s in sigs if k == kind and s == sig]
        else:
            same = [k for k, s in sigs if (k is None or k == kind) and len(s) == 3 and abs(s[0] - sig[0]) <= 2
                    and abs(s[1] - sig[1]) <= 3 and abs(s[2] - sig[2]) <= 0.7]
        if same:
            continue
        if not free:
            print("no free slots left")
            break
        slot = free.pop(0)
        sigs.append((kind, sig))
        name = name_of(kind, sig)
        lines.append(f"{entry}\t{slot}\t{name}\t0\t--align")
        used_entries.add(entry)
        added += 1
        print(f"{entry} -> slot {slot}: {name}")
    open(pieces_path, "w").write("\n".join(lines) + "\n")
    print(f"{added} pieces added")


main()
