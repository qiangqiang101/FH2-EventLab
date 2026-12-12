<h1 align="center">EventLab for Forza Horizon 2</h1>

**EventLab**, the event creator from Forza Horizon 5, brought to **Forza Horizon 2** on PC (Azimuth). Place the game's props anywhere in the open world, build layouts with a free-flying editor, drive your own routes and race them against Drivatars, and share your events and prefabs with everyone, on the mainland and on Storm Island.

EventLab is a mod for the [FH2 Mod Platform](https://github.com/Trinculo54/fh2-mod-platform).

![Main](screenshots/main.png)
![Blueprint](screenshots/blueprints.png)
![Creator](screenshots/creator.png)
![Objects](screenshots/objects.png)

> [!NOTE]
> EventLab is a work in progress. Custom models (your own meshes) aren't in yet: [docs/custom-models.md](docs/custom-models.md) explains how add-on pieces work and what's missing.

## The EventLab hub

**Pause > COMMUNITY**: the FORZA HUB tile is now **EVENTLAB**, with a picture of its own (the PORSCHE tab's FORZA HUB tile is left as it is). It opens the hub:

- The hub: **BLUEPRINT EVENTS** (the big tile), **CREATE EVENT** and **PREFABS**.
- **EVENTS** has four tabs (LB / RB): **COMMUNITY EVENTS** (it opens on this one), **MY EVENTS**, **FAVORITES** and **HISTORY**. See [Community events and prefabs](#community-events-and-prefabs).
- **MY EVENTS**: your saved events and layouts, in a row of tiles like the game's own (the chosen one on the second tile, lifted; the row slides as you move), each with its flyer and its event's name. Choosing one puts it in the world. If it has a route, you can race it (**Enter Event**, the game's own race) or **Edit Event**; Back takes it away again. **X** deletes one (it asks first; its file and picture are deleted for good), **Y** renames it (an event's name; a layout without a route, its file's), with the keyboard.
- **CREATE EVENT**: a new event, starting with driving its route (see below).
- **PREFABS** has two tabs: **COMMUNITY PREFABS** (shared by others) and **MY PREFABS** (yours, and ones you've downloaded or put in the prefabs folder), in a grid with their pictures. Choose one of yours for its menu: **Rename**, **Share** or **Delete** (they're in the Blueprint Builder's library too). **View** opens the same search as the events' (prefab name, creator, share code: a prefab keeps its share code once it's shared or downloaded), **X** shares one, **Y** renames one. Only prefabs whose pieces the map you're on has are listed (a mainland prefab doesn't show on Storm Island, and the other way round). A prefab or layout you save records you as its creator (your gamertag as Azimuth signs you in, or `[EventLab] Creator` in EventLab.ini).

## The Blueprint Builder

The Blueprint Builder is EventLab's editor, made to work like FH5's. Open it from an event: CREATE EVENT (**View** while driving the route), or **EDIT BLUEPRINT** on the event's page. An event is always its objects and its route together. The camera leaves the car and flies. The crosshair in the middle of the screen is where things go; a hand shows in it when it's over one of your objects. The top left says the mode (CREATION MODE or SELECTION MODE) and the camera, the top right your blueprint's OBJECTS budget and how many props are selected.

**Cameras** (**L3**, or MORE OPTIONS): FREE CAM flies (left stick level, right stick look, RT / LT up and down). ORBIT CAM turns round a point on the ground: the left stick moves the point, the right stick turns round it, RT / LT bring the camera nearer or further.

**Menu** opens the **library**, laid out like the game's own tile rows: tabs between LB and RB (Ramps & Platforms, Shapes, Roads & Racing, Walls & Fences, Signs & Flags, Gameplay, Decoration, Lighting, Car Park, Vehicles, Industrial, Urban, Rural, Natural, Festival, My Prefabs, World Objects; FH2 has no Dinosaurs, Hot Wheels or HALO), a row of objects with a picture of each (d-pad or left stick; hold to go faster), **A** takes the chosen one.

Besides the game's breakable props, the tabs have about 430 of the map's own models: ramps, bridges and car-meet platforms, the festival's temporary road pieces, walls and barriers, stages and tents, and houses, shops and other buildings. The first time you pick one, it takes a few seconds to show while the game loads its model (from where it stands on the map); after that it's there at once.

Holding an object:

| Controller | Does |
|---|---|
| A | Place it |
| B | Back (an object you picked up with Edit goes back where it was) |
| View | MORE OPTIONS |
| LT / RT | Lower / raise it |
| D-pad left / right | Rotate |
| D-pad up / down | Pitch |
| LB / RB | Roll |
| R3 | Reset its turn and height |

After you place something, **Y** clones it (the tip says so).

**Snapping** (attachment nodes, on in MORE OPTIONS): fences, walls, barriers, gates, road pieces, bridges, ramps and platforms snap end to end to one of the same kind when you hold it near either end of it, in line and at the same height. To lay a row: place one, **Y** to clone it, move towards its end and place again.

With nothing held (**CREATION MODE**): **A** edits the object under the crosshair (picks it up), **X** deletes it, **Y** clones it. **Y** over the game's own world (a festival hall, a ramp, a stage) copies that object; see World objects below. **R3** switches to **SELECTION MODE**: **A** adds the object under the crosshair to the selection, hold **A** for a sphere that grows (let go to add everything in it), **X** removes it, and **Y** saves the selection as a prefab (PHOTO, then its name with the keyboard). Edit, clone and delete act on the whole selection when the object under the crosshair is part of it.

**View** opens **MORE OPTIONS**: Step Rotation and its Step Amount, Camera Mode, Camera Speed (slow, medium, fast), Attachment Nodes, and a Time of Day and Weather to preview while you build (they go back when you leave).

**B** leaves: SAVE AND EXIT saves your blueprint (MY EVENTS lists it) and takes its PHOTO, or EXIT WITHOUT SAVING. From a route, it asks RESUME ROUTE.

Props stay where you put them: when you drive away and come back, they're back in place. Props are smashable (cars knock them over and break them) or solid: MORE OPTIONS' **SMASHABLE OBJECTS** sets which new ones from the library are, and **X** while holding an object changes it for that one (its card says which). Parts of the world (roads, ramps, buildings) are never smashable. Any object can be used anywhere on the map: one the game doesn't use near you has its model loaded first, a few seconds the first time.

## Creating a route

Choose **CREATE EVENT** in the hub: the menus close and you're back on the road. There's no start line yet: drive to where your route should start (the Blueprint Builder works meanwhile) and press **X** to place the start line, as a checkpoint is placed (left stick slides it, the triggers narrow or widen it, A confirms). Then drive. The top right shows ROUTE LENGTH and the checkpoints.

| Controller | Does |
|---|---|
| X | Place a checkpoint: the car stops and the camera pulls back; the gate starts four cars wide, centred on the car, its two red flares at its ends. The left stick slides it across, LT / RT make it narrower / wider (from a car's width to the road's; the camera pulls back as it widens), **A** confirms, **B** cancels |
| Y | The game's rewind: the route after where you rewind to is erased, and its checkpoints with it |
| View | The Blueprint Builder |
| Menu | ROUTE OPTIONS |

**ROUTE OPTIONS**: Place Finish Line (a sprint ends here), View Map, Blueprint Builder, Delete All Objects, Redraw Route (back to the start line, over the loading screen), Quit (**SAVE AND QUIT** keeps your objects even without a finished route: MY EVENTS lists them, and its Edit Event draws the route later; **QUIT WITHOUT SAVING** drops your changes).

When you leave the route creator (Quit, or done with the event page), what it put in the world goes with it: the props you placed, the gates' flags and flares. Your saved event is in MY EVENTS. A test drive brings you back to the event page when it's over. The Blueprint Builder's EXIT WITHOUT SAVING takes away what you placed too.

Drive back across the start line after two checkpoints and 300 m, and it's a **circuit**.

Then **SAVE ROUTE** shows your route's outline, its name and length: **A** names it (the keyboard; the game's race shows the name) and saves it, **B** goes back to driving it. **ROUTE CREATION COMPLETE** then offers **Create event with this route**, **Edit route** and **Quit**.

### The event page

Laps, Drivatars, time of day and weather are chosen in the game's own EVENT OPTIONS before each race, so the event page has no settings of its own.

**EVENTLAB** has your event's EDIT NAME, DESCRIPTION, CREATE/CHOOSE ROUTE (the game's fast travel, over its loading screen, to your start line, and the route is drawn again as you drive), EDIT BLUEPRINT (the game's fast travel to the event's objects, then the Blueprint Builder on them; SAVE AND EXIT or EXIT WITHOUT SAVING brings you back), CUSTOM FLYER (a PHOTO for MY EVENTS), **TEST DRIVE** and **PUBLISH**, with your route's preview and the flyer (your name PRESENTS, the event's name). PUBLISH is locked until you finish a test drive; publishing puts the event's files in `fh2-mods\EventLab\published`, ready to share. MY EVENTS' **Edit Event** opens the page for a saved event.

While you're creating (the Blueprint Builder or a route), the traffic and the free-roam Drivatars are taken away and none join the roads (they come back when you're done), so nothing knocks your props about or hits your car; Nitro System's NOS is off, and FH2 ANNA is hidden.

## Community events and prefabs

Events and prefabs can be shared on the **CommunityGarage** community server, the one CommunityGarage's liveries and tunes use, under the same accounts, limits and moderation.

- **Sharing**: an event from its event page (**PUBLISH**, then **SHARE**: it has to have been test driven first), a prefab with **X** in MY PREFABS. Each share gets a 9-digit **share code** (shown under its description) anyone can search for. Sharing needs the CommunityGarage mod (its account); without it you can still browse, download and race.
- **COMMUNITY EVENTS**: the 50 newest shared events, each with its picture, creator, downloads, map (LOCATION) and **POPULARITY** (stars: how many players have it in their FAVORITES; 6, 16, 26, 41 and 61 favourites for one to five). **A** races one (**Enter Event**: it isn't added to MY EVENTS), **X** reports it to the moderators, **Y** adds it to FAVORITES or takes it out.
- **Search** (**View**): EVENT NAME, CREATOR (gamertag) and SHARE CODE, any or all of them, then SEARCH. **Sort** (**Menu**): LATEST (the default), POPULARITY or DOWNLOADS. Both reset when you leave EVENTS.
- **FAVORITES** and **HISTORY** (the community events you've raced) are kept on your PC (`fh2-mods\EventLab\community\favorites.json`, `history.json`), with the pictures, so they show without the server too.
- **COMMUNITY PREFABS**: **A** downloads one into MY PREFABS, **X** reports it, **Y** takes one of yours off the server.

## Storm Island

EventLab works on Storm Island too: the Blueprint Builder, routes, races and sharing. Events record the map they were made on. Entering an event made on the other map takes you there first with the game's own trip (its loading screen), then starts the race or opens the event page. On the island the library shows the objects the island can draw; the 39 it can't (models or textures the island doesn't have) are left out.

## Keyboard and mouse

EventLab's own screens (the Blueprint Builder, the route creator, the event page and their menus) read the controller themselves, so keys and the mouse reach them only through [FH2 Mouse & Keyboard](https://github.com/qiangqiang101/FH2-MouseKeyboard), which gives them its keys (EventLab's `EventLab.Input` interface, `include/eventlab_input.h`). With it, its menu keys work them as the controller's buttons do (Enter select, Esc back, the arrows, X / Y, Tab for View, M for Menu, Page Up / Page Down, Z / C the triggers, F / V the stick clicks), right click is B. Their menus take the mouse as the game's do: the row under the cursor is chosen and a click takes it (on a MORE OPTIONS value, a click on its left or right half changes it), a click on a library tab goes to it, and a click on a library tile chooses it (a second click on the chosen one picks it up). The tabs on EventLab's EVENTS and PREFABS pages can be clicked too. In the Blueprint Builder W A S D fly, Q / E go down and up, the mouse looks around and the wheel turns what you hold (in the library it steps along the row). In the route creator the car drives on the driving keys, and X, Y, Tab and M (or Esc) are the route creator's. While you type a name no key does anything else. The keys are FH2 Mouse & Keyboard's, set on its Keyboard & Mouse page. Without it, EventLab is the controller's, as before.

## Racing a route

In **MY EVENTS**, choose an event, then **Enter Event**: the game's own solo race on your route. The menus close and it starts where you are. With the **[Extra Options](https://github.com/RokkuDayo/forzahorizon2_extraoptions)** mod installed, EventLab uses its offline race (its **Show All Events** setting can stay off, EventLab turns it on just while the race is set up); without it, EventLab sets the race up itself:

1. **EVENT OPTIONS**: car class, Drivatar count, grid order, weather, time of day and laps.
2. Your car.
3. The race: a grid of Drivatars, your checkpoints, and the game's results.

It's a standalone race, not tied to any championship, so your career isn't touched. The race shows your event's name, and when it's over the event's props and route are taken away. Drive the route again (CREATE/CHOOSE ROUTE on the event's page) if it was made before EventLab recorded the line you drive, so the Drivatars can follow it off the road too.

The event page's **TEST DRIVE** is the same game race with no Drivatars, you alone on your route. Reach the finish and PUBLISH unlocks; after the results you're back on the event page. During the game's race only its own checkpoint flares show (EventLab's are off until it's over).

## World objects as props

Most of the map's useful models are in the library's tabs (see the Blueprint Builder). For anything else, point the crosshair at it in the world (a festival hall, a stage, a grandstand) and press **Y**: EventLab copies it and you hold the copy; **A** puts it down wherever you like. Copies you made this way are in the library's WORLD OBJECTS tab as "World object <number>". Either kind is saved with your layouts and prefabs like any prop.

A copy collides like the original: you can drive into a copied hall, or up and over a ramp. A library model's collision is made from its own mesh; one you copy is the game's collision where the original stands, and many small festival pieces (towers, lamps, flags) have none there, so their copies are decorations you drive through. Copies are drawn anywhere on the map, even far from where the original stands.

## Pictures

Saving a blueprint or prefab in the Blueprint Builder (and the event page's CUSTOM FLYER) switches it to **PHOTO**, a photo mode of EventLab's own (the game's photo mode isn't used, so there's no Horizon Promo). Its panel shows the camera's altitude, zoom, pitch, yaw and roll, as the game's does:

| Control | Does |
|---|---|
| Left stick, right stick, LT / RT | Fly and look, as in the Blueprint Builder |
| RB / LB (hold) | Zoom in / out (up to 8x) |
| D-pad left / right (hold) | Roll |
| D-pad down | Zoom and roll back to normal |
| View | Hide the panel and bar |
| A | Take the photo |
| B | No photo (the picture is the view as it was saved) |

MY EVENTS and PREFABS show the photo. Finishing a route takes a picture of the road ahead, until you take a flyer. A picture is saved next to its layout or prefab as `<name>.swatchbin`, the game's own picture format, so share it with the `.json`.

## Files

Everything is saved as small text files (JSON) in your Azimuth folder:

- `fh2-mods\EventLab\layouts\`: your layouts and their routes (MY EVENTS).
- `fh2-mods\EventLab\prefabs\`: your prefabs (PREFABS), with their pictures (`.swatchbin`).
- `fh2-mods\EventLab\models\`: the world objects you've copied (their shapes). Share these with a layout or prefab that uses copies.
- `fh2-mods\EventLab\worldmodels\` and `worldmodels.tsv`: the library's models and their shapes, and `fh2-mods\EventLab\props\`: the library's pictures. These come with EventLab; layouts that use them work for everyone who has it.

- `fh2-mods\EventLab\community\`: community events you've raced (fetched to race them), FAVORITES and HISTORY, and the pictures shown.

Besides sharing in game (above), a prefab can be shared as its `.json` file (Discord, a website): put one in the `prefabs` folder to use it. Props are saved by name, so they work for everyone.

## Installing

1. Put `EventLab.dll` in the `fh2-mods` folder of your Azimuth folder (the one with `azimuth.exe`), and the `EventLab` folder (the library's pictures and models) beside it.
2. EventLab needs FH2 Mod Platform 2.9.3 (API 12: the FORZA HUB tile, closing the menus, fast travel, tile pictures, canvas pictures, and the View and Menu buttons on a page of its own; made for EventLab and offered to the platform). It's `DWrite.dll` next to `azimuth.exe`.

   > **The release zip ships an unreleased FH2 Mod Platform 2.9.3.** Its `DWrite.dll` is built from the `eventlab` branch of [qiangqiang101/fh2-mod-platform](https://github.com/qiangqiang101/fh2-mod-platform/tree/eventlab), a fork with the changes above; they've been offered to the platform but aren't in an official release yet. Extracting the zip replaces the `DWrite.dll` you have. It's meant to run your other platform mods as 2.9.2 does; if one misbehaves, put your old `DWrite.dll` back to check whether it's this build.
3. Optional: the **[Extra Options](https://github.com/RokkuDayo/forzahorizon2_extraoptions)** mod. Races don't need it: without it, EventLab runs the solo race itself (EVENT OPTIONS with Car Division, Drivatar Count, Grid Order and Stock Cars Only, the car screen, the race, its rewards). With it, EventLab uses Extra Options' race, as before; its settings can stay as they are.
4. For sharing: the **[CommunityGarage](https://github.com/qiangqiang101/CommunityGarage)** mod (its account and server). Without it, community events can be browsed, downloaded and raced, not shared.
5. Optional: an FH2 ANNA with its `set_blocked` interface (version 7) hides ANNA while you create; older ones carry on as before.

## Settings

`fh2-mods\EventLab.ini`:

| Setting | Default | Does |
|---|---|---|
| `[Snap] Spacing` | `1.0` | Attachment nodes' spacing, times the prop's size |
| `[Props] ResetRadius` | `80` | A knocked-over prop goes back to its place once you're this far away (metres) |
| `[Props] DrawDistance` | `250` | How far away an event's objects are shown (metres, 130 to 1000). Lower it if the game slows down with large events |
| `[Props] Wake` | `0` | 1: props fall and settle as they're made (thin ones may topple) |
| `[Editor] FovAxis` | `v` | `h` if the selection's markers sit beside the props |
| `[Race] Drivatars` | `5` | How many Drivatars join a race (0: a time trial on your own) |
| `[Race] Solo` | `1` | 0: hide Enter Event |
| `[EventLab] Trace` | `0` | 1: more detail in `platform.log`, and the testing commands (`fh2mod EventLab ...`) |

EventLab has no keyboard keys: everything is on the controller (keys acted even while typing in another window). Typing a name uses the keyboard box.

## Building

You need CMake, Ninja and [llvm-mingw](https://github.com/mstorsjo/llvm-mingw). The FH2 Mod Platform is a submodule:

```sh
git clone --recursive <this repository>
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=fh2-mod-platform/cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build      # build/EventLab.dll
```

`tools/deploy.sh` copies the build into the game's `fh2-mods`, with the library's pictures and models from `assets/`. Those are made from the game's own files by `tools/prop_pictures` (with ForzaTech Studio's libraries; its README has the steps), and the hub's two pictures from yours by `tools/make_art.py`. `tools/test/` has the in-game tests (a virtual Xbox pad, ViGEmBus and vgamepad). `docs/design.md` has how it works, and what's known about the game.

## Credits

- **Playground Games**: Forza Horizon 2, and EventLab in Forza Horizon 5.
- **[FH2 Mod Platform](https://github.com/Trinculo54/fh2-mod-platform)**.
- **WreckingBall**, **ANNA Drone Mode**, **FH2 Mouse & Keyboard** and **Extra Options**: what's known about the game's props, cameras and Drivatars.
- **Extra Options' offline events** (by qiangqiang101 and Arthur): EventLab's own solo race, for when Extra Options isn't installed, is ported from them (`src/offline.cpp`), with their translations of its EVENT OPTIONS rows.
- **ForzaTech Studio**: reading the game's models and textures for the library's pictures.

## License

[MIT](LICENSE).

## AI Usage Disclosure

EventLab was made with the help of AI: most of its code, its reverse engineering notes (`docs/`), the library's
picture and model tools, and this README were written by Anthropic's Claude (Claude Code), working in the game and
the codebase under the author's direction. The author set what to build, tested it in game, and reviewed and
committed every change. The tile pictures in `assets/` are the author's; the library's object pictures are rendered
from the game's own models.
