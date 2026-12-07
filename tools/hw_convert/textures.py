# The Hot Wheels track's own textures (FH3's), made into FH2 textures for the pack (make_pack.py --fh3-textures).
#
# FH3's track pieces (material trackpiece_orange, shader hwt_diff1gloss1norm2_transao) use six textures of the Hot
# Wheels island's GeoChunk0. A model names them by hash (CRC-32 of the path, in its TRef list); the island's
# Ribbon_00\island_00.pvs holds a 56-byte record a texture (hash first; the orange set is records 1263..1268), and
# ChunkMap0.dat gives each GeoChunk entry an id: 0x05000000 | record << 4 | part (a texture's sizes are split over
# parts, its biggest the highest). So the entries:
#   1237 colour (orange, a lighter band down the middle)    1234 masks: R the shading (AO) baked into the colour
#   1248 normal (the track's grooves)                        1240 gloss (scratched)
#   (1245 a fine detail normal and 1242 the lights' glow aren't used: FH2's material has one normal and no glow)
#
# FH2 gets them as three of the map's textures that only models the pieces have taken over list: slots 15, 16 and 17 of
# the track's texture table (models 3-19 list them). FH2 reads a track texture only as entries of the track's packages,
# by its slot number (0x05000000 | slot << 4 | part), never by a file name, and those three slots have no entries at
# all; so they're added to a copy of the smallest package, GeoChunk5 (geochunk.py, its own 11 entries kept as they
# are), in the pack's media. EventLab tells FH2 where they are and what they are (packs.cpp textures.txt,
# worldmodels.cpp): one part, one size, uncompressed (swatch.py). The colour's made near white (FH3's colour divided by
# its own average) so the pieces keep their own colours from the vertex tint (orange, blue, cyan).
import os
import subprocess

import numpy as np
from PIL import Image

import geochunk
from swatch import swatchbin_rgba

ENTRIES = {"colour": 1237, "masks": 1234, "normal": 1248, "gloss": 1240}
SLOTS = {"colour": (15, 0x01ABB12B), "normal": (16, 0xFC20F49B), "gloss": (17, 0xB02D2D98)}   # slot, its hash
PACKAGE = 5
SIZE = 512
GLOSS_SCALE = 0.45
UV_METRES = 20   # one repeat of the track textures along the track (hw_convert --uv-metres)
COLOUR_LEVEL = 0.32   # the shader (vertex colour modulate) doubles: near white saturated the tint to yellow


def fh3_texture(exe, minizip, entry, work):
    out = os.path.join(work, f"tex{entry}.dds")
    if not os.path.exists(out):
        r = subprocess.run([exe, "texture", minizip, str(entry), out], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit(f"hw_convert texture {entry} failed:\n{r.stdout}{r.stderr}")
    im = Image.open(out)
    im.load()
    return im


def make(exe, minizip, work, anthem_media, fh2_anthem):
    """Writes the pack's GeoChunk5.minizip and ChunkMap5.dat into anthem_media (from FH2's own, in fh2_anthem); gives
    back {name: (slot, hash)}."""
    # (channels taken before scaling: Pillow scales R G B A weighted by A, and the masks' A is black off the middle)
    get = lambda k, mode: fh3_texture(exe, minizip, ENTRIES[k], work).convert(mode).resize((SIZE, SIZE), Image.LANCZOS)
    colour = np.asarray(get("colour", "RGB"), np.float32)
    ao = np.asarray(fh3_texture(exe, minizip, ENTRIES["masks"], work).getchannel("R").resize((SIZE, SIZE), Image.LANCZOS), np.float32)[..., None] / 255
    colour = colour / colour.reshape(-1, 3).mean(0) * ao * COLOUR_LEVEL   # grey (the tint doubles it), FH3's shading kept
    out = {"colour": np.concatenate([np.clip(colour * 255, 0, 255), np.full((SIZE, SIZE, 1), 255.0)], -1).astype(np.uint8)}
    # the normal: x and y as FH3 has them (R, G), z worked out, and x again in A (read as R G, A G or R G B)
    n = np.asarray(get("normal", "RGB"), np.float32) / 127.5 - 1
    x, y = n[..., 0], n[..., 1]
    z = np.sqrt(np.clip(1 - x * x - y * y, 0, 1))
    to8 = lambda v: np.clip((v + 1) * 127.5, 0, 255)
    out["normal"] = np.stack([to8(x), to8(y), to8(z), to8(x)], -1).astype(np.uint8)
    g = (np.asarray(get("gloss", "L"), np.float32) * GLOSS_SCALE).astype(np.uint8)   # FH2's shader reads it shinier than FH3's
    out["gloss"] = np.stack([g, g, g, g], -1)
    # (as FH3 has them: across the track left to right, along it top to bottom; the pieces' own texture coordinates
    # are made to match, hw_convert --uv-metres)
    os.makedirs(anthem_media, exist_ok=True)
    new = []
    for k, img in out.items():
        new.append((0x05000000 | SLOTS[k][0] << 4, swatchbin_rgba(img)))   # its only part, 0
        Image.fromarray(img[..., :3]).resize((256, 256)).save(os.path.join(work, f"hw_{k}.png"))
    geochunk.add_entries(os.path.join(fh2_anthem, f"GeoChunk{PACKAGE}.minizip"), os.path.join(fh2_anthem, f"ChunkMap{PACKAGE}.dat"),
                         os.path.join(anthem_media, f"GeoChunk{PACKAGE}.minizip"), os.path.join(anthem_media, f"ChunkMap{PACKAGE}.dat"), new)
    return SLOTS
