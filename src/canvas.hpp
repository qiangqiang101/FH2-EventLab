// EventLab's in-world screens, drawn on the HUD layer's canvas (one canvas for the mod; see canvas.cpp): the
// Blueprint Builder's HUD and library, the route creator's HUD, dialogs, the MORE OPTIONS list and the help bar, laid
// out as FH5's (docs/fh5-creator.md) in FH2's own look.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace el::ui {

// ---- the canvas's values ------------------------------------------------------------------------------------
// Numbers (N)
constexpr int kMarks       = 6;    // selection markers: N0..N11 (x, y); off screen when unused
constexpr int nObjBar      = 12;   // OBJECTS budget bar, 0..1
constexpr int nTop         = 13;   // the Blueprint Builder's HUD (mode, objects, camera toggle): opacity
constexpr int nLib         = 14;   // the library
constexpr int nDlg         = 15;   // a dialog
constexpr int nDlgSel      = 16;   // its highlight's y
constexpr int nDlgY        = 17;   // its offset (centred)
constexpr int nList        = 18;   // MORE OPTIONS
constexpr int nListSel     = 19;   // its highlight's y
constexpr int nRoute       = 20;   // the route creator's HUD
constexpr int nRouteBar    = 21;   // ROUTE LENGTH bar, 0..1
constexpr int nTipLib      = 22;   // "PRESS (Menu) TO OPEN BLUEPRINT BUILDER LIBRARY"
constexpr int nTipClone    = 23;   // "PRESS (Y) TO CLONE HIGHLIGHTED OBJECT"
constexpr int nHelp        = 24;   // the help bar
constexpr int nCross       = 25;   // the crosshair
constexpr int nSphere      = 26;   // the sphere selection's ring, scale (0: none)
constexpr int nHelpX       = 27;   // the help bar moved right (route mode: the game's minimap is there)
constexpr int nDlgMsg      = 28;   // the dialog's message panel
constexpr int nHelpScale   = 29;   // the help bar made smaller when its items wouldn't fit
constexpr int nDlgRow0     = 30;   // its rows' opacity: N30..N37
constexpr int kDlgRows     = 8;
constexpr int nSave        = 40;   // SAVE ROUTE (the route's outline on a blueprint)
constexpr int nTipGate     = 41;   // "Move it across with the left stick..." while placing a checkpoint
constexpr int nToast       = 42;   // a short note in the middle (saved, can't...)
constexpr int nCamMode     = 43;   // the Blueprint Builder's (L3) CAMERA MODE box
constexpr int nOutline     = 44;   // the route's outline (SAVE ROUTE, the event page's preview): opacity
constexpr int nOutX        = 45;   //   where its 1680 x 660 box goes, and its scale
constexpr int nOutY        = 46;
constexpr int nOutS        = 47;
constexpr int nEvent       = 48;   // the event page (EVENTLAB)
constexpr int nEvSel       = 49;   //   its highlight's y
constexpr int nEvTick      = 50;   //   TEST DRIVE passed
constexpr int nEvLock      = 51;   //   PUBLISH locked
constexpr int nEvPub       = 52;   //   published
constexpr int nOutStart    = 53;   // the outline's start (x, y): a dot
constexpr int nOutStartY   = 54;
constexpr int nListRow0    = 55;   // the list's rows' opacity (N55..N61): a list with fewer rows hides the rest
// shown (1) or not (0), and their opposites: what a switch would be, but the help bar has the switches
constexpr int nHand        = 62, nNoHand = 63;      // the crosshair's hand (an object under it), or its dot
constexpr int nCard        = 64;                    // the held object's card
constexpr int nOrbit       = 65, nNoOrbit = 66;     // ORBIT CAM: the camera tag orange, the toggle on
constexpr int nSelect      = 67, nNoSelect = 68;    // selection mode: the crosshair's ball green
constexpr int nListRow7    = 69;                    // the list's 8th row's opacity (N55..N61 are the first 7)
constexpr int nSeg0        = 72;   // the outline: segments of 4 numbers (x, y, length, angle) in its box
constexpr int kSegs        = 64;   // their slots (the selection outlines share them)
constexpr int kSegsDrawn   = 56;   // the outline's segments drawn: 8 fewer than slots, so the event page's 8th row (EVENT SETTINGS)
                                   // and the flyer's settings have the bindings they need (the canvas's 1024 were all but used)
// focusable rows, as FH2's menu tiles: each has 3 numbers (its focus colour shown, the unfocused look shown, its scale)
constexpr int nRows0       = nSeg0 + 4 * kSegs;   // 328
enum RowGroup { kGroupDlg, kGroupList, kGroupEv, kGroups };
constexpr int kGroupRows[kGroups]  = {8, 8, 8};
constexpr int kGroupSlots[kGroups] = {8, 8, 7};   // their numbers' run; the event page's 8th row's are spare ones (N38, N39, N70)
constexpr int row_n(int group, int row, int k) {
    if (group == kGroupEv && row == 7) return k == 0 ? 38 : k == 1 ? 39 : 70;
    int base = nRows0;
    for (int g = 0; g < group; ++g) base += 3 * kGroupSlots[g];
    return base + 3 * row + k;
}
// the library's strip, as FH2's tile rows (RECOMMENDED DESIGNS): the whole row slides a tile at each step
constexpr int nLibSlide    = row_n(kGroups, 0, 0);   // 394: the tiles' offset in x, easing back to 0
constexpr int nLibEdge     = nLibSlide + 1;          //   the two tiles off the ends shown (while sliding)
constexpr int nTileOp0     = nLibSlide + 2;          //   each slot's opacity: an item, or an empty slot's faint tile
constexpr int nTilePic0    = nTileOp0 + 10;          //   each slot's picture shown (1) or its name alone (0)
constexpr int nTileName0   = nTilePic0 + 10;         //   each slot's name alone shown (the opposite)
constexpr int nTileCellX0  = nTileName0 + 10;        //   each slot's picture: the atlas moved left and up to its cell
constexpr int nTileCellY0  = nTileCellX0 + 10;
constexpr int nHover      = nTileCellY0 + 10;       // the object under the crosshair: its name shown
constexpr int nHoverBox0   = nHover + 1;             //   orange corners round it on screen: left, top, right, bottom
// the selected objects' outlines (Blueprint Builder): each its box's outline on screen, green bars round a light green
// fill of triangles. The triangles and most bars take the route outline's segments (N72..N327), never shown at once.
constexpr int nSelHi       = nHoverBox0 + 4;         // 451: the outlines shown
constexpr int kHiTris      = 20;                     // triangles: 6 numbers (turn, width, height, turn, x, y)
constexpr int kHiEdgesA    = 34;                     // bars: 4 numbers (x, y, length, angle), in the segments' slots
constexpr int kHiEdgesB    = 13;                     //   and after nSelHi
constexpr int kHiEdges     = kHiEdgesA + kHiEdgesB;
constexpr int hi_tri_n(int t) { return nSeg0 + 6 * t; }
constexpr int hi_edge_n(int e) { return e < kHiEdgesA ? nSeg0 + 6 * kHiTris + 4 * e : nSelHi + 1 + 4 * (e - kHiEdgesA); }
static_assert(hi_edge_n(kHiEdgesA - 1) + 4 <= nRows0, "the outlines' slots past the route outline's");
// the held object's attachment nodes (FH5's spheres on the snapping points): each 2 numbers (x, y on screen of a 28 px
// sphere), in the selection outlines' triangle slots (N72..): the outlines are never drawn while holding. (Their size
// isn't bound: the canvas's 1024 bindings were all but used.)
constexpr int kNodes       = 10;
constexpr int node_n(int i, int k) { return nSeg0 + 2 * i + k; }
static_assert(node_n(kNodes - 1, 2) < hi_edge_n(0), "the nodes' slots in the outlines' triangles'");
constexpr int nNodes       = nSelHi + 1 + 4 * kHiEdgesB;   // 507: the nodes shown
constexpr int nPhoto       = nNodes + 1;                   // PHOTO: the game's photo mode's camera panel and reticle
constexpr int nCardPic     = nPhoto + 1;                   // the held object's card: its picture shown
constexpr int nCardCellX   = nPhoto + 2;                   //   its cell of the sheet (as a library tile's)
constexpr int nCardCellY   = nPhoto + 3;
constexpr int kNumbers     = nPhoto + 4;                   // 512 (the most a canvas has)
// the card's picture's sheet: the library's slot 0 text (that tile only shows while the strip slides; the library and
// the card aren't on screen at once). All 96 texts are taken.
constexpr int tCardPic     = 77;   // tTilePic0
static_assert(kNumbers <= 512, "a canvas has at most 512 numbers");
constexpr float kTilePicScale = 0.9f;                // an atlas cell (192 x 152) shown at 173 x 137

// Texts (T)
constexpr int tMode        = 0;    // CREATION MODE / SELECTION MODE
constexpr int tCam         = 1;    // FREE CAM / ORBIT CAM
constexpr int tObjPct      = 2;    // "2%"
constexpr int tSel         = 3;    // "0/100"
constexpr int tCard        = 4;    // the held object's name
constexpr int tTab0        = 5;    // library tabs: previous, CURRENT, next, the one after (T5..T8)
constexpr int tTile0       = 9;    // library tiles' slots 0..7 (T9..T16); slots 8 and 9 are T75, T76 (tile_t)
constexpr int kTiles       = 10;   // slot 0 off the left end, 1..8 on screen (the chosen one in 2, the second), 9 off
                                   // the right end: the ends show while the row slides
constexpr int tTag         = 17;   // the chosen object's name
constexpr int tDlgTitle    = 18;
constexpr int tDlgMsg      = 19;
constexpr int tDlgRow0     = 20;   // T20..T27
constexpr int tDlgSel      = 28;   // the highlighted row's text (white, on the highlight)
constexpr int tListDesc    = 29;   // MORE OPTIONS: the row's description
constexpr int tListVal0    = 30;   // its values (T30..T36)
constexpr int kListRows    = 8;    // the 8th's value and label are T88, T89 (list_val_t, list_lab_t)
constexpr int tListSelLab  = 37;   // the highlighted row's label and value
constexpr int tListSelVal  = 38;
constexpr int tRouteLen    = 39;   // "0.3/64.4 km"
constexpr int tRouteCps    = 40;   // "1/250"
constexpr int tSaveName    = 41;   // SAVE ROUTE: the route's name
constexpr int tSaveLen     = 42;   //   its length
constexpr int tToast       = 43;
constexpr int tTipGate     = 44;
constexpr int tLibCount    = 45;   // the library's "3 / 41"
constexpr int tListLab0    = 46;   // the list's labels (T46..T52)
constexpr int tListTitle   = 53;   // MORE OPTIONS, EVENT SETTINGS
constexpr int tEvVal0      = 54;   // the event page's values (T54..T60)
constexpr int kEvRows      = 8;   // EDIT NAME .. PUBLISH. (An 8th row, SHARE, once
                                  // took the canvas to 1030 bindings, over the 1024 a canvas may have: the platform left the
                                  // whole canvas out (every EventLab screen unseen, route mode's menus taking the pad unseen)
constexpr int tEvLab7      = 61;   // the 8th row's (SHARE's) label and value: the texts run out at 96
constexpr int tEvVal7      = 62;
constexpr int tEvDesc      = 63;   // the highlighted row's description, under the route preview
constexpr int tFlyBy       = 64;   // the flyer: "<CREATOR> PRESENTS"
constexpr int tFlyName     = 65;   //   the event's name
constexpr int tFlyInfo     = 66;   //   "SPRINT  3.2 KM"
constexpr int tFlyDesc     = 67;   //   its description
constexpr int tEvLab0      = 68;   // the event page's row labels (T68..T74)
inline int ev_lab_t(int row) { return row < 7 ? tEvLab0 + row : tEvLab7; }
inline int ev_val_t(int row) { return row < 7 ? tEvVal0 + row : tEvVal7; }
constexpr int tTileMore    = 75;   // the library's slots 8 and 9 (T75, T76)
constexpr int tTilePic0    = 77;   // the library's slots' pictures (texture paths; "" for none): T77..T86
constexpr int tHover       = 87;   // the object under the crosshair's name
constexpr int tListVal7    = 88;   // the list's 8th row's value and label
constexpr int tListLab7    = 89;
constexpr int tCardSmash   = 90;   // the held object's card: "SMASHABLE: ON (X)"
constexpr int tPhoto0      = 91;   // PHOTO's camera panel: altitude, zoom, pitch, yaw, roll (T91..T95)
constexpr int kTexts       = 96;   // the most a canvas has
constexpr int list_val_t(int i) { return i < 7 ? tListVal0 + i : tListVal7; }
constexpr int list_lab_t(int i) { return i < 7 ? tListLab0 + i : tListLab7; }
constexpr int list_row_n(int i) { return i < 7 ? nListRow0 + i : nListRow7; }
constexpr int tile_t(int slot) { return slot < 8 ? tTile0 + slot : tTileMore + (slot - 8); }

// Switches (B): the help bar's items (their glyph and words are fixed; each shows when its switch is on), in the
// bar's order, then the rest.
enum Help : int {
    hPlace,          // A  Place Object
    hStartLine,      // X  Place Start Line     (route mode, before the start line is down)
    hBack,           // B  Back
    hLibrary,        // Menu  Blueprint Builder Library
    hMoreOptions,    // View  More Options
    hSelectionMode,  // R3  Selection Mode
    hCreationMode,   // R3  Creation Mode
    hExit,           // B  Exit Blueprint Builder
    hEdit,           // A  Edit Object
    hDelete,         // X  Delete Object
    hClone,          // Y  Clone Object
    hAdd,            // A  Add to Selection
    hSphere,         // A  Hold for Sphere Selection
    hRemove,         // X  Remove from Selection
    hSavePrefab,     // Y  Save as Prefab
    hHeight,         // LT RT  Height
    hRotate,         // D-pad left/right  Rotate
    hPitch,          // D-pad up/down  Pitch
    hRoll,           // LB RB  Roll
    hReset,          // R3  Reset Object
    hSelect,         // A  Select
    hConfirm,        // A  Confirm
    hCancel,         // B  Cancel
    hCheckpoint,     // X  Place Checkpoint
    hRewind,         // Y  Rewind
    hBuilder,        // View  Blueprint Builder
    hRouteOptions,   // Menu  Route Options
    hMoveGate,       // left stick left/right  Move Checkpoint
    hGateWidth,      // LT RT  Narrow / Widen
    kHelpItems
};
// the screens shown, with FH2's page transition (switches: a DataTrigger plays it)
constexpr int bDlg  = kHelpItems;       // a dialog
constexpr int bList = kHelpItems + 1;   // MORE OPTIONS / EVENT SETTINGS
constexpr int bPage = kHelpItems + 2;   // SAVE ROUTE / the event page
constexpr int kSwitches = kHelpItems + 3;
static_assert(kSwitches <= 32, "a canvas's switches are one 32-bit mask");
// a pair of numbers for something shown or not (nHand and nNoHand...)
void set_shown(int on_n, int off_n, bool on);

std::string xaml();   // the canvas's XAML (editor_init_hud gives it to the layer)

// Setting values (any thread; only changes reach the game). flush() sends what changed; the screens call it once a
// frame.
void set_n(int i, float v);
void set_n_fine(int i, float v);   // set_n without its rounding to tenths (a scale)
void set_t(int i, const std::string& s);
void set_b(int i, bool on);
void set_help(std::initializer_list<int> items);   // exactly these help items, the rest off
void clear();                                      // every screen off (whoever takes the canvas starts from here)
void flush();

// ---- a dialog, in FH2's message box's look: a title, a message, choices -------------------------------------
struct Dialog {
    std::string title, message;
    std::vector<std::string> choices;
    int sel = 0;
    bool open = false;
    bool back = true;   // B closes it (a choice of -1)
    std::function<void(int)> done;
};
// Opens one (it replaces any); `done` gets the choice, or -1 for B.
void dialog_open(const std::string& title, const std::string& message, std::vector<std::string> choices, std::function<void(int)> done,
                 bool back = true);
bool dialog_is_open();
// A menu's presses (a dialog, a list, the event page), as FH2's own menus take them: the left stick as the d-pad, and a
// direction held repeats (after 0.4 s, then every 80 ms). `held` the buttons down now, `press` those newly down; the
// d-pad's bits of the result are the steps to take this frame.
uint16_t menu_press(uint16_t held, uint16_t press, int16_t lx, int16_t ly);
// The row after `sel` (dir -1 up, +1 down) of n: a press goes round from the last to the first (and back); a held
// direction's repeats stop at the ends.
int menu_step(int sel, int n, int dir);
// Each frame while one's open: its buttons (XInput bits newly pressed) and drawing. True while it's open.
bool dialog_frame(uint16_t press);
void dialog_close();

// A note in the middle of the screen for a while.
void toast(const std::string& s, unsigned ms = 2500);
void toast_frame();

std::string km(float metres);   // "0.3" (kilometres, one decimal)

// A group's rows focused as FH2's menus focus a tile (Shared_TextMenus.xaml's TextMenu storyboards): the colour (white
// to orange, the words dark to white) at once, and the tile coming forward (ZOffset -50 there; here a
// scale of 1.035) over 0.36 s with a circle ease, and back the same way when it loses focus. Each frame a group shows.
void rows_focus(RowGroup group, int sel);

// The route's outline drawn in its box (x, z points every few metres), and where the box goes on screen.
void outline(const std::vector<float>& line, const std::vector<float>& gates_xz);
void outline_at(float x, float y, float scale);

constexpr float kEvStep = 90, kEvGap = 18;   // the event page's rows: a row's height and its gap, and the gap before TEST DRIVE
inline float ev_row_y(int row) { return row * kEvStep + (row >= 6 ? kEvGap : 0); }

// ---- the mouse (kbm.cpp's pointer, in the canvas's 1920 x 1080) ----
// The point of a tilted screen (a dialog, MORE OPTIONS, the event page) under the cursor at (X, Y).
void untilt(float X, float Y, float* x, float* y);
// MORE OPTIONS' row under the cursor (-1 none); `side` -1 / 1 on its value's left / right half, else 0.
int list_row_at(float X, float Y, int* side);
// The event page's row under the cursor (-1 none).
int ev_row_at(float X, float Y);

// The event page's row labels.
extern const char* const kEvLabels[kEvRows];

} // namespace el::ui
