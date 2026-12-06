# FH2 smoke and flare effects

What EventLab found about the game's smoke effects (Forza Horizon 2 PC, Azimuth 1.0, 2026-12-06): which ones there
are, what they look like, and how a mod makes one. Tested in free roam at the festival with EventLab's `smoketest`
command.

## Making one

A particle effect is made by name, as the game's route checkpoints make their flares (see `src/smoke.cpp`):

```
0x12840C0(particleManager, shared_ptr* out, const std::string& instance, const std::string& effect,
          const Matrix44* where, bool 0)
```

- `particleManager` is the pointer at game+0x367A7B0.
- `instance` is any name; the checkpoints use `"Checkpoint_FX"`.
- `effect` is the effect's name (the list below).
- `where` is a 4x4 matrix, rows: x axis, y axis, z axis, position.
- `out` comes back empty if the effect isn't loaded where you are ("the game made none").

The checkpoints then apply an overrides block:

- 0x288000 initialises it.
- Set +0x3D and +0x3E to 1.
- Call 0x2996D0(ps + 0x2E0, &block).
- Destroy the block's std::function at +0x170 with 0x107D360.
- On the particle system, set +0x9E = 0, +0x9F = 1 and u16 +0x9B = 1.

To take one away, stop it emitting with 0x12984B0(ps), then let go of the shared_ptr. What's already out fades over a
few seconds. Only dropping the reference left the smoke burning for good. Killing it at once with 0x1284790 crashed
the game later.

The overrides block's colour (+0x140 flag, +0x150 RGBA) does **not** tint these effects: red flares stayed red with
blue, green, yellow and grey.

## The effects

The effect names are in `media\fxparticles\xboxone\ParticlesLibrary.fxb` (a compiled library: the names are in its
string table, the textures referenced by id).

### Tested

| Effect | Colour | Shape |
|---|---|---|
| `SMOKE_Flare_Smoke` | red | **rises in a column like a flare** (the race checkpoints'); the only one that does |
| `SMOKE_AviationDisplay_Colour1` | white | flat trail along the ground |
| `SMOKE_AviationDisplay_Colour2` | **blue** | flat trail along the ground |
| `SMOKE_AviationDisplay_Colour3` | pink | flat trail along the ground |
| `SMOKE_AviationDisplay_Italy_Green` | green | flat trail along the ground |
| `SMOKE_AviationDisplay_Italy_White` | white | flat trail along the ground |
| `SMOKE_AviationDisplay_Italy_Green_End` | green | flat trail |
| `SMOKE_AviationDisplay_Italy_Green_Showcase` | green | flat trail |
| `SMOKE_AviationDisplay_Italy_Green_ShowcaseQR` | green | flat trail |
| `SMOKE_AviationDisplay_Italy_White_Showcase` | white | flat trail |
| `SMOKE_Festival_Smoke_Machine` | (made; not looked at closely) | |

The aviation display smokes are made to trail behind a moving aircraft. Standing still they lie low and spread
sideways with the wind, like tyre smoke. Turning the effect's matrix (its z or x axis up or down, upside down) made
no difference.

**Made none at the festival** (not loaded there; may work elsewhere): `Aviation_Smoke_Green`, `Aviation_Smoke_White`,
`Smoke_Display_Team`, `Flare_Thick`, `SMOKE_Flare_Linger`.

### Not tested yet

Other smoke effects in the library:

- **Aviation:** `Aviation_Smoke_Red`, `Aviation_Smoke_Thin`, `Aviation_Smoke_Thin_Red`,
  `SMOKE_AviationDisplay_Italy_Red` (with `_End`, `_Showcase`, `_ShowcaseQR`), `SMOKE_AviationDisplay_Italy_White_End`,
  `SMOKE_AviationDisplay_Italy_White_ShowcaseQR`, `SMOKE_AviationDisplay_Italy_Red_ShowcaseQR`.
- **Aircraft:** `SMOKE_AH64_Tail_Smoke`, `SMOKE_Aircraft_Contrails`, `SMOKE_CargoEngine_White`,
  `SMOKE_Cargo_Plane_Trails`.
- **Ambient:** `SMOKE_Ambient_Dust`, `SMOKE_Ambient_Ground_Smoke`, `SMOKE_Ambient_Wispy_Ground_Smoke`,
  `SMOKE_Chimney_Smoke`, `SMOKE_Chimney_Stack_Thick_Smoke`, `SMOKE_Dry_Ice`, `SMOKE_Wispy_Thin`,
  `SMOKE_Intiial_Spillout` (sic).
- **Festival:** `SMOKE_Festival_Autoshow_Smoke`, `SMOKE_Festival_Canopy_Smoke`, `SMOKE_Festival_Foodstand_Smoke`,
  `SMOKE_Festival_Main_Stage_Smoke` (and `_Daytime`), `SMOKE_Festival_Middle_Stage_Smoke` (and `_Small`),
  `SMOKE_Festival_Smoke_Machine_Seq_Vertical`, `SMOKE_Festival_Smoke_Machine_Sequence`,
  `SMOKE_Festival_Smoke_Machine_Vertical`, `SMOKE_Festival_Sub_Stage_Smoke` (and `_Daytime`),
  `SMOKE_Festival_Vendor_Steam`, `SMOKE_Festival_Vendor_Steam_Pipe`, `SMOKE_Festival_Vendor_Steam_Small`.
- **Light shafts:** `AMB_Festival_Lightshaft_Cone_Smoke` (and `_Anim`, `_Substage`, `_White_Anim`).
- **Cars:** `SMOKE_Exhaust_Fumes`, `SMOKE_Idle_Exhaust_Smoke`, `SMOKE_Tyre_Smoke_Wispy_Billow`,
  `SMOKE_Tyre_Smoke_Wispy_Distortion` (and `_Hard`), `SMOKE_Tyre_Dirt_Wispy_Distortion` (and `_AI`),
  `SMOKE_Gravel_Smoke_Wispy_Distortion`.
- **Trains:** `SMOKE_Mallard_Long_Trail`, `SMOKE_Mallard_Train_Bridge`, `SMOKE_Mallard_Train_Smoke`,
  `SMOKE_Mallard_Train_Smoke_Wheel`, `SMOKE_volumetric_train_trail`.
- **Volcano:** `SMOKE_Volcano_Stage_1`, `SMOKE_Volcano_Wispy`.

## Where the red flare's colour comes from

The red is a **tint parameter in its two materials**, not a texture.

- **Effect:** `SMOKE_Flare_Smoke`. Its smoke emitters use `Particles.zip: Materials\SMOKE_Flare_Initial.materialbin` and
  `SMOKE_Flare_Linger.materialbin`.
- **Material format:** a Grub bundle ("burG"), then the shader's name and path. After that comes a count byte, and that
  many entries of `u16 2, u32 id, u8 type, value`. Type 2 is one float, 0xB two floats, 1 four floats.
- **The tint:** id `0x57C321A6`, type 1: (0.83, 0.08, 0.05, 1) in Initial, (0.83, 0.06, 0.03, 1) in Linger. Set it to
  (0.06, 0.28, 0.83, 1) and the flare is a blue column, shaped exactly like the red one. The game doesn't check the
  bundle's last 4 bytes, so edited materials load.
- **Not the colour:** the emitters' own colour curves are white, fading out (only the transparency changes). The
  textures `GR_Flare_Smoke_GRAD` (pink), `GR_SmokeFlare_DIFF` (grey) and `SMOKE_Flare_Smoke_End_Diff` made no
  difference when replaced.

Replacing the two materials makes **every** flare that colour, the game's race checkpoints included.

## Adding a new effect (how EventLab's blue flare is made)

To have a blue flare *and* the red one, EventLab adds a copy of the flare to the particle library when it starts
(`smoke_init` in `src/smoke.cpp`). It reads the game's own files and writes the results through the platform's
`set_file`.

### The library's layout

`media\fxparticles\xboxone\ParticlesLibrary.fxb`, magic "FxBk":

- **Pointers:** every record points at others by **file offset**, and there's no relocation table. So data can be
  added at the end of the file.
- **Header:**
  - the file size at +0x0C;
  - the string table at +0x14 .. +0x18;
  - the effect dictionary at +0x4C .. +0x54, with its count at +0x58. The dictionary is sorted (name offset, effect
    record offset) pairs.
- **Id table:** a table of (effect id, record) sits right after the dictionary, so the dictionary can't grow in
  place.
- **Effect record:**
  - its name at +0;
  - its child count at +0x24;
  - its first child at +0x28 (which equals the record + 0x38).
- **Child records** follow one another: `[type][0][time][flag][property count][begin][0][end][0][0]`, then
  (property, value) pairs from begin to end.
- **Property keys** are offsets of property records:
  - 0x2DC70: the name;
  - 0x2DC80: `Particle.Appearance.Color` (an offset of a colour curve);
  - 0x2E030: `Particle.Appearance.Material` (an offset of a "<name>.material" string);
  - 0x2E200: `Light.Color` (ARGB inline).

### The steps

1. Copy the flare's record and its 24 children (one contiguous block) to the end of the file. Any pointer in the copy
   that points inside the block moves with it.
2. Point the copy's smoke emitters' materials at new strings, `SMOKE_Flare_Blue_Initial.material` and
   `SMOKE_Flare_Blue_Linger.material`. Write blue copies of the two materials under those names
   (`Particles/Materials/SMOKE_Flare_Blue_Initial.materialbin` / `_Linger`).
3. Make its glow's `Light.Color` blue: 0xFFF02659 becomes 0xFF2659F0.
4. Point the dictionary entry of an effect nothing uses (`Particle_SMOKE_Idle_Exhaust_Smoke_Test`; the game's code
   never names it) at the copy, then update the header's file size.

Making `Particle_SMOKE_Idle_Exhaust_Smoke_Test` then gives a blue flare. The same steps would make a flare of any
colour, or a copy of any other effect.
