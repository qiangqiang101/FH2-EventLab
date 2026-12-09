# Custom models in EventLab

EventLab's Blueprint Builder can show pieces that aren't in Forza Horizon 2: models from an **add-on pack**, in a library tab of their own. This page explains how a pack works, what each of its files must contain, and what we've learned about getting new models into FH2.

> **Status.** Add-on packs are experimental. The converter, `tools/hw_convert`, reads **Forza Horizon 3 models only**. A mesh from Blender (OBJ, glTF, FBX) can't be turned into an FH2 model yet: that needs an importer, which hasn't been written. Everything else on this page (slots, collision, textures, the library) works for any model once it's an FH2 `.modelbin`.

## How it works

FH2 can't take new models, but it has thousands of model numbers that nothing on the map uses. A pack **takes over** some of these unused numbers, called *slots*: for each slot it supplies a new model file, and FH2 draws that model whenever EventLab places the slot. Nothing else in the world changes, because nothing else used those numbers.

1. **[Extra Options](https://github.com/RokkuDayo/forzahorizon2_extraoptions)** loads the pack and serves its `media` folder as the game's own.
2. FH2 reads a slot's model from a loose file, `media\tracks\anthem\patch_bin\Anthemout.<slot>.modelbin`, when EventLab asks for that model on its own.
3. EventLab reads the pack's `eventlab` folder: which slots are pieces, their names, their library tab, their collision and their pictures (`src/packs.cpp`).
4. In the Blueprint Builder the pieces appear in their tab. They're placed, saved and shared like any other object.

## The pack's folder

A pack sits in `azimuth-windows\mods\Forza Horizon 2\<pack name>\`:

```
<pack name>\
  mod.json                       Extra Options' description of the pack
  media\tracks\anthem\patch_bin\
    Anthemout.<slot>.modelbin    each piece's model (FH2 format)
  eventlab\
    pieces.tsv                   the list of pieces
    <slot>.json                  each piece's collision shape
    <slot>.png                   each piece's library picture, 192 x 152
    texture_models.txt           optional: map models to keep loaded for their textures
    textures.txt                 optional: textures the pack replaces
    track_files\                 optional: a track package with the pack's own textures
```

`mod.json`:

```json
{
  "format_version": 1,
  "id": "my-eventlab-pieces",
  "name": "My EventLab Pieces",
  "author": "Your name",
  "version": "1.0.0",
  "description": "Pieces for EventLab's Blueprint Builder",
  "media": "media",
  "dependencies": []
}
```

Extra Options adds a new pack's folder name to `mods\Forza Horizon 2\loadorder.txt` when the game starts. EventLab reads packs in that order and skips lines starting with `#` or `;`, so you can switch a pack off there. **Don't list a pack twice:** a name that appears twice turns off every pack for that run.

## Slots: picking model numbers

Every piece needs a slot of its own: an FH2 model number that no placement on the map uses and no streaming zone lists. With the game running and `Trace=1` in `EventLab.ini`, this command lists them:

```
fh2mod EventLab wm unused
```

Slots are mainland (map 542) model numbers; packs are mainland only for now. Keep a list of the slots you've taken, and never use one for two pieces.

## pieces.tsv

One line per piece, fields separated by tabs. Lines starting with `#` are comments.

```
# slot	name	library tab	ends	spine	role
4	Straight 30m	MY PIECES	<ends>	<spine>
10	Support	MY PIECES			support
```

| Field | Needed | What it is |
|---|---|---|
| slot | yes | The model number the piece takes over. |
| name | yes | Its name in the library. |
| library tab | yes, in practice | The tab it appears in, in capitals. Always set it: there's no sensible default yet. |
| ends | no | Where a track piece joins others, for snapping (below). |
| spine | no | Points along the road's middle, for supports to snap under. |
| role | no | `support` for a support that snaps under track. |

**Ends** are separated by `;`. Each end is 9 numbers separated by `,`: the point in the middle of the road surface at the end, the direction pointing out of the piece, and the up direction (x, y, z each), in metres in the model's own space. Two pieces snap when a held piece's end comes near a placed piece's free end. Only put ends where the road actually ends, one per exit.

**Spine** points are separated by `;`, each `x,z,road,underside`: a point along the middle of the road, the road's height there, and the height of the underside, roughly every 4 m.

`tools/hw_convert/ends.py` measures ends and spines from a model automatically, by finding the end caps and casting rays down onto the road. For a shape it gets wrong, `make_pack.py` takes hand-placed ends (`--end x,z,heading`) or `--keep-ends`.

## The model: `Anthemout.<slot>.modelbin`

This is the hard part. FH2's world models have a strict layout, and two lessons cost hours each:

- **Don't write the file with ForzaTech Studio.** Its writer produces a newer layout of the mesh blocks and drops the model's texture references. FH2 can't read the result, even for an unchanged FH2 file saved back. `hw_convert` uses ForzaTech's libraries **only to read** files, and writes the model itself.
- **Start from an FH2 model as a template.** `hw_convert` copies the blocks, versions and vertex layouts of FH2's own *Temporary Road* (mainland `GeoChunk0.minizip`, entry 5264), then rebuilds the mesh into it. That's what keeps FH2 happy.

What FH2 expects, as `hw_convert` writes it:

| Part | Format |
|---|---|
| Positions | `R32G32B32_FLOAT`, metres. The model centred across the ground, its lowest point at 0. |
| Attributes | 28 bytes: normal (`R16G16B16A16_FLOAT`), two texture coordinates (`R16G16_UNORM`), tangent (`R16G16B16A16_FLOAT`), colour (`R8G8B8A8`). |
| Indices | 16-bit, so at most 65,535 vertices per model. |
| Shadows | Every part has a shadow part drawing the same triangles, or it casts no shadow. |
| Materials | The template's. The vertex colour tints them (see Textures). |

```
hw_convert <template.modelbin> <source.modelbin> <out.modelbin> [shape.json] [geometry.obj]
```

Options: `--level` turns the piece to lie level with its long side ahead, `--align` turns it only about the vertical (a ramp keeps its climb), `--mirror` swaps left and right, `--scale-yz <k>` scales height and length, and `--uv-metres <R>` repeats the texture every R metres along the road. It needs ForzaTech Studio in `D:\Games\FH2\ForzaTech.Studio` (for reading). Passing `geometry.obj` writes the result as an OBJ too, so you can check it before starting the game.

`tools/hw_convert/make_pack.py` runs everything for a whole pack: it extracts each source model, converts it, measures its ends, draws its picture, and writes `pieces.tsv` and `mod.json`.

**Detail levels.** FH3 stores each detail level of a model as a separate entry. Always convert the most detailed one (LOD0); a lower one looks like a different, rougher piece.

**Draw distance** comes from the slot model's own detail ranges, measured from the piece's centre. A very large piece may not be drawn until you're close to its middle.

## Collision: `<slot>.json`

FH2 doesn't give a piece collision on its own. EventLab builds it from this file:

```json
{"format": "EventLab world model", "version": 1, "track": 542, "model": 10, "keep_edges": true,
 "axis": [1,0,0, 0,1,0, 0,0,1], "centre": [0, 4.2, 0], "half": [6.0, 4.2, 15.0],
 "verts": [x, y, z, ...], "tris": [a, b, c, surface, ...]}
```

- `model` must be the piece's slot. `hw_convert` writes 0 there, and `make_pack.py` sets it.
- `axis`, `centre` and `half` are the piece's bounding box.
- `tris` has four numbers per triangle: three vertex numbers and the surface (what the car drives on).
- `"keep_edges": true` keeps every triangle. Without it, EventLab drops thin, steep strips it takes for plank edges, which can remove most of a steep road.

Driving on converted pieces can be **bumpy**, and that isn't solved. FH2's car physics reads a fourth number on each collision vertex, which in the game's own shapes holds connection data we haven't decoded. EventLab writes a neutral value (`[Collision] VertexW` in `EventLab.ini`, default `7FC00000`), which helps but doesn't remove the bumps. Pieces that lean or twist even a few degrees at their ends make it worse, so make road surfaces level across.

> **Never leave a test shape in `fh2-mods\EventLab\models\542-<model>.json`.** A shape there replaces that model's collision everywhere, every session: a test shape left on one of the map's real models makes every copy of it on the map collide as your test shape.

## Textures

A piece's material can't simply name a new texture: a texture FH2 hasn't loaded draws **black**, and a model loaded from a loose file only loads the textures its slot model already lists. Two ways work:

1. **Tint the map's own textures.** The material uses FH2's generic vertex-colour shader (`_library\materials\pg\diff1norm1gloss1_vcmodulate.materialbin`) with an existing texture (for example `GEN_OBJ_Wall_Rendered_Smooth`'s), and each vertex's colour tints it. List the model whose textures you borrow in `eventlab\texture_models.txt` (one model number per line), so EventLab keeps it loaded while a piece is. `tools/hw_convert/clean_template.py` makes this material.
2. **Your own textures in a track package.** FH2 reads track textures only from its own track packages, never from loose files (tested three ways). `tools/hw_convert/textures.py` and `geochunk.py` add the textures to a copy of the mainland's smallest package (`GeoChunk5.minizip` and `ChunkMap5.dat`), kept in the pack's `eventlab\track_files\`. EventLab installs it when the game starts, and `eventlab\textures.txt` tells it which texture records to point at the new ones (one line each: hash in hex, slot, package, width, height).

## The library picture: `<slot>.png`

192 × 152 pixels, the piece seen from above at three quarters on a white background, like the library's other pictures. `make_pack.py` draws these from the converted model. Without one, the tile has no picture.

## Testing

With `Trace=1` in `EventLab.ini`:

- `fh2mod EventLab put <name> x y z yaw pitch roll` places a piece exactly.
- `fh2mod EventLab snaptest <name> x y z yaw pitch roll` reports where a held piece there would snap.
- `fh2mod EventLab status` shows the held track piece and its distance to the nearest free end.
- `fh2mod EventLab bumprec <seconds>` logs the car's pose every frame, to measure bumpiness.

Test a new model **raised and straight ahead of the car**. A model at ground level can hide inside the road surface and look as if it wasn't drawn at all.

## What's missing

- **An importer for your own meshes.** `hw_convert` would need to read OBJ or glTF instead of an FH3 model, then build the same FH2 model, collision shape and picture from it.
- **Storm Island.** Packs take mainland slots only.
- **Smooth driving** on converted pieces (see Collision).
