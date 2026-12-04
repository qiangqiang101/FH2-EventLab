# FH5's route creator and Blueprint Builder (the reference EventLab follows)

How FH5 works, from the maintainer's notes and screenshots and from FH5 itself (run 2026-12-03). FH5 sets the layout,
flow and words; EventLab's screens use FH2's own tiles, colours and fonts.

## Create route

- Reached from the event page's CREATE/CHOOSE ROUTE: ROUTE SELECT (a big blueprint banner "CREATE NEW ROUTE" over a
  strip: CREATE NEW, HORIZON ROUTE, then the saved routes as outline tiles with their length and an edit badge). CREATE
  NEW picks a car (MY CARS) and drops you on the road.
- It's a custom race with only you in it. You drive the start point, the checkpoints and the finish. Driving back into
  the start point makes it a circuit. No traffic or Drivatars.
- HUD: top right ROUTE LENGTH, a thin bar with "0.3/64.4 km" (driven / the most), and "Checkpoints: 1/250". Help bar
  bottom left: X Place Checkpoint (only while moving), Y Rewind, View Blueprint Builder, Menu Route Options.
- The route driven shows as a line on the minimap (GPS-like).
- **X** places a checkpoint. The car freezes, the camera pulls back, the gate shows as two red flares with blue chevrons
  on the road; help bar only "A Confirm, B Cancel". Left stick left/right slides the gate across, RT wider, LT
  narrower. **A** confirms (Checkpoints 1/250) and driving carries on.
- **Y** is the game's own rewind (Resume From Here, Rewind Farther, Cancel, View Replay; the driven route shows on the
  road as blue chevrons). Resuming erases the line driven after that point; a checkpoint behind it is removed.
- **View** switches to the Blueprint Builder. Leaving it (B) asks RESUME ROUTE: "Are you ready to continue creating
  your custom route?" YES / NO.
- **Menu** opens ROUTE OPTIONS: Place Finish Line, Checkpoint Type, View Map, Blueprint Builder, Delete All Objects,
  Redraw Route, Quit (A Select, B Cancel).
  - CHECKPOINT TYPE: Flag, Red Flare, Blue Flare. (EventLab: Flag, Red Flare, White Flare; FH2 has no blue smoke.)
  - Place Finish Line asks FINISH ROUTE: "Are you sure you want to place the finish line and continue? You can edit your
    route later, including any objects added in Blueprint Builder." YES / NO.
  - Quit asks DISCARD ROUTE: "Are you sure you want to quit? You'll lose your changes to this Route." YES / NO.
- After the finish line: SAVE ROUTE, a map with the route drawn on it, its name (NEW FILE) and ROUTE LENGTH, and a
  strip of tiles below: CREATE NEW, then the saved routes (a route outline and its length, an edit badge).
- After saving: ROUTE CREATION COMPLETE, "What would you like to do next?": Create event with this route, Edit route,
  Quit.

## The event page (EVENTLAB)

- Rows (white tiles, the focused one outlined pink): EDIT NAME, DESCRIPTION, CREATE/CHOOSE ROUTE, EVENT SETTINGS
  ("HOT SEASON / EVENING / CLEAR"), CAR THEMES, MUSIC ("TRACK UNCHANGED"), CUSTOM FLYER (camera icon), RULES OF PLAY
  (a teal tile); under them TEST DRIVE (a tick once passed) and PUBLISH (a padlock until the test drive is passed).
- Middle: ROUTE PREVIEW, the map with the route; under it the focused row's description ("Change the name of your
  Event.", "Change the weather conditions, time of day, and other settings.", "Create advanced rules for your Event.").
- Right: the flyer (an edit badge, "<GAMERTAG> PRESENTS", the car, the car theme's logo, the event name, the season).
- EVENT SETTINGS (a list box like MORE OPTIONS; EventLab has none: FH2's EVENT OPTIONS before each race does it): Racing Series (Street, Drag, ...), Drivatar Difficulty, Max Number of
  Drivatars (11), Halo Sky, Season, Weather/Time of Day Mode, Weather, Time Progression (Rolling), Time of Day, Rewind
  (On), Locked Camera, Traffic (On), Keyword 1, Keyword 2, Performance Class (Any), CONFIRM.
- CAR THEMES: tabs (Current Car, Car Type, Horizon Special, Decade) over a grid of theme logos; counts of eligible
  garage cars and all eligible cars.
- MUSIC (SELECT MUSIC): tabs (Quick Options, then each radio station); Random, Track Unchanged, No Music; a
  DESCRIPTION box.
- RULES OF PLAY: rules of Trigger, Conditions, Actions (not for EventLab yet).

## Blueprint Builder

- HUD top left: CREATION MODE / SELECTION MODE in big letters, under it the camera (FREE CAM in grey, ORBIT CAM in
  pink). Top right: OBJECTS with a budget bar and % (2% for one cone), "Props Selected: 0/100". Bottom left over the
  help bar: "(L3) CAMERA MODE" with a toggle. Centre: a ring crosshair (a dot in a dashed circle in a translucent blue
  ball); a hand icon in it when an object is under it. A big tip in the middle of the screen: "PRESS (Menu) TO OPEN
  BLUEPRINT BUILDER LIBRARY", or "PRESS (Y) TO CLONE HIGHLIGHTED OBJECT" after placing.
- **Cameras:** FREE CAM: left stick flies level, right stick looks, RT/LT up/down. ORBIT CAM: left stick moves the
  pivot (the ball) over the ground, right stick orbits round it, RT/LT height. L3 switches.
- **Menu** opens the library: tabs between LB and RB (Ramps & Platforms, Shapes, Roads & Racing, Walls & Fences, ...),
  a strip of white tiles with the object's picture (a "+ 6" badge on some: a family of sizes), the chosen one in the
  third slot with a pink outline, the object's name in a yellow tag top right ("CONCRETE CONE SMALL"). A Select Object,
  B Back, Y Like Prop. Categories: Ramps & Platforms, Shapes, Roads & Racing, Walls & Fences, Signs & Flags, Gameplay
  (smashables: bowling pins, crates, piñatas), Decoration, Lighting, Car Park, Vehicles (props, not game cars),
  Industrial, Urban, Rural, Natural, Dinosaurs, Festival, Horizon History, Hot Wheels, HALO, My Prefabs, Community
  Prefabs. (FH2 has no Dinosaurs, Hot Wheels or HALO; Community Prefabs is skipped.)
- **Holding an object** (it floats over the pivot; its picture in a card top right): A Place Object, B Back, View More
  Options, LT/RT Height, d-pad left/right Rotate, d-pad up/down Pitch, LB/RB Roll, R3 Reset Object. Left stick moves
  it. After placing, **Y** clones the last object. Roads, fences and walls snap to one of the same kind when moved
  close (attachment nodes).
- **Nothing held (creation mode):** Menu Blueprint Builder Library, View More Options, R3 Selection Mode, B Exit
  Blueprint Builder; with an object under the crosshair also A Edit Object, X Delete Object, Y Clone Object.
- **Selection mode:** Menu Library, View More Options, R3 Creation Mode, B Exit, A Add to Selection, hold A for Sphere
  Selection, X Remove from Selection. Selected objects are outlined green with a hatch; Props Selected counts them.
  With a selection, **Y** saves a prefab: a photo camera (a square frame, Take photo / Exit), then SAVE PREFAB (the
  creator card on the left, SAVE NEW PREFAB then the saved prefabs in a grid).
- **MORE OPTIONS** (View): a list box, the focused row's description above it:
  - Step Rotation (Off/On): "Step Rotation allows objects to be rotated in fixed increments, such as 45° or 90°,
    depending on the value you choose as the Step Amount."
  - Step Amount (Degrees), a slider, 15.
  - Camera Mode (Orbit Cam / Free Cam): "Choose how to control the camera in Blueprint Builder. In Orbit Cam mode you
    can move the anchor-point around which the camera rotates, whereas in Free Cam mode you control the camera directly
    in first-person."
  - Camera Speed (Slow / Medium / Fast): "Choose how fast the camera moves and rotates in Blueprint Builder. This also
    affects how quickly objects rotate. Try using Slow speed for greater precision when placing objects, and Fast speed
    for travelling over large distances."
  - Attachment Nodes (On/Off): "Some objects have attachment nodes which automatically snap together when moved close
    to one another. Turn this Off if you want to disable the automatic snapping behaviour."
  - Time of Day (Early Afternoon, ...): "Select a time of day to preview within the Blueprint Builder."
  - Weather (Clear, ...): "Select a weather to preview within the Blueprint Builder."
