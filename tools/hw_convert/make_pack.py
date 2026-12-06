# Builds the "EventLab Hot Wheels" Extra Options pack from FH3's Hot Wheels track pieces (src/packs.cpp reads it).
#
#   python make_pack.py [pieces.tsv]
#
# pieces.tsv (beside this script): FH3 entry <tab> slot <tab> name <tab> level (1: turned to lie level, long side ahead)
# [<tab> more hw_convert options, e.g. --scale-yz 0.5]
# For each piece: the FH3 model taken from FH3's GeoChunk0.minizip, converted by hw_convert (FH2's Temporary Road,
# GeoChunk0 entry 5264, as the template) into the pack's media\tracks\anthem\patch_bin\Anthemout.<slot>.modelbin, its
# collision shape eventlab\<slot>.json, its library picture eventlab\<slot>.png (192 x 152, as tools/prop_pictures'),
# then eventlab\pieces.tsv and mod.json. loadorder.txt is left to Extra Options: it adds a new pack's folder itself as
# the game starts, and a name listed twice turns off every pack for that run.
import json, os, subprocess, sys
import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
FH3 = r"D:\Games\DUMPDUMP\Microsoft.ForzaHorizon3HotWheels\Media\Tracks\island\GeoChunk0.minizip"
FH2 = r"D:\Games\FH2\Anthem_1.0.0.64_x64__8wekyb3d8bbwe\Mount\media\tracks\anthem\GeoChunk0.minizip"
MODS = r"D:\Games\FH2\azimuth-windows\mods\Forza Horizon 2"
PACK = "EventLab Hot Wheels"
WORK = os.path.join(os.environ.get("TEMP", HERE), "eventlab_hw")
EXE = os.path.join(HERE, "bin", "Debug", "net9.0", "hw_convert.exe")


def run(*args):
    r = subprocess.run([EXE, *args], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"hw_convert {' '.join(args)} failed:\n{r.stdout}{r.stderr}")
    return r.stdout


def picture(obj, out, w=192, h=152):
    """The piece from above at three quarters, flat shaded in its tints, on white (as the library's other pictures)."""
    V, C, F = [], [], []
    for line in open(obj):
        p = line.split()
        if p and p[0] == "v":
            V.append([float(x) for x in p[1:4]])
            C.append([float(x) for x in p[4:7]] if len(p) >= 7 else [0.8, 0.8, 0.8])
        elif p and p[0] == "f":
            F.append([int(x.split("/")[0]) - 1 for x in p[1:4]])
    V, C, F = np.array(V), np.array(C), np.array(F)
    yaw, pitch = np.radians(35), np.radians(30)
    Ry = np.array([[np.cos(yaw), 0, -np.sin(yaw)], [0, 1, 0], [np.sin(yaw), 0, np.cos(yaw)]])
    Rx = np.array([[1, 0, 0], [0, np.cos(pitch), -np.sin(pitch)], [0, np.sin(pitch), np.cos(pitch)]])
    P = V @ (Rx @ Ry).T
    ss = 3   # drawn bigger, then shrunk (smooth edges)
    lo, hi = P[:, :2].min(0), P[:, :2].max(0)
    s = min((w - 16) / max(hi[0] - lo[0], 1e-6), (h - 16) / max(hi[1] - lo[1], 1e-6)) * ss
    off = np.array([w * ss / 2, h * ss / 2]) - (lo + hi) / 2 * s
    img = Image.new("RGB", (w * ss, h * ss), (255, 255, 255))
    d = ImageDraw.Draw(img)
    T = P[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-9
    light = 0.35 + 0.65 * np.abs(n @ (np.array([0.3, 0.8, -0.5]) / np.linalg.norm([0.3, 0.8, -0.5])))
    col = C[F].mean(1)
    for i in np.argsort(-T[:, :, 2].mean(1)):   # far first
        pts = [(x * s + off[0], h * ss - (y * s + off[1])) for x, y, _ in T[i]]
        c = np.clip(col[i] * light[i] * 255, 0, 255).astype(int)
        d.polygon(pts, fill=tuple(c))
    img.resize((w, h), Image.LANCZOS).save(out)


def main():
    pieces = [l.rstrip("\n").split("\t") for l in open(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "pieces.tsv"))
              if l.strip() and not l.startswith("#")]
    os.makedirs(WORK, exist_ok=True)
    pack = os.path.join(MODS, PACK)
    media = os.path.join(pack, "media", "tracks", "anthem", "patch_bin")
    ev = os.path.join(pack, "eventlab")
    os.makedirs(media, exist_ok=True)
    os.makedirs(ev, exist_ok=True)
    # the template: FH2's Temporary Road (GeoChunk0 entry 5264), its material given the near-white diffuse of
    # GEN_OBJ_Wall_Rendered_Smooth (GeoChunk0 entry 23536, model 8982 on the map) by clean_template.py
    road = os.path.join(WORK, "template_road.modelbin")
    wall = os.path.join(WORK, "wall_smooth.modelbin")
    tpl = os.path.join(WORK, "template.modelbin")
    if not os.path.exists(road): run("extract", FH2, "5264", road)
    if not os.path.exists(wall): run("extract", FH2, "23536", wall)
    subprocess.run([sys.executable, os.path.join(HERE, "clean_template.py"), road, wall, tpl], check=True)
    listing = []
    for entry, slot, name, level, *extra in pieces:
        slot = int(slot)
        src = os.path.join(WORK, f"{entry}.modelbin")
        if not os.path.exists(src):
            run("extract", FH3, entry, src)
        shape = os.path.join(ev, f"{slot}.json")
        obj = os.path.join(WORK, f"{entry}.obj")
        args = [tpl, src, os.path.join(media, f"Anthemout.{slot:05d}.modelbin"), shape, obj] + (["--level"] if level == "1" else []) + (extra[0].split() if extra and extra[0].strip() else [])
        print(f"{name} (FH3 {entry} -> slot {slot}): {run(*args).strip().splitlines()[-1]}")
        d = json.load(open(shape))
        d["model"] = slot
        json.dump(d, open(shape, "w"))
        picture(obj, os.path.join(ev, f"{slot}.png"))
        listing.append(f"{slot}\t{name}\tHOT WHEELS")
    # the map's models whose textures the template's material uses, kept loaded with the pieces (src/packs.cpp)
    open(os.path.join(ev, "texture_models.txt"), "w").write("# FH2 models to keep loaded for their textures (src/packs.cpp)\n8982\n")
    open(os.path.join(ev, "pieces.tsv"), "w").write("# slot\tname\tlibrary tab (src/packs.cpp)\n" + "\n".join(listing) + "\n")
    json.dump({"format_version": 1, "id": "eventlab-hot-wheels", "name": PACK, "author": "EventLab",
               "version": "0.1.0", "description": "FH3's Hot Wheels track pieces for EventLab's Blueprint Builder",
               "media": "media", "dependencies": []}, open(os.path.join(pack, "mod.json"), "w"), indent=2)
    print(f"{len(listing)} pieces in {pack} (Extra Options adds it to loadorder.txt as the game starts)")


main()
