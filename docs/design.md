# EventLab for Forza Horizon 2: design

EventLab brings the later Horizon games' EventLab to FH2 on PC (Azimuth), as a mod on the FH2 Mod Platform.
This file is the plan: what each feature needs from the game, what's already known (with the mod it came from), what
still has to be found, and the order to build it in. RVAs are offsets from the game's base, 24 Nov 2015 build.

## Features

1. **Menu.** Pause > COMMUNITY: the FORZA HUB tile becomes EVENTLAB, and opens an EventLab hub page laid out like
   FH5's (a big EVENT BLUEPRINTS tile, then MY EVENTS, PREFABS, FIND PREFABS).
2. **Prop placer.** Spawn props in the open world: the game's smashable props, any world model the game has loaded
   (walls, barriers, buildings), and custom models from `mediaoverride`.
3. **Level designer.** A free camera, a cursor on the ground, select one or many props, duplicate, move, rotate,
   delete, undo.
4. **Snapping.** Grid snap, angle snap, and snapping a prop to the end of the one before it, so fences, walls, cones
   and trees line up.
5. **Prefabs.** Save a selection as a prefab; prefabs are files players can share (Discord, websites).
6. **Custom races.** Place checkpoints, pick the race type, laps, car class and number of Drivatars, and race it.

## What the game gives us

### Menu (known, needs a platform change)

- The tile is `PART_Button_ForzaHub` in `A_PauseMenu.xaml` (COMMUNITY tab, grid 3,1), and the PORSCHE tab has
  `PART_Button_Panama_ForzaHub`. Its title is `PauseMenu.str` `0x0B2D` (`IDS_TileTitle_ForzaHub`) and
  `Panama.str` `0xF09A`; EventLab renames only the COMMUNITY tab's (`set_string`, in `fh2mod_init`): the PORSCHE tab's
  tile is left as the game has it.
- Its handler is `0xDBE2D0(page)` (the name is read from the global at `0x2E10AA8`; the PORSCHE tab's at
  `0x2E10818`, handler next to it). It checks the tile has the focus (`0xDC17D0(page, name)`), then fires a
  state-machine event or calls `0x1422F10`. Not focused: `0xDDD560(page, name)`.
- The platform lets a mod's page take over a tile only for Achievements (`kTiles` in `fh2-mod-platform/src/settings.cpp`),
  by hooking its `call 0xCB47B0(page, &out, 0xFE)`. FORZA HUB has no such call, so the platform needs a second kind
  of tile: hook the handler function itself, and open the page when the tile has the focus. That's a small,
  self-contained platform change (a `kTiles` entry with a "function" kind), best offered upstream as a pull request.
- The hub page is then a **page of your own design** (`set_page_xaml`): the game's tile templates, the four tiles as
  `Button`s, slots and `on_button` for what A does. The big tile's picture needs a texture of our own, as a
  `.swatchbin` given to the game with `set_file`; FH2Neon already makes these (`FH2Neon/src/icon_data.h`, `tools/`).
- The tile's picture (2026-12-04): EventLab's own, from the user (a car in long grass); the hub's MY EVENTS tile has a second (a truck at the festival at night). Both square, 512 x 512, as their tiles are (`A_Double_Size_Tile`, `_TileX2`: nothing stretched), made by `tools/make_art.py` into `assets/`, carried in EventLab.dll (`src/art.rc`), decoded with WIC and written as textures at start (`src/art.cpp`); the EVENTLAB tile's set with the platform's `set_page_tile_icon` (API 12), its title white.

### Props (known, from WreckingBall)

- `CWorldCollObjMan` (one per map) owns the world's collidable objects. Its pointer comes from its update,
  `0x384C00(mgr, float, float)`, which is also the safe place to spawn (the game's own thread).
- **Spawn:** `0x369690 SpawnObject(mgr, 0, id, slot, vec4* pos, float rot[12], 0, nullptr)` → slot or < 0.
  `id = (piece << 16) | def` (`0xFFFF` piece = the whole object). Slots: the smallest free one from the set at
  `mgr+0x508`, else `0x37A7D0 RecycleSlot(mgr)`. Object = `(*(mgr+0x290))[slot]`. After it, as the game's
  BreakIntoPieces does: key at `+0xC8`, state `+0x148`, `BindModel 0x377340(mgr, slot, obj, model, m[16])`,
  `+0x124 = id`, `AddPhysics 0x369E80(mgr, obj)`.
- **Catalog:** about 260 smashable definitions (WreckingBall's `def_names.inc`: cones, barriers, fences, hay bales,
  barrels, pallets, signs, street lights, bushes, a few smashable trees). The definition table is
  `*(mgr+0x4C8)`; names are hashed with `0x126E020` and compared with `def+0xC4`. Definition numbers differ
  between the mainland and Storm Island, so props are saved **by name**, never by number.
- **Any model:** `BindModel` draws the object with any model number, and a copied definition with one box shape
  (WreckingBall's `pole_body_def`/`log_body_def` recipe, served through a hooked `0x12CC010` lookup under a private
  id) gives it matching collision. The ~88,000 placed world models (`tp+0xFB78`, 0x70 each: model, position,
  rotation) are the catalog for walls, rails and buildings. A model draws only while it's loaded
  (`(tp+0xF618)[model]+8 != 0`), so the catalog shows what's loaded around the player, and a saved event refuses
  models that aren't loaded where it's placed.
- **Tested in game (2026-12-02):** a prop works as a **loose piece**: `SpawnObject`, state 5, the default key,
  `BindModel`, `AddPhysics` and the wake. It shows where it's put, a car knocks it over, and nothing crashes. The
  cone's whole definition has mass 0.04 and no pieces.
- **Standing props don't work that way (tested):** the game's own standing props are drawn by a *placed world
  model* (`tp+0xFB78`), and their object is only collision. When one is hit, the game hides that placed model by an
  index from the object's identity (`+0xB8`, index at `+0xBC`), and draws the object instead. Ours has no placed
  model, so that index is garbage. The game then crashes (`0x134DDA0`, which hides a placed instance, reading past
  the list) or hides some other world model. Hitting goes through `MakeDynamic 0x368C60` (hooked for ours: only
  `0x377120`, the moving body), and also through another route (WreckingBall's breakable clutter, most likely)
  that the hook doesn't catch. So props are loose pieces until a "no placed model" index is found.
- **Testing tools:** `tools/test/spawn_test.sh` restarts the game, drives into free roam with a virtual Xbox pad
  (`tools/test/pad.py`, ViGEmBus), spawns with `fh2mod EventLab spawn` and drives into it. EventLab logs faults in
  game code for a minute after each spawn (another mod, FH2 Mod Platform for .NET, can end the process before the
  platform's crash report is written). `game+0x13B39A0` faults now and then on its own and is ignored.
- **The car's pose:** `LocalPlayer 0x21E0C0(*[0x34ABA60], 0)`, `0x2DA060(player, &car)` (released through the
  car's vtable `+0x18`); `*(car+0x4C08) - 0x3A0` is its dynamics, position `+0x10`, forward `+0x40` (checked).
- **Staying put:** a prop that must not move or break has its `OnCollision` (vtable slot 0, `0x378230`) swallowed,
  as WreckingBall does for solid barriers. Breakable props are a per-prop option.
- **Staying there:** the game fades a loose piece once the player is ~150 m from `+0xB0/+0xB4` (`0x384A10`), and
  WreckingBall fades non-default keys after 45 s. EventLab keeps its own list of placed props, gives them the
  default key, skips them in the cull (hook `0x384A10` or keep `+0xB0/B4` near the player), and respawns any that
  stream out, so a layout is there whenever you come back.
- **Moving:** WreckingBall never teleports a body. The editor moves a prop by despawning and respawning it (fine
  at editing speed), until a body set-transform function is found.
- **Custom models from mediaoverride** (new meshes) need the `.modelbin` format and a model slot of our own:
  research, after everything else.

### Custom races (partly known)

- Extra Options (`fh2/offline_events.c`) already sets up offline races: Drivatar count (up to 11), grid order, car
  class and division, traffic, through the race options object (`0x98F580` init, byte setters `0x17D9E00` etc.).
  It also adds events with SQL (`Tracks`, `AnthemEventRaces`: `NumLaps`, `RaceModeId`).
- Checkpoints are a vector of 64-byte gates at `ARCheckpointComponent+0xD8` (position `+0x20`, facing `+0x10`,
  half-width `+0x30`); `0x74E9F0` moves the visible gate (CheckpointCop).
- Standings: participant list `*(0x365A808)`, sort `0xFAEF20`, gates counted `+0xC8` via `0xFAD640`, progress
  `+0x60` (CheckpointCop).
- **The hard part is where AI cars drive.** They follow the route's road-network nodes (route `+0x18`) by progress,
  and the route files (`.nt`, `Tracks.Route`, `RibbonConfiguration`) aren't reverse-engineered. The lead: the GPS
  already builds a route from road nodes (`0x6BEC10` builds an EventRoute from the sat-nav). If EventLab can build a
  route through the player's checkpoints the same way and hand it to a race, Drivatars follow roads between the
  checkpoints. Off-road routes (FH5's cross-country) would need more.

### Editor camera and input (known, from ANNA Drone Mode, FH2Mouse, FH2-ModPlatform.NET)

- **Free camera:** ANNA Drone Mode's method. Hook the cockpit camera's update `0x103C590(cam, dt, reset)` and
  overwrite its position (`cam+0x1A0`, `double[4]`) and look direction (`+0x1C0`, `float[3]`) after the original;
  rebuild the view in `0x1034360` with LookTo `0x9A8280`; FOV `0x10340F0`; return 0 from the collision
  `0x103EF50` to fly through things. The camera director (`[0x34ABA60]+0x48+0x98+0x2D0` → view vt`+0x38`) switches
  groups (`0xFE5780`) so a cockpit camera is active. The game takes the camera back beyond ~400 m from the car;
  `SetStreamingFocus 0xF92360(player, pos)` may keep the world loaded around the camera instead.
- **The car stays put:** brake it through its body velocity (`0x12CDCF0`/`0x12E3CF0`, body = car+0x4C08), and
  clear the driving-input permission bit (`*(input+0x38)` deque front, entry+4 bit 1) so it takes no input while
  menus still work. ANNA Drone Mode is a working, tested example of both.
- **Input:** the controller through XInput directly (all four pads, only while the game is in front); the keyboard
  through `GetAsyncKeyState`; the mouse through `GetCursorPos`/`ScreenToClient`, the wheel through a `WH_MOUSE_LL`
  hook (Azimuth swallows mouse messages), all as FH2Mouse does.
- **The cursor in the world:** nothing does it yet. Build the ray from the view matrix (rows right, up, forward;
  translation in the 4th column) and the FOV, and find where it meets the ground with the collision query
  `CollisionWorld::GetPolys 0x12CC730` (triangles in a box; WreckingBall hooks it, so its `world` pointer is known
  there). Which axis the FOV is for, and the matrix's handedness, are to be found in game.
- **Drawing:** no 3D debug drawing. The editor's HUD (selected prop, mode, snap, help) is the platform's HUD layer
  preview (a panel of 8 rows, prompts, chips). Selection shows in the world as a spawned marker prop (an arrow
  sign or cone over the selection) and, for the gizmo and selection boxes, a transparent overlay window drawn with
  GDI+ as Drone Mode's help bar is, from our own world→screen projection.

## Files

- Layouts and prefabs are JSON, UTF-8, in `fh2-mods\EventLab\` (`events\*.json`, `prefabs\*.json`). A prop is
  `{ "kind": "smashable"|"model", "name": "...", "pos": [x,y,z], "rot": [yaw,pitch,roll], "solid": true }`, names
  rather than numbers. A prefab's positions are relative to its first prop, so it can be put down anywhere. Sharing a
  prefab is sharing its file; FIND PREFABS lists files dropped in the folder.

## Stages

Each stage ends with something to try in game. Done ones were tested in game with `tools/test/*.sh` (a virtual
Xbox pad drives the game; screenshots in `C:/tmp/el`).

1. **Menu — done.** The FORZA HUB tile on the COMMUNITY tab is EVENTLAB (the PORSCHE tab's is left alone) and opens the hub, in FH2's own
   style (the game's tile templates): EVENT BLUEPRINTS, MY EVENTS (lists the saved layouts and loads one), PREFABS,
   FIND PREFABS. Needs the platform's new "ForzaHub" tile kind (`fh2-mod-platform/src/settings.cpp`, `kTiles`:
   the handlers `0xDBE2D0`/`0xDBF360` hooked; `tools/deploy.sh --platform` installs it, keeping the old
   `DWrite.dll` in `fh2-mods\EventLab\platform-backup`). Still to do: the tile's icon (it shows the Forza Hub
   logo; `Data_Bound/CU2/ForzaHub.png`), translations of the two new platform sentences.
2. **Props and layouts — done.** (The keyboard keys below were all taken out on 2026-12-04, at the user's request:
   EventLab is controller only; `fh2mod EventLab place|undo` stay for testing.) F7 places the `[Place] Prop` ahead of the car, Shift+F7 takes the last away;
   `fh2mod EventLab place|undo|clear|save|load|list|layouts|catalog|status|survey`. Layouts are JSON in
   `fh2-mods\EventLab\layouts`. Props stay: spawned within 130 m, put back 80 m after they're knocked (`[Props]
   ResetRadius`). The catalog is the 763 names in `media\audio\AudioCollisionInfo.xml`, 261 of them on the mainland.
   Coming back after driving more than 150 m away (the game removes the props) respawns them: confirmed in game.
3. **Editor — done.** F9 or LB+RB+D-pad up. The camera leaves the car (the cockpit camera's update, view and
   collision hooked; the car braked and its driving input held), flies level on the left stick, RT/LT up and down,
   and keeps 1.5 m above the ground. The cursor is a ray through the world's collision triangles (`GetPolys`).
   A places, X selects (several), LB held moves, D-pad up/down turns 15 degrees, D-pad left/right changes the prop,
   Y deletes, B leaves. The HUD layer shows the bar, a panel and, on its canvas, a cross and rings on the selected
   props (the projection uses the field of view as the vertical one: checked in game). Props stand asleep where
   they're put (`[Props] Wake=0`) and a car still knocks them over.
4. **Snapping and duplicating — done.** L3: snap off / grid 1 m / line (A fills the line from the last prop to the
   cursor with copies spaced by the prop's size, facing along it; `[Snap] Spacing`). View duplicates the
   selection; R3 unselects.
5. **Prefabs and files — done.** RB+View saves the selection as `fh2-mods\EventLab\prefabs\prefab-<time>.json`
   (positions from its middle); prefabs follow the props in the D-pad's list and A puts one down, turned. The hub's
   PREFABS and FIND PREFABS list them and pick one for the editor. RB+A saves the layout (MY EVENTS loads it).
6. **Routes — done.** The hub's CREATE ROUTE (or `fh2mod EventLab route`) starts
   route mode once the player's back on the road: the car's spot is the start line; D-pad up / Insert places a
   checkpoint across the road, down / Backspace takes it away, right / End finishes point to point, left / Delete
   cancels, View / B opens the Blueprint Builder (the editor). Driving back across the start line after two
   checkpoints and 300 m offers a circuit: for 10 s right / End finishes it as one (the bar's prompt says
   Circuit); driving on, the route stays point to point (it closed itself at first, which made sprints that
   pass the start hard to make). LB / Page Up sets the gate width (Narrow 8 m, Normal 14, Wide 20, Extra wide 28):
   the last gate's, and the next ones'. Checkpoints are marked with the game's own red checkpoint smoke (below), the
   start and finish also with the Horizon teardrop flag (`GEN_OBJ_Flag_Sail_Green` stands in for smoke if making it
   ever fails); the route is saved in the layout's JSON (`route`: type, length, laps,
   best, gates). The HUD layer shows the bar and tip card. While creating, the free-roam Drivatars' pool is emptied
   (`FreeroamDrivatarComponent` update `0x55E9A0`, as Extra Options does): no new ones come, and those about are
   despawned (see "No AI while creating" below; they were stopped at first). The traffic goes too: the traffic
   and festival loading managers' GetMaxActive (`0x83EC00`, chains with TrafficDensity's slot hooks) gives 0, and from
   `CarSpawnModule::Update` (`0x729A70`) the game's own `DespawnTraffic` (`0x7257E0`, false: at once) runs when
   creating starts and its spawn (`0x725900`) when it ends.
   - **Pad layers:** the platform's latched layers hide the d-pad and View from the game (opened from the input
     update only while the game takes driving input), but its presses are delivered only from the controller slot
     the game calls active, which with FH2Mouse's keyboard is another slot than the pad's. So EventLab reads the
     presses with XInput itself and uses the layers only to hide the buttons. The platform's `FH2_PAD_LAYER_WORLD`
     check said the driving view was off screen while driving here, so it isn't used.
   - **Checkpoint smoke (smoke.cpp):** the game's route checkpoints (`0x4C4540`) make each gate side's smoke with
     `0x12840C0(particleManager [0x367A7B0], shared_ptr* out, "Checkpoint_FX", "SMOKE_Flare_Smoke", Matrix44*, 0)`,
     then apply an overrides block (`0x288000` init, `+0x3D`/`+0x3E` = 1, `0x2996D0(ps+0x2E0, &block)`, its
     std::function at `+0x170` destroyed by `0x107D360`) and set `ps+0x9E = 0`, `+0x9F = 1`, u16 `+0x9B = 1`
     (`0x4B5E80`). Dropping the shared_ptr (`0x4AAB30`) takes it away. EventLab does the same for gate sides within
     260 m (40 at most); a side that doesn't move keeps its smoke. Tested in game. Particles.zip has no other
     flare colours as systems (`_Composite_Flare_1..7`, `Flare_*` textures: maybe later, for FH5's flare colours).
7. **World models as props — first version (worldmodels.cpp; tested 2026-12-03).** The editor's L3 copies the world
   object at the cursor (a festival hall, a stage, a barrier): the copy is a prop named `model:<track>:<number>`, made
   as props are but drawn with the world model (BindModel) and with no physics.
   - The world's placed models are CTrackPresentation's (`tp`, learnt from 0x132D540(tp, &index), which makes a
     collision placement's instance as its tile streams in): render placements `tp+0xFB78` (0x70 each: model +0x10,
     detail bits +0x1C, 0x40000 the closest of 4; position +0x38), their instances `(tp+0xF630)[i]` (world matrix
     +0x20; some are all zero), model resources `(tp+0xF618)[model]` (TrackRenderModel11; +0x08 its info while asked
     for: the model's box, 3 axis rows, centre +0x30, half sizes +0x40). Found through the deferred
     ITrackPresentation's named params objects (Trinculo's IDA-made PDB) and two research passes over the exe.
   - **Collision:** the mainland's collision placements (`tp+0xFB90`) are whole 100 m chunks, not a template per
     model, so a copy's collision is the triangles CollisionWorld::GetPolys gives inside the original's box (records:
     word 0 the surface, indexes +4/+8/+0xC, the face's normal +0x10), kept in the model's own space in
     `fh2-mods\EventLab\models\<track>-<number>.json` and added, moved to each copy, to every query that meets it
     (the editor's GetPolys hook; the car's queries come through CompoundCollisionWorld 0x12CCC10). Tested: a car
     drives up a 2-triangle ramp (one-sided, normal (b-a)x(c-a): with both faces it fell through), and stops against
     the copied hall's stairs. Many small festival pieces (towers, lamps, flags) have no collision of their own: their
     copies are decorations.
   - **Staying drawn:** a model is loaded only with the PVS zones that list it. EventLab sets its "permanent" byte
     (+0x11, as the game does for models a track keeps, vf127) and its textures' (+0x08), once it's loaded; a copy far
     from its original after a restart gets its model from the original's zone: EnableCinematicPVSZone
     0x1330100(tp, zone) for a moment (zone: CHexZoneTopography vf5 0x1889D20(*(tp+0xF7E0), x, z)), on the
     presentation thread (after vf90 0x1359CD0, which reads that list), then pinned 4 s after it's loaded (vf3
     0x138D2B0), then DisableCinematicPVSZone 0x132F580. Tested: the hall copied at the festival, drawn 3 km away in
     the hills, also after a restart.
   - Open: sharing (a layout or prefab with copies needs their files in `models`), pictures and names of the copied
     objects (they're "World object <number>"), standing props' own collision objects (none found linked to placed
     models yet).
8. **Races — time trial done; Drivatars racing it: first version (ai.cpp).** MY EVENTS: a layout with a route offers "Race it"
   (or `fh2mod EventLab race [layout]`). A rolling start: follow the red smoke to the start line (the tip says how
   far and which way); crossing it starts the clock. Only the next two gates smoke; each checkpoint shows its split,
   a circuit counts laps (the route's `laps`, 3), and the finish shows the time; a new best is saved in the layout's
   file and shown on the bar. D-pad down / Backspace restarts (drive back across the start), left / Delete quits.
   The clock only runs while the game takes driving input (not paused, no menu). Tested in game (race_test.sh).
   Drivatars racing it (ai.cpp, tested at the festival): as the clock starts, the `[Race] Drivatars` (5) free-roam
   Drivatars within 250 m get the route: the gates after the start line (all laps) snapped to road nodes (a gate
   with no road within 150 m is left out), as a target list in mode 3 (RaceTargetedFreeroam's road speeds), as
   `0x18EA570` does for road trips but with mode 3's updater (+0x180) and speeds (+0x298). Their other mode changes
   are refused while they race (the mode setter 0x18E8320 is hooked, which also lists the drivers). Each one's
   progress is counted as it comes near where it goes through a gate (the gate's road node; the next gate or up to 3
   further, so a missed gate or one off the road doesn't stop the count); the bar shows the player's place (POS 2/6)
   and the finish says it. Afterwards they're set back to mode 1 (free roam).
   - **Staying in the race:** free roam parks Drivatars it no longer wants (about 270 m from the player): an AI car
     object flags itself (+0x92) and counts down (+0x94, 0x18EFA40), then `0x18D5300(car object)` switches its driver
     (+0x38) to mode 0 and parks its car (+0x10); `0x18D52F0(obj, 0)` jumps there too. Hooked: a racing Drivatar's is
     refused and its flag cleared (found by scanning the stack for return addresses when the mode-0 change came:
     0x18D5313 < 0x18EFAAC < 0xA77768 < 0xF62239 < 0x18EF28F < 0x84356B, the AI car's update). Tested: three
     Drivatars raced on 850-1160 m from the parked player, 8-12 gates of 66 along, a minute in.
   - **Before the start:** when a race is armed, the Drivatars within 400 m of the player get a one-gate route, the
     start line; at the end of a target list they stop and wait (tested: two of three stopped 6 m from the start
     line and stayed a minute; one stopped 108 m short). The clock's start gives the ones within 250 m the race.
   - Seen in game: they drive the route at speed (about 90 km/h through the festival roads). Limits: roads only,
     the AI's own line between gates, and no grid: they wait wherever they stopped near the start line (AI cars aren't moved).
   What the game does (2026-12-02, from the exe; [C] confirmed in code, [G] guessed):
   - **A race's route** [C]: `Tracks.Route` in `gamedbRC.slt` → `media\tracks\anthem\trackroutes\RouteNNNN.nt` (XML
     locators: `route_waypoint_%03d`, `route_checkpoint_%03d_left/right`, `start_location_%03d`, `finish_line`) and
     `media\openworld\anthem\aitracks\RouteNNNN.owt` (the AI's track: 'FTWO' v3; branches of 0x30 (first node, next[3],
     count...), nodes of 0x30 every ~2 m (centre float4, half-width float4, 4 uints not decoded)). `AITrackComponent`
     loads the .owt (0x720D0B), `TrackLoader` parses it (0x18E0480/0x18E0300).
   - **Routes from points** [C]: `0x3209B0` snaps each `route_waypoint` to a road node with
     `0x1917040(navWorld, const float4*)` and plans with `0x191BAD0(RoutePlanner*, Navigation::Route* out,
     const std::vector<Node*>*, int maxNodes 0x1000, 0)` (planner made by `0x1914270(planner, navWorld+0x20,
     RoadSpeeds*)`, as at 0x320D0F-0x320DA7). `Navigation::Route` (ctor 0x19141F0): nodes at +0x18/+0x20.
   - **An AI car's driving** [C]: its `Festival::Behavior` (from a car entity via 0x3D2D10): mode at +0x280, set by
     `0x18E8320`; 2-5 TargetedFreeroam kinds (2 TargetedFreeroam, 3 RaceTargetedFreeroam, 4 RoadTripRoute, 5
     RoadTripNoRoute), 6 a navigation route, 7 a racing track (.owt). `0x18E94A0 SetRaceTrack(driver, shared_ptr<Track>*)`
     (mode 7, or 6 with none). `0x18EA570(driver, std::vector<Node*>* targets, int start, int mode)` gives a car a target
     list (road trips' `SetAllFestivalAIRoutes`, 0x728620), planned with 0x191BAD0 from its own node.
   - **Spawning a race's cars** [C]: race_flow.xml: `LoadFestivalCars` 0x8ADA70, `RouteAssignment` 0x9100D0,
     `PlaceCarsOnGrid` 0x8EA730 at the `start_location_*` locators.
   - **Plan:** first, target lists: snap the gates to road nodes, and give free-roam Drivatars near the start the list
     (mode 3, racing speeds) — roads only, the AI's own line between gates. Later, a generated .owt for off-road
     routes and the game's own racing behaviour.
   - **The game's own races (2026-12-02, from the exe and data; [C] confirmed, [G] guessed):**
     - *Starting* [C]: a `race_activation` (TriggerZones `tz_race_activations`, an `EventRaceId`) runs
       `race_trigger_activation.root` (waits for `ARUIActivateButtonPress`) > `offline_race_entry_flow`
       (`career.set_current_career_race`, car screen) > `prepare_offline_race_activation`: `PrepareRaceOptions`
       (`CareerRaceOptionsComponent` 0x47E570 reads `AnthemEventRaces`: TrackId, NumLaps, RaceModeId,
       NumberOfAIDrivers) writes the track id into `CGameOptions` (`*(*(0x34D6348)+0xB0)`, vfunc 0x1F, set 0x17D9E60,
       +0x148; get vfunc 0x1E). Then `entities_route_race`'s `RaceRouteEntityCreateComponent::OnAdded` (0x61DF90)
       reads it and makes `route` (template `route_race_fixed`: the .nt from `game:\media\tracks\%s\trackroutes\%s.nt`,
       0x5E7A98; RouteId; ai_track RouteName) and `race_<id>` (template `race_flow`).
     - *race_flow.xml* [C]: pre_race (setup_game_players, score manager, route_assignment, grid ordering,
       `hud_checkpoint.LoadRouteCheckpoints`, PlaceCarsOnGrid, rollup) > `global.start_race` > `321_countdown`
       (StartRaceCounter, enable_car_control) > race > `wait_for_end_condition` > post_race (`RaceFinished`, results
       `ui_screens.show_event_results`, rewards) > quit (`QuitRace` > `RaceQuit`, unload_festival_cars, free roam
       entity group). Restart: `RestartRace`.
     - *Ending* [C]: a car's gate tracker 0x13DF6C0 (gates +0/+8, next +0x80; +0x8F finished); the participant update
       0xFB3B20 times it (+0x58, splits +0xA0/+0xA8, finish +0x78) and sets state 1 (0xF99890); state 2 [G] via
       CGameManager 0xFA4860; `WaitForEndCondition` 0x963DE0 fires onFinish at the local participant's +0xE0 == 2.
     - *Race encounters* (1v1 vs a free-roam Drivatar) [C]: `RaceEncounterBegin` (event 0x34BE958; broadcast
       0x1903CD0(component, eventId*, payload*), ids from 0x19048A0(out, name)); RaceEncounterRouteComponent
       (vtable 0x2CB1EB8): destination 0x622F00 > SetDestination 0x628340(this, float4*); route plotted 0x626C70 adds
       the finish gate with 0x742B40(ARCheckpoint, float4*, float4*, float4*, width, height) to ARCheckpoint+0x1D0,
       shown by LoadDynamicCheckpoints 0x74B340; RouteComponent::Update 0x6257C0: progress >= 1 > RaceEncounterWon
       (0x34BE898), the opponent's or too big a gap > RaceEncounterLost (0x34BE7B0).
     - *Ways in*: (A) hijack a race encounter: our finish via 0x628340, our gates via 0x742B40 (one opponent, roads,
       won by sat-nav progress [G]); (B) a real race: a `Tracks` + `AnthemEventRaces` row (database), our own
       RouteNNNN.nt from the gates, our track id written after 0x47E570 on an activation: the game does grid,
       countdown, AI, laps, results. Blocker for (B): the .owt AI track (4 node fields not decoded), or AI cars kept
       on ai.cpp's target lists.
   - **From FH2-TrackLoader (Trinculo54, suderek) and suderek's FH2_TopGearDLC (read 2026-12-02):**
     - TrackLoader is mostly plans so far; its racing part ("routes, grid, AI lanes, races and Drivatars") is still to
       be filled from Trinculo54's FM5 import pipeline, which raced Drivatars on Le Mans in FH2 but isn't public.
       Its notes: new rows (Tracks, Environments) from id 10000, added with SQL that never replaces a stock row; a
       race's route id, track id and event id are the same number.
     - TopGearDLC's `build_dunsfold_garage.py` writes a route file the game reads (`trackroutes/route5001.nt`, served
       from `mediaoverride\tracks\<media>\trackroutes\`): `<TrackLocators>` of `<Locator Version="3">` with Name,
       GUID, SceneTransform (`value._11`..`_44`, the position in `_41`..`_43`) and AttachTo, named
       `route_waypoint_%03d`, `route_checkpoint_%03d`(`_left`/`_right`), `start_location_000`, `finish_line`.
     - Its `Tracks` row shows the columns a race needs, among them `Route`, `StartLine`, `FinishLine`,
       `DefaultStartGridPositionsId`, `StrayWarningDistance`, `StrayTeleportDistance` and `UseCrossCountryAI` (the AI
       off the road network).
     - `track_flow.h` registers a state flow of its own at runtime: a Builder (0x98 bytes, ctor 0x191FDF0, vtable
       0x2CA16F8), LoadFile 0x867E50(builder, "game:\media\StateFlow\<group>.xml", ...), ValidateGroup
       0x1928B10, FindGroup 0x1922E20, through the GameStateMachineModule (0x3EB640, vtable 0x2CA1740). Its flows are
       built from the game's own states (global.*, garage.*, ui_screens.*) and entity groups with RoutePresentation
       (`ApplyRouteChange`): the way EventLab could run a race flow of its own on its own route.
     - Neither has the .owt (AI track) writer.
   - **The full race (gamerace.cpp; working, tested 2026-12-03):** MY EVENTS > "Full race with Drivatars", then any
     race started from a championship runs on the EventLab route as the game's own race (grid, countdown, Drivatars,
     the game's checkpoints and smoke, progress, results). What it took:
     - The id the race reads (CGameOptions +0x148, getter 0x17D8B70, hooked) is the route's id (`Tracks.Route`),
       not a track id: EventLab's own route id is returned for it while armed.
     - The override folder is only seen for files that are there when the game starts: route files written during
       play were never read (served as a stock route's, the stock file; as a new id, no file: every car at the world's
       origin). Pointing the paths at `game:\mediaoverride` (instruction hooks at 0x5E7A9F, 0x10DDAA3 the locators'
       loader, 0x720D12 the AI track's) doesn't open either. So EventLab keeps a pool of route ids, 9900-9903, whose
       `Route<id>.nt`/`.owt` are claimed (set_file) at every start, so they're there when the game starts, and
       rewrites one with the route chosen (a new one each time: the game keeps a route it has read).
     - Route files written as the stock ones are (`Locator Version='2'`, `GUID value='0'`, no byte-order mark); the
       AI track from the line driven in route mode (recorded every 2 m, saved as the route's `line`), or else the
       game's road planning through the gates (its node list comes destination first: reversed by which way reaches
       the next gate soonest; off-road gates can't be planned, so drive the route again to record its line).
     - Tested: race 1381's start point (2321, -3636) teleported to, X, A: the cars on EventLab's grid at the festival,
       the first checkpoint's smoke, Drivatars racing, 39% progress after it.
     - Started from EventLab with no race of the save's (tested 2026-12-03): as Storm Island's heats start from free
       roam, `RaceToRaceComponent::TransitionDirectToRace` 0x671320(self, eventRaceId) on the free-roam entity's
       `freeroam_to_race_switch` (the instance whose TargetFlow, std::string at +0xE8, is
       "...activation_flow_race_to_race"; instances recorded by hooking its ctor 0x64EF30 and dtor 0x657AD0). It makes a
       race start point on the spot and starts its flow: the race's menu (Start Race Event, difficulty, grid) comes up at
       EventLab's start line. The race under it: AnthemEventRaces 1 (P2P, 11 Drivatars) for a sprint, 210 (LapsRace,
       3 laps, 11 Drivatars) for a circuit; its name and laps are that race's. (Driving into a stock race's start point
       and pressing X for the player was tried and dropped: the game's races come and go.)
     - **Rule (the user, 2026-12-03): never a championship's race under EventLab's** (it'd count for that
       championship and ruin a career). The championship-style start above is removed; the full race is only the solo
       one (HORIZON SOLO: the online route start point, run offline by Extra Options' Show All Events flow, career race
       cleared).
     - **The solo race works (tested 2026-12-03):** MY EVENTS › Full race with Drivatars starts the game's own online
       route start point for route 251 (D'Orcia Circuit, AnthemOnlineEvents 98; a free-roam online race, not a
       championship's): its entity (0x1908000), `activation_state_machine` (0x19048A0 + 0x3CFE20), started (0x564320).
       EVENT OPTIONS → car → the race's menu → 11 Drivatars, 3 laps, on EventLab's route 9900 (the route id swap);
       checkpoints count; quitting gives free roam back and the route id back. Needs Extra Options with Show All Events
       on (its apply/prepare hooks 0x8161c1/0x7d7ee8 only take over then, and prepare matches the options page's owner,
       so it must be a real start point: one EventLab made crashed the page or was refused).
       Finding the start points: they're made by the RTTI factory (`CConstructor0<NetworkRouteActivationComponent>`,
       ctor 0x7FDEE0) at boot, before EventLab's hooks are in, so they're recorded by their update, vtable slot 4
       0x80F390, as well (`[Race] Solo=0` hides the option).
     - Names: Trinculo's IDA-made `forza_durango_release_final.pdb` (in the game's Mount folder; publics only, RTTI
       class / vfN names and states) dumped with `llvm-pdbutil dump -publics` to C:\tmp\re\pdb\names.txt.
     - The race's name (tested 2026-12-03): a route has a `title` (named after CREATE ROUTE finishes, or MY EVENTS'
       Rename race: typed, or letters picked with the d-pad, while `editor_hold_input` keeps the car from driving).
       While EventLab's race is armed, 0xB4E040 (ShortDisplayNameAllCaps of a track, the race's menu, results...)
       gives the title for the host's track (its event's `AnthemOnlineEvents.TrackId`, asked of the game's database),
       made with `MakeDisplayString` 0x323310(&out, utf8, -1). Tested: the race's menu says the name. Other name
       queries not hooked: 0x987030 (DisplayName, EnvironmentId, Ribbon) and 0xE877B0 (ShortDisplayName).
     - **Circuits laid out as the stock ones (tested 2026-12-04, the user's AIRPORT circuit, 2 laps):** all 58 stock
       circuits put the last checkpoint on `finish_line` and the first one further on; their waypoints are a loop
       from `finish_line` round to it again; their grid is 12-34 m behind the line; and their `.owt` line starts well
       before it (the finish is 35 m or more along). EventLab writes them so: checkpoints gates 1..n-1 then the start
       line, waypoints start line..gates..start line, the grid 15 m back, the line turned to start 150 m before the
       start line. Each part was needed: with the start line as checkpoint 000 the checkpoints stopped after lap 1;
       with the line starting on the finish the start's crossing counted as a lap; with waypoint 000 at the next gate
       the game called the checkpoint missed at GO and respawned the car. Sprints are unchanged (their start line is
       no checkpoint; waypoints and checkpoints are the gates after it).
     - **Waypoints every 100 m along the line driven** (with each gate's own, in order): the game takes a car far from
       the waypoints' path as going the wrong way and respawns it, so off-road curves between far gates (920 m on the
       AIRPORT circuit) respawned the player. 9 waypoints there became 35; half a lap off-road ran without a respawn.
     - Open: the laps default is route 251's; the first launch after installing may not see the pool's files yet
       (a second launch does); the intro card isn't checked.
9. **Custom models** from mediaoverride.
10. **Pictures — of layouts and prefabs, in the hub (pictures.cpp; tested 2026-12-03).** Saving a layout or prefab (the
    editor) or a route (route mode) captures the view from the screen (GDI; the top middle, x 15..85%, y 0..62%,
    clear of the editor's panels and the game's HUD), scaled to 512 x 256, as `<name>.swatchbin` beside its .json.
    - The format: a "burG" 1.0.1 bundle, 0x53 bytes of header copied from the game's ControllerIcons
      Bumper_Silhouette (32 x 32, format 0xAD: 32 bits R G B A) with its sizes changed (file 0x0C, data 0x20 / 0x24,
      width / height 0x40 / 0x42 and 0x46 / 0x48), then the pixels in 8 x 8 tiles row by row, Z order in a tile.
      Shown exactly at 512 x 256.
    - Showing: the platform takes images only from the game's texture folders, or loose files there: so
      `ui\textures\Anthem\EventLab\sNN.swatchbin` (XAML `/ForzaUI;component/Textures/Anthem/EventLab/sNN.png`).
      Like the route files, they're written as EventLab starts (32 slots: the newest pictures, the rest grey spares);
      the game reads a slot again each time a page shows it (tested: rewritten while running, the new picture showed).
    - Not in the editor's prop strip: the platform's HUD canvas takes no pictures (Source is refused there).

## To do (from the user, 2026-12-02)

1. **A ghost of the prop while placing — done (blinking, not see-through; tested).** A copy of the prop without
   physics at the cursor, made again as the cursor moves. The game can't draw a prop half-transparent: the fade at
   `+0x120` leaves it solid below ~0.09 s and hides it for good above (tested at many values), so the ghost blinks
   (0.7 s shown, 0.3 s hidden) instead.
2. **On the ground by default — done (tested).** Props go on the ground at the cursor; the editor's HEIGHT row moves
   the next props (and the selection) up to float or down to sink in, 0.25 m steps (-3 m to +10 m).
3. **Solid or knockable, per prop — done (tested).** The editor's TYPE row: Knockable (a loose piece, asleep until
   hit) or Solid (`"solid": true` in the layout and prefab files). A solid prop's body is made with mass 100000: the
   definition's mass (`+0x9C`) is what `AddPhysics` gives the body, so it's swapped for that call and put back (the
   definition is shared). Tested with a square hay bale: at its own mass a car sends it 46 m, solid it moves 0.6 m
   and the car glances off. Changing TYPE changes the selection too (made again).
4. **A prop picker — done as a strip of tiles, without pictures (tested).** On the editor's PROP row, a row of five
   tiles above the bar (the chosen prop in the middle in FH2's orange, its neighbours either side, the count above),
   as the Garage's upgrade parts are; holding left/right runs through the props. The blinking ghost at the cursor is
   the picture. Real pictures need textures of our own, and the game's are Xbox One GPU-tiled (`.swatchbin`, format
   bytes `2d..48`/`2e..b8`, sizes padded to 32 px; neither linear BC3 nor linear 8-bit decodes FH3's ANNA masks
   right), and the HUD canvas takes no pictures at all; so pictures wait for a swatchbin writer.
5. **No ANNA or NitroSystem while creating — done (tested).** While route mode or the Blueprint Builder is on,
   NitroSystem's NOS is blocked (`NitroSystem.Control`) and FH2 ANNA is blocked (its new interface version 7,
   `set_blocked`/`is_blocked`, added to FH2 ANNA for this: hidden, closed, its d-pad the game's, voice ignored;
   `creator_tick` in drivatars.cpp). Needs an FH2 ANNA built from its repo with that change (not yet released).

Done since: SNAP's ENDS mode (end-to-end snapping, as FH5's attachment nodes do it by hand): the cursor on or near a prop puts the next one against the end on the cursor's side, in line and facing the same way (its bounding radius standing in for half its length, times [Snap] Spacing), and on down the line past ends already taken (tested: three wire fences 3.4 m apart in a line). Done since: turning a selection turns it about its middle as a group (`world_turn`); undo (R3 in the editor, 30
back: a snapshot of the layout when a button that can change it is pressed, kept if it did change; tested).

Also still to do (as of 2026-12-08; done since: Drivatars racing a route, world models, the route creator's look, the
EVENTLAB tile's icon, pictures, renaming prefabs (PREFABS' Y), translations): offering the platform change upstream and
the pad layer's active-slot issue (both with the platform's author), release. FH5's flare colours: not possible, a
workaround is used.

**Translations (2026-12-08):** every player-visible text goes through `FH2_TR` (keys `editor.*`, `opt.*`, `route.*`,
`event.*`, `hub.*`, `help.*`, `hud.*`, `cat.*`, `race.*`, `misc.*`), listed in `l10n/EventLab.pot` (the platform's
`tools/l10n/extract.py`), translated into all 15 of the game's other languages (`l10n/*.po`) and built in as
`src/eventlab_l10n.inc` (`po2inc.py`). The game's fonts (`ui\Fonts.zip`, `fontsettings.xml`) decide what can show:
Anthem A-D have every Latin letter the game's languages need; Japanese, Korean and Chinese fall back to fonts of 1169,
850 and 1669 characters and Russian to Verdana, and every .po was checked against them. The HUD canvas's XAML (help bar
words, fixed labels) is written once at start, in the language the game had last time. Race titles go to the game's
MakeDisplayString, which reads the Windows code page: `game_text` (gamerace.cpp) falls back to English when the code
page lacks a letter.

The library's object names (about 1000, made at run time from the models' names) are a second table: their tidy English
in `l10n/objects/objects.pot` (msgctxt `obj.<name as made>`; `src/eventlab_objnames.inc`, from it, is the English the
code shows), translations in `l10n/objects/<lang>.po`, built as `src/eventlab_objects_l10n.inc`
(`eventlab_object_translations`, added after the main table). Snapping still goes by the made English names
(`library_key`). Capitals and cutting long names go by letters, not bytes (`text_upper`, `text_cut`).

## FH5's route creator and Blueprint Builder (2026-12-04)

The user asked for both to work as FH5's (`docs/fh5-creator.md`, written from their notes and from running FH5). Done
and tested in game; it replaces the stage-3..6 controls above (the d-pad route keys, the left-side editor menu, its
SNAP/HEIGHT/TYPE rows and the PROP strip).

- **One canvas for both** (`canvas.cpp`): the HUD layer's canvas carries every in-world screen: the Blueprint
  Builder's HUD (mode, camera tag, OBJECTS budget bar, Props Selected, the held object's card, (L3) CAMERA MODE, the
  crosshair ball with a hand over objects, the sphere selection's ring, the selection's markers), its library (tabs,
  strip, the chosen object's yellow-tag name), MORE OPTIONS (a list), the route creator's ROUTE
  LENGTH and checkpoints, SAVE ROUTE (the route's outline on a blueprint grid, 64 segments), the event page
  (EVENTLAB: rows, ROUTE PREVIEW, the row's description, the flyer), dialogs in the look of FH2's
  `A_MessageBox.xaml`, and FH2's own help bar (`A_Style_ButtonBar` with the game's `ControllerButtonControl`s, one
  switch per item; its scale shrinks when the items wouldn't fit). Values are set from any thread and flushed once a
  frame; only changes reach the game.
- **Platform changes for it** (the EventLab fork): the canvas allows 384 numbers, 96 texts of 256 characters and
  1024 bindings (it was 32 / 16 / 64 characters / 64); the page's binding budget is 4096.
- **Blueprint Builder** (`editor.cpp`): FH5's modes and buttons (see the README). Held objects are the world's
  ghosts (`world_ghosts`: up to 24 at once, turned in yaw, pitch and roll, made again only when they move; the game
  counts a ghost's triangles in its collision, so the cursor's rays skip spheres round what's held, above its
  base). ORBIT CAM keeps a pivot on the ground (a ray down from 40 m above it each frame). Library categories:
  `categories.cpp` sorts the map's props by name into FH5's tabs; Gameplay, Roads & Racing and Natural are
  knockable, the rest solid. Leaving asks SAVE AND EXIT / EXIT WITHOUT SAVING (from route mode, RESUME ROUTE).
- **Time of day and weather** (`env.cpp`): `TOD::SetTime` 0x197AEC0 on `*(LocalPlayer(0)+0x480)` (seconds at
  +0x10; +0x24 stops the clock, as the StopTimeOfDay state does); `Weather::SetControl` 0x1981860 on
  `*(LocalPlayer(1)+0x488)` with a control naming a preset of `media\weather\Presets.xml` (found by 0x1981E00), and
  0x1981C80 to let it go. Previews in MORE OPTIONS; the event's settings apply to its race; both are put back after.
- **Route creator** (`route.cpp`): X places a checkpoint with the car held (left stick slides it, triggers widen it;
  cones show its ends while it moves, its flares once it settles), Y is the game's rewind (a jump of more than 8 m
  cuts the line back to the nearest point and drops the checkpoints placed after it), View the Blueprint Builder,
  Menu ROUTE OPTIONS. Crossing the start line (two checkpoints, 300 m) makes a circuit. SAVE ROUTE, the keyboard for
  its name, ROUTE CREATION COMPLETE, the event page. Its pad layers: `Route` (X, Menu, View) while driving,
  `RouteMenu` (everything) while a screen is up, `Race` (the d-pad) while racing.
- **Events** (`layout.cpp`): a route has `description`, `tod`, `weather`, `drivatars`, `tested` (a finished
  race sets it) and `published`. Checkpoints are always the game's red flares (the user's choice; FH5's Flag / Blue Flare
  types were dropped: FH2 has no blue smoke, and a flag's cloth isn't drawn on a piece EventLab makes). PUBLISH (once tested) copies the event's files to `fh2-mods\EventLab\published`.
- **Checkpoints (2026-12-04, from the user's notes):** X pulls the camera back as FH5's (`editor_view`: the editor's
  camera in a view-only mode, 9 m behind and 3.5 m above the car, looking just past the gate, the field of view 10%
  wider; no HUD or buttons of its own). The gate starts four car widths wide (8 m) centred on the car, and is kept between a car's width (3 m)
  and the road's, inside its edges (its two flares move with it: a particle system keeps its place in four matrices whose position rows
  are at +0x110, +0x150, +0x190 and +0x1D0, found by searching one for the point it was made at; written each frame,
  it emits from the new place, so there's no trail of re-made smoke; `smoke_preview`). The road is measured across from the car, 0.5 m at a time, until the ground's
  surface changes (`editor_surface_at`: the collision triangle's word 0, its low 16 bits; 0x0008 on the festival's
  asphalt, 0x000C on a mountain road, the high 16 change per triangle) or steps over a metre. The
  help bar adds Move Checkpoint (left stick) and Narrow / Widen (LT / RT).
- **CREATE ROUTE closes the menus (platform `close_menus`, API 12 in 2.9.3):** a HUD page can only leave by "back", so
  the platform's page node in pause.xml sends back through `global.check_bool_sticky` on the game's own
  `CarMeetEnteredViaQuitShowdownForSolo` (a one-shot flag the flows set and clear straight away): set, it clears it and
  goes to `unpause_and_exit_to_hud` (where the pause menu's own B goes); unset, back to the pause menu. close_menus sets
  it as States::AddSticky does (name to id 0x87ECA0, the bool type 0x18A1F60 / 0x189FF70, "true" parsed 0x18A0170, a
  copy 0x1898190 stored by 0x940720 in the UI manager *0x34E43B8) and makes the page go back (its vtable +0x518). The
  named UI events (0xDA7500) were tried first: an event fired from a page that didn't register it calls a null handler.
- **No AI while creating:** as the game's own flow clears the roads (global.xml: ai_spawning_mode_none, then
  ai_despawn_both): the spawn mode (CarSpawnModule +0x1DC, bit 0 traffic, bit 1 festival, the free-roam Drivatars;
  SetSpawnMode 0x92EAF0 writes it) set to none, then `DespawnTraffic` / `DespawnFestival` (0x7257E0 / 0x7257A0, at
  once). Every Drivatar goes (the game parks its unused drivers under the map). When creating's over the mode goes back
  and 0x7258E0 spawns both. Without the mode the despawned Drivatars came straight back. (Stopping them instead, and
  giving their driving back after, aborted the game once a stopped one had been deleted: a pure virtual call.)
- **Flares are stopped, not only let go:** as the game's checkpoints do (0x4C4830): 0x12984B0(ps) stops it emitting (what's
  out fades), then the reference goes; only dropping the reference left a flare burning for good. (0x1284790, the kill
  at once, crashed the particle update afterwards, so it isn't used.)
- **Menus as FH2's:** each row is an FH2 menu tile (Shared_TextMenus.xaml): the focus colours change at once and the
  tile comes forward over 0.36 s (circle ease; ZOffset -50 there, a 3.5% scale here, eased per row in code); no
  separate highlight bar, no shadow.
- **TEST DRIVE is the game's race, alone** (`gamerace_test_drive`): the solo race on the route with the game options'
  Drivatar count getter (vfunc 0x17D8A50, +0x248) answering 0 and the car count (0x17D8A70, +0x228) 1 while it's
  EventLab's (writing the fields wasn't enough: Extra Options writes them on Start and the grid still had 11). Passed
  when the gates are crossed in order to the finish (tracked from the world update); then `tested` is saved and the
  event page opens again. Rivals wasn't used: it belongs to a stock track, so it would download that track's ghost and
  upload test times to its online leaderboard.
- **One pair of flares in the game's race:** while a race runs on EventLab's route, EventLab's own checkpoint smoke is
  off (`smoke_only(-1, -1)` as the route is taken); the game's race has its own.
- **Leaving clears the world:** route mode's end (Quit, the event page closed, ROUTE CREATION COMPLETE's Quit) and the
  Blueprint Builder's EXIT WITHOUT SAVING call `world_unload_all` (props, gate flags, smoke). A test drive keeps it and
  opens the event page again after the race (`route_race_over`).
- **FH2's feel for the screens:** dialogs, the lists and SAVE ROUTE / the event page come in and go out with FH2's own
  page transition (Global_Transitions.xaml: from Z +300 and clear to 0, 0.3 s quartic ease out; out to -300, 0.2 s),
  played by a DataTrigger on a switch (bDlg, bList, bPage), and sit in `A_Style_ContentControl_ScreenTilt` (tilted back
  9 degrees, drawn as a trapezoid, as FH2's menus are). A dialog that replaces another lets it go out first. The
  highlighted row is 50 forward in Z, as FH2's focused menu rows are. (The four HUD switches that were B27..B30 became
  numbers, so the help bar and the three screens fit the 32-bit mask.)
- **Not as FH5:** no minimap
  GPS line for the route (the game's minimap isn't drawn from data we can set); no EVENT SETTINGS (the user's choice,
  2026-12-04: the game's own EVENT OPTIONS, before every race, sets laps, Drivatars, time of day and weather); Hot Wheels, HALO and Dinosaurs don't exist in FH2.

## Later on 2026-12-04

- **The hub, as FH2's pages:** MY EVENTS is the game's carousel (`local:VirtualizingScrollPanel` with
  `FocusItemIndex="1"`, as Shared_Carousel.xaml's `A_Style_Carousel6ItemList`): the chosen tile second, the row sliding,
  faint empty tiles; the chosen tile grows to 1.12 over 0.3 s with its drop shadow (the carousel item's own
  storyboards). Tiles show each event's flyer and its event name (the route's title; a layout without a route, its
  file name). Names are platform page texts (API 11), so a rename (Y: RENAME EVENT for an event, its title; else the
  file) changes them in place (`page_text_changed`). The EVENTLAB tile and MY EVENTS' big tile have the user's own
  pictures (`assets/tile_*.png`, `src/art.cpp`: carried in the DLL, decoded with WIC, written as textures), the EVENTLAB
  tile's through the platform's `set_page_tile_icon` (API 12).
- **No faked presses anywhere:** delete's focus, PREFABS' search and the rename work from EventLab's own threads
  (the platform applies `set_page_slot` / `focus_page_element` at the game's next tick, API 12); VIEW MAP is the
  platform's `open_map`.
- **Fast travel to the event:** CREATE/CHOOSE ROUTE and REDRAW ROUTE take the car to the start line, EDIT BLUEPRINT
  (a new event page row, between CREATE/CHOOSE ROUTE and CUSTOM FLYER) to the middle of the event's objects, with the
  game's own fast travel and loading screen (the platform's `fast_travel`: the module's destination set with its own
  0x561F20, then free roam's map event through a sticky check to `fast_travel_to_position_no_cutscene`, then
  `show_hud_and_continue`). Route mode waits off until the HUD is back and the car is there, then draws the route
  again from the start line, or opens the Blueprint Builder. EDIT BLUEPRINT's SAVE AND EXIT / EXIT WITHOUT SAVING
  come back to the event page (the objects as they were put back for the second).
- **No EVENT SETTINGS:** the game's EVENT OPTIONS sets laps, Drivatars, time of day and weather before each race.
  Enter Event uses them; TEST DRIVE still forces no Drivatars.
- **Circuits as the stock ones:** see stage 8's note: checkpoints gates 1..n-1 then the start line, waypoints a loop
  (one every 100 m along the line driven, so off-road curves aren't "wrong way"), the grid 15 m behind the line, the AI
  line starting 150 m before it.
- **The library's pictures:** every prop and library model rendered from the game's own files with ForzaTech
  Studio's libraries (`tools/prop_pictures`): the track's 20 `GeoChunk*.minizip` have unnamed entries, so every
  modelbin is indexed by the mesh names in it; `bin.zip`'s `AssetManifest.xml` maps a prop's `.max` to its meshes and a
  model number (`anthemout.NNNNN.modelbin`) to them; textures are found by the GUID in their names and headers (the
  biggest copy: the chunks hold small low-quality ones too). EventLab packs the PNGs into atlases at start (10 x 12
  cells of 192 x 152 = 1920 x 1824, sizes multiples of 32 as the game's textures are: at 1976 high nothing drew), in
  the library's tab order, 7 files instead of 818, written after the platform's start; a tile shows its cell, the atlas
  in a clipped window moved by two numbers; the canvas binds a tile's picture to a text (the platform's canvas pictures, 2.9.3). The library looks like FH2's
  Design Editor LAYER SELECT: one dark tab bar with the current tab yellow (`A_Color_AnthemYellow`), a grey panel with
  the name and count, light tiles, the chosen one white with the orange bar, moving with the row.
- **The map's models in the library:** about 430 of the manifest's models (LOD0 only; collision blocks, building
  parts and pieces over 120 m or 30,000 triangles left out) in FH5's tabs (`worldmodels.tsv`), each with a shape made
  from its render mesh (`fh2-mods\EventLab\worldmodels\542-N.json`, read when first used) and a placement (the
  manifest's Instance Index) where an original stands.
- **Any model loaded first:** a copy, held or placed, of a model that isn't loaded draws nothing, for good; and that's
  true of the breakable props too (a barrel at the airport, where none is loaded, drew nothing at any height, its
  physics there). So `spawn_one` waits: `worldmodels_model_ready` pins a loaded model, or loads it from the zone of the
  nearest render placement that uses it (`tp+0xFB78`), as copies far from their originals already were.
- **Snapping world models:** a library model snaps along its box's longer side (x or z in its own space), end to end
  by its real length (two half-extents); props as before, by their radius along their facing. Roads, bridges, ramps,
  platforms, gates and bollards snap too.
- **The editor's camera floor:** measured from the camera down (it was from 3 m above it, which took a roof or the
  next beam of a tower over the camera for the floor and pushed the camera up, again and again).
- **A session without the HUD layer** (the platform leaves it out after a crash as the HUD page was written): the
  hub says so and offers only Enter Event; route mode and the Blueprint Builder don't start (they'd be unseen and
  take every button).
- **Every library object tested (`fh2mod EventLab checkmodels [skip] [count]`, 2026-12-04):** each model loaded in turn
  from a cold start. 81 of 689 couldn't be at first: their one render placement is a procedural template's, at (0, 0).
  The zones know: a GeoChunk's `pvsz` entry (`ChunkMapN.dat`: one u32 per archive entry, type 12 in the top byte, the
  zone number in the low 24 bits; the file "PVSZ", a byte, a u32 count, u32s with render placement indexes in their
  low 24 bits) lists the placements a zone loads, templates included, and the zone numbers are the game's
  (EnableCinematicPVSZone's). `model_zones.tsv` (tools/prop_pictures `zones.cs`, `propzones.py`: a model's own
  placement, or a template's that bundles its mesh) gives each library model a zone, loaded directly. After it, 12
  still fail (10 small props no zone lists, 2 world models) and one (House Grand A, zone 2770) crashed the game as
  its zone loaded, twice: those 13 are hidden (`library_hidden.txt`). Loading zones back to back for minutes (the
  check) freezes the game after a few hundred, so the check runs in batches of 100 with a restart between.

## Storm Island and other maps (research, 2026-12-08)

Decided: EventLab works on Storm Island and add-on maps (TopGear's test track later), every feature, and racing an event
made for another map takes the player there ("take me there"). Events record their map (`"track"`: the game's track
id, 542 the mainland Anthem, 549 Storm Island Test03; files without one are the mainland's); COMMUNITY's stats show it
(LOCATION). An event for another map offers the trip there; on Storm Island the races aren't in yet (a note says so).

What the game does (stateflow.zip, EntityModel.zip):
- Travel between the maps is the state group `track_swap` (track_swap_flow.xml): `root_island` / `root_mainland` stop
  the car, fade, show the loading screen, `SwapTrack`, load the map's navigation (`load_navigation_world`), wait for the
  locators (`is_locators_module_ready`) and drive on. `try_swap_to_island` / `try_swap_to_mainland` ask first
  (`track_swap_prompt`). `switch_to_correct_track_start_race` (travel, then the race) is only used for Rivals events
  (race_trigger_activation.xml `prepare_offline_race_activation`).
- The travel point on each map is the entity `island_activation` (template `activation_location_track_swap`, whose
  `TrackSwapComponent`, vtable 0x2CCB220, is only on it; its update is an empty stub): mainland `entities_offline_freeroam.xml`
  runs `track_swap.try_swap_to_island`, the island's `entities_offline_freeroam_island.xml` `try_swap_to_mainland`.
- A state can be run by loading an entity group of one's own: an entity with a `GameStateMachineComponent` (`TargetFlow`
  the state, `Autostart` true), loaded through the entity group manager: context 0x19242B0(nullptr), entity system
  0x867DC0(context, &shared), group manager 0x52BAB0(system, &shared), load 0x50A6B0(manager, &receipt, &name, &parent,
  true, false) (suderek's TopGear does this: track_group.h, build_visit.py). Calling these is fine; hooking the ones on
  [[trackloader-compat]]'s list isn't (0x867E50, 0x50A2E0... are on it).

- Done (travel.cpp, tested 2026-12-08 both ways): the load only works inside a running state flow. 0x19242B0 reads the
  executing flow's context from a thread-local (gs:[0x58][tls][0x148]+0x20), empty elsewhere: from the world update and
  from the hub's on_button it crashed. So EventLab hooks free roam's pause flow update (States::WaitForPause vtable
  0x2D2F6F8, slot +0x70, the slot the platform's open_map / fast_travel hook too: hook_pointer chains them; installed
  at the first trip, as at fh2mod_init the table isn't readable yet) and loads the group after the update when it took
  no transition (0x19281B0). `root_island` / `root_mainland` then run the game's own trip: loading screen, the car at
  the other map's harbor. ENTER EVENT on an event for another map asks "Travel there now?", closes the menus, and the
  trip starts at free roam's next update (given up after 30 s). The trip only, not yet the race after it.

- Island races (2026-12-08: raced to the finish and results; 2 of 11 Drivatars ended at 0 %, not yet looked into): the route files go to the map's own folders
  (tracks	est03	rackroutes, OpenWorld	est03\AITracks; the pool's claimed in both at start), and the host start
  point is one of the island's (IsOnIsland +0x718 = 1), whose online races are its own kinds (RaceModes 32 RallyX laps,
  33 RallyRush P2P, 34/35 cross-country, 25/26 King/Infection): a sprint on a RallyRush, a circuit on a RallyX. The
  island race's lap tracker keeps its own checkpoints (3, not EventLab's): progress is EventLab's line's all the same.
- Lap progress: a jump along the line is refused only past what the car has really driven since its place was last
  taken (steps over 10 m, the game putting the car somewhere, don't count): measured per frame, a car 39 m off the line
  on the island was refused at 18 % for the rest of the race.

Plan: (1) travel: done (above); (2) island races: in (above); (2) island races: take over one of the island's stock races (its route points while there), the
race files in tracks\test03\trackroutes and openworld\test03\aitracks; (3) the route creator and Blueprint Builder on
the island (world models per track, their pictures); (4) add-on maps (TopGear) by their track ids.
