# Prop pictures

The Blueprint Builder library's pictures (`assets/props/<prop>.png`, 192 x 152, transparent background) are rendered
from FH2's own models and textures, read with ForzaTech Studio's libraries (installed at `D:\Games\FH2\ForzaTech.Studio`;
change `dir` in the tools if it's elsewhere). .NET 9 SDK. Every step reads the game's
`media\tracks\anthem` (paths at the top of each tool).

1. `dotnet run --project index -- C:/tmp/ft/models.tsv`: every modelbin in the 20 `GeoChunk*.minizip` archives (they
   have no file names): its mesh name (`..._LOD0`) and the textures it names. About 6 minutes.
2. Extract `AssetManifest.xml` from the track's `bin.zip` to `C:/tmp/ft/bin/`, and the prop names
   (`media\audio\AudioCollisionInfo.xml`'s `Name`s) to `C:/tmp/ft/propnames.txt`; then `python match.py`: each prop's
   `.max` (the manifest's `<Mesh Source>`) and its LOD0 meshes' entries, to `C:/tmp/ft/props.tsv`.
3. The textures' GUIDs are in their names (`..._diff_<guid>.swatch`) and in each texture's header:
   `dotnet run --project texidx -- <out.tsv> <guids.txt>` finds them (render lists the GUIDs its materials ask for in
   `C:/tmp/ft/missing_guids.txt` for a second pass). The archives hold small low-quality copies too; render takes the
   biggest.
4. `dotnet run --project render -- C:/tmp/ft/props.tsv <textures.tsv> <out dir> [name filter]`: each prop's LOD0
   meshes with its materials' diffuse textures, a 3/4 view, lit, supersampled; `_sheet.png` shows them all. A
   texture's alpha is only its opacity for alpha-tested materials (the cone's holds something else).

EventLab writes them as textures as it starts (`src/art.cpp`), and the library's tiles bind to them (`src/canvas.cpp`,
the platform's 2.9.3 canvas pictures). 212 of the mainland's 221 library props have one; the rest keep the name-only
tile (their meshes are named apart from their `.max`).
