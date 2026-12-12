// EventLab's in-world screens on the HUD layer's canvas (the platform's canvas preview, fh2mod_hud.h: XAML of our own
// over the free-roam HUD page, with numbers, texts and switches we set). FH5's layout (docs/fh5-creator.md), FH2's
// look: its help bar (ContentControl A_Style_ButtonBar with the game's own ControllerButtonControls, as the rewind's),
// its message box (A_MessageBox.xaml: a big heading, the message on A_Style_FZMaterial_Panel_Background, rows of
// white tiles with the focused one in A_Color_TileSelected_Background), its HUD text styles and colours.
//
// What shows is set by numbers (a group's Opacity) and switches (a help item's Visibility, which collapses it in the
// bar). Every screen starts from clear(), so one screen's leftovers never show on another's.
#include "sounds.hpp"
#include "canvas.hpp"

#include "editor.hpp"
#include "eventlab.hpp"
#include "fh2mod_hud.h"
#include "kbm.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace el::ui {
namespace {

// ---- the values, and what changed ----------------------------------------------------------------------------
std::mutex g_mu;
float g_n[kNumbers]           = {};
bool g_n_dirty                = true;
std::string g_t[kTexts];
bool g_t_dirty[kTexts]        = {};
uint32_t g_b = 0, g_b_sent = 0xFFFFFFFFu;

// ---- XAML helpers ---------------------------------------------------------------------------------------------
std::string N(int i) { return "{Binding N" + std::to_string(i) + "}"; }
std::string T(int i) { return "{Binding T" + std::to_string(i) + "}"; }
std::string V(int i) { return "{Binding B" + std::to_string(i) + ", Converter={StaticResource A_FZBooleanToVisibilityConverter}}"; }
std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// A fixed text for an attribute in the markup: &, <, > and quotes escaped, and a leading { kept from being read as a
// binding ("{}" first, as XAML has it). For translated words, which may have any of them.
std::string xml(const char* s) {
    std::string out = s && *s == '{' ? "{}" : "";
    for (; s && *s; ++s) switch (*s) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += *s;
        }
    return out;
}
// Its letters (UTF-8's code points), for measuring.
size_t letters(const char* s) {
    size_t n = 0;
    for (; s && *s; ++s) n += (static_cast<unsigned char>(*s) & 0xC0) != 0x80;
    return n;
}

// A text: style, colour, its text (a binding or a fixed string) and anything else.
std::string text(const char* style, const char* color, const std::string& txt, const std::string& extra = "") {
    return std::string("<local:FZTextBlock Style=\"{StaticResource ") + style + "}\" Color=\"" + color + "\" Text=\"" + txt + "\" " + extra + " />";
}
// A plain filled box.
std::string box(const char* color, const std::string& extra = "") {
    return std::string("<local:FZMaterial Color=\"") + color + "\" " + extra + " />";
}
// One of the game's controller pictures, alone (as in its help bars).
std::string glyph(const char* button) {
    return std::string("<local:ControllerButtonControl Button=\"") + button + "\" VerticalAlignment=\"Center\" />";
}

// FH2's page transition (Global_Transitions.xaml's A_Style_FrameworkElement_DefaultTransition), played by a switch
// instead of the page's transition manager: in, from 300 back to 0 in Z and from clear, 0.3 s, quartic ease out; out,
// to -300 and clear, 0.2 s. `zoom` false: the fade only (a screen's dimming).
std::string transition(const char* type, int b, bool zoom) {
    const std::string t = type;
    std::string x = "<" + t + ".Style><Style TargetType=\"" + t + "\"><Setter Property=\"Opacity\" Value=\"0\" />";
    if (zoom) x += "<Setter Property=\"local:ZPanel.ZOffset\" Value=\"300\" />";
    x += "<Style.Triggers><DataTrigger Binding=\"{Binding B" + std::to_string(b) + "}\" Value=\"True\">";
    x += "<DataTrigger.EnterActions><BeginStoryboard><Storyboard>"
         "<DoubleAnimation Storyboard.TargetProperty=\"(UIElement.Opacity)\" To=\"1\" Duration=\"0:0:0.3\" />";
    if (zoom)
        x += "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:ZPanel.ZOffset)\">"
             "<DiscreteDoubleKeyFrame KeyTime=\"0:0:0\" Value=\"300\" />"
             "<EasingDoubleKeyFrame KeyTime=\"0:0:0.3\" Value=\"0\"><EasingDoubleKeyFrame.EasingFunction><QuarticEase EasingMode=\"EaseOut\" />"
             "</EasingDoubleKeyFrame.EasingFunction></EasingDoubleKeyFrame></DoubleAnimationUsingKeyFrames>";
    x += "</Storyboard></BeginStoryboard></DataTrigger.EnterActions>";
    x += "<DataTrigger.ExitActions><BeginStoryboard><Storyboard>"
         "<DoubleAnimation Storyboard.TargetProperty=\"(UIElement.Opacity)\" To=\"0\" Duration=\"0:0:0.2\" />";
    if (zoom)
        x += "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:ZPanel.ZOffset)\">"
             "<EasingDoubleKeyFrame KeyTime=\"0:0:0.2\" Value=\"-300\"><EasingDoubleKeyFrame.EasingFunction><QuarticEase EasingMode=\"EaseIn\" />"
             "</EasingDoubleKeyFrame.EasingFunction></EasingDoubleKeyFrame></DoubleAnimationUsingKeyFrames>";
    x += "</Storyboard></BeginStoryboard></DataTrigger.ExitActions></DataTrigger></Style.Triggers></Style></" + t + ".Style>";
    return x;
}
// A screen: its dimming fades, and its content comes in with the transition, tilted as FH2's menus are
// (A_Style_ContentControl_ScreenTilt: turned 9 degrees back about its bottom edge, so it's drawn as a trapezoid).
std::string screen(int b, const char* dim, const std::string& content) {
    return "<Grid Width=\"1920\" Height=\"1080\">" + transition("Grid", b, false) + "<local:FZMaterial Color=\"" + dim + "\" /></Grid>" +
           "<Grid Width=\"1920\" Height=\"1080\">" + transition("Grid", b, true) +
           "<ContentControl Style=\"{StaticResource A_Style_ContentControl_ScreenTilt}\"><Canvas Width=\"1920\" Height=\"1080\">" + content +
           "</Canvas></ContentControl></Grid>";
}

constexpr const char* kWhite  = "#FFF5F5F5";
constexpr const char* kDark   = "#FF061B29";   // A_Color_Tile_Text
constexpr const char* kOrange = "#FFFE5723";   // A_Color_TileSelected_Background
constexpr const char* kTile   = "#FFF5F5F5";   // A_Color_Tile_Background
constexpr const char* kPanel  = "#99323A41";   // A_Color_Description_Background
constexpr const char* kStrip  = "#B2101418";   // the HUD's dark glass

// ---- the help bar -----------------------------------------------------------------------------------------------
struct Item {
    int id;
    const char* buttons[2];
};
const Item kItems[kHelpItems] = {
    {hPlace, {"A", nullptr}},
    {hStartLine, {"X", nullptr}},
    {hBack, {"B", nullptr}},
    {hLibrary, {"Start", nullptr}},
    {hMoreOptions, {"Back", nullptr}},
    {hSelectionMode, {"R3", nullptr}},
    {hCreationMode, {"R3", nullptr}},
    {hExit, {"B", nullptr}},
    {hEdit, {"A", nullptr}},
    {hDelete, {"X", nullptr}},
    {hClone, {"Y", nullptr}},
    {hAdd, {"A", nullptr}},
    {hSphere, {"A", nullptr}},
    {hRemove, {"X", nullptr}},
    {hSavePrefab, {"Y", nullptr}},
    {hHeight, {"LTrigger", "RTrigger"}},
    {hRotate, {"DPadHorizontal", nullptr}},
    {hPitch, {"DPadVertical", nullptr}},
    {hRoll, {"LBumper", "RBumper"}},
    {hReset, {"R3", nullptr}},
    {hSelect, {"A", nullptr}},
    {hConfirm, {"A", nullptr}},
    {hCancel, {"B", nullptr}},
    {hCheckpoint, {"X", nullptr}},
    {hRewind, {"Y", nullptr}},
    {hBuilder, {"Back", nullptr}},
    {hRouteOptions, {"Start", nullptr}},
    {hMoveGate, {"LThumbLeftRight", nullptr}},
    {hGateWidth, {"LTrigger", "RTrigger"}},
};

// An item's words, in the game's language (looked up when used: the table above is made before the platform is there).
const char* item_words(int id) {
    switch (id) {
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hPlace: return FH2_TR(g_api, g_mod, "help.PlaceObject", "Place Object");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hStartLine: return FH2_TR(g_api, g_mod, "help.PlaceStartLine", "Place Start Line");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hBack: return FH2_TR(g_api, g_mod, "help.Back", "Back");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hLibrary: return FH2_TR(g_api, g_mod, "help.BlueprintBuilderLibrary", "Blueprint Builder Library");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hMoreOptions: return FH2_TR(g_api, g_mod, "help.MoreOptions", "More Options");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hSelectionMode: return FH2_TR(g_api, g_mod, "help.SelectionMode", "Selection Mode");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hCreationMode: return FH2_TR(g_api, g_mod, "help.CreationMode", "Creation Mode");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hExit: return FH2_TR(g_api, g_mod, "help.ExitBlueprintBuilder", "Exit Blueprint Builder");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hEdit: return FH2_TR(g_api, g_mod, "help.EditObject", "Edit Object");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hDelete: return FH2_TR(g_api, g_mod, "help.DeleteObject", "Delete Object");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hClone: return FH2_TR(g_api, g_mod, "help.CloneObject", "Clone Object");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hAdd: return FH2_TR(g_api, g_mod, "help.AddToSelection", "Add to Selection");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hSphere: return FH2_TR(g_api, g_mod, "help.HoldForSphereSelection", "Hold for Sphere Selection");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hRemove: return FH2_TR(g_api, g_mod, "help.RemoveFromSelection", "Remove from Selection");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hSavePrefab: return FH2_TR(g_api, g_mod, "help.SaveAsPrefab", "Save as Prefab");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hHeight: return FH2_TR(g_api, g_mod, "help.Height", "Height");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hRotate: return FH2_TR(g_api, g_mod, "help.Rotate", "Rotate");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hPitch: return FH2_TR(g_api, g_mod, "help.Pitch", "Pitch");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hRoll: return FH2_TR(g_api, g_mod, "help.Roll", "Roll");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hReset: return FH2_TR(g_api, g_mod, "help.ResetObject", "Reset Object");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hSelect: return FH2_TR(g_api, g_mod, "help.Select", "Select");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hConfirm: return FH2_TR(g_api, g_mod, "help.Confirm", "Confirm");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hCancel: return FH2_TR(g_api, g_mod, "help.Cancel", "Cancel");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hCheckpoint: return FH2_TR(g_api, g_mod, "help.PlaceCheckpoint", "Place Checkpoint");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hRewind: return FH2_TR(g_api, g_mod, "help.Rewind", "Rewind");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hBuilder: return FH2_TR(g_api, g_mod, "help.BlueprintBuilder", "Blueprint Builder");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hRouteOptions: return FH2_TR(g_api, g_mod, "help.RouteOptions", "Route Options");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hMoveGate: return FH2_TR(g_api, g_mod, "help.MoveCheckpoint", "Move Checkpoint");
    // L10N(max=26): a button's words in the help bar along the bottom of the editor's screens
    case hGateWidth: return FH2_TR(g_api, g_mod, "help.NarrowWiden", "Narrow / Widen");
    default: return "";
    }
}

std::string help_bar() {
    std::string x = "<ContentControl Style=\"{StaticResource A_Style_ButtonBar}\" Opacity=\"" + N(nHelp) +
                    "\" RenderTransformOrigin=\"0,1\"><ContentControl.RenderTransform><TransformGroup><ScaleTransform ScaleX=\"" + N(nHelpScale) +
                    "\" ScaleY=\"" + N(nHelpScale) + "\" /><TranslateTransform X=\"" + N(nHelpX) +
                    "\" /></TransformGroup></ContentControl.RenderTransform><local:ControllerButtonPanel HorizontalAlignment=\"Left\" VerticalAlignment=\"Bottom\" "
                    "Background=\"{x:Null}\">";
    for (const Item& it : kItems) {
        if (it.buttons[1])   // two pictures, one description: the first alone, the second with the words
            x += std::string("<local:ControllerButtonControl Button=\"") + it.buttons[0] + "\" Visibility=\"" + V(it.id) + "\" />";
        x += std::string("<local:ControllerButtonControl Button=\"") + (it.buttons[1] ? it.buttons[1] : it.buttons[0]) + "\" Description=\"" +
             xml(item_words(it.id)) + "\" Visibility=\"" + V(it.id) + "\" />";
    }
    return x + "</local:ControllerButtonPanel></ContentControl>";
}

// ---- the Blueprint Builder's HUD ----------------------------------------------------------------------------
std::string builder_top() {
    std::string x = "<Canvas Opacity=\"" + N(nTop) + "\">";
    // top left: the mode, and the camera in a tag (grey; orange for the orbit camera)
    x += "<StackPanel Canvas.Left=\"74\" Canvas.Top=\"36\">";
    x += text("A_Style_FZTextBlock_HudLarge", kWhite, T(tMode));
    x += "<Grid HorizontalAlignment=\"Left\" Margin=\"0,6,0,0\" MinWidth=\"190\" Height=\"32\">" + box(kPanel) +
         box(kOrange, "Opacity=\"" + N(nOrbit) + "\"") + text("A_Style_FZTextBlock_HudSmall", kWhite, T(tCam), "Margin=\"10,0,10,0\" VerticalAlignment=\"Center\"") +
         "</Grid></StackPanel>";
    // top right: OBJECTS, its budget, and the props selected
    x += "<StackPanel Canvas.Left=\"1500\" Canvas.Top=\"36\" Width=\"346\">";
    // L10N(max=20): the Blueprint Builder's HUD, top right: over the bar of how much of the object budget is used
    x += text("A_Style_FZTextBlock_HudLarge", kWhite, xml(FH2_TR(g_api, g_mod, "hud.Objects", "OBJECTS")), "HorizontalAlignment=\"Right\"");
    x += "<Grid Height=\"32\" Margin=\"0,6,0,0\">" + box(kStrip) + "<local:FZMaterial Color=\"" + kOrange +
         "\" HorizontalAlignment=\"Left\" Width=\"346\" RenderTransformOrigin=\"0,0.5\"><local:FZMaterial.RenderTransform><ScaleTransform ScaleX=\"" +
         N(nObjBar) + "\" ScaleY=\"1\" /></local:FZMaterial.RenderTransform></local:FZMaterial>" +
         text("A_Style_FZTextBlock_HudSmall", kWhite, T(tObjPct), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,10,0\"") +
         "</Grid>";
    x += "<Grid Height=\"32\" Margin=\"0,4,0,0\">" + box(kStrip) +
         // L10N(max=20): the Blueprint Builder's HUD, top right: followed by the number of objects selected
         text("A_Style_FZTextBlock_HudSmall", kWhite, xml(FH2_TR(g_api, g_mod, "hud.PropsSelected", "Props Selected:")), "HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" Margin=\"10,0,0,0\"") +
         text("A_Style_FZTextBlock_HudSmall", "#FFFFC21A", T(tSel), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,10,0\"") +
         "</Grid>";
    // the held object's card
    // its picture (the library tile's: a cell of the props' or prefabs' sheet, shrunk) over its name
    x += "<Grid Height=\"200\" Width=\"190\" HorizontalAlignment=\"Right\" Margin=\"0,10,0,0\" Opacity=\"" + N(nCard) + "\">" + box(kStrip) +
         "<Viewbox Width=\"120\" Height=\"95\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Top\" Margin=\"0,10,0,0\" Opacity=\"" + N(nCardPic) + "\">"
         "<Grid Width=\"" + num(192 * kTilePicScale) + "\" Height=\"" + num(152 * kTilePicScale) + "\" ClipToBounds=\"True\">"
         "<local:FZMaterial ImageSource=\"" + T(tCardPic) + "\" Stretch=\"Fill\" Width=\"" + num(1920 * kTilePicScale) + "\" Height=\"" + num(1824 * kTilePicScale) +
         "\" HorizontalAlignment=\"Left\" VerticalAlignment=\"Top\"><local:FZMaterial.RenderTransform><TranslateTransform X=\"" + N(nCardCellX) +
         "\" Y=\"" + N(nCardCellY) + "\" /></local:FZMaterial.RenderTransform></local:FZMaterial></Grid></Viewbox>" +
         text("A_Style_FZTextBlock_HudSmall", kWhite, T(tCard), "TextWrapping=\"Wrap\" TextAlignment=\"Center\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Center\" Margin=\"12,112,12,30\"") +
         text("A_Style_FZTextBlock_HudSmall", "#FFFFFF4B", T(tCardSmash), "TextAlignment=\"Center\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Bottom\" Margin=\"6,0,6,8\"") +
         "</Grid></StackPanel>";
    // bottom left, over the help bar: (L3) CAMERA MODE, a toggle
    x += "<Grid Canvas.Left=\"74\" Canvas.Top=\"930\" Width=\"330\" Height=\"52\" Opacity=\"" + N(nCamMode) + "\">" + box(kStrip) +
         "<StackPanel Orientation=\"Horizontal\" Margin=\"10,0,0,0\" VerticalAlignment=\"Center\">" + glyph("L3") +
         // L10N(max=20): the Blueprint Builder's HUD, bottom left: beside the L3 button and the orbit camera's on/off switch
         text("A_Style_FZTextBlock_HudSmall", kWhite, xml(FH2_TR(g_api, g_mod, "hud.CameraMode", "CAMERA MODE")), "Margin=\"10,0,0,0\" VerticalAlignment=\"Center\"") + "</StackPanel>" +
         "<Grid Width=\"60\" Height=\"28\" HorizontalAlignment=\"Right\" Margin=\"0,0,14,0\">" + box(kWhite, "Opacity=\"" + N(nNoOrbit) + "\"") +
         box(kOrange, "Opacity=\"" + N(nOrbit) + "\"") +
         "<Ellipse Width=\"20\" Height=\"20\" Fill=\"#FF8A8F94\" HorizontalAlignment=\"Left\" Margin=\"5,0,0,0\" Opacity=\"" + N(nNoOrbit) + "\" />" +
         "<Ellipse Width=\"20\" Height=\"20\" Fill=\"" + kWhite + "\" HorizontalAlignment=\"Right\" Margin=\"0,0,5,0\" Opacity=\"" + N(nOrbit) + "\" />" +
         "</Grid></Grid>";
    return x + "</Canvas>";
}

// The crosshair: a translucent ball with a dashed ring and a dot (a hand when an object's under it), the sphere
// selection's ring, and the selection's markers.
// The selected objects' outlines: triangles (a unit corner turned, stretched and turned again) and bars.
std::string sel_highlight() {
    std::string x = "<Canvas Opacity=\"" + N(nSelHi) + "\">";
    for (int t = 0; t < kHiTris; ++t) {
        const int b = hi_tri_n(t);
        x += "<Path Data=\"M 0 0 L 100 0 L 0 100 Z\" Fill=\"#3836E836\"><Path.RenderTransform><TransformGroup><RotateTransform Angle=\"" + N(b) +
             "\" /><ScaleTransform ScaleX=\"" + N(b + 1) + "\" ScaleY=\"" + N(b + 2) + "\" /><RotateTransform Angle=\"" + N(b + 3) +
             "\" /><TranslateTransform X=\"" + N(b + 4) + "\" Y=\"" + N(b + 5) + "\" /></TransformGroup></Path.RenderTransform></Path>";
    }
    for (int e = 0; e < kHiEdges; ++e) {
        const int sg = hi_edge_n(e);
        x += "<Grid Width=\"1\" Height=\"3\">" + box("#FF36F036") +
             "<Grid.RenderTransform><TransformGroup><TranslateTransform Y=\"-1.5\" X=\"0\" /><ScaleTransform ScaleX=\"" + N(sg + 2) +
             "\" ScaleY=\"1\" /><RotateTransform Angle=\"" + N(sg + 3) + "\" /><TranslateTransform X=\"" + N(sg) + "\" Y=\"" + N(sg + 1) +
             "\" /></TransformGroup></Grid.RenderTransform></Grid>";
    }
    return x + "</Canvas>";
}

std::string crosshair() {
    std::string x = sel_highlight() + "<Canvas Opacity=\"" + N(nCross) + "\">";
    // ORBIT CAM, as FH5's: a translucent ball, a dashed ring and a small ring on it
    x += "<Canvas Opacity=\"" + N(nOrbit) + "\">";
    x += "<Ellipse Canvas.Left=\"885\" Canvas.Top=\"465\" Width=\"150\" Height=\"150\" Fill=\"#3A9EC9FF\" Opacity=\"" + N(nNoSelect) + "\" />";
    x += "<Ellipse Canvas.Left=\"885\" Canvas.Top=\"465\" Width=\"150\" Height=\"150\" Fill=\"#3A7CFF8E\" Opacity=\"" + N(nSelect) + "\" />";
    x += "<Ellipse Canvas.Left=\"918\" Canvas.Top=\"498\" Width=\"84\" Height=\"84\" Stroke=\"#E6FFFFFF\" StrokeThickness=\"3\" StrokeDashArray=\"2 1.5\" />";
    x += "<Ellipse Canvas.Left=\"989\" Canvas.Top=\"490\" Width=\"16\" Height=\"16\" Stroke=\"" + std::string(kOrange) + "\" StrokeThickness=\"3\" />";
    x += "</Canvas>";
    // FREE CAM: a plain ring
    x += "<Ellipse Canvas.Left=\"898\" Canvas.Top=\"478\" Width=\"124\" Height=\"124\" Stroke=\"#E6FFFFFF\" StrokeThickness=\"4\" Opacity=\"" +
         N(nNoOrbit) + "\" />";
    x += "<Ellipse Canvas.Left=\"953\" Canvas.Top=\"533\" Width=\"14\" Height=\"14\" Fill=\"#F2FFFFFF\" Opacity=\"" + N(nNoHand) + "\" />";
    // a hand: palm and four fingers, and the thumb
    // orange corners round the object under the crosshair (its box on screen), as a frame picks out a tile
    {
        auto corner = [&](int xi, int yi, const char* data) {
            return "<Path Data=\"" + std::string(data) + "\" Stroke=\"" + kOrange + "\" StrokeThickness=\"4\" Opacity=\"" + N(nHover) +
                   "\"><Path.RenderTransform><TranslateTransform X=\"" + N(nHoverBox0 + xi) + "\" Y=\"" + N(nHoverBox0 + yi) +
                   "\" /></Path.RenderTransform></Path>";
        };
        x += corner(0, 1, "M 0 22 L 0 0 L 22 0") + corner(2, 1, "M -22 0 L 0 0 L 0 22") + corner(0, 3, "M 0 -22 L 0 0 L 22 0") +
             corner(2, 3, "M -22 0 L 0 0 L 0 -22");
    }
    // the name of the object under the crosshair, on a dark tag under it: what A, X or Y will act on
    x += "<Grid Canvas.Left=\"660\" Canvas.Top=\"622\" Width=\"600\" Opacity=\"" + N(nHover) + "\"><Border HorizontalAlignment=\"Center\">" +
         "<Grid>" + box("#CC101418") + text("A_Style_FZTextBlock_HudSmall", kWhite, T(tHover), "Margin=\"12,4,12,4\" HorizontalAlignment=\"Center\"") +
         "</Grid></Border></Grid>";
    x += "<Path Canvas.Left=\"945\" Canvas.Top=\"522\" Fill=\"#F2FFFFFF\" Opacity=\"" + N(nHand) +
         "\" Data=\"M 4 14 L 4 4 L 6 2 L 8 4 L 8 12 L 9 12 L 9 2 L 11 0 L 13 2 L 13 12 L 14 12 L 14 3 L 16 1 L 18 3 L 18 13 L 19 13 L 19 6 "
         "L 21 4 L 23 6 L 23 22 L 20 29 L 14 32 L 8 31 L 5 27 L 0 19 L 1 16 L 4 17 Z\" />";
    // the sphere selection, as FH5's glowing ball: a light see-through body, a bright rim, a wide soft glow inside it
    // and a highlight up on the left, all scaled together (one ScaleTransform: the canvas's bindings are nearly all used)
    x += "<Grid Canvas.Left=\"860\" Canvas.Top=\"440\" Width=\"200\" Height=\"200\" RenderTransformOrigin=\"0.5,0.5\"><Grid.RenderTransform>"
         "<ScaleTransform ScaleX=\"" + N(nSphere) + "\" ScaleY=\"" + N(nSphere) + "\" /></Grid.RenderTransform>"
         "<Ellipse Width=\"200\" Height=\"200\" Fill=\"#2EBFE6FF\" />"
         "<Ellipse Width=\"184\" Height=\"184\" Stroke=\"#33FFFFFF\" StrokeThickness=\"14\" />"
         "<Ellipse Width=\"200\" Height=\"200\" Stroke=\"#E6FFFFFF\" StrokeThickness=\"2.5\" />"
         "<Ellipse Width=\"70\" Height=\"46\" Fill=\"#26FFFFFF\" Margin=\"36,30,94,124\" /></Grid>";
    x += "</Canvas>";
    // the held object's attachment nodes, as FH5's spheres on the snapping points: a white ball with a light top
    // (placed from its top left)
    x += "<Canvas Opacity=\"" + N(nNodes) + "\">";
    for (int i = 0; i < kNodes; ++i)
        x += "<Grid Width=\"28\" Height=\"28\"><Grid.RenderTransform><TranslateTransform X=\"" + N(node_n(i, 0)) + "\" Y=\"" + N(node_n(i, 1)) +
             "\" /></Grid.RenderTransform>"
             "<Ellipse Width=\"28\" Height=\"28\" Fill=\"#B3E8F4FF\" Stroke=\"#FFFFFFFF\" StrokeThickness=\"2\" />"
             "<Ellipse Width=\"16\" Height=\"16\" Fill=\"#E6FFFFFF\" Margin=\"3,3,9,9\" />"
             "<Ellipse Width=\"6\" Height=\"6\" Fill=\"#FFFFFFFF\" Margin=\"7,7,15,15\" /></Grid>";
    x += "</Canvas>";
    // the selection's markers (off screen when unused), in a canvas of their own: placed from its top left
    x += "<Canvas>";
    for (int i = 0; i < kMarks; ++i)
        x += "<Ellipse Width=\"30\" Height=\"30\" Stroke=\"#FF3CE03C\" StrokeThickness=\"4\" Fill=\"#403CE03C\"><Ellipse.RenderTransform><TranslateTransform X=\"" +
             N(2 * i) + "\" Y=\"" + N(2 * i + 1) + "\" /></Ellipse.RenderTransform></Ellipse>";
    return x + "</Canvas>";
}

// The tips in the middle: as FH2 ANNA's prompts ("Press LB to activate Cinematic Camera": the HUD's medium text at 40,
// in its own colour, the button's picture 40 high between the words), not FH5's big capitals.
std::string tips() {
    // `words`: the sentence with {button} where the button's picture goes (translated whole, then cut there)
    auto tip = [](int n, const char* words, const char* button) {
        const std::string w = words;
        const size_t at     = w.find("{button}");
        std::string b = at == std::string::npos ? w : w.substr(0, at), a = at == std::string::npos ? "" : w.substr(at + 8);
        while (!b.empty() && b.back() == ' ') b.pop_back();   // the picture has its own room either side
        while (!a.empty() && a.front() == ' ') a.erase(0, 1);
        const std::string before = xml(b.c_str()), after = xml(a.c_str());
        const char* colour = "{StaticResource A_Color_HUD_Text_NoBackground}";
        return "<StackPanel Orientation=\"Horizontal\" HorizontalAlignment=\"Center\" Opacity=\"" + N(n) + "\">" +
               text("A_Style_FZTextBlock_HudMedium", colour, before, "FontSize=\"40\" VerticalAlignment=\"Center\"") +
               std::string("<Viewbox Width=\"62\" Height=\"62\" Margin=\"10,0,0,0\" VerticalAlignment=\"Center\">") + glyph(button) + "</Viewbox>" +
               text("A_Style_FZTextBlock_HudMedium", colour, after, "FontSize=\"40\" VerticalAlignment=\"Center\"") + "</StackPanel>";
    };
    std::string x = "<Grid Width=\"1920\" Height=\"60\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Left\" Margin=\"0,700,0,0\">";
    // L10N(max=50): a prompt in the middle of the Blueprint Builder's screen; {button} is the Menu button's picture
    x += tip(nTipLib, FH2_TR(g_api, g_mod, "hud.TipLibrary", "Press {button} to open Blueprint Builder Library"), "Start");
    // L10N(max=50): a prompt in the middle of the Blueprint Builder's screen; {button} is the Y button's picture
    x += tip(nTipClone, FH2_TR(g_api, g_mod, "hud.TipClone", "Press {button} to clone highlighted object"), "Y");
    x += "<Grid HorizontalAlignment=\"Center\" Opacity=\"" + N(nTipGate) + "\">" +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tTipGate), "HorizontalAlignment=\"Center\"") + "</Grid>";
    x += "</Grid>";
    // a note, higher up
    x += "<Grid Width=\"1920\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Left\" Margin=\"0,180,0,0\" Opacity=\"" + N(nToast) +
         "\"><Grid HorizontalAlignment=\"Center\">" + box(kStrip) +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tToast), "Margin=\"24,10,24,10\"") + "</Grid></Grid>";
    return x;
}

// The library: tabs between LB and RB, a strip of tiles (the third is the chosen one, framed), the chosen object's
// name in a tag over the strip's right end.
std::string library() {
    // laid out as FH2's own tile rows (the Design Editor's LAYER SELECT): one dark bar of tabs, the current one in the
    // game's yellow (A_Color_AnthemYellow); a grey panel on the right with the chosen object's name and the count;
    // light, see-through tiles, the chosen one (always the second) white, raised, with the orange bar under it
    constexpr const char* kYellow = "#FFFFFF4B";
    constexpr const char* kBar    = "#F00B121B";   // the pause menu's tab bar: dark navy
    constexpr const char* kTabLine = "#FF3E454E";  // its lines between the tabs
    constexpr const char* kGrey   = "#B3505A63";
    constexpr const char* kLight  = "#E6E6E2DA";
    std::string x = "<Canvas Opacity=\"" + N(nLib) + "\">";
    x += "<Grid Canvas.Left=\"60\" Canvas.Top=\"698\" Height=\"50\">" + box(kBar) + "<StackPanel Orientation=\"Horizontal\">";
    // as the pause menu's tab bar: LB and RB with room either side, a full-height grey line between every two items (LB
    // and RB too, and either side of the current tab's yellow)
    const std::string line = "<Grid Width=\"2\">" + box(kTabLine) + "</Grid>";
    x += "<Grid Width=\"96\"><Grid HorizontalAlignment=\"Center\">" + glyph("LBumper") + "</Grid></Grid>" + line;
    for (int i = 0; i < 4; ++i) {
        const bool cur = i == 1;
        x += "<Grid Width=\"230\">" + (cur ? box(kYellow) : std::string()) +
             text("A_Style_FZTextBlock_HudMedium", cur ? kDark : kWhite, T(tTab0 + i), "HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\"") + "</Grid>" + line;
    }
    x += "<Grid Width=\"96\"><Grid HorizontalAlignment=\"Center\">" + glyph("RBumper") + "</Grid></Grid></StackPanel></Grid>";
    x += "<Grid Canvas.Left=\"1400\" Canvas.Top=\"698\" Width=\"460\" Height=\"50\">" + box(kGrey) +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tTag), "HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" Margin=\"18,0,120,0\" TextTrimming=\"CharacterEllipsis\"") +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tLibCount), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,18,0\"") + "</Grid>";
    // the tiles: slot s at 60 + (s - 1) * 226, all moved together by nLibSlide as the row slides (the chosen one, slot 2,
    // moves with them: its look is the tile's own, so it never sits apart from it); an empty slot is a faint tile
    // clipped to the bar's ends (x 60 to 1862, the tab bar's left and the name panel's right): sliding, tiles go under
    // the edges instead of past them
    x += "<Grid Canvas.Left=\"60\" Canvas.Top=\"0\" Width=\"1802\" Height=\"1080\" ClipToBounds=\"True\"><Canvas Margin=\"-60,0,0,0\">"
         "<Canvas.RenderTransform><TranslateTransform X=\"" + N(nLibSlide) + "\" /></Canvas.RenderTransform>";
    for (int i = 0; i < kTiles; ++i) {
        const bool end = i == 0 || i == kTiles - 1, cur = i == 2;
        x += "<Grid Canvas.Left=\"" + num(60 + (i - 1) * 226) + "\" Canvas.Top=\"760\" Width=\"220\" Height=\"196\" RenderTransformOrigin=\"0.5,1\"" +
             (end ? " Opacity=\"" + N(nLibEdge) + "\"" : std::string()) + ">" +
             (cur ? "<Grid.RenderTransform><ScaleTransform ScaleX=\"1.06\" ScaleY=\"1.1\" /></Grid.RenderTransform>" : std::string()) +
             "<Grid Opacity=\"" + N(nTileOp0 + i) + "\">" + box(cur ? kTile : kLight) +
             "<Grid Opacity=\"" + N(nTilePic0 + i) + "\"><Grid Width=\"" + num(192 * kTilePicScale) + "\" Height=\"" + num(152 * kTilePicScale) +
             "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Top\" Margin=\"0,4,0,0\" ClipToBounds=\"True\"><local:FZMaterial ImageSource=\"" +
             T(tTilePic0 + i) + "\" Stretch=\"Fill\" Width=\"" + num(1920 * kTilePicScale) + "\" Height=\"" + num(1824 * kTilePicScale) +
             "\" HorizontalAlignment=\"Left\" VerticalAlignment=\"Top\"><local:FZMaterial.RenderTransform><TranslateTransform X=\"" + N(nTileCellX0 + i) +
             "\" Y=\"" + N(nTileCellY0 + i) + "\" /></local:FZMaterial.RenderTransform></local:FZMaterial></Grid>" +
             // its name under it on up to two lines (the tile's 196 high: the picture's 4 + 137, two lines below)
             text("A_Style_FZTextBlock_HudSmall", kDark, T(tile_t(i)),
                  "TextWrapping=\"Wrap\" TextAlignment=\"Center\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Top\" Margin=\"8,143,8,0\"") + "</Grid>" +
             text("A_Style_FZTextBlock_HudSmall", kDark, T(tile_t(i)),
                  "TextWrapping=\"Wrap\" TextAlignment=\"Center\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Margin=\"10\" Opacity=\"" + N(nTileName0 + i) + "\"") +
             (cur ? "<Grid Height=\"8\" VerticalAlignment=\"Bottom\" Margin=\"0,0,0,-8\">" + box(kOrange) + "</Grid>" : std::string()) +
             "</Grid></Grid>";
    }
    x += "</Canvas></Grid>";
    return x + "</Canvas>";
}

// A focusable row: the orange tile shown when focused (k 0), the white tile's words when not (k 1), all
// scaled about its middle (k 2). `dark` and `light` are its contents in the two looks.
std::string row(RowGroup g, int i, const std::string& attrs, const std::string& dark, const std::string& light) {
    return "<Grid " + attrs + "><Grid RenderTransformOrigin=\"0.5,0.5\"><Grid.RenderTransform><ScaleTransform ScaleX=\"" + N(row_n(g, i, 2)) +
           "\" ScaleY=\"" + N(row_n(g, i, 2)) + "\" /></Grid.RenderTransform>" + box(kTile) + box(kOrange, "Opacity=\"" + N(row_n(g, i, 0)) + "\"") + "<Grid Opacity=\"" + N(row_n(g, i, 1)) +
           "\">" + dark + "</Grid><Grid Opacity=\"" + N(row_n(g, i, 0)) + "\">" + light + "</Grid></Grid></Grid>";
}

// A dialog: the screen dimmed, a heading, the message, rows; the highlight (orange, white words) over the chosen row,
// brought 50 forward as FH2's focused menu rows are (A_StoryBoard_TextMenu_Focus_ZOffset).
std::string dialog() {
    std::string x;
    // the rows at a place of EventLab's (nDlgY: the mouse finds them there, dlg_rows_top), the heading and the message
    // over them, standing on them
    x += "<Canvas><Canvas.RenderTransform><TranslateTransform Y=\"" + N(nDlgY) + "\" /></Canvas.RenderTransform>";
    x += "<Grid Canvas.Left=\"685\" Canvas.Top=\"-700\" Width=\"550\" Height=\"1000\"><StackPanel VerticalAlignment=\"Bottom\">";
    x += "<Border Margin=\"0,0,0,30\">" + text("A_Style_FZTextBlock_Heading_Large_Tight", kWhite, T(tDlgTitle)) + "</Border>";
    x += "<Grid Margin=\"0,0,0,6\" Opacity=\"" + N(nDlgMsg) + "\">" + box(kPanel) + "<Border Margin=\"20\">" +
         text("A_Style_FZTextBlock_Body_Tight", kWhite, T(tDlgMsg), "TextWrapping=\"Wrap\"") + "</Border></Grid>";
    x += "</StackPanel></Grid>";
    x += "<StackPanel Canvas.Left=\"685\" Canvas.Top=\"300\" Width=\"550\">";
    for (int i = 0; i < kDlgRows; ++i) {
        auto words = [&](const char* c) {
            return text("A_Style_FZTextBlock_Heading_Small_Tight", c, T(tDlgRow0 + i), "Margin=\"20,0,20,0\" VerticalAlignment=\"Center\"");
        };
        x += row(kGroupDlg, i, "Height=\"50\" Margin=\"0,0,0,3\" Opacity=\"" + N(nDlgRow0 + i) + "\"", words(kDark), words(kWhite));
    }
    x += "</StackPanel>";
    x += "</Canvas>";
    return "<Canvas>" + screen(bDlg, "#B8000000", x) + "</Canvas>";
}

// MORE OPTIONS: as a dialog, with a description over rows of a label and a value between arrows.
std::string list() {
    std::string x;
    x += "<StackPanel Canvas.Left=\"640\" Canvas.Top=\"200\" Width=\"640\">";
    x += "<Border Margin=\"0,0,0,20\">" + text("A_Style_FZTextBlock_Heading_Large_Tight", kWhite, T(tListTitle), "HorizontalAlignment=\"Center\"") + "</Border>";
    x += "<Grid Height=\"130\" Margin=\"0,0,0,6\">" + box(kPanel) + "<Border Margin=\"20,14,20,14\">" +
         text("A_Style_FZTextBlock_Body_Tight", kWhite, T(tListDesc), "TextWrapping=\"Wrap\" TextAlignment=\"Center\" VerticalAlignment=\"Center\"") +
         "</Border></Grid>";
    // the value's arrows, as FH2's option rows (EVENT OPTIONS): white on the chosen row, small and faint on the others.
    // Shapes (Path, Ellipse) aren't drawn in the tilted screens, so each is the game's FZMaterial: a square turned 45
    // degrees in a box half its width that cuts it off (ClipToBounds), leaving a triangle.
    auto arrows = [](const char* c, bool focused) {
        auto tri = [&](bool left, int right_margin) {
            // left-pointing: the square's middle on the box's right edge; right-pointing: on its left edge
            return std::string("<Grid Width=\"8\" Height=\"16\" ClipToBounds=\"True\" HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,") +
                   std::to_string(right_margin) + ",0\"" + (focused ? "" : " Opacity=\"0.45\"") + ">" +
                   "<local:FZMaterial Color=\"" + (focused ? kWhite : c) + "\" Width=\"11\" Height=\"11\" HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" Margin=\"" +
                   (left ? "2" : "-6") + ",0,0,0\" RenderTransformOrigin=\"0.5,0.5\"><local:FZMaterial.RenderTransform><RotateTransform Angle=\"45\" />"
                   "</local:FZMaterial.RenderTransform></local:FZMaterial></Grid>";
        };
        return tri(true, 252) + tri(false, 14);
    };
    x += "<StackPanel>";
    for (int i = 0; i < kListRows; ++i) {
        auto look = [&](const char* c) {
            return text("A_Style_FZTextBlock_Heading_Small_Tight", c, T(list_lab_t(i)), "Margin=\"20,0,0,0\" VerticalAlignment=\"Center\"") + arrows(c, c == kWhite) +
                   "<Grid Width=\"220\" HorizontalAlignment=\"Right\" Margin=\"0,0,32,0\">" +
                   text("A_Style_FZTextBlock_Heading_Small_Tight", c, T(list_val_t(i)), "HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\"") +
                   "</Grid>";
        };
        x += row(kGroupList, i, "Height=\"44\" Margin=\"0,0,0,3\" Opacity=\"" + N(list_row_n(i)) + "\"", look(kDark), look(kWhite));
    }
    x += "</StackPanel></StackPanel>";
    return x;
}

// The route creator: ROUTE LENGTH (a bar: driven of the most a route may be) and the checkpoints, top right.
std::string route_top() {
    std::string x = "<StackPanel Canvas.Left=\"1500\" Canvas.Top=\"36\" Width=\"346\" Opacity=\"" + N(nRoute) + "\">";
    // L10N(max=20): the route creator's HUD, top right: over the bar of the route's length
    x += text("A_Style_FZTextBlock_HudLarge", kWhite, xml(FH2_TR(g_api, g_mod, "hud.RouteLength", "ROUTE LENGTH")), "HorizontalAlignment=\"Right\"");
    x += "<Grid Height=\"32\" Margin=\"0,6,0,0\">" + box(kStrip) + "<local:FZMaterial Color=\"" + kOrange +
         "\" HorizontalAlignment=\"Left\" Width=\"346\" RenderTransformOrigin=\"0,0.5\"><local:FZMaterial.RenderTransform><ScaleTransform ScaleX=\"" +
         N(nRouteBar) + "\" ScaleY=\"1\" /></local:FZMaterial.RenderTransform></local:FZMaterial>" +
         text("A_Style_FZTextBlock_HudSmall", kWhite, T(tRouteLen), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,10,0\"") +
         "</Grid>";
    x += "<Grid Height=\"32\" Margin=\"0,4,0,0\">" + box(kStrip) +
         // L10N(max=20): the route creator's HUD, top right: followed by the number of checkpoints
         text("A_Style_FZTextBlock_HudSmall", kWhite, xml(FH2_TR(g_api, g_mod, "hud.Checkpoints", "Checkpoints:")), "HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" Margin=\"10,0,0,0\"") +
         text("A_Style_FZTextBlock_HudSmall", "#FFFFC21A", T(tRouteCps), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,10,0\"") +
         "</Grid>";
    return x + "</StackPanel>";
}

// The route's outline: a blueprint (a blue box with a grid) and the route's segments, drawn in a 1680 x 660 box that
// SAVE ROUTE shows big and the event page small (outline_at).
std::string outline_xaml() {
    std::string x = "<Canvas Opacity=\"" + N(nOutline) + "\"><Canvas.RenderTransform><TransformGroup><ScaleTransform ScaleX=\"" + N(nOutS) +
                    "\" ScaleY=\"" + N(nOutS) + "\" /><TranslateTransform X=\"" + N(nOutX) + "\" Y=\"" + N(nOutY) +
                    "\" /></TransformGroup></Canvas.RenderTransform>";
    x += "<Grid Width=\"1680\" Height=\"660\">" + box("#FF1478C8") + "</Grid>";
    std::string grid = "M 0 0";
    for (int gx = 0; gx <= 1680; gx += 60) grid += " M " + num(gx) + " 0 L " + num(gx) + " 660";
    for (int gy = 0; gy <= 660; gy += 60) grid += " M 0 " + num(gy) + " L 1680 " + num(gy);
    x += "<Path Stroke=\"#40FFFFFF\" StrokeThickness=\"1\" Data=\"" + grid + "\" />";
    for (int i = 0; i < kSegsDrawn; ++i) {
        const int sg = nSeg0 + 4 * i;
        x += "<Grid Width=\"1\" Height=\"10\">" + box(kWhite) +
             "<Grid.RenderTransform><TransformGroup><TranslateTransform Y=\"-5\" X=\"0\" /><ScaleTransform ScaleX=\"" + N(sg + 2) +
             "\" ScaleY=\"1\" /><RotateTransform Angle=\"" + N(sg + 3) + "\" /><TranslateTransform X=\"" + N(sg) + "\" Y=\"" + N(sg + 1) +
             "\" /></TransformGroup></Grid.RenderTransform></Grid>";
    }
    x += "<Ellipse Width=\"30\" Height=\"30\" Fill=\"" + std::string(kOrange) + "\" Stroke=\"" + kWhite +
         "\" StrokeThickness=\"4\"><Ellipse.RenderTransform><TranslateTransform X=\"" + N(nOutStart) + "\" Y=\"" + N(nOutStartY) +
         "\" /></Ellipse.RenderTransform></Ellipse>";
    return x + "</Canvas>";
}

// SAVE ROUTE: the outline big, its name and length under it.
std::string save_route() {
    std::string x = "<Canvas Opacity=\"" + N(nSave) + "\">";
    // L10N(max=24): the heading of the screen that shows the finished route's outline big, before it's saved
    x += text("A_Style_FZTextBlock_Heading_Large_Tight", kWhite, xml(FH2_TR(g_api, g_mod, "hud.SaveRoute", "SAVE ROUTE")), "Canvas.Left=\"120\" Canvas.Top=\"100\"");
    x += "<Grid Canvas.Left=\"120\" Canvas.Top=\"850\" Width=\"1680\" Height=\"60\">" + box(kPanel) +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tSaveName), "HorizontalAlignment=\"Left\" VerticalAlignment=\"Center\" Margin=\"20,0,0,0\"") +
         text("A_Style_FZTextBlock_HudMedium", kWhite, T(tSaveLen), "HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,20,0\"") +
         "</Grid>";
    return x + "</Canvas>";
}

// The flyer's EVENT SETTINGS, a setting a line: the list's own label and value texts (MORE OPTIONS' list, which
// EVENT SETTINGS uses; the event page isn't up while it is, so the route sets them to the settings for both)
std::string fly_settings() {
    std::string x = "<StackPanel Margin=\"0,24,0,0\">";
    for (int i = 0; i < 5; ++i)
        x += "<Grid Margin=\"0,0,0,6\">" + text("A_Style_FZTextBlock_HudSmall", "#FFC8CDD2", T(list_lab_t(i))) +
             text("A_Style_FZTextBlock_HudSmall", kWhite, T(list_val_t(i)), "HorizontalAlignment=\"Right\"") + "</Grid>";
    return x + "</StackPanel>";
}

// The event page (FH5's EVENTLAB): its rows on the left, the route's preview and the row's description in the middle,
// the flyer on the right.
std::string event_page() {
    std::string x = "<Canvas Opacity=\"" + N(nEvent) + "\">";
    x += text("A_Style_FZTextBlock_Heading_Large_Tight", kWhite, "EVENTLAB", "Canvas.Left=\"100\" Canvas.Top=\"70\"");
    // the rows
    x += "<StackPanel Canvas.Left=\"100\" Canvas.Top=\"170\" Width=\"520\">";
    const float h = kEvStep - 6;
    for (int i = 0; i < kEvRows; ++i) {
        auto look = [&](const char* c, const char* c2) {
            return text("A_Style_FZTextBlock_Heading_Small_Tight", c, T(ev_lab_t(i)), "Margin=\"20,12,0,0\" VerticalAlignment=\"Top\"") +
                   text("A_Style_FZTextBlock_Body_Tight", c2, T(ev_val_t(i)), "Margin=\"20,0,60,10\" VerticalAlignment=\"Bottom\"");
        };
        x += row(kGroupEv, i, "Height=\"" + num(h) + "\" Margin=\"0,0,0," + num(i == 5 ? 6 + kEvGap : 6) + "\"", look(kDark, "#FF5A6470"),
                 look(kWhite, kWhite));
    }
    x += "</StackPanel>";
    // TEST DRIVE's tick, PUBLISH's padlock and tick
    x += "<Path Canvas.Left=\"560\" Canvas.Top=\"" + num(170 + ev_row_y(6) + 30) +
         "\" Data=\"M 0 12 L 10 22 L 30 0\" Stroke=\"#FF3CB43C\" StrokeThickness=\"6\" Opacity=\"" + N(nEvTick) + "\" />";
    x += "<Canvas Canvas.Left=\"562\" Canvas.Top=\"" + num(170 + ev_row_y(7) + 22) + "\" Opacity=\"" + N(nEvLock) + "\">" +
         "<Path Data=\"M 4 14 L 4 8 A 10 10 0 0 1 24 8 L 24 14\" Stroke=\"#FF5A6470\" StrokeThickness=\"4\" />" +
         "<Grid Width=\"28\" Height=\"22\" Canvas.Top=\"14\">" + box("#FF5A6470") + "</Grid></Canvas>";
    x += "<Path Canvas.Left=\"560\" Canvas.Top=\"" + num(170 + ev_row_y(7) + 30) +
         "\" Data=\"M 0 12 L 10 22 L 30 0\" Stroke=\"#FF3CB43C\" StrokeThickness=\"6\" Opacity=\"" + N(nEvPub) + "\" />";
    // the middle: ROUTE PREVIEW, the outline goes in its box (outline_at 680, 220, 1/3), the description under it
    // L10N(max=24): the event page, over the small outline of the event's route
    x += text("A_Style_FZTextBlock_HudMedium", kWhite, xml(FH2_TR(g_api, g_mod, "hud.RoutePreview", "ROUTE PREVIEW")), "Canvas.Left=\"680\" Canvas.Top=\"176\"");
    x += "<Grid Canvas.Left=\"680\" Canvas.Top=\"460\" Width=\"560\" Height=\"200\">" + box(kPanel) +
         text("A_Style_FZTextBlock_Body_Tight", kWhite, T(tEvDesc), "TextWrapping=\"Wrap\" Margin=\"20\"") + "</Grid>";
    // the flyer
    x += "<Grid Canvas.Left=\"1300\" Canvas.Top=\"170\" Width=\"520\" Height=\"720\">" + box("#FF21293A") +
         "<Grid Height=\"200\" VerticalAlignment=\"Top\">" + box(kOrange) + "</Grid>" +
         "<StackPanel Margin=\"30,40,30,30\">" + text("A_Style_FZTextBlock_HudSmall", kWhite, T(tFlyBy)) +
         text("A_Style_FZTextBlock_HudVeryLarge", kWhite, T(tFlyName), "TextWrapping=\"Wrap\" Margin=\"0,10,0,0\"") +
         "<Grid Height=\"110\" />" + text("A_Style_FZTextBlock_HudMedium", kWhite, T(tFlyInfo)) + fly_settings() +
         text("A_Style_FZTextBlock_Body_Tight", "#FFC8CDD2", T(tFlyDesc), "TextWrapping=\"Wrap\" Margin=\"0,20,0,0\"") + "</StackPanel></Grid>";
    return x + "</Canvas>";
}

// ---- the dialog's state -------------------------------------------------------------------------------------
std::mutex g_dlg_mu;
Dialog g_dlg;
// A dialog's rows' top: the whole (the heading, 34 high and its 30 under it; the message's panel, roughly; the rows) in
// the middle of the screen
constexpr float kDlgPitch = 53;
float dlg_rows_top(const Dialog& d) {
    const float above = 64.f + (d.message.empty() ? 0.f : 46.f + 30.f * static_cast<float>((d.message.size() + 44) / 45));
    const float h     = above + kDlgPitch * static_cast<float>(d.choices.size());
    return std::round(540.f - h / 2 + above);
}
DWORD g_dlg_closed_at = 0;   // the last one went then
DWORD g_dlg_in_at     = 0;   // a new one comes in then (after the last one's gone out)

std::string g_toast;
DWORD g_toast_until = 0;

} // namespace

// PHOTO: as the game's own photo mode (Scenes/Anthem/A_PhotoMode.xaml), its values copied (the page's own styles aren't
// the HUD's). Its camera panel at the screen's padding (78) top left, 276 wide, glass (A_Color_Panel_Background
// #99323A41): ALTITUDE and ZOOM, a label (A_Style_FZTextBlock_TitleLabel: Anthem B 38) over a big value
// (TelemetryValueLarge: Anthem A 88, MaxWidth 250), then Pitch, Yaw and Roll (the game's words, InGame.str), 64-high rows
// of label and value (TelemetryLabelSmall: Anthem B 32, MaxWidth 90), 2 px dividers (#FF272D33) between; all text
// A_Color_Panel_Foreground #FFF5F5F5, shrunk to fit its MaxWidth as the game's SafeLocalized styles do (Stretch Uniform).
// Its reticle (A_PhotoMode_Reticle.png, 256) in the middle; its help bar, photo_bar. Hide UI (nPhoto 0) takes all away.
std::string photo() {
    const char* fg = "#FFF5F5F5";
    auto divider   = [] { return std::string("<local:FZMaterial Height=\"2\" Color=\"#FF272D33\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_Standard}\" />"); };
    auto big = [&](const std::string& label, int t) {
        return std::string("<StackPanel>") +
               text("A_Style_FZTextBlock_AnthemB", fg, label, "FontSize=\"38\" Margin=\"18,14,18,0\" HorizontalAlignment=\"Left\" MaxWidth=\"190\" Stretch=\"Uniform\"") +
               text("A_Style_FZTextBlock_AnthemA", fg, T(t), "FontSize=\"88\" Margin=\"18,-16,18,0\" HorizontalAlignment=\"Left\" MaxWidth=\"250\" Stretch=\"Uniform\"") +
               "</StackPanel>";
    };
    auto small = [&](const std::string& label, int t) {
        return std::string("<Grid Height=\"64\">") +
               text("A_Style_FZTextBlock_AnthemB", fg, label,
                    "FontSize=\"32\" Margin=\"18,0,0,0\" VerticalAlignment=\"Center\" HorizontalAlignment=\"Left\" MaxWidth=\"90\" Stretch=\"Uniform\"") +
               text("A_Style_FZTextBlock_AnthemB", fg, T(t),
                    "FontSize=\"32\" Margin=\"0,0,18,0\" VerticalAlignment=\"Center\" HorizontalAlignment=\"Right\" MaxWidth=\"90\" Stretch=\"Uniform\"") +
               "</Grid>";
    };
    std::string x = "<Canvas Opacity=\"" + N(nPhoto) + "\">";
    // L10N(max=14): photo mode's camera panel, top left: the camera's height above the ground (shrunk to fit)
    const std::string altitude = xml(FH2_TR(g_api, g_mod, "hud.photo.Altitude", "ALTITUDE"));
    // L10N(max=14): photo mode's camera panel: the camera's zoom (shrunk to fit)
    const std::string zoom = xml(FH2_TR(g_api, g_mod, "hud.photo.Zoom", "ZOOM"));
    // L10N(max=8): photo mode's camera panel: the camera's tilt up and down (beside its value; shrunk to fit)
    const std::string pitch = xml(FH2_TR(g_api, g_mod, "hud.photo.Pitch", "Pitch"));
    // L10N(max=8): photo mode's camera panel: the camera's turn left and right (beside its value; shrunk to fit)
    const std::string yaw = xml(FH2_TR(g_api, g_mod, "hud.photo.Yaw", "Yaw"));
    // L10N(max=8): photo mode's camera panel: the camera's lean to the side (beside its value; shrunk to fit)
    const std::string roll = xml(FH2_TR(g_api, g_mod, "hud.photo.Roll", "Roll"));
    x += "<Grid Canvas.Left=\"78\" Canvas.Top=\"78\" MinWidth=\"276\">"
         "<local:FZMaterial Color=\"#99323A41\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_Standard}\" /><StackPanel>" +
         big(altitude, tPhoto0) + divider() + big(zoom, tPhoto0 + 1) + divider() + small(pitch, tPhoto0 + 2) + divider() +
         small(yaw, tPhoto0 + 3) + divider() + small(roll, tPhoto0 + 4) + "</StackPanel></Grid>";
    x += "<local:FZMaterial Canvas.Left=\"832\" Canvas.Top=\"412\" Width=\"256\" Height=\"256\" "
         "ImageSource=\"/ForzaUI;component/Textures/Anthem/A_PhotoMode_Reticle.png\" />";
    return x + "</Canvas>";
}
// PHOTO's help bar: the game's photo mode has A Take photo, B Exit, X Focus, Y Effects mode, View Hide UI, LB Reset
// Cosmetic Damage; this one's, in that order, with its own zoom and roll. Fixed (no switches), shown with the panel
// (nPhoto: one binding), placed as the editor's (help_bar).
std::string photo_bar() {
    auto item = [](const char* button, const char* words) {
        return std::string("<local:ControllerButtonControl Button=\"") + button + "\"" + (words ? " Description=\"" + xml(words) + "\"" : std::string()) + " />";
    };
    return "<ContentControl Style=\"{StaticResource A_Style_ButtonBar}\" Opacity=\"" + N(nPhoto) +
           "\"><local:ControllerButtonPanel HorizontalAlignment=\"Left\" VerticalAlignment=\"Bottom\" Background=\"{x:Null}\">" +
           // L10N(max=26): photo mode's help bar: A takes the photo
           item("A", FH2_TR(g_api, g_mod, "help.TakePhoto", "Take photo")) +
           // L10N(max=26): photo mode's help bar: B leaves photo mode
           item("B", FH2_TR(g_api, g_mod, "help.Exit", "Exit")) + item("LBumper", nullptr) +
           // L10N(max=26): photo mode's help bar: LB and RB zoom the camera
           item("RBumper", FH2_TR(g_api, g_mod, "help.Zoom", "Zoom")) +
           // L10N(max=26): photo mode's help bar: the d-pad leans the camera to the side
           item("DPadHorizontal", FH2_TR(g_api, g_mod, "help.Roll", "Roll")) +
           // L10N(max=26): photo mode's help bar: View hides the panel, help bar and reticle
           item("Back", FH2_TR(g_api, g_mod, "help.HideUI", "Hide UI")) + "</local:ControllerButtonPanel></ContentControl>";
}

std::string xaml() {
    g_n[nSphere] = 0.01f;   // the sphere's scale is never 0 (editor.cpp), from the first time the canvas is drawn
    std::string x;
    x += photo();
    x += crosshair();
    x += "<Canvas>" + builder_top() + route_top() + "</Canvas>";
    x += tips();
    x += "<Canvas>" + library() + "</Canvas>";
    x += "<Canvas>" + screen(bPage, "#E8101418", save_route() + event_page() + outline_xaml()) + "</Canvas>";
    x += dialog();
    x += "<Canvas>" + screen(bList, "#B8000000", list()) + "</Canvas>";
    x += help_bar();   // over the dialogs' dimming, as the game's own help bars are
    x += photo_bar();
    return x;
}

void set_n(int i, float v) {
    if (i < 0 || i >= kNumbers) return;
    v = std::round(v * 10) / 10;   // a tenth of a pixel or degree is all that shows
    std::scoped_lock lk{g_mu};
    if (g_n[i] != v) g_n[i] = v, g_n_dirty = true;
}
void set_n_fine(int i, float v) {
    if (i < 0 || i >= kNumbers) return;
    v = std::round(v * 10000) / 10000;
    std::scoped_lock lk{g_mu};
    if (g_n[i] != v) g_n[i] = v, g_n_dirty = true;
}
void set_t(int i, const std::string& s) {
    if (i < 0 || i >= kTexts) return;
    std::scoped_lock lk{g_mu};
    if (g_t[i] != s) g_t[i] = s, g_t_dirty[i] = true;
}
void set_shown(int on_n, int off_n, bool on) {
    set_n(on_n, on ? 1.f : 0.f);
    set_n(off_n, on ? 0.f : 1.f);
}
void set_b(int i, bool on) {
    if (i < 0 || i >= kSwitches) return;
    std::scoped_lock lk{g_mu};
    g_b = on ? (g_b | (1u << i)) : (g_b & ~(1u << i));
}
void set_help(std::initializer_list<int> items) {
    uint32_t bits = 0;
    for (int i : items) bits |= 1u << i;
    // its width as FH2's help bar draws it (measured: about 9.8 px a letter, 67 px an item, 45 more for a second
    // picture), against the 1772 px between its margins
    float width = 0;
    for (const Item& it : kItems)
        if (bits & (1u << it.id)) width += 9.8f * static_cast<float>(letters(item_words(it.id))) + 67.f + (it.buttons[1] ? 45.f : 0.f);
    const float scale = std::round(std::min(1.f, 1772.f / std::max(1.f, width)) * 100) / 100;
    std::scoped_lock lk{g_mu};
    g_b = (g_b & ~((1u << kHelpItems) - 1)) | bits;
    const float shown = bits ? 1.f : 0.f;
    if (g_n[nHelp] != shown) g_n[nHelp] = shown, g_n_dirty = true;
    if (g_n[nHelpScale] != scale) g_n[nHelpScale] = scale, g_n_dirty = true;
}
void clear() {
    std::scoped_lock lk{g_mu};
    for (int i : {nTop, nLib, nDlg, nList, nRoute, nTipLib, nTipClone, nHelp, nCross, nHelpX, nSave, nTipGate, nToast, nCamMode, nOutline, nEvent,
                  nSelHi})
        g_n[i] = 0;
    g_n[nSphere] = 0.01f;   // never 0 (editor.cpp: a scale drawn at 0 isn't drawn again)
    for (int i = 0; i < kMarks; ++i) g_n[2 * i] = -200, g_n[2 * i + 1] = -200;
    g_n_dirty = true;
    g_b       = 0;
}
void flush() {
    const FH2HudInterface* hud = editor_hud();
    if (!hud) return;
    float n[kNumbers];
    bool send_n = false;
    std::vector<std::pair<int, std::string>> texts;
    uint32_t b    = 0;
    bool send_b   = false;
    {
        std::scoped_lock lk{g_mu};
        if (g_n_dirty) std::copy(g_n, g_n + kNumbers, n), send_n = true, g_n_dirty = false;
        for (int i = 0; i < kTexts; ++i)
            if (g_t_dirty[i]) texts.emplace_back(i, g_t[i]), g_t_dirty[i] = false;
        if (g_b != g_b_sent) b = g_b, send_b = true, g_b_sent = g_b;
    }
    if (send_n) hud->set_hud_canvas_numbers(g_mod, n, kNumbers);
    for (auto& [i, s] : texts) hud->set_hud_canvas_text(g_mod, static_cast<uint32_t>(i), s.c_str());
    if (send_b) hud->set_hud_canvas_switches(g_mod, b);
}

// ---- the mouse (kbm.cpp) ------------------------------------------------------------------------------------------
// The tilted screens (screen(): A_Style_ContentControl_ScreenTilt, turned back about their bottom edge) are drawn
// smaller the higher up they are: a point of theirs under the cursor is found by undoing that (a perspective about the
// middle of the screen, measured in game).
constexpr float kTiltDeg = 9.f, kTiltEye = 2220.f;   // (MORE OPTIONS' rows measured: within a pixel)
void untilt(float X, float Y, float* x, float* y) {
    const float c = std::cos(kTiltDeg * 3.14159265f / 180.f), s = std::sin(kTiltDeg * 3.14159265f / 180.f);
    float f = 1.f, h = 0.f;
    for (int i = 0; i < 12; ++i) {
        const float yr = 540.f + (Y - 540.f) / f;   // where it'd be, tilted, before the perspective
        h = (1080.f - yr) / c;                      // its height over the bottom edge, flat
        f = kTiltEye / (kTiltEye + std::max(-kTiltEye * 0.5f, h * s));
    }
    *x = 960.f + (X - 960.f) / f;
    *y = 1080.f - h;
}

// MORE OPTIONS' rows (list()): under the title (34 high, measured), its gap, the description (130) and its gap
constexpr float kListTop = 200 + 34 + 20 + 130 + 6, kListPitch = 47;
int list_row_at(float X, float Y, int* side) {
    float x = 0, y = 0;
    untilt(X, Y, &x, &y);
    if (side) *side = 0;
    if (x < 640 || x > 1280 || y < kListTop) return -1;
    const int r = static_cast<int>((y - kListTop) / kListPitch);
    if (r >= kListRows) return -1;
    if (side && x >= 1010) *side = x < 1138 ? -1 : 1;   // the value, between its arrows: its left half back, its right on
    return r;
}

// The event page's rows (event_page())
int ev_row_at(float X, float Y) {
    float x = 0, y = 0;
    untilt(X, Y, &x, &y);
    if (x < 100 || x > 620) return -1;
    for (int r = 0; r < kEvRows; ++r)
        if (y >= 170 + ev_row_y(r) && y <= 170 + ev_row_y(r) + kEvStep - 6) return r;
    return -1;
}

// ---- dialogs ----------------------------------------------------------------------------------------------------
void dialog_open(const std::string& title, const std::string& message, std::vector<std::string> choices, std::function<void(int)> done,
                 bool back) {
    std::scoped_lock lk{g_dlg_mu};
    g_dlg.title   = title;
    g_dlg.message = message;
    g_dlg.choices = std::move(choices);
    if (g_dlg.choices.size() > kDlgRows) g_dlg.choices.resize(kDlgRows);
    g_dlg.sel  = 0;
    g_dlg.back = back;
    g_dlg.done = std::move(done);
    // replacing one (open, or just closed by its choice): the old goes out first, as FH2's menus do
    const DWORD now = GetTickCount();
    g_dlg_in_at     = (g_dlg.open || now - g_dlg_closed_at < 250) ? now + 220 : now;
    g_dlg.open      = true;
    play_sound(Sound::PopUpOpen);   // the game's pop-up menu opening
    tracef("dialog: %s", title.c_str());
}
bool g_menu_repeat = false;   // this frame's step is a held direction's repeat
int menu_step(int sel, int n, int dir) {
    if (n <= 0) return 0;
    const int to = sel + dir;
    if (to < 0) return g_menu_repeat ? 0 : n - 1;
    if (to >= n) return g_menu_repeat ? n - 1 : 0;
    return to;
}
uint16_t menu_press(uint16_t held, uint16_t press, int16_t lx, int16_t ly) {
    constexpr uint16_t kDirs = 0x1 | 0x2 | 0x4 | 0x8;   // d-pad up, down, left, right
    uint16_t dirs            = held & kDirs;
    // the stick: its stronger axis past half way (so a diagonal is one direction)
    const int ax = lx, ay = ly;
    if (std::abs(ax) > 16000 || std::abs(ay) > 16000) dirs = std::abs(ay) >= std::abs(ax) ? (ay > 0 ? 0x1 : 0x2) : (ax < 0 ? 0x4 : 0x8);
    static uint16_t was  = 0;
    static DWORD since   = 0, last = 0;
    const DWORD now      = GetTickCount();
    uint16_t step        = (dirs & ~was) | (press & kDirs);
    if (step || !dirs) since = now, last = now;
    else if (now - since > 400 && now - last > 80) step = dirs, last = now;
    g_menu_repeat = step && !(dirs & ~was) && !(press & kDirs);
    was           = dirs;
    return static_cast<uint16_t>((press & ~kDirs) | step);
}
bool dialog_is_open() {
    std::scoped_lock lk{g_dlg_mu};
    return g_dlg.open;
}
void dialog_close() {
    std::scoped_lock lk{g_dlg_mu};
    if (g_dlg.open) g_dlg_closed_at = GetTickCount();
    g_dlg.open = false;
    set_b(bDlg, false);
}

bool dialog_frame(uint16_t press) {
    std::function<void(int)> done;
    int chosen = -2;
    {
        std::scoped_lock lk{g_dlg_mu};
        if (!g_dlg.open) {
            set_b(bDlg, false);
            return false;
        }
        if (static_cast<int32_t>(GetTickCount() - g_dlg_in_at) < 0) {   // the last one going out
            set_b(bDlg, false);
            return true;
        }
        const int n = static_cast<int>(g_dlg.choices.size());
        const int sel_was = g_dlg.sel;
        // the mouse (kbm.cpp): a row under the cursor as it moves is chosen; a click on one takes it (A, next frame)
        if (const KbmPointer m = kbm_pointer(); m.shown && n && (m.moved || m.click)) {
            float x = 0, y = 0;
            untilt(m.x, m.y, &x, &y);
            const float top = dlg_rows_top(g_dlg);
            const int r     = x >= 685 && x <= 1235 && y >= top ? static_cast<int>((y - top) / kDlgPitch) : -1;
            if (r >= 0 && r < n) {
                g_dlg.sel = r;
                if (m.click) kbm_press(0x1000);
            }
        }
        if (n && (press & 0x1)) g_dlg.sel = menu_step(g_dlg.sel, n, -1);   // d-pad up
        if (n && (press & 0x2)) g_dlg.sel = menu_step(g_dlg.sel, n, 1);    // d-pad down
        if (n && (press & 0x1000)) chosen = g_dlg.sel;                  // A
        else if (g_dlg.back && (press & 0x2000)) chosen = -1;           // B
        // the game's pop-up menu sounds: a row move, A, B
        if (chosen == -1) play_sound(Sound::Back);
        else if (chosen >= 0) play_sound(Sound::Select);
        else if (g_dlg.sel != sel_was) play_sound(Sound::Move);
        // drawing
        set_b(bDlg, true);
        set_t(tDlgTitle, g_dlg.title);
        set_t(tDlgMsg, g_dlg.message);
        set_n(nDlgMsg, g_dlg.message.empty() ? 0.f : 1.f);
        for (int i = 0; i < kDlgRows; ++i) {
            set_t(tDlgRow0 + i, i < n ? g_dlg.choices[static_cast<size_t>(i)] : "");
            set_n(nDlgRow0 + i, i < n ? 1.f : 0.f);
        }
        rows_focus(kGroupDlg, n ? g_dlg.sel : -1);
        set_n(nDlgY, dlg_rows_top(g_dlg) - 300);
        if (g_dlg.back) set_help({hSelect, hCancel});
        else set_help({hSelect});
        if (chosen != -2) {
            g_dlg.open      = false;
            g_dlg_closed_at = GetTickCount();
            done            = std::move(g_dlg.done);
            set_b(bDlg, false);
        }
    }
    if (done) done(chosen);
    return true;
}

void toast(const std::string& s, unsigned ms) {
    g_toast       = s;
    g_toast_until = GetTickCount() + ms;
    set_t(tToast, s);
    set_n(nToast, 1);
}
void toast_frame() {
    if (g_toast_until && static_cast<int32_t>(GetTickCount() - g_toast_until) >= 0) g_toast_until = 0, set_n(nToast, 0);
}

const char* const kEvLabels[kEvRows] = {"EDIT NAME", "DESCRIPTION", "CREATE/CHOOSE ROUTE", "EVENT SETTINGS", "EDIT BLUEPRINT", "CUSTOM FLYER", "TEST DRIVE", "PUBLISH"};

// The line fitted into the 1680 x 660 box (60 px of margin), north up: x east to the right, z north up. Its points are
// thinned to kSegsDrawn segments, each a bar from one point to the next.
void outline(const std::vector<float>& line, const std::vector<float>& gates_xz) {
    std::vector<float> xz;   // x, z pairs
    for (size_t i = 0; i + 2 < line.size(); i += 3) xz.push_back(line[i]), xz.push_back(line[i + 2]);
    if (xz.size() < 4) xz = gates_xz;
    const size_t n = xz.size() / 2;
    if (n < 2) {
        for (int i = 0; i < kSegsDrawn; ++i) set_n(nSeg0 + 4 * i + 2, 0);
        set_n(nOutStart, -100), set_n(nOutStartY, -100);
        return;
    }
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], xz[2 * i + k]), hi[k] = std::max(hi[k], xz[2 * i + k]);
    const float w = std::max(1.f, hi[0] - lo[0]), h = std::max(1.f, hi[1] - lo[1]);
    const float sc = std::min(1560.f / w, 540.f / h);
    const float ox = 840 - (lo[0] + w / 2) * sc, oz = 330 + (lo[1] + h / 2) * sc;
    auto at = [&](size_t i, float* px, float* py) { *px = ox + xz[2 * i] * sc, *py = oz - xz[2 * i + 1] * sc; };
    for (int k = 0; k < kSegsDrawn; ++k) {
        const size_t a = k * (n - 1) / kSegsDrawn, b = (k + 1) * (n - 1) / kSegsDrawn;
        const int sg = nSeg0 + 4 * k;
        if (b <= a) {
            set_n(sg + 2, 0);
            continue;
        }
        float ax, ay, bx, by;
        at(a, &ax, &ay), at(b, &bx, &by);
        const float len = std::sqrt((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
        set_n(sg, ax), set_n(sg + 1, ay), set_n(sg + 2, len + 4), set_n(sg + 3, std::atan2(by - ay, bx - ax) * 57.2958f);
    }
    float sx, sy;
    at(0, &sx, &sy);
    set_n(nOutStart, sx - 15), set_n(nOutStartY, sy - 15);
}
void outline_at(float x, float y, float scale) {
    set_n(nOutX, x), set_n(nOutY, y);
    std::scoped_lock lk{g_mu};
    const float v = std::round(scale * 1000) / 1000;   // finer than set_n's tenths
    if (g_n[nOutS] != v) g_n[nOutS] = v, g_n_dirty = true;
    if (g_n[nOutline] != 1) g_n[nOutline] = 1, g_n_dirty = true;
}

// FH2's focus: colour at once; Z (here scale) over 0.36 s, CircleEase (EaseOut, its default), both ways.
void rows_focus(RowGroup g, int sel) {
    struct Row {
        float from = 0, to = 0;
        DWORD at   = 0;
    };
    static Row rows[kGroups][8];
    const DWORD now = GetTickCount();
    for (int i = 0; i < kGroupRows[g]; ++i) {
        Row& r         = rows[g][i];
        const float to = i == sel ? 1.f : 0.f;
        float t        = std::min(1.f, static_cast<float>(now - r.at) / 360.f);
        float p        = r.from + (r.to - r.from) * std::sqrt(1 - (t - 1) * (t - 1));
        if (to != r.to) r.from = p, r.to = to, r.at = now, t = 0, p = r.from;
        set_n(row_n(g, i, 0), to);
        set_n(row_n(g, i, 1), 1 - to);
        // the scale finer than set_n's tenths
        const float s = std::round((1.f + 0.035f * p) * 1000) / 1000;
        std::scoped_lock lk{g_mu};
        if (g_n[row_n(g, i, 2)] != s) g_n[row_n(g, i, 2)] = s, g_n_dirty = true;
    }
}

std::string km(float m) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", m / 1000.f);
    return b;
}

} // namespace el::ui
