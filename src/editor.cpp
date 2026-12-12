// The Blueprint Builder (EventLab's editor), as FH5's (docs/fh5-creator.md): the camera leaves the car and flies; a
// crosshair in the middle of the screen finds the ground and the objects; objects come from the library, are held,
// turned and placed, edited, cloned, deleted and selected.
//
//   CREATION MODE   Menu  library      View  MORE OPTIONS      R3  selection mode      B  exit (a dialog)
//                   with an object under the crosshair: A  edit it (pick it up)   X  delete it   Y  clone it
//                   (Y with none of ours under it copies the game's own object there: worldmodels.cpp)
//   HOLDING         A  place   B  back (an edited one goes back)   View  MORE OPTIONS   LT / RT  height
//                   D-pad left/right  rotate   D-pad up/down  pitch   LB / RB  roll   R3  reset
//   SELECTION MODE  A  add the object under the crosshair (hold: a sphere that grows; let go to add all in it); on one
//                      that's selected already, pick the whole selection up to move it
//                   X  remove it   Y  save the selection as a prefab   R3  creation mode
//   Cameras (L3, or MORE OPTIONS): FREE CAM (left stick flies level, right stick looks, RT / LT up and down) or
//   ORBIT CAM (left stick moves the point it turns round, right stick turns round it, RT / LT nearer and further).
// The HUD (canvas.cpp): the mode and camera top left, OBJECTS (the layout's share of its budget) and the props selected
// top right, the held object's card, CAMERA MODE, the crosshair (a hand on an object), and the game's own help bar.
//
// The camera (the game's facts as ANNA Drone Mode documents them, 24 Nov 2015 build):
//  - The cockpit cameras (driver, hood, bumper) share an update, 0x103C590(camera, dt, reset), which puts the camera
//    at the car each frame: its position at +0x1A0 (doubles x, y, z, w) and the way it looks at +0x1C0 (floats).
//    The editor's are written after it. Their view, 0x1034360(camera, out), is made again from those with the game's
//    LookTo (0x9A8280, vectorcall: out, eye, direction, up) and the world's up. 0x103EF50 (vtable +0x230) moves a
//    camera out of the ground and buildings: skipped while editing, so the camera flies through them.
//  - Their vtables' slots +0x238, +0x1B8, +0x1D0, +0x1C8 and +0x200 say how the car's drawn; while editing they say
//    what the chase cameras' do (1, 1, 0, 0, 3), so the car's drawn whole from outside.
//  - The camera director ([0x34ABA60] +0x48 +0x98 +0x2D0, the first view's vtable +0x38; vtable 0x2C6C840) shows
//    its camera at +0x208, its groups (64 bytes each) at +0x188..+0x190 with their camera at +0x30; 0x399FF0
//    (director+0x1B0) is the current group and 0xFE5780(director, group) changes it. From a chase camera the editor
//    changes to a group with a cockpit camera, and back when it's over.
//  - The input update, 0x1075490(inputs, dt): the current player's input at [0x365D7C8] +0xAB28 has a std::deque of
//    contexts at +0x38 ({proxy, blocks, capacity, start, count}, two 8-byte entries a block), its permissions at
//    entry +4; bit 1 at the front lets the car take driving input. The editor clears it while it's on, so the car
//    takes none (menus and the pause still work), and the controller is read with XInput.
//  - The car is braked to a stop through its body: (car target +0x4BE8) vtable +0x288 / +0x290 get and set the
//    velocity at body -0x350.
// The ground: CollisionWorld::GetPolys, 0x12CC730(world, box[8], max, tris, verts, flags), gives the triangles in a
// box (WreckingBall): 32 bytes each, vertex indexes at +4/+8/+0xC into a vec4 array. The editor hooks it only to
// learn `world`, and casts its ray through the triangles along the view, ten metres at a time, on the world's thread.
#include "sounds.hpp"
#include "editor.hpp"

#include "canvas.hpp"
#include "kbm.hpp"
#include "categories.hpp"
#include "diag.hpp"
#include "env.hpp"
#include "eventlab.hpp"
#include "fh2mod_hud.h"
#include "game.hpp"
#include "art.hpp"
#include "keyboard.hpp"
#include "layout.hpp"
#include "packs.hpp"
#include "pictures.hpp"
#include "route.hpp"
#include "world.hpp"
#include "worldmodels.hpp"

#include <windows.h>

#include <immintrin.h>

#include <algorithm>
#include <functional>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace el {
namespace {

constexpr uintptr_t kVtables[3]     = {0x2E78120, 0x2E77EA8, 0x2E703B0};   // driver, hood, bumper
constexpr uintptr_t kCamUpdate      = 0x103C590;
constexpr uintptr_t kCamView        = 0x1034360;
constexpr uintptr_t kCamFov         = 0x10340F0;
constexpr uintptr_t kCamCollide     = 0x103EF50;
constexpr uintptr_t kLookTo         = 0x09A8280;
constexpr uintptr_t kDirectorVt     = 0x2C6C840;
constexpr uintptr_t kCurrentGroup   = 0x0399FF0;
constexpr uintptr_t kSetGroup       = 0x0FE5780;
constexpr uintptr_t kInputUpdate    = 0x1075490;
constexpr uintptr_t kInputs         = 0x365D7C8;
constexpr uintptr_t kGetPolys       = 0x12CC730;
constexpr uintptr_t kBodyGetVel     = 0x12CDCF0;
constexpr uintptr_t kBodySetVel     = 0x12E3CF0;
constexpr uintptr_t kTargetPredicted = 0x2E79540, kTargetCar = 0x2C5CE28, kTargetPlayerCar = 0x2E6B348, kGetVelocity = 0xF646B0;
constexpr std::ptrdiff_t CAM_POS = 0x1A0, CAM_DIR = 0x1C0;
constexpr int kSlotCount = 5;
constexpr uintptr_t kSlots[kSlotCount]     = {0x238, 0x1B8, 0x1D0, 0x1C8, 0x200};
constexpr uint32_t kSlotEditing[kSlotCount] = {1, 1, 0, 0, 3};

// metres from the car the camera may fly: no limit in practice (the map's ~10 km across). The game doesn't take the
// camera back (tested to 850 m); the world loads around it once it's 250 m off (streaming_focus_frame). ("camrange")
std::atomic<double> g_range{20000};
constexpr float kSpeed    = 12;
constexpr float kYawRate  = 1.8f, kPitchRate = 1.3f, kMaxPitch = 1.5f;
constexpr float kBrake    = 25, kStopped = 0.3f;
// metres the cursor reaches (the user's rule: no maximum in CREATION MODE; only the world near the camera is loaded,
// so further there's nothing to hit). Checked in 10 m steps to 150 m, then in steps a tenth of the distance.
constexpr float kRayRange = 5000;
float g_air_t = 30;   // with nothing under the crosshair, the held object stays this far along it (the last hit's distance)
constexpr float kMinHeight = 1.5f; // metres the camera keeps above the ground
constexpr DWORD kWantMs   = 3000;
constexpr size_t kBudget  = 400;   // props a layout may have: OBJECTS' 100%
constexpr size_t kMaxSelected = 100;
constexpr float kSpeeds[4] = {0.4f, 1.0f, 2.5f, 2.5f};   // MORE OPTIONS' Camera Speed: Slow, Medium, Fast, Turbo
// how much faster the camera flies (only: turning and objects' rotation stay at Fast's) at each speed: Turbo, for huge
// pieces (a Hot Wheels run is 130 m), flies 4 times Fast (120 m/s)
constexpr float kFlyBoost[4] = {1, 1, 1, 4};

using UpdateFn   = void (*)(void* camera, float dt, uint8_t reset);
using ViewFn     = void* (*)(void* camera, void* out);
using FovFn      = float (*)(void* camera);
using CollideFn  = uint64_t (*)(void* camera, void* a, uint8_t b, float fov, void* view, void* position);
using SlotFn     = uint32_t (*)(void* camera);
using LookToFn   = void*(__vectorcall*)(void* out, __m128 eye, __m128 direction, __m128 up);
using GetFn      = void* (*)(void* self);
using GroupFn    = int* (*)(void* list);
using SetGroupFn = void (*)(void* director, int group);
using InputFn    = uintptr_t (*)(void* inputs, float dt);
using PolysFn    = int (*)(void* world, const float* box, int max, uint8_t** tris, uint8_t** verts, uint8_t flags);
using VelocityFn = void* (*)(void* target, float* out);
using SetVelFn   = void (*)(void* body, const float* v);

UpdateFn o_update   = nullptr;
ViewFn o_view       = nullptr;
FovFn o_fov         = nullptr;
CollideFn o_collide = nullptr;
SlotFn o_slot[3 * kSlotCount] = {};
InputFn o_input     = nullptr;
PolysFn o_polys     = nullptr;

const FH2HudInterface* g_hud = nullptr;
bool g_hud_ok                = false;

// ---- state shared between the game's threads --------------------------------------------------------------
std::atomic<bool> g_hooked{false}, g_on{false}, g_written{false}, g_ended{false}, g_toggle{false};
std::atomic<DWORD> g_start_at{0};   // CREATE ROUTE in the hub: start once driving, until this tick
std::atomic<void*> g_cam{nullptr}, g_want{nullptr};
std::atomic<DWORD> g_want_at{0};
std::atomic<void*> g_coll_world{nullptr};
std::atomic<float> g_last_fov{0};
std::atomic<float> g_floor{-1e9f};   // the ground under the camera (the world's thread), or -1e9

struct Pose {
    float pos[3] = {}, fwd[3] = {0, 0, 1}, right[3] = {1, 0, 0}, up[3] = {0, 1, 0};
    bool valid = false;
};
struct Cursor {
    float pos[3] = {};
    bool hit     = false;
    int hover    = -1;   // the object under the crosshair, by index in the layout
};
std::mutex g_mu;   // g_pose, g_cursor
Pose g_pose;
std::string g_held_info;   // (testing) editor_held_info
Cursor g_cursor;

// ---- small things ----------------------------------------------------------------------------------------
template <class T> T rd(const void* p, std::ptrdiff_t off = 0) { return peek_or<T>(p, off, T{}); }
bool has_vtable(void* obj, uintptr_t rva) { return rd<uintptr_t>(obj) == g_base + rva; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float wrap(float a) {
    while (a > 3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}
float wrap360(float a) {
    a = std::fmod(a, 360.f);
    return a < 0 ? a + 360.f : a;
}

bool mounted(void* camera) {
    for (uintptr_t v : kVtables)
        if (camera && has_vtable(camera, v)) return true;
    return false;
}

void* director() {
    uint8_t* m = rd<uint8_t*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager));
    m = rd<uint8_t*>(m, 0x48);
    m = rd<uint8_t*>(m, 0x98);
    m = rd<uint8_t*>(m, 0x2D0);
    void* view = rd<void*>(m);
    if (!view) return nullptr;
    const uintptr_t get = rd<uintptr_t>(rd<uint8_t*>(view), 0x38);
    if (get < g_base || get >= g_base + kGameImageSize) return nullptr;
    void* d = reinterpret_cast<GetFn>(get)(view);
    return has_vtable(d, kDirectorVt) ? d : nullptr;
}
void* active_camera(void* d) { return d ? rd<void*>(d, 0x208) : nullptr; }
int group_of(void* d) {
    if (!d || !rd<uint64_t>(d, 0x1D0)) return -1;
    return rd<int>(reinterpret_cast<GroupFn>(g_base + kCurrentGroup)(static_cast<uint8_t*>(d) + 0x1B0));
}
int groups_of(void* d, uint8_t** groups) {
    *groups      = rd<uint8_t*>(d, 0x188);
    uint8_t* end = rd<uint8_t*>(d, 0x190);
    if (!*groups || end <= *groups || (end - *groups) % 64 || (end - *groups) / 64 > 32) return 0;
    return static_cast<int>((end - *groups) / 64);
}
bool set_group(void* d, int g) {
    uint8_t* groups;
    if (g < 0 || g >= groups_of(d, &groups) || !rd<void*>(groups + g * 64, 0x30)) return false;
    reinterpret_cast<SetGroupFn>(g_base + kSetGroup)(d, g);
    return group_of(d) == g;
}
int mounted_group(void* d) {
    uint8_t* groups;
    const int n = groups_of(d, &groups);
    for (int g = 0; g < n; ++g)
        if (mounted(rd<void*>(groups + g * 64, 0x30))) return g;
    return -1;
}

// ---- the controller (XInput, every pad together, only while the game is in front) -------------------------
struct Pad {
    DWORD packet;
    uint16_t buttons;
    uint8_t lt, rt;
    int16_t lx, ly, rx, ry;
};
constexpr uint16_t kStart = 0x10, kView = 0x20, kL3 = 0x40, kR3 = 0x80;
constexpr uint16_t kUp = 0x1, kDown = 0x2, kLeft = 0x4, kRight = 0x8, kLB = 0x100, kRB = 0x200, kA = 0x1000, kB = 0x2000, kX = 0x4000,
                   kY = 0x8000;
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, Pad*);

XInputGetStateFn xinput() {
    static XInputGetStateFn fn = nullptr;
    static bool tried          = false;
    if (!tried) {
        tried     = true;
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) m = LoadLibraryExW(L"xinput9_1_0.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m) fn = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
    }
    return fn;
}
bool game_in_front() {
    DWORD pid = 0;
    if (HWND w = GetForegroundWindow()) GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}
void read_pad(Pad* p) {
    *p = {};
    if (!game_in_front()) return;
    auto further = [](int16_t a, int16_t b) { return std::abs(b) > std::abs(a) ? b : a; };
    if (XInputGetStateFn get = xinput())
        for (DWORD i = 0; i < 4; ++i) {
            Pad one{};
            if (get(i, &one) != 0) continue;
            p->buttons |= one.buttons;
            p->lt = std::max(p->lt, one.lt), p->rt = std::max(p->rt, one.rt);
            p->lx = further(p->lx, one.lx), p->ly = further(p->ly, one.ly);
            p->rx = further(p->rx, one.rx), p->ry = further(p->ry, one.ry);
        }
    kbm_add(&p->buttons, &p->lt, &p->rt, &p->lx, &p->ly);   // FH2 Mouse & Keyboard's keys (kbm.cpp), polled each frame
}
float axis(int16_t v) {
    constexpr float kDead = 0.24f;
    float f = v / 32767.0f;
    const float a = std::fabs(f);
    if (a <= kDead) return 0;
    f = clampf((a - kDead) / (1 - kDead), 0, 1) * (f < 0 ? -1.f : 1.f);
    return f * std::fabs(f);
}
float trigger(uint8_t v) { return v > 30 ? (v - 30) / 225.0f : 0.0f; }

// ---- the camera thread's own -----------------------------------------------------------------------------
struct Fly {
    double pos[3] = {}, anchor[3] = {}, written[3] = {};
    float yaw = 0, pitch = 0, vel[3] = {}, yaw_rate = 0, pitch_rate = 0;
    double pivot[3] = {};   // ORBIT CAM: the point it turns round
    float dist      = 25;   // and how far it is from it
    uint16_t buttons = 0;
} g_fly;

// the camera's heading in degrees, as a prop's yaw (0 faces +z): what's taken from the library starts facing the view's way
float view_yaw_deg() { return wrap360(g_fly.yaw * 57.2957795f); }

std::atomic<float> g_pivot_ground{-1e9f};   // ORBIT CAM: the ground under the pivot (the world's thread)
std::atomic<bool> g_orbit{false};
double g_pivot_query[3] = {};               // the pivot, for the world's thread (racy, only a hint)

// What's held: one object, or a group (a prefab, a selection), each part from the group's anchor (its middle, at its
// lowest part's height) with its own turn; the group turns as one by `turn` (yaw only for a group).
struct Part {
    std::string name;
    float off[3] = {};
    float rot[3] = {};
    bool solid   = false;
};
struct Held {
    bool on = false;
    std::vector<Part> parts;
    float turn[3] = {};      // yaw, pitch, roll added (degrees)
    float adjust[3] = {};    // the part of that the rotate / pitch / roll buttons made (not the camera's turning)
    float height  = 0;       // metres over the ground
    float picked  = 0;       // `height` when it was picked up or cloned: snapped, only the triggers' change since counts
    bool edited   = false;   // picked up with Edit: B puts it back as it was
    std::vector<Prop> was;   // ...this
    std::string label;       // its card
    std::string item;        // the library item it came from ("" for objects picked up): the card's picture
};

enum class Screen { World, Library, Options, Photo };

struct Edit {
    Screen screen    = Screen::World;
    bool select_mode = false;
    std::vector<int> sel;   // selected objects, by index in the layout
    Held held;
    // the library
    std::vector<Category> cats;
    int cat = 0, item = 0;
    std::string start_item;   // from the hub: held as the editor starts
    // MORE OPTIONS
    int opt_row = 0;
    bool step_rot = false, nodes = true;
    bool smash_new = true;   // MORE OPTIONS' SMASHABLE OBJECTS: what a new object from the library is
    int step = 15, speed = 1, tod = 0, weather = 0;
    // selection mode: A held makes a sphere
    DWORD a_down_at = 0;
    bool a_down     = false;
    float sphere    = 0;   // metres
    // after placing: Y clones what was placed
    std::vector<int> last_placed;
    DWORD placed_at = 0;
    bool placed_any = false;   // the library's tip goes once something's placed
    bool exit_saving = false;  // SAVE AND EXIT: the editor goes when PHOTO's done
    // PHOTO: after a save, the layout's or prefab's picture is framed with the editor's camera
    std::string photo_kind, photo_name;   // "" when not
    DWORD photo_shot_at = 0;              // A pressed: the bar's hidden, the picture's taken, then back
    std::string hud_key;
    DWORD hud_at = 0;
} g_edit;

void hud_show(bool on);
std::atomic<bool> g_photo_on{false};   // PHOTO: the view takes the zoom and roll below
std::atomic<float> g_zoom{1.0f};       // 1x to 8x (the field of view narrowed)
std::atomic<float> g_roll{0.0f};       // radians, the camera tilted about where it looks
bool g_photo_ui = true;                // its panel and bar shown (View hides them, as the game's Hide UI)
bool g_photo_wait_up = true;           // the buttons held as it began are let go first
std::string g_photo_key;
void end();
void prefab_name_ask(const std::string& name);

// View only (route.cpp's checkpoint, as FH5 pulls the camera back): the editor's camera behind and above the car,
// looking at a point, wider; no HUD, no buttons.
std::atomic<bool> g_view_only{false}, g_want_view{false};
std::mutex g_view_mu;
float g_view_at[3] = {}, g_view_yaw = 0;   // the point looked at, and the car's heading (radians)
float g_view_span = 0;                     // how far either side of it has to be seen (metres)
std::atomic<bool> g_want_photo{false};   // the editor starts in PHOTO, and ends with it (route.cpp's CUSTOM FLYER)
std::string g_photo_for;                 // its layout
bool g_photo_only = false;               // this session is only that
void photo_start(const char* kind, const std::string& name) {
    g_zoom = 1.0f, g_roll = 0.0f, g_photo_ui = true, g_photo_wait_up = true, g_photo_key.clear();
    g_photo_on = true;
    Edit& e         = g_edit;
    e.screen        = Screen::Photo;
    e.photo_kind    = kind;
    e.photo_name    = name;
    e.photo_shot_at = 0;
    world_ghosts({});
    ui::clear();
    ui::flush();
    if (g_hud_ok) g_hud->show_hud_layer(g_mod, FH2_HUD_PART_CANVAS);   // the camera panel and its help bar are the canvas's (photo, photo_bar)
    logf("editor: PHOTO for %s/%s", kind, name.c_str());
}
void photo_end(const char* note) {
    Edit& e    = g_edit;
    g_photo_on = false;
    ui::set_n(ui::nPhoto, 0);
    g_zoom = 1.0f, g_roll = 0.0f;
    const std::string kind = e.photo_kind, name = e.photo_name;
    e.photo_kind.clear();
    e.photo_name.clear();
    e.photo_shot_at = 0;
    e.screen        = Screen::World;
    e.hud_key.clear();
    hud_show(true);
    ui::toast(note, 3000);
    if (kind == "prefabs") prefab_name_ask(name);   // then its name, as FH5's SAVE PREFAB
    if (g_photo_only) {   // the event page's flyer: back to it
        g_photo_only = false;
        end();
        return;
    }
    if (e.exit_saving) {
        e.exit_saving = false;
        end();
    }
}
// each frame while it's on: the game's photo mode's controls and panel
//   LS / RS / LT / RT  fly and look (the editor's)   LB / RB (held)  zoom out / in   D-pad left / right (held)  roll
//   D-pad down  zoom and roll back   View  hide the panel and bar   A  take the photo   B  no photo
void photo_frame(uint16_t press, uint16_t held, float dt, float altitude, float pitch, float yaw) {
    Edit& e         = g_edit;
    const DWORD now = GetTickCount();
    if (e.photo_shot_at) {   // the panel and bar are hidden: the picture, then back to editing
        // L10N(max=90): a note at the bottom of the screen once the Blueprint Builder's photo (of a saved blueprint or prefab) is taken
        if (now - e.photo_shot_at > 1200) photo_end(FH2_TR(g_api, g_mod, "editor.photo.taken", "Photo taken"));
        return;
    }
    if (press & kA) {
        e.photo_shot_at = now;
        ui::set_n(ui::nPhoto, 0), ui::flush();   // the camera panel and reticle off the picture
        if (g_hud_ok) g_hud->show_hud_layer(g_mod, 0);
        pictures_take(e.photo_kind.c_str(), e.photo_name, 300, true);   // once they're gone from the screen
        return;
    }
    // L10N(max=90): a note at the bottom of the screen when B skips the photo of a saved blueprint or prefab; its picture in the hub is then the view as it was saved
    if (press & kB) return photo_end(FH2_TR(g_api, g_mod, "editor.photo.skipped", "No photo: the picture is the view as it was saved"));
    if (g_photo_wait_up) {
        if (!(held & (kLB | kRB | kLeft | kRight))) g_photo_wait_up = false;
        held = 0;
    }
    if (held & kRB) g_zoom = std::min(8.0f, g_zoom.load() * (1 + dt * 1.2f));
    if (held & kLB) g_zoom = std::max(1.0f, g_zoom.load() / (1 + dt * 1.2f));
    if (held & kRight) g_roll = std::min(1.571f, g_roll.load() + dt * 0.6f);
    if (held & kLeft) g_roll = std::max(-1.571f, g_roll.load() - dt * 0.6f);
    if (press & kDown) g_zoom = 1.0f, g_roll = 0.0f;
    if (press & kView) {
        g_photo_ui = !g_photo_ui;
        if (g_hud_ok) g_hud->show_hud_layer(g_mod, g_photo_ui ? FH2_HUD_PART_CANVAS : 0);
        g_photo_key.clear();
    }
    ui::set_n(ui::nPhoto, g_photo_ui ? 1.f : 0.f);
    ui::flush();   // (the editor's frame, which flushes, isn't run in PHOTO)
    if (!g_hud_ok || !g_photo_ui) return;
    char alt[24], zoom[24], pit[24], yw[24], rl[24];
    // as the game's photo mode shows them: "1.2 M", "1.1x", "-11.3 °"
    std::snprintf(alt, sizeof alt, "%.1f M", altitude);
    std::snprintf(zoom, sizeof zoom, "%.1fx", g_zoom.load());
    std::snprintf(pit, sizeof pit, "%.1f \xC2\xB0", pitch);
    std::snprintf(yw, sizeof yw, "%.1f \xC2\xB0", yaw);
    std::snprintf(rl, sizeof rl, "%.1f \xC2\xB0", g_roll.load() * 57.2958f);
    const std::string key = std::string(alt) + zoom + pit + yw + rl;
    if (key == g_photo_key || now - e.hud_at < 100) return;
    g_photo_key = key;
    e.hud_at    = now;
    // the camera panel, reticle and help bar, as the game's photo mode's (canvas.cpp: photo, photo_bar)
    ui::set_t(ui::tPhoto0, alt), ui::set_t(ui::tPhoto0 + 1, zoom), ui::set_t(ui::tPhoto0 + 2, pit), ui::set_t(ui::tPhoto0 + 3, yw);
    ui::set_t(ui::tPhoto0 + 4, rl);
    ui::flush();
}

void* car_target(void* t) {
    for (int i = 0; i < 3 && has_vtable(t, kTargetPredicted); ++i) t = rd<void*>(t, 8);
    if (!(has_vtable(t, kTargetCar) || has_vtable(t, kTargetPlayerCar))) return nullptr;
    if (rd<uintptr_t>(rd<uint8_t*>(t), 0x10) != g_base + kGetVelocity || !rd<void*>(t, 0x4BE8)) return nullptr;
    return t;
}
void brake_car(void* camera, float dt) {
    void* t       = car_target(rd<void*>(camera, 8));
    uint8_t* body = t ? rd<uint8_t*>(t, 0x4BE8) : nullptr;
    uint8_t* vt   = rd<uint8_t*>(body);
    if (!body || rd<uintptr_t>(vt, 0x288) != g_base + kBodyGetVel || rd<uintptr_t>(vt, 0x290) != g_base + kBodySetVel) return;
    alignas(16) float v[4];
    if (!peek(body, -0x350, &v)) return;
    const float h = std::sqrt(v[0] * v[0] + v[2] * v[2]), after = h - kBrake * dt;
    const float k = after > kStopped ? after / h : 0.0f;
    v[0] *= k, v[2] *= k;
    reinterpret_cast<SetVelFn>(g_base + kBodySetVel)(body, v);
}

constexpr const char* kPrefab = "prefab:";   // the library's prefabs are "prefab:<file name>"
bool is_prefab(const std::string& item) { return item.rfind(kPrefab, 0) == 0; }

std::atomic<bool> g_want_item{false};
std::vector<Prop> g_event_props;   // the event's objects as EDIT BLUEPRINT opened (EXIT WITHOUT SAVING puts them back)
std::mutex g_item_mu;
std::string g_item_wanted;   // from the hub: the item the editor starts holding

void load_library() {
    Edit& e = g_edit;
    std::vector<std::string> props;
    for (const CatalogItem& c : world_catalog()) props.push_back(c.name);
    std::vector<std::string> prefabs = library_prefabs_here(prefab_files());   // this map's
    std::sort(prefabs.begin(), prefabs.end());
    const std::string was = e.cats.empty() || e.cats[static_cast<size_t>(e.cat)].items.empty() ? std::string()
                                                                                                 : e.cats[static_cast<size_t>(e.cat)].items[static_cast<size_t>(e.item)];
    e.cats = library_categories(props, worldmodels_names(), worldmodels_catalog(), prefabs);
    e.cat = e.item = 0;
    for (size_t c = 0; c < e.cats.size(); ++c)
        for (size_t i = 0; i < e.cats[c].items.size(); ++i)
            if (e.cats[c].items[i] == was) e.cat = static_cast<int>(c), e.item = static_cast<int>(i);
}
bool find_item(const std::string& name, int* cat, int* item) {
    for (size_t c = 0; c < g_edit.cats.size(); ++c)
        for (size_t i = 0; i < g_edit.cats[c].items.size(); ++i)
            if (g_edit.cats[c].items[i] == name) return *cat = static_cast<int>(c), *item = static_cast<int>(i), true;
    return false;
}

// ---- holding ------------------------------------------------------------------------------------------------
// Smashable: a prop with physics that cars knock over and break; not, it stays put (a heavy body). A world model has
// no physics either way: cars only collide with it.
bool is_world_model(const std::string& n) { return n.rfind("model:", 0) == 0; }
std::string smash_text(const Held& h) {
    int on = 0, off = 0;
    for (const auto& p : h.parts)
        if (!is_world_model(p.name)) (p.solid ? off : on)++;
    // L10N(max=24): on the held object's card, in capitals: a part of the world (road, ramp, building) cars can't smash
    if (!on && !off) return FH2_TR(g_api, g_mod, "editor.card.smash.never", "CAN'T BE SMASHED");
    // L10N(max=24): on the held object's card, in capitals: some of the held objects can be smashed by cars, some not; (X) is the button that changes it
    if (on && off) return FH2_TR(g_api, g_mod, "editor.card.smash.some", "SMASHABLE: SOME  (X)");
    // L10N(max=24): on the held object's card, in capitals: cars can smash the held object; (X) is the button that changes it
    if (on) return FH2_TR(g_api, g_mod, "editor.card.smash.on", "SMASHABLE: ON  (X)");
    // L10N(max=24): on the held object's card, in capitals: cars can't smash the held object; (X) is the button that changes it
    return FH2_TR(g_api, g_mod, "editor.card.smash.off", "SMASHABLE: OFF  (X)");
}
// X while holding: all of it smashable, or (all smashable already) none of it
void toggle_smash(Held& h) {
    bool any_solid = false, any = false;
    for (const auto& p : h.parts)
        if (!is_world_model(p.name)) any = true, any_solid = any_solid || p.solid;
    // L10N(max=90): a note at the bottom of the screen when X is pressed holding a part of the world (road, ramp, building)
    if (!any) return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.smash_world", "This object is part of the world: it can't be smashed"));
    for (auto& p : h.parts)
        if (!is_world_model(p.name)) p.solid = !any_solid;
    // L10N(max=90): a note at the bottom of the screen: X made the held object smashable by cars
    if (any_solid) ui::toast(FH2_TR(g_api, g_mod, "editor.toast.smash_on", "Smashable: On"));
    // L10N(max=90): a note at the bottom of the screen: X made the held object no longer smashable by cars
    else ui::toast(FH2_TR(g_api, g_mod, "editor.toast.smash_off", "Smashable: Off"));
}

std::string card_for(const Held& h) {
    if (h.parts.size() == 1) return library_name(h.parts[0].name);
    if (!h.label.empty()) return h.label;
    // L10N(max=40): on the held object's card when several objects (a selection) are held; {n} is how many
    return fh2_fill(FH2_TR_PLURAL(g_api, g_mod, "editor.card.objects", "{n} object", "{n} objects", static_cast<int64_t>(h.parts.size())),
                    {{"n", std::to_string(h.parts.size())}});
}

void drop_held();

// A library item held: one prop or model, or a prefab whole (what was held goes first: an edited one back).
bool hold_item(const std::string& item) {
    if (g_edit.held.on) drop_held();
    Held h;
    h.on   = true;
    h.item = item;
    if (is_prefab(item)) {
        std::vector<Prop> props;
        const std::string err = prefab_load(item.substr(std::strlen(kPrefab)), &props);
        if (!err.empty() || props.empty()) {
            // L10N(max=90): a note at the bottom of the screen when a prefab picked in the library can't be read from its file
            ui::toast(FH2_TR(g_api, g_mod, "editor.toast.prefab_load_failed", "That prefab couldn't be loaded"));
            logf("editor: prefab %s: %s", item.c_str(), err.c_str());
            return false;
        }
        for (const Prop& p : props) {
            Part q;
            q.name = p.name, q.solid = p.solid;
            std::memcpy(q.off, p.pos, sizeof q.off);   // a prefab's props are relative to its middle at ground level
            std::memcpy(q.rot, p.rot, sizeof q.rot);
            h.parts.push_back(q);
        }
        // L10N(max=40): on the held object's card while a prefab is held; {name} is the prefab's name, as the player typed it
        h.label = fh2_fill(FH2_TR(g_api, g_mod, "editor.card.prefab", "Prefab: {name}"), {{"name", item.substr(std::strlen(kPrefab))}});
    } else {
        Part q;
        q.name  = item;
        q.solid = !g_edit.smash_new;
        h.parts.push_back(q);
    }
    h.turn[0]   = view_yaw_deg();   // as FH5: facing the way the camera looks (then turning with it)
    g_edit.held = std::move(h);
    return true;
}

struct Sphere {
    float c[3], r;
    float base;   // its foot: the ground under it isn't skipped
};
float ray_segment(void* world, const float o[3], const float d[3], float t0, float t1, const std::vector<Sphere>& skip);
// Objects of the layout held: picked up (edited: they leave the layout until placed, or B puts them back) or cloned.
void hold_props(const std::vector<int>& which, bool edit, float ground) {
    std::vector<Prop> props = world_props(which);
    if (props.empty()) return;
    Held h;
    h.on = true;
    float mid[3] = {0, 1e9f, 0};
    for (const Prop& p : props) mid[0] += p.pos[0], mid[2] += p.pos[2], mid[1] = std::min(mid[1], p.pos[1]);
    mid[0] /= static_cast<float>(props.size()), mid[2] /= static_cast<float>(props.size());
    for (const Prop& p : props) {
        Part q;
        q.name = p.name, q.solid = p.solid;
        for (int k = 0; k < 3; ++k) q.off[k] = p.pos[k] - mid[k], q.rot[k] = p.rot[k];
        h.parts.push_back(q);
    }
    // its height: 0, on whatever the crosshair's on (as a library object starts). Taken from the original (its height
    // over the crosshair's point, or over the surface under it) it was wrong whenever the crosshair's ray went past the
    // original (between a barrier's rails, off a ramp's edge): the clone was held 13 m over what was aimed at, out of
    // sight. LT / RT lift it; a snapped one goes level with the piece it snaps to (held_now).
    (void)ground;
    h.height = 0.f;
    h.picked = h.height;
    if (edit) {
        h.edited = true;
        h.was    = props;
        world_delete(which);
        g_edit.sel.clear();
        g_edit.last_placed.clear();
    }
    g_edit.held = std::move(h);
}

namespace {
void rows_to_ypr(const float m[3][3], float ypr[3]);
// `w` turned by the turn that takes the axes `from` to `to` (rows: right, up, forward): sum of (from_i . w) to_i
void turn_by(const float from[3][3], const float to[3][3], const float w[3], float out[3]) {
    float r[3] = {};
    for (int i = 0; i < 3; ++i) {
        const float d = from[i][0] * w[0] + from[i][1] * w[1] + from[i][2] * w[2];
        for (int k = 0; k < 3; ++k) r[k] += d * to[i][k];
    }
    for (int k = 0; k < 3; ++k) out[k] = r[k];
}
// a part's rotation (yaw, pitch, roll) turned that way too
void turn_rot(const float from[3][3], const float to[3][3], float rot[3]) {
    float m[3][3], t[3][3];
    rot_matrix(rot, m);
    for (int i = 0; i < 3; ++i) turn_by(from, to, m[i], t[i]);
    rows_to_ypr(t, rot);
}
const float kIdentity[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
}   // namespace

// Where each held part goes, with the cursor at `at` (the ground). One object turns by its own yaw, pitch and roll; a
// group (a selection, a prefab) turns as one, rigidly, about its anchor: its pieces' places and their own turns both.
// How far over the crosshair's point a held object stands: every object put at the point sank into the ground (the
// ground's collision, which the crosshair meets, is a little under what's drawn; the user's). EventLab.ini [Place] Lift.
float place_lift(const std::string&) {
    static const float lift = static_cast<float>(ini_float("Place", "Lift", 0.15f));
    return lift;
}

std::vector<GhostPart> held_parts_at(const Held& h, const float at[3]) {
    std::vector<GhostPart> out;
    if (h.parts.size() == 1) {
        const Part& p = h.parts[0];
        GhostPart g;
        g.name   = p.name;
        g.pos[0] = at[0] + p.off[0], g.pos[1] = at[1] + place_lift(p.name) + h.height + p.off[1], g.pos[2] = at[2] + p.off[2];
        for (int k = 0; k < 3; ++k) g.rot[k] = wrap360(p.rot[k] + h.turn[k]);
        // its middle on the crosshair, not its model's origin (a barrier's is at one end): the box's middle across the
        // ground, turned as it is, taken off
        float half[3], centre[3];
        if (worldmodels_extent(p.name, half, centre)) {
            float m[3][3];
            rot_matrix(g.rot, m);
            for (int k : {0, 2}) g.pos[k] -= m[0][k] * centre[0] + m[2][k] * centre[2];
        }
        out.push_back(g);
        return out;
    }
    float g3[3][3];
    rot_matrix(h.turn, g3);   // the group's turn (rows: where its right, up and forward go)
    for (const Part& p : h.parts) {
        GhostPart g;
        g.name = p.name;
        float off[3];
        turn_by(kIdentity, g3, p.off, off);
        g.pos[0] = at[0] + off[0], g.pos[1] = at[1] + place_lift(p.name) + h.height + off[1], g.pos[2] = at[2] + off[2];
        for (int k = 0; k < 3; ++k) g.rot[k] = p.rot[k];
        turn_rot(kIdentity, g3, g.rot);
        out.push_back(g);
    }
    return out;
}

// FH5's attachment nodes: a held fence, wall, barrier or road piece put near one of the same kind goes against its
// end, in line with it. A prop's length is along its facing (+z at yaw 0); its bounding radius stands in for half
// of it. The cursor's side of the prop picks the end; an end that's taken already goes on down the line.
bool snappable(const std::string& n) {
    // a world model by its library name ("Temporary Road"), a prop by its own
    const std::string s = n.rfind("model:", 0) == 0 ? library_key(n) : n;
    for (const char* k : {"Fence", "Fencing", "Barrier", "Wall", "Rail", "Mesh", "Chainlink", "Concrete_Block", "Road", "Kerb", "Curb", "Bridge",
                          "Platform", "Ramp", "Gate", "Bollard"})
        if (s.find(k) != std::string::npos) return true;
    return false;
}
// Which pieces snap to which: a fence, wall or barrier only to another of those, a road, ramp or platform only to
// another of those (a barrier on a ramp snapped to the ramp's own top edge, top edge on top edge, and hung down off its
// side). 0 for a piece that doesn't snap.
namespace {
const std::vector<PackEnd>* track_ends(const std::string& name);
}
int snap_family(const std::string& n) {
    if (track_ends(n)) return 0;   // a track piece joins track pieces only, end to end (attach_track)
    const std::string s = n.rfind("model:", 0) == 0 ? library_key(n) : n;
    for (const char* k : {"Fence", "Fencing", "Barrier", "Wall", "Rail", "Mesh", "Chainlink", "Concrete_Block", "Kerb", "Curb", "Gate", "Bollard"})
        if (s.find(k) != std::string::npos) return 1;
    for (const char* k : {"Road", "Bridge", "Platform", "Ramp"})
        if (s.find(k) != std::string::npos) return 2;
    return 0;
}
// The piece's length along the line it makes: a world model's from its box (along its longer side, x or z, in its own
// space), a prop's bounding radius along its facing. `along_x`: the line runs along the piece's own x (its right).
float snap_half(const std::string& n, bool* along_x, float* off) {
    float half[3], centre[3];
    if (worldmodels_extent(n, half, centre)) {
        *along_x = half[0] > half[2];
        *off     = *along_x ? centre[0] : centre[2];
        return *along_x ? half[0] : half[2];
    }
    *along_x = false, *off = 0;
    return world_prop_radius(n);
}
bool attach(const std::string& name, float at[3], float* yaw) {
    const auto poses = world_poses();
    const float r_new = world_prop_radius(name);
    int best = -1;
    float best_d = 1e9f;
    for (size_t i = 0; i < poses.size(); ++i) {
        if (poses[i].name != name) continue;
        const float dx = at[0] - poses[i].pos[0], dz = at[2] - poses[i].pos[2], d = std::sqrt(dx * dx + dz * dz);
        if (d < world_prop_radius(name) + r_new + 1.5f && d < best_d) best = static_cast<int>(i), best_d = d;
    }
    if (best < 0) return false;
    const PropPose* p = &poses[static_cast<size_t>(best)];
    bool along_x = false;
    float off = 0;
    const float h = snap_half(name, &along_x, &off);   // same piece both ends: the same length
    const float r = p->yaw * 3.14159265f / 180.f;
    // the line's direction: the piece's facing, or its right for a piece longer across (rows as rot_matrix: yaw 0 faces +z)
    const float fx = along_x ? std::cos(r) : std::sin(r), fz = along_x ? -std::sin(r) : std::cos(r);
    const float side = (at[0] - p->pos[0]) * fx + (at[2] - p->pos[2]) * fz >= 0 ? 1.f : -1.f;
    // a world model's box is its mesh's, exact: end to end; a prop's radius is rounder than its length, so a little in
    const bool exact    = name.rfind("model:", 0) == 0;
    const float spacing = (exact ? 1.f : 0.95f) * static_cast<float>(ini_float("Snap", "Spacing", 1.0f));
    (void)off;
    for (int step = 0; step < 100; ++step) {
        const float d = (exact ? 2 * h : world_prop_radius(p->name) + r_new) * spacing;
        at[0] = p->pos[0] + fx * side * d, at[1] = p->pos[1], at[2] = p->pos[2] + fz * side * d;
        const PropPose* taken = nullptr;
        for (const PropPose& q : poses)
            if (&q != p && std::fabs(q.pos[0] - at[0]) < 0.5f && std::fabs(q.pos[2] - at[2]) < 0.5f) taken = &q;
        if (!taken) break;
        p = taken;
    }
    *yaw = p->yaw;
    return true;
}

// A world model's attachment nodes, as FH5's: the middle of the top edge of each of its four sides, in 3D (its pitch
// and roll count), so a piece goes on any side of another (a ramp on a platform's side as well as its end) and a line
// of pieces carries on up a slope. The held piece keeps the way it's turned, put square to the other (the nearest 90
// degrees); left flat (no pitch or roll of its own) it takes the other's slope. Its side facing the other's goes on
// the node: top edge on top edge. An end that's taken already goes on down the line.
namespace {
float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// rows (rot_matrix's: right, up, forward in the world) back to yaw, pitch, roll
void rows_to_ypr(const float m[3][3], float ypr[3]) {
    const float d = 180.f / 3.14159265f;
    const float* f = m[2];
    ypr[1]         = std::asin(std::clamp(f[1], -1.f, 1.f)) * d;
    ypr[0]         = std::atan2(f[0], f[2]) * d;
    const float cy = std::cos(ypr[0] / d), sy = std::sin(ypr[0] / d);
    const float r0[3] = {cy, 0, -sy};
    const float u0[3] = {f[1] * r0[2] - f[2] * r0[1], f[2] * r0[0] - f[0] * r0[2], f[0] * r0[1] - f[1] * r0[0]};
    ypr[2]            = std::atan2(dot3(m[0], u0), dot3(m[0], r0)) * d;
    for (int k = 0; k < 3; ++k) ypr[k] = wrap360(ypr[k]);
}
// The sides of a box that have nodes: both axes (0 right, 2 forward), or only the long one for a thin piece (a wall,
// a fence: one side under a third of the other), whose faces aren't for snapping: end to end only.
bool node_axis(const float half[3], int a) {
    const float lo = std::min(half[0], half[2]), hi = std::max(half[0], half[2]);
    if (lo >= hi / 3.f) return true;
    return a == (half[0] > half[2] ? 0 : 2);
}
// a box's node on its side along local axis `a` (0 right, 2 forward), `s` +1 or -1: in the world, from `pos`
void box_node(const float pos[3], const float m[3][3], const float half[3], const float centre[3], int a, float s, float out[3]) {
    float local[3] = {centre[0], centre[1] + half[1], centre[2]};
    local[a] += s * half[a];
    for (int k = 0; k < 3; ++k) out[k] = pos[k] + m[0][k] * local[0] + m[1][k] * local[1] + m[2][k] * local[2];
}
}   // namespace

constexpr float kSnapReach = 2.0f;   // metres between a held piece's node and another's for it to snap
// Snapping moves the held piece, never turns it: it's turned as the player has it (rotate, pitch and roll all work
// while it's snapped). `at` is where it is now (at the crosshair), turned `rot`; out_pos where it snaps to, false if
// nothing's within kSnapReach.
//   Same family (a barrier to a barrier, a road to a road): the nearest pair of nodes (the middle of a side's top edge;
//   a thin piece's ends only) meet.
//   A fence, wall or barrier to a road, ramp or platform: its foot's middle goes onto the nearest point of the other's
//   top edges (along a ramp's side, anywhere on it).
// Of the snaps within reach, the nearest in 3D wins (a deck over another: the one at the held piece's height, not the
// one under it, as far away across the ground). `ok` (a group's: snap_group) can refuse a move.
bool attach_box(const std::string& name, const float at[3], const float rot[3], float out_pos[3], float out_rot[3],
                const std::function<bool(const float move[3])>& ok = nullptr) {
    float hh[3], hc[3], hm[3][3];
    if (!worldmodels_extent(name, hh, hc)) return false;
    rot_matrix(rot, hm);
    const float rot_keep[3] = {rot[0], rot[1], rot[2]};
    const int family = snap_family(name);
    const auto poses = world_poses();
    // same family, the distance is across the ground only (a road piece held on the runway snaps into a gap in a ramp
    // overhead; the crosshair's on the ground under it), up to half the held piece's narrower side; a barrier onto a
    // road, in 3D within kSnapReach (across the ground only, a barrier held on the field went up onto a ramp's edge)
    const float flat_reach = std::max(kSnapReach, 0.5f * std::min(hh[0], hh[2]));
    float best = 1e9f, move[3] = {};
    bool found = false;
    bool flat  = true;
    auto consider = [&](const float from[3], const float to[3], float node_reach = 0) {
        float d2 = 0, d3 = 0;
        for (int k = 0; k < 3; ++k) {
            const float d = (to[k] - from[k]) * (to[k] - from[k]);
            d3 += d;
            if (!flat || k != 1) d2 += d;
        }
        const float reach = flat ? std::max(flat_reach, node_reach) : kSnapReach;
        if (d2 >= reach * reach || d3 >= best) return;
        const float m[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        for (const PropPose& q : poses)   // a spot that's taken already (a piece there): not this one
            if (std::fabs(q.pos[0] - at[0] - m[0]) < 0.5f && std::fabs(q.pos[1] - at[1] - m[1]) < 0.5f && std::fabs(q.pos[2] - at[2] - m[2]) < 0.5f)
                return;
        if (ok && !ok(m)) return;
        best = d3, found = true;
        std::memcpy(move, m, sizeof move);
    };
    float foot[3];   // the held piece's foot's middle
    for (int k = 0; k < 3; ++k) foot[k] = at[k] + hm[0][k] * hc[0] + hm[1][k] * (hc[1] - hh[1]) + hm[2][k] * hc[2];
    for (const PropPose& p : poses) {
        const int pf = snap_family(p.name);
        if (!pf || (pf != family && !(family == 1 && pf == 2))) continue;
        const float dx = p.pos[0] - at[0], dz = p.pos[2] - at[2];
        if (dx * dx + dz * dz > 40.f * 40.f) continue;
        float ph[3], pc[3], pm[3][3];
        if (!worldmodels_extent(p.name, ph, pc)) continue;
        rot_matrix(p.rot, pm);
        flat = pf == family;
        if (pf == family) {
            for (int a : {0, 2})
                for (float sg : {1.f, -1.f}) {
                    if (!node_axis(ph, a)) continue;
                    float other[3];
                    box_node(p.pos, pm, ph, pc, a, sg, other);
                    for (int b : {0, 2})
                        for (float tg : {1.f, -1.f}) {
                            if (!node_axis(hh, b)) continue;
                            // sides facing each other only (the same side of both met as a piece on top of the other)
                            if (sg * tg * dot3(pm[a], hm[b]) > -0.7f) continue;
                            float mine[3];
                            box_node(at, hm, hh, hc, b, tg, mine);
                            // along the held piece's own side b: up to three quarters of its length that way (4 m
                            // at most), so a piece (a prefab) held overlapping another's end by half or more snaps
                            // out to the flush spot (2 m wasn't half a temporary road piece's 4.6 m)
                            consider(mine, other, std::min(4.f, 1.5f * hh[b]));
                        }
                }
        } else {   // the foot onto the nearest point of one of its top edges
            for (int a : {0, 2})
                for (float sg : {1.f, -1.f}) {
                    const int along = 2 - a;
                    float mid[3], dir[3];
                    box_node(p.pos, pm, ph, pc, a, sg, mid);
                    for (int k = 0; k < 3; ++k) dir[k] = pm[along][k];
                    float t = 0;
                    for (int k = 0; k < 3; ++k) t += (foot[k] - mid[k]) * dir[k];
                    t = std::clamp(t, -ph[along], ph[along]);
                    float pt[3];
                    for (int k = 0; k < 3; ++k) pt[k] = mid[k] + dir[k] * t;
                    consider(foot, pt);
                }
        }
    }
    if (!found) return false;
    for (int k = 0; k < 3; ++k) out_pos[k] = at[k] + move[k];
    for (int k = 0; k < 3; ++k) out_rot[k] = rot_keep[k];
    return true;
}

// Track pieces (the Hot Wheels pack's: packs.cpp) join end to end, as FH5's track pieces do: an end of the held piece
// goes onto another piece's free end and the piece is turned, sloped and leaned so the track carries on there, the
// roads' surfaces meeting (a bend's next piece goes on round, a ramp's on up). Its ends: tools/hw_convert/ends.py.
// A track piece joins only track pieces; it has no box nodes.
namespace {
const std::vector<PackEnd>* track_ends(const std::string& name) {
    if (name.rfind("model:542:", 0) != 0) return nullptr;
    const PackPiece* p = packs_piece(std::atoi(name.c_str() + 10));
    return p && !p->ends.empty() ? &p->ends : nullptr;
}
struct WorldEnd {
    float point[3], out[3], up[3];
};
WorldEnd end_in_world(const float pos[3], const float rot[3], const PackEnd& e) {
    float m[3][3];
    rot_matrix(rot, m);
    WorldEnd w{};
    for (int k = 0; k < 3; ++k) {
        w.point[k] = pos[k];
        for (int i = 0; i < 3; ++i) {
            w.point[k] += m[i][k] * e.point[i];
            w.out[k] += m[i][k] * e.out[i];
            w.up[k] += m[i][k] * e.up[i];
        }
    }
    return w;
}
float dist3(const float* a, const float* b) { return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])); }
// out and up made square to each other (up's part along out taken off), and their side: a frame
void end_frame(const float out[3], const float up[3], float f[3][3]) {
    float o[3] = {out[0], out[1], out[2]};
    const float ol = std::sqrt(dot3(o, o));
    for (float& v : o) v /= ol;
    float u[3];
    const float d = dot3(up, o);
    for (int k = 0; k < 3; ++k) u[k] = up[k] - o[k] * d;
    const float ul = std::sqrt(dot3(u, u));
    for (float& v : u) v /= ul;
    const float s[3] = {o[1] * u[2] - o[2] * u[1], o[2] * u[0] - o[0] * u[2], o[0] * u[1] - o[1] * u[0]};
    for (int k = 0; k < 3; ++k) f[0][k] = o[k], f[1][k] = u[k], f[2][k] = s[k];
}
// The held piece's pose with its end `mine` (its own space) on the world end `theirs`, facing it
void join(const PackEnd& mine, const WorldEnd& theirs, float out_pos[3], float out_rot[3]) {
    float a[3][3], b[3][3];
    end_frame(mine.out, mine.up, a);
    const float back[3] = {-theirs.out[0], -theirs.out[1], -theirs.out[2]};   // it carries on the other way
    end_frame(back, theirs.up, b);
    // the turn taking a's frame to b's: the piece's own axes in the world (rows: right, up, forward)
    float m[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = b[0][j] * a[0][i] + b[1][j] * a[1][i] + b[2][j] * a[2][i];
    rows_to_ypr(m, out_rot);
    rot_matrix(out_rot, m);   // as the game will turn it
    for (int k = 0; k < 3; ++k) out_pos[k] = theirs.point[k] - (m[0][k] * mine.point[0] + m[1][k] * mine.point[1] + m[2][k] * mine.point[2]);
}
// The placed track pieces' ends nothing's joined to yet (another piece's end on it: taken), near `near_to` (within `reach`)
std::vector<WorldEnd> free_ends(const std::vector<PropPose>& poses, const float near_to[3], float reach) {
    std::vector<WorldEnd> all;
    for (const PropPose& p : poses)
        if (const auto* ends = track_ends(p.name))
            for (const PackEnd& e : *ends) all.push_back(end_in_world(p.pos, p.rot, e));
    std::vector<WorldEnd> out;
    for (size_t i = 0; i < all.size(); ++i) {
        if (std::hypot(all[i].point[0] - near_to[0], all[i].point[2] - near_to[2]) > reach) continue;
        bool taken = false;
        for (size_t j = 0; j < all.size() && !taken; ++j) taken = j != i && dist3(all[i].point, all[j].point) < 1.f;
        if (!taken) out.push_back(all[i]);
    }
    return out;
}
constexpr float kTrackReach = 12.f;   // metres between a held piece's end and a free end for it to join
// The held track piece `name`, at `at` turned `rot`, joined to a free end: the one the crosshair's on (its sphere,
// within about 2 degrees), the held piece's end most nearly facing it joining; else the nearest pair of ends within
// kTrackReach. False if none.
bool attach_track(const std::string& name, const float at[3], const float rot[3], const Pose& pose, float out_pos[3], float out_rot[3],
                  int* joined_end = nullptr) {
    const auto* mine = track_ends(name);
    if (!mine) return false;
    const auto poses = world_poses();
    const std::vector<WorldEnd> free = free_ends(poses, at, 250.f);
    if (free.empty()) return false;
    std::vector<WorldEnd> held;
    for (const PackEnd& e : *mine) held.push_back(end_in_world(at, rot, e));
    // aimed at a free end's sphere
    if (pose.valid) {
        const WorldEnd* aimed = nullptr;
        float best = 1e9f;
        for (const WorldEnd& f : free) {
            const float r[3] = {f.point[0] - pose.pos[0], f.point[1] - pose.pos[1], f.point[2] - pose.pos[2]};
            const float depth = dot3(r, pose.fwd);
            if (depth < 1.f || depth > kRayRange) continue;
            float off2 = 0;
            for (int k = 0; k < 3; ++k) off2 += (r[k] - pose.fwd[k] * depth) * (r[k] - pose.fwd[k] * depth);
            const float reach = std::max(0.6f, depth * 0.035f);
            if (off2 < reach * reach && std::sqrt(off2) / depth < best) best = std::sqrt(off2) / depth, aimed = &f;
        }
        if (aimed) {
            size_t pick = 0;
            float most = 1e9f;
            for (size_t i = 0; i < held.size(); ++i)
                if (const float facing = dot3(held[i].out, aimed->out); facing < most) most = facing, pick = i;
            join((*mine)[pick], *aimed, out_pos, out_rot);
            if (joined_end) *joined_end = static_cast<int>(pick);
            return true;
        }
    }
    // the nearest pair of ends
    const WorldEnd* to = nullptr;
    size_t pick = 0;
    float best = kTrackReach;
    for (const WorldEnd& f : free)
        for (size_t i = 0; i < held.size(); ++i)
            if (const float d = dist3(held[i].point, f.point); d < best) best = d, to = &f, pick = i;
    if (!to) return false;
    join((*mine)[pick], *to, out_pos, out_rot);
    if (joined_end) *joined_end = static_cast<int>(pick);
    return true;
}

// Supports (the Hot Wheels struts): a held one goes under the nearest point of a placed track piece's road (its
// spine: packs.hpp) within kSupportReach of where it's held, upright, its top against the road's underside, turned
// along the track. A point that has a support already is taken (the next nearest).
const PackPiece* support_piece(const std::string& name) {
    if (name.rfind("model:542:", 0) != 0) return nullptr;
    const PackPiece* p = packs_piece(std::atoi(name.c_str() + 10));
    return p && p->support ? p : nullptr;
}
constexpr float kSupportReach = 8.f;
bool attach_support(const std::string& name, const float at[3], float out_pos[3], float out_rot[3]) {
    float half[3], centre[3];
    if (!support_piece(name) || !worldmodels_extent(name, half, centre)) return false;
    const auto poses = world_poses();
    // the supports placed already: their tops
    std::vector<std::array<float, 3>> tops;
    for (const PropPose& q : poses)
        if (support_piece(q.name)) {
            float qh[3], qc[3], m[3][3];
            if (!worldmodels_extent(q.name, qh, qc)) continue;
            rot_matrix(q.rot, m);
            const float top[3] = {qc[0], qc[1] + qh[1], qc[2]};
            std::array<float, 3> w{};
            for (int k = 0; k < 3; ++k) w[k] = q.pos[k] + m[0][k] * top[0] + m[1][k] * top[1] + m[2][k] * top[2];
            tops.push_back(w);
        }
    float best = kSupportReach, under[3] = {}, along[3] = {};
    bool found = false;
    for (const PropPose& p : poses) {
        const auto* ends = track_ends(p.name);
        const PackPiece* pp = ends ? packs_piece(std::atoi(p.name.c_str() + 10)) : nullptr;
        if (!pp || pp->spine.empty()) continue;
        if (std::hypot(p.pos[0] - at[0], p.pos[2] - at[2]) > 200.f) continue;
        float m[3][3];
        rot_matrix(p.rot, m);
        auto world = [&](float x, float y, float z, float w[3]) {
            for (int k = 0; k < 3; ++k) w[k] = p.pos[k] + m[0][k] * x + m[1][k] * y + m[2][k] * z;
        };
        for (size_t i = 0; i < pp->spine.size(); ++i) {
            const auto& s = pp->spine[i];
            float w[3];
            world(s[0], s[3], s[1], w);
            const float d = std::hypot(w[0] - at[0], w[2] - at[2]);
            if (d >= best) continue;
            bool taken = false;
            for (const auto& t : tops) taken = taken || dist3(t.data(), w) < 1.5f;
            if (taken) continue;
            best = d, found = true;
            std::memcpy(under, w, sizeof w);
            // the track's way there: from the spine's neighbouring points (the piece's own z where it has one)
            const auto& a = pp->spine[i > 0 ? i - 1 : i];
            const auto& b = pp->spine[i + 1 < pp->spine.size() ? i + 1 : i];
            float wa[3], wb[3];
            world(a[0], a[3], a[1], wa);
            world(b[0], b[3], b[1], wb);
            if (&a == &b) world(s[0], s[3], s[1] + 1.f, wb);
            for (int k = 0; k < 3; ++k) along[k] = wb[k] - wa[k];
        }
    }
    if (!found) return false;
    out_rot[0] = std::atan2(along[0], along[2]) * 180.f / 3.14159265f, out_rot[1] = 0, out_rot[2] = 0;
    float m[3][3];
    rot_matrix(out_rot, m);
    const float top[3] = {centre[0], centre[1] + half[1], centre[2]};
    for (int k = 0; k < 3; ++k) out_pos[k] = under[k] - (m[0][k] * top[0] + m[1][k] * top[1] + m[2][k] * top[2]);
    return true;
}
}   // namespace

// A snapping sphere the crosshair's on: the held piece goes to it, its side facing that one's on the sphere, wherever the
// ray then reaches the ground (aimed at a ramp's sphere over a gap, the ray went through the gap and the piece lay on
// the ground below). The sphere nearest the crosshair's line within about 2 degrees (or 0.6 m), the nearest first.
bool snap_aimed_ray(const std::string& name, const float rot[3], const Pose& pose, float out_pos[3]) {
    float hh[3], hc[3], hm[3][3];
    if (!worldmodels_extent(name, hh, hc)) return false;
    if (!pose.valid) return false;
    rot_matrix(rot, hm);
    const int family = snap_family(name);
    float best = 1e9f;
    bool found = false;
    const auto poses = world_poses();
    for (const PropPose& p : poses) {
        if (snap_family(p.name) != family) continue;
        float ph[3], pc[3], pm[3][3];
        if (!worldmodels_extent(p.name, ph, pc)) continue;
        rot_matrix(p.rot, pm);
        for (int a : {0, 2})
            for (float sg : {1.f, -1.f}) {
                if (!node_axis(ph, a)) continue;
                float node[3];
                box_node(p.pos, pm, ph, pc, a, sg, node);
                const float r[3] = {node[0] - pose.pos[0], node[1] - pose.pos[1], node[2] - pose.pos[2]};
                const float depth = dot3(r, pose.fwd);
                if (depth < 1.f || depth > kRayRange) continue;
                float off2 = 0;
                for (int k = 0; k < 3; ++k) off2 += (r[k] - pose.fwd[k] * depth) * (r[k] - pose.fwd[k] * depth);
                const float reach = std::max(0.6f, depth * 0.035f);
                if (off2 > reach * reach) continue;
                const float score = std::sqrt(off2) / depth;
                if (score >= best) continue;
                // the held piece's side most nearly facing that one
                int b = -1;
                float tb = 1, most = 1e9f;
                for (int ax : {0, 2})
                    for (float tg : {1.f, -1.f}) {
                        if (!node_axis(hh, ax)) continue;
                        const float f = sg * tg * dot3(pm[a], hm[ax]);
                        if (f < most) most = f, b = ax, tb = tg;
                    }
                if (b < 0) continue;
                const float zero[3] = {};
                float mine[3], at[3];
                box_node(zero, hm, hh, hc, b, tb, mine);
                for (int k = 0; k < 3; ++k) at[k] = node[k] - mine[k];
                bool taken = false;   // a seam between two pieces: the place is another piece's already (or half of it)
                const float clear = std::min(hh[0], hh[2]);
                for (const PropPose& q : poses)
                    if (snap_family(q.name) == family && std::hypot(q.pos[0] - at[0], q.pos[2] - at[2]) < clear && std::fabs(q.pos[1] - at[1]) < 2.f)
                        taken = true;
                if (taken) continue;
                std::memcpy(out_pos, at, sizeof at);
                best = score, found = true;
            }
    }
    return found;
}
bool snap_to_aimed(const std::string& name, const float rot[3], float out_pos[3]) {
    Pose pose;
    {
        std::scoped_lock lk{g_mu};
        pose = g_pose;
    }
    return snap_aimed_ray(name, rot, pose, out_pos);
}

// a group: first turned to the placed piece nearest any of its world model pieces (within 20 m, the same kind), snapped
// or not, as one block about that piece of the group: the other's own turn in the world (its tilt; its heading to the
// quarter turn nearest the way it's held, so rotate picks it), unless the player has pitched or rolled it with the
// buttons while holding it (`adjust`: theirs is kept). A prefab is held turned as the camera looks, so it was hardly ever lined up
// with what's there. Then each of its snapping pieces is tried as one would snap, and the one that moves least snaps,
// the rest of the group going with it (not only the piece nearest the crosshair: that's the group's middle, whose ends
// were rarely near the other piece's). A world model snaps by its nodes; a prop to another of its own, when it's lined
// up with it already (within a few degrees, either way round).
// `lift`: the triggers' change since it was held. False if none snaps (turned all the same).
bool snap_group(std::vector<GhostPart>& parts, float lift, const float adjust[3]) {
    float ext[3], ctr[3];
    const auto poses = world_poses();
    {   // lined up with what's there
        const PropPose* other = nullptr;
        size_t pivot = 0;
        float nd     = 20.f;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (!snappable(parts[i].name) || track_ends(parts[i].name) || !worldmodels_extent(parts[i].name, ext, ctr)) continue;
            const int family = snap_family(parts[i].name);
            for (const PropPose& q : poses)
                if (snap_family(q.name) == family || (family == 1 && snap_family(q.name) == 2))
                    if (const float d = std::hypot(q.pos[0] - parts[i].pos[0], q.pos[2] - parts[i].pos[2]); d < nd) nd = d, other = &q, pivot = i;
        }
        // pitched or rolled with the buttons while held: the player's own turn is kept, all of it (a part of the
        // other's would tilt it wrong: its pitch and roll on another heading tilt the other way in the world). Turned
        // round (rotate): it still lines up, the quarter turn nearest the way they've turned it.
        if (other && adjust[1] == 0 && adjust[2] == 0) {
            const GhostPart was = parts[pivot];
            float from[3][3], to[3][3], q[3][3];
            rot_matrix(was.rot, from);
            rot_matrix(other->rot, q);
            // the other's own turn in the world (its tilt as it is), a quarter turn round its own up at a time: the one
            // whose forward is nearest the held piece's. Its surface lies in the other's plane.
            float bestd = -2.f;
            for (int k = 0; k < 4; ++k) {
                const float a = k * 1.5707963f, c = std::cos(a), sn = std::sin(a);
                float r[3], f[3];
                for (int j = 0; j < 3; ++j) r[j] = q[0][j] * c - q[2][j] * sn, f[j] = q[2][j] * c + q[0][j] * sn;
                if (const float d = dot3(f, from[2]); d > bestd) {
                    bestd = d;
                    for (int j = 0; j < 3; ++j) to[0][j] = r[j], to[1][j] = q[1][j], to[2][j] = f[j];
                }
            }
            for (GhostPart& h : parts) {   // the turn taking that piece's axes to `to`, for the whole group, about it
                const float rel[3] = {h.pos[0] - was.pos[0], h.pos[1] - was.pos[1], h.pos[2] - was.pos[2]};
                float moved[3];
                turn_by(from, to, rel, moved);
                for (int k = 0; k < 3; ++k) h.pos[k] = was.pos[k] + moved[k];
                turn_rot(from, to, h.rot);
            }
        }
    }
    // a move that would put any of the group's pieces where a piece is already (as a single piece's own spot) isn't taken
    const std::function<bool(const float*)> on_free = [&](const float* m) {
        for (const GhostPart& g : parts)
            for (const PropPose& q : poses)
                if (std::fabs(q.pos[0] - g.pos[0] - m[0]) < 0.5f && std::fabs(q.pos[1] - g.pos[1] - m[1]) < 0.5f &&
                    std::fabs(q.pos[2] - g.pos[2] - m[2]) < 0.5f)
                    return false;
        return true;
    };
    float best = 1e9f, move[3] = {};
    bool found = false;
    for (const GhostPart& g : parts) {
        if (!snappable(g.name) || track_ends(g.name)) continue;
        float to[3] = {g.pos[0], g.pos[1], g.pos[2]};
        if (worldmodels_extent(g.name, ext, ctr)) {
            float rot[3];
            if (!attach_box(g.name, g.pos, g.rot, to, rot, on_free)) continue;
        } else {
            float yaw = g.rot[0];
            if (!attach(g.name, to, &yaw)) continue;
            const float turn = std::fabs(std::remainder(yaw - g.rot[0], 180.f));   // 0 or 180 apart: lined up
            if (turn > 2.5f || std::fabs(std::remainder(g.rot[1], 360.f)) > 0.5f || std::fabs(std::remainder(g.rot[2], 360.f)) > 0.5f)
                continue;   // (level with the other, as a single prop: attach)
        }
        const float d = std::sqrt((to[0] - g.pos[0]) * (to[0] - g.pos[0]) + (to[1] - g.pos[1]) * (to[1] - g.pos[1]) +
                                  (to[2] - g.pos[2]) * (to[2] - g.pos[2]));
        if (d < best) {
            best = d, found = true;
            for (int k = 0; k < 3; ++k) move[k] = to[k] - g.pos[k];
        }
    }
    if (!found) return false;
    // level with the other piece: the triggers' change isn't added (the crosshair goes through the pieces to the ground,
    // so a prefab is lifted to a deck's height with them, and that lift on top of the deck's height floated it above it)
    (void)lift;
    for (GhostPart& g : parts)
        for (int k = 0; k < 3; ++k) g.pos[k] += move[k];
    return true;
}

// The held parts where they'd go now (the cursor, snapped), or none without the ground.
std::vector<GhostPart> held_now(const Cursor& cur) {
    const Edit& e = g_edit;
    if (!e.held.on || !cur.hit) return {};
    float at[3] = {cur.pos[0], cur.pos[1], cur.pos[2]};
    std::vector<GhostPart> parts = held_parts_at(e.held, at);
    float ext[3], ctr[3];
    if (e.nodes && parts.size() == 1 && track_ends(parts[0].name)) {   // a track piece: end to end (attach_track)
        Pose pose;
        {
            std::scoped_lock lk{g_mu};
            pose = g_pose;
        }
        // joined: the triggers' height (as any snapped piece), and the rotate / pitch / roll buttons' turn since it
        // joined, about the joined end (the piece's own axes there): the player lines it up by hand from there
        static float base[3] = {}, base_h = 0;   // the buttons' adjustment and the triggers' height when it joined
        int end_i = -1;
        if (!attach_track(parts[0].name, parts[0].pos, parts[0].rot, pose, parts[0].pos, parts[0].rot, &end_i)) {
            for (int k = 0; k < 3; ++k) base[k] = e.held.adjust[k];
            base_h = e.held.height;   // (lifted to reach a raised end, it joins there, not that far above it)
            return parts;
        }
        const float extra[3] = {e.held.adjust[0] - base[0], e.held.adjust[1] - base[1], e.held.adjust[2] - base[2]};
        if (extra[0] != 0 || extra[1] != 0 || extra[2] != 0) {
            const PackEnd& me = (*track_ends(parts[0].name))[static_cast<size_t>(end_i)];
            float m[3][3], x[3][3], f[3][3];
            rot_matrix(parts[0].rot, m);
            rot_matrix(extra, x);
            float pivot[3];
            for (int k = 0; k < 3; ++k) pivot[k] = parts[0].pos[k] + m[0][k] * me.point[0] + m[1][k] * me.point[1] + m[2][k] * me.point[2];
            for (int i = 0; i < 3; ++i)   // the extra turn in the piece's own axes: rows x[i] . (m's rows)
                for (int k = 0; k < 3; ++k) f[i][k] = x[i][0] * m[0][k] + x[i][1] * m[1][k] + x[i][2] * m[2][k];
            rows_to_ypr(f, parts[0].rot);
            rot_matrix(parts[0].rot, f);
            for (int k = 0; k < 3; ++k) parts[0].pos[k] = pivot[k] - (f[0][k] * me.point[0] + f[1][k] * me.point[1] + f[2][k] * me.point[2]);
        }
        parts[0].pos[1] += e.held.height - base_h;
        return parts;
    }
    if (e.nodes && parts.size() == 1 && support_piece(parts[0].name)) {   // a support: under a track's road
        attach_support(parts[0].name, parts[0].pos, parts[0].pos, parts[0].rot);
        return parts;
    }
    if (e.nodes && parts.size() == 1 && snappable(parts[0].name) && worldmodels_extent(parts[0].name, ext, ctr)) {
        // a world model: its nodes (level with the other piece; what the triggers have changed since it was picked up or
        // cloned on top: it still goes up and down, and a clone snaps level, as its original), or as it is
        if (snap_to_aimed(parts[0].name, parts[0].rot, parts[0].pos) ||
            attach_box(parts[0].name, parts[0].pos, parts[0].rot, parts[0].pos, parts[0].rot))
            parts[0].pos[1] += e.held.height - e.held.picked;
        return parts;
    }
    if (e.nodes && parts.size() > 1) {   // a group: snap_group
        snap_group(parts, e.held.height - e.held.picked, e.held.adjust);
        return parts;
    }
    if (e.nodes && parts.size() == 1 && snappable(parts[0].name)) {
        float p[3] = {cur.pos[0], cur.pos[1], cur.pos[2]}, yaw = parts[0].rot[0];
        if (attach(parts[0].name, p, &yaw)) {
            std::memcpy(parts[0].pos, p, sizeof p);
            parts[0].pos[1] += e.held.height - e.held.picked;   // level with the other piece, and the triggers' change
            parts[0].rot[0] = yaw;
        }
    }
    return parts;
}

void place_held(const Cursor& cur) {
    Edit& e = g_edit;
    const std::vector<GhostPart> parts = held_now(cur);
    // L10N(max=90): a note at the bottom of the screen when A is pressed to place the held object with the crosshair on nothing
    if (parts.empty()) return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.place_no_ground", "Point the crosshair at the ground to place it"));
    if (world_prop_count() + parts.size() > kBudget)
        // L10N(max=90): a note at the bottom of the screen when the blueprint's object budget is full
        return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.budget_full", "The blueprint has as many objects as it can take"));
    e.last_placed.clear();
    for (size_t i = 0; i < parts.size(); ++i) {
        const int at = world_place_rot(parts[i].name, parts[i].pos, parts[i].rot, e.held.parts[i].solid);
        if (at >= 0) e.last_placed.push_back(at);
    }
    tracef("editor: placed %s (%zu)", card_for(e.held).c_str(), parts.size());
    e.held       = Held{};
    e.placed_at  = GetTickCount();
    e.placed_any = true;
    world_ghosts({});
}

void drop_held() {   // B: a new one goes, an edited one goes back where it was
    Edit& e = g_edit;
    if (e.held.edited)
        for (const Prop& p : e.held.was) world_place_rot(p.name, p.pos, p.rot, p.solid);
    e.held = Held{};
    world_ghosts({});
}

// ---- saving ---------------------------------------------------------------------------------------------------
// The selection as a prefab: positions from its middle, at the lowest prop's height. Named prefab-<date>-<time>, then
// its photo (PHOTO) and its name (the keyboard).
void save_prefab(const std::vector<int>& which) {
    std::vector<Prop> props = world_props(which);
    if (props.empty()) return;
    float mid[3] = {0, 1e9f, 0};
    for (const Prop& p : props) mid[0] += p.pos[0], mid[2] += p.pos[2], mid[1] = std::min(mid[1], p.pos[1]);
    mid[0] /= props.size(), mid[2] /= props.size();
    for (Prop& p : props)
        for (int k = 0; k < 3; ++k) p.pos[k] -= mid[k];
    SYSTEMTIME t;
    GetLocalTime(&t);
    char name[64];
    std::snprintf(name, sizeof name, "prefab-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::string err = prefab_save(name, props);
    if (!err.empty()) {
        logf("editor: couldn't save the prefab: %s", err.c_str());
        // L10N(max=90): a note at the bottom of the screen when saving the selection as a prefab fails
        return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.prefab_save_failed", "The prefab couldn't be saved"));
    }
    logf("editor: saved %zu props as prefab %s", props.size(), name);
    pictures_take("prefabs", name);   // the hub's picture of it: the view as it's saved, until...
    photo_start("prefabs", name);     // ...the photo taken now (PHOTO)
}

// After a prefab's photo: its name, typed (Esc keeps prefab-<date>).
std::atomic<int> g_kb_state{0};   // 1 asking, 2 typed, 3 kept
std::mutex g_kb_mu;
std::string g_kb_text, g_kb_prefab;
void prefab_name_ask(const std::string& name) {
    {
        std::scoped_lock lk{g_kb_mu};
        g_kb_prefab = name;
    }
    g_kb_state = 1;
    // L10N(max=28): the on-screen keyboard's title, in capitals, after a selection is saved as a prefab
    const char* title = FH2_TR(g_api, g_mod, "editor.prefab_name.title", "NAME YOUR PREFAB");
    // L10N(max=90): under the on-screen keyboard's title; PREFABS is the hub's list of prefabs (keep it as the hub's tile says it)
    const char* desc = FH2_TR(g_api, g_mod, "editor.prefab_name.description", "PREFABS in the hub lists it by this name.");
    if (!keyboard_open(title, desc, "", [](void*, bool typed, const char* text) {
            {
                std::scoped_lock lk{g_kb_mu};
                g_kb_text = text ? text : "";
            }
            g_kb_state = typed ? 2 : 3;
        }))
        g_kb_state = 3;
}
void prefab_name_frame() {
    const int st = g_kb_state.load();
    if (st < 2) return;
    g_kb_state = 0;
    std::string typed, from;
    {
        std::scoped_lock lk{g_kb_mu};
        typed = g_kb_text, from = g_kb_prefab;
    }
    if (st != 2) return;
    std::string to;
    for (char c : typed)
        if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') to += c;
    while (!to.empty() && to.back() == ' ') to.pop_back();
    while (!to.empty() && to.front() == ' ') to.erase(0, 1);
    if (to.empty() || to == from) return;
    const std::string dir = eventlab_folder("prefabs");
    if (!MoveFileExA((dir + "\\" + from + ".json").c_str(), (dir + "\\" + to + ".json").c_str(), 0)) {
        // L10N(max=90): a note at the bottom of the screen when the typed prefab name is taken; {name} is the name it keeps (prefab-<date>-<time>)
        ui::toast(fh2_fill(FH2_TR(g_api, g_mod, "editor.toast.prefab_name_taken", "A prefab already has that name; it keeps {name}"), {{"name", from}}));
        return;
    }
    MoveFileExA((dir + "\\" + from + ".swatchbin").c_str(), (dir + "\\" + to + ".swatchbin").c_str(), MOVEFILE_REPLACE_EXISTING);   // its picture
    pictures_rename("prefabs", from, to);
    logf("editor: prefab %s named %s", from.c_str(), to.c_str());
    // L10N(max=90): a note at the bottom of the screen once a prefab is named; {name} is the name typed
    ui::toast(fh2_fill(FH2_TR(g_api, g_mod, "editor.toast.prefab_saved", "Prefab saved: {name}"), {{"name", to}}));
    load_library();
}

void save_layout() {
    std::string name;
    std::string err;
    {
        std::scoped_lock lk{g_layout_mu};
        name = g_layout_name;
        if (name.empty() || name == "untitled") {
            SYSTEMTIME t;
            GetLocalTime(&t);
            char buf[64];
            std::snprintf(buf, sizeof buf, "event-%04d%02d%02d-%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
            name = buf;
        }
        err = layout_save(name);
        if (err.empty()) g_layout_name = name;
    }
    if (!err.empty()) {
        logf("editor: couldn't save the layout: %s", err.c_str());
        g_edit.exit_saving = false;
        // L10N(max=90): a note at the bottom of the screen when saving the blueprint (the layout of objects) fails
        return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.blueprint_save_failed", "The blueprint couldn't be saved"));
    }
    pictures_take("layouts", name);   // the hub's picture of it: the view as it's saved, until...
    photo_start("layouts", name);     // ...the photo taken now (PHOTO)
    logf("editor: saved the layout as %s", name.c_str());
}

// ---- starting and ending --------------------------------------------------------------------------------------
void begin(void* camera) {
    uint8_t* c = static_cast<uint8_t*>(camera);
    Fly& f     = g_fly;
    f          = Fly{};
    for (int i = 0; i < 3; ++i) f.anchor[i] = rd<double>(c, CAM_POS + i * 8);
    const float dx = rd<float>(c, CAM_DIR), dz = rd<float>(c, CAM_DIR + 8);
    f.yaw   = std::atan2(dx, dz);
    f.pitch = -0.45f;
    // behind the car and above it, looking down past it
    f.pos[0] = f.anchor[0] - std::sin(f.yaw) * 10, f.pos[1] = f.anchor[1] + 7, f.pos[2] = f.anchor[2] - std::cos(f.yaw) * 10;
    for (int i = 0; i < 3; ++i) f.pivot[i] = f.anchor[i];
    f.dist = 16;
    Pad p;
    read_pad(&p);
    f.buttons = p.buttons;   // what's held now isn't a press
    if (g_want_view.exchange(false)) {   // the camera only, eased from here to its place behind the car
        g_view_only = true;
        g_written   = false;
        g_cam       = camera;
        g_want      = nullptr;
        g_on        = true;
        logf("editor: on, view only (camera %p)", camera);
        return;
    }
    Edit& e = g_edit;
    e.sel.clear();
    e.held        = Held{};
    e.screen      = Screen::World;
    e.select_mode = false;
    e.placed_any  = false;
    e.exit_saving = false;
    e.last_placed.clear();
    e.hud_key.clear();
    load_library();   // again each time: prefabs saved or dropped in since
    if (route_on_event_page()) {   // EDIT BLUEPRINT: what to put back if it's left without saving
        std::scoped_lock lk{g_layout_mu};
        g_event_props = g_layout;
    }
    if (g_want_item.exchange(false)) {   // the hub's PREFABS: held as it starts
        std::string item;
        {
            std::scoped_lock lk{g_item_mu};
            item = g_item_wanted;
        }
        int c, i;
        if (find_item(item, &c, &i)) e.cat = c, e.item = i;
        hold_item(item);
    }
    g_written = false;
    g_cam     = camera;
    g_want    = nullptr;
    g_on      = true;
    hud_show(true);
    diag_arm(60000);
    logf("editor: on (camera %p)", camera);
    g_photo_only = g_want_photo.exchange(false);
    if (g_photo_only) {
        std::string name;
        {
            std::scoped_lock lk{g_item_mu};
            name = g_photo_for;
        }
        photo_start("layouts", name);
    }
}

void end() {
    if (!g_on.exchange(false)) return;
    if (g_view_only.exchange(false)) {
        g_written = false;
        g_cam     = nullptr;
        g_ended   = true;
        {
            std::scoped_lock lk{g_mu};
            g_pose.valid = false;
        }
        logf("editor: view only off");
        return;
    }
    Edit& e = g_edit;
    if (e.held.on) drop_held();   // an edited object goes back
    e.screen = Screen::World;
    ui::dialog_close();
    env_restore();
    g_written = false;
    g_cam     = nullptr;
    g_ended   = true;
    {
        std::scoped_lock lk{g_mu};
        g_pose.valid = false;
    }
    hud_show(false);
    logf("editor: off");
}

// B with nothing held: leaving asks first.
void ask_exit() {
    if (route_on_event_page()) {   // EDIT BLUEPRINT: back to the event page
        // L10N(max=28): the heading of the dialog B opens in the Blueprint Builder, in capitals
        const char* title = FH2_TR(g_api, g_mod, "editor.exit.title", "EXIT BLUEPRINT BUILDER");
        // L10N(max=200): the dialog's message when the Blueprint Builder was opened from an Event's page (EDIT BLUEPRINT); "it" is that Event
        const char* message = FH2_TR(g_api, g_mod, "editor.exit_event.message", "Do you want to save your Event's objects before you go back to it?");
        // L10N(max=24): a button of the exit dialog, in capitals
        const char* save = FH2_TR(g_api, g_mod, "editor.exit.save", "SAVE AND EXIT");
        // L10N(max=24): a button of the exit dialog, in capitals
        const char* discard = FH2_TR(g_api, g_mod, "editor.exit.discard", "EXIT WITHOUT SAVING");
        ui::dialog_open(title, message, {save, discard}, [](int c) {
                            if (c == 0) {
                                std::string err, name;
                                {
                                    std::scoped_lock lk{g_layout_mu};
                                    name = g_layout_name;
                                    err  = layout_save(name);
                                }
                                // L10N(max=90): a note at the bottom of the screen when saving an Event's objects (SAVE AND EXIT) fails
                                if (!err.empty()) return ui::toast(FH2_TR(g_api, g_mod, "editor.toast.event_save_failed", "The Event's objects couldn't be saved"));
                                logf("editor: the event's objects saved (%s)", name.c_str());
                            } else {
                                world_restore(g_event_props);
                            }
                            end();
                        });
        return;
    }
    if (route_is_on()) {   // FH5: back to the route being driven
        // L10N(max=28): the heading of the dialog B opens in the Blueprint Builder while a route is being made, in capitals
        const char* title = FH2_TR(g_api, g_mod, "editor.resume_route.title", "RESUME ROUTE");
        // L10N(max=200): the message of the RESUME ROUTE dialog: YES goes back to driving the route being made
        const char* message = FH2_TR(g_api, g_mod, "editor.resume_route.message", "Are you ready to continue creating your custom route?");
        // L10N(max=24): a button of the RESUME ROUTE dialog, in capitals
        const char* yes = FH2_TR(g_api, g_mod, "editor.resume_route.yes", "YES");
        // L10N(max=24): a button of the RESUME ROUTE dialog, in capitals
        const char* no = FH2_TR(g_api, g_mod, "editor.resume_route.no", "NO");
        ui::dialog_open(title, message, {yes, no}, [](int c) {
            if (c == 0) end();
        });
        return;
    }
    // L10N(max=28): the heading of the dialog B opens in the Blueprint Builder, in capitals
    const char* title = FH2_TR(g_api, g_mod, "editor.exit.title", "EXIT BLUEPRINT BUILDER");
    // L10N(max=200): the exit dialog's message; MY EVENTS is the hub's list of saved blueprints (keep it as the hub's tile says it)
    const char* message = FH2_TR(g_api, g_mod, "editor.exit.message", "Do you want to save your blueprint before you leave? MY EVENTS in the hub lists it.");
    // L10N(max=24): a button of the exit dialog, in capitals
    const char* save = FH2_TR(g_api, g_mod, "editor.exit.save", "SAVE AND EXIT");
    // L10N(max=24): a button of the exit dialog, in capitals
    const char* discard = FH2_TR(g_api, g_mod, "editor.exit.discard", "EXIT WITHOUT SAVING");
    ui::dialog_open(title, message, {save, discard}, [](int c) {
                        if (c == 1) world_unload_all(), end();   // discarded: what was placed goes
                        if (c == 0) {
                            g_edit.exit_saving = true;
                            save_layout();
                        }
                    });
}

// ---- MORE OPTIONS ---------------------------------------------------------------------------------------------
// The rows' descriptions, beside the list (looked up as they're shown, so they're in the game's language).
const char* opt_desc(int row) {
    switch (row) {
        // L10N(max=300): MORE OPTIONS' description of STEP ROTATION, under the list
        case 0: return FH2_TR(g_api, g_mod, "opt.StepRotation.description",
                              "Step Rotation allows objects to be rotated in fixed increments, such as 45\xC2\xB0 or 90\xC2\xB0, depending on the value you choose as "
                              "the Step Amount.");
        // L10N(max=300): MORE OPTIONS' description of STEP AMOUNT (DEGREES), under the list
        case 1: return FH2_TR(g_api, g_mod, "opt.StepAmount.description", "The angle Step Rotation turns an object by with each press.");
        // L10N(max=300): MORE OPTIONS' description of CAMERA MODE, under the list
        case 2: return FH2_TR(g_api, g_mod, "opt.CameraMode.description",
                              "Choose how to control the camera in Blueprint Builder. In Orbit Cam mode you can move the anchor-point around which the camera "
                              "rotates, whereas in Free Cam mode you control the camera directly in first-person.");
        // L10N(max=300): MORE OPTIONS' description of CAMERA SPEED, under the list; Slow, Fast and Turbo are its choices
        case 3: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.description",
                              "Choose how fast the camera moves and rotates in Blueprint Builder. This also affects how quickly objects rotate. Try using Slow speed "
                              "for greater precision when placing objects, and Fast speed for travelling over large distances. Turbo flies much faster "
                              "still, for big builds, with objects rotating as at Fast.");
        // L10N(max=300): MORE OPTIONS' description of ATTACHMENT NODES, under the list; Off is its choice
        case 4: return FH2_TR(g_api, g_mod, "opt.AttachmentNodes.description",
                              "Some objects have attachment nodes which automatically snap together when moved close to one another. Turn this Off if you want to "
                              "disable the automatic snapping behaviour.");
        // L10N(max=300): MORE OPTIONS' description of TIME OF DAY, under the list
        case 5: return FH2_TR(g_api, g_mod, "opt.TimeOfDay.description", "Select a time of day to preview within the Blueprint Builder.");
        // L10N(max=300): MORE OPTIONS' description of WEATHER, under the list
        case 6: return FH2_TR(g_api, g_mod, "opt.Weather.description", "Select a weather to preview within the Blueprint Builder.");
        // L10N(max=300): MORE OPTIONS' description of SMASHABLE OBJECTS, under the list; X is the pad's button
        case 7: return FH2_TR(g_api, g_mod, "opt.SmashableObjects.description",
                              "Choose whether the objects you add from the Blueprint Builder Library can be knocked over and smashed by cars. Press X while "
                              "holding an object to change it for that object. Parts of the world (roads, ramps, buildings) can't be smashed.");
    }
    return "";
}
// The rows' labels, in capitals.
const char* opt_label(int row) {
    switch (row) {
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals
        case 0: return FH2_TR(g_api, g_mod, "opt.StepRotation.label", "STEP ROTATION");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals: the angle STEP ROTATION turns by
        case 1: return FH2_TR(g_api, g_mod, "opt.StepAmount.label", "STEP AMOUNT (DEGREES)");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals
        case 2: return FH2_TR(g_api, g_mod, "opt.CameraMode.label", "CAMERA MODE");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals
        case 3: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.label", "CAMERA SPEED");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals: objects' snapping points
        case 4: return FH2_TR(g_api, g_mod, "opt.AttachmentNodes.label", "ATTACHMENT NODES");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals
        case 5: return FH2_TR(g_api, g_mod, "opt.TimeOfDay.label", "TIME OF DAY");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals
        case 6: return FH2_TR(g_api, g_mod, "opt.Weather.label", "WEATHER");
        // L10N(max=30): a row of the Blueprint Builder's MORE OPTIONS, in capitals: whether new objects can be smashed by cars
        case 7: return FH2_TR(g_api, g_mod, "opt.SmashableObjects.label", "SMASHABLE OBJECTS");
    }
    return "";
}
// CAMERA MODE's value, also the camera shown top left
const char* cam_name(bool orbit) {
    // L10N(choice): CAMERA MODE's value in MORE OPTIONS and the camera's name top left, in capitals: the camera turns round a point
    if (orbit) return FH2_TR(g_api, g_mod, "opt.CameraMode.choice.OrbitCam", "ORBIT CAM");
    // L10N(choice): CAMERA MODE's value in MORE OPTIONS and the camera's name top left, in capitals: the camera flies freely
    return FH2_TR(g_api, g_mod, "opt.CameraMode.choice.FreeCam", "FREE CAM");
}
std::string opt_value(int row) {
    const Edit& e = g_edit;
    switch (row) {
        // L10N(choice): STEP ROTATION's value in MORE OPTIONS, in capitals
        case 0: return e.step_rot ? FH2_TR(g_api, g_mod, "opt.StepRotation.choice.On", "ON")
                                  // L10N(choice): STEP ROTATION's value in MORE OPTIONS, in capitals
                                  : FH2_TR(g_api, g_mod, "opt.StepRotation.choice.Off", "OFF");
        case 1: return std::to_string(e.step);
        case 2: return cam_name(g_orbit.load());
        case 3:
            switch (e.speed) {
                // L10N(choice): CAMERA SPEED's value in MORE OPTIONS, in capitals
                case 0: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.choice.Slow", "SLOW");
                // L10N(choice): CAMERA SPEED's value in MORE OPTIONS, in capitals
                case 1: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.choice.Medium", "MEDIUM");
                // L10N(choice): CAMERA SPEED's value in MORE OPTIONS, in capitals
                case 2: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.choice.Fast", "FAST");
                // L10N(choice): CAMERA SPEED's value in MORE OPTIONS, in capitals: faster than FAST
                default: return FH2_TR(g_api, g_mod, "opt.CameraSpeed.choice.Turbo", "TURBO");
            }
        // L10N(choice): ATTACHMENT NODES' value in MORE OPTIONS, in capitals
        case 4: return e.nodes ? FH2_TR(g_api, g_mod, "opt.AttachmentNodes.choice.On", "ON")
                               // L10N(choice): ATTACHMENT NODES' value in MORE OPTIONS, in capitals
                               : FH2_TR(g_api, g_mod, "opt.AttachmentNodes.choice.Off", "OFF");
        case 5: {
            std::string s = env_tod_name(e.tod);   // translated, in capitals already (env.cpp)
            return s;
        }
        case 6: {
            std::string s = env_weather_name(e.weather);   // translated, in capitals already (env.cpp)
            return s;
        }
        // L10N(choice): SMASHABLE OBJECTS' value in MORE OPTIONS, in capitals
        case 7: return e.smash_new ? FH2_TR(g_api, g_mod, "opt.SmashableObjects.choice.On", "ON")
                                   // L10N(choice): SMASHABLE OBJECTS' value in MORE OPTIONS, in capitals
                                   : FH2_TR(g_api, g_mod, "opt.SmashableObjects.choice.Off", "OFF");
    }
    return "";
}
void set_orbit(bool on);
void options_change(int row, int dir) {
    Edit& e = g_edit;
    switch (row) {
        case 0: e.step_rot = !e.step_rot; break;
        case 1: e.step = std::clamp(e.step + dir * 5, 5, 90); break;
        case 2: set_orbit(!g_orbit.load()); break;
        case 3: e.speed = std::clamp(e.speed + dir, 0, 3); break;
        case 4: e.nodes = !e.nodes; break;
        case 5:
            e.tod = (e.tod + kTodChoices + dir) % kTodChoices;
            env_preview(e.tod, e.weather);
            break;
        case 6:
            e.weather = (e.weather + kWeatherChoices + dir) % kWeatherChoices;
            env_preview(e.tod, e.weather);
            break;
        case 7: e.smash_new = !e.smash_new; break;
    }
}
void options_frame(uint16_t press) {
    Edit& e = g_edit;
    // the mouse (kbm.cpp): the row under the cursor is chosen; a click on its value's left or right half changes it
    if (const KbmPointer m = kbm_pointer(); m.shown && (m.moved || m.click) && e.screen == Screen::Options) {
        int side    = 0;
        const int r = ui::list_row_at(m.x, m.y, &side);
        if (r >= 0 && r != e.opt_row) e.opt_row = r, play_sound(Sound::Move);
        if (r >= 0 && m.click && side) kbm_press(side < 0 ? kLeft : kRight);
    }
    if (press & (kUp | kDown)) play_sound(Sound::Move);   // the game's menu sounds: a row move, a value's change, B
    if (press & kUp) e.opt_row = ui::menu_step(e.opt_row, ui::kListRows, -1);
    if (press & kDown) e.opt_row = ui::menu_step(e.opt_row, ui::kListRows, 1);
    if (press & (kLeft | kRight)) options_change(e.opt_row, (press & kRight) ? 1 : -1), play_sound(Sound::Scroll);
    if (press & (kB | kView)) e.screen = Screen::World, play_sound(Sound::Back);
    ui::set_n(ui::nList, e.screen == Screen::Options ? 1.f : 0.f);
    ui::set_b(ui::bList, e.screen == Screen::Options);
    for (int i = 0; i < ui::kListRows; ++i) ui::set_t(ui::list_val_t(i), opt_value(i));
    // L10N(max=28): the heading of the Blueprint Builder's options (View), in capitals
    ui::set_t(ui::tListTitle, FH2_TR(g_api, g_mod, "editor.options.title", "MORE OPTIONS"));
    for (int i = 0; i < ui::kListRows; ++i) ui::set_t(ui::list_lab_t(i), opt_label(i)), ui::set_n(ui::list_row_n(i), 1);
    ui::set_t(ui::tListDesc, opt_desc(e.opt_row));
    ui::rows_focus(ui::kGroupList, e.opt_row);
    ui::set_help({ui::hBack});
}

// ---- the library ----------------------------------------------------------------------------------------------
void library_frame(uint16_t press, uint16_t held) {
    Edit& e = g_edit;
    if (e.cats.empty()) {
        // L10N(max=90): a note at the bottom of the screen when the library (Menu) has no objects for this map
        ui::toast(FH2_TR(g_api, g_mod, "lib.toast.empty", "Nothing to place on this map yet"));
        e.screen = Screen::World;
        return;
    }
    // d-pad or the left stick through the items, held to go faster (after 0.4 s, 12 a second)
    static DWORD held_since = 0, last_step = 0;
    const DWORD now = GetTickCount();
    Pad p;
    read_pad(&p);
    uint16_t lr = held & (kLeft | kRight);
    if (!lr && axis(p.lx) > 0.5f) lr = kRight;
    if (!lr && axis(p.lx) < -0.5f) lr = kLeft;
    static uint16_t lr_was = 0;
    uint16_t step = (lr & ~lr_was) & (kLeft | kRight);
    if (!lr || step) held_since = now, last_step = now;
    else if (now - held_since > 400 && now - last_step > 80) step = lr, last_step = now;
    lr_was = lr;
    const int ncat = static_cast<int>(e.cats.size());
    // the game's menu sounds (sounds.cpp): a tab change, a step along the row (not at its ends), A, B
    const int cat_was = e.cat, item_was = e.item;
    // the mouse (kbm.cpp; canvas.cpp's library() has the places): a click on a tab goes to it (LB and RB too), on a tile
    // chooses it, and on the chosen one takes it (A). (The row slides to the chosen tile, so the cursor going over
    // the tiles doesn't choose them: they'd run along under it.)
    if (const KbmPointer m = kbm_pointer(); m.shown && m.click) {
        if (m.y >= 698 && m.y <= 748 && m.x >= 60) {   // the tab bar: LB (96), the 4 tabs (230 and a 2 line), RB
            const float x = m.x - 60;
            int to        = e.cat;
            if (x < 96) to = e.cat - 1;
            else if (x < 98 + 4 * 232) to = e.cat - 1 + static_cast<int>((x - 98) / 232);
            else if (x < 98 + 4 * 232 + 96) to = e.cat + 1;
            if (x < 96 || x >= 98 + 4 * 232) to = (to + ncat) % ncat;   // LB and RB go round, as the buttons
            if (to >= 0 && to < ncat && to != e.cat) e.cat = to, e.item = 0;
        } else if (m.y >= 760 && m.y <= 956 && m.x >= 60) {   // the tiles: slot s at 60 + (s - 1) * 226, 220 wide
            const int slot = 1 + static_cast<int>((m.x - 60) / 226);
            const int k    = e.item - 2 + slot;
            const int nk   = static_cast<int>(e.cats[static_cast<size_t>(e.cat)].items.size());
            if (slot >= 1 && slot <= 8 && m.x - 60 - (slot - 1) * 226 <= 220 && k >= 0 && k < nk) {
                if (k == e.item) kbm_press(kA);
                else e.item = k;
            }
        }
    }
    if (press & kRB) e.cat = (e.cat + 1) % ncat, e.item = 0;
    if (press & kLB) e.cat = (e.cat + ncat - 1) % ncat, e.item = 0;
    const int n = static_cast<int>(e.cats[static_cast<size_t>(e.cat)].items.size());
    if (step & kRight) e.item = std::min(n - 1, e.item + 1);
    if (step & kLeft) e.item = std::max(0, e.item - 1);
    if (e.cat != cat_was) play_sound(Sound::Tab);
    else if (e.item != item_was) play_sound(Sound::Scroll);
    const std::vector<std::string>& items = e.cats[static_cast<size_t>(e.cat)].items;
    if (press & kA) {
        if (hold_item(items[static_cast<size_t>(e.item)])) {
            play_sound(Sound::Select);
            e.screen      = Screen::World;
            e.select_mode = false;   // FH5: holding is creation mode
        }
    }
    if (press & (kB | kStart)) {
        play_sound(Sound::Back);
        e.screen = Screen::World;
    }
    // drawing
    for (int i = 0; i < 4; ++i) {
        const int c = e.cat - 1 + i;
        ui::set_t(ui::tTab0 + i, c >= 0 && c < ncat ? e.cats[static_cast<size_t>(c)].name : "");
    }
    // the row, as FH2's tile rows: the chosen item on the second tile (slot 2; slot 0 is off the left end), empty
    // slots faint; a step slides the whole row a tile (from where it was, easing in over 0.25 s, quartic out)
    static int was_item = -1, was_cat = -1;
    static float slide_from = 0.f;
    static DWORD slide_at = 0;
    const DWORD t_now = GetTickCount();
    auto slide_now = [&] {
        const float t = std::min(1.f, static_cast<float>(t_now - slide_at) / 250.f);
        return slide_from * std::pow(1.f - t, 4.f);
    };
    if (e.cat == was_cat && e.item != was_item && was_item >= 0)
        slide_from = std::clamp(slide_now() + 226.f * static_cast<float>(e.item - was_item), -452.f, 452.f), slide_at = t_now;
    else if (e.cat != was_cat)
        slide_from = 0.f;
    was_item = e.item, was_cat = e.cat;
    const float slide = slide_now();
    ui::set_n(ui::nLibSlide, std::round(slide * 2.f) / 2.f);
    // the two tiles off the ends: shown while sliding; between slides drawn all but unseen, not hidden (at 0 the game
    // doesn't draw them, so their pictures weren't loaded yet as they slid in: two blank tiles for the slide's length)
    ui::set_n(ui::nLibEdge, std::fabs(slide) > 0.5f ? 1.f : 0.004f);
    for (int i = 0; i < ui::kTiles; ++i) {
        const int k = e.item - 2 + i;
        const bool have = k >= 0 && k < n;
        {   // the game's text trimming draws a cut name below its tile: cut here instead, to what fits a tile's two lines
            std::string nm = have ? library_name(items[static_cast<size_t>(k)]) : "";
            nm = text_cut(nm, 44);
            ui::set_t(ui::tile_t(i), nm);
        }
        ui::set_n(ui::nTileOp0 + i, have ? 1.f : 0.35f);
        // its picture (rendered from the prop's model: art.cpp), or its name alone
        std::string atlas;
        int col = 0, row = 0;
        bool pic = have && art_prop_cell(items[static_cast<size_t>(k)], &atlas, &col, &row);
        if (have && !pic && is_prefab(items[static_cast<size_t>(k)]))   // a prefab: its photo (pictures.cpp's sheet)
            pic = pictures_prefab_cell(items[static_cast<size_t>(k)].substr(std::strlen(kPrefab)), &atlas, &col, &row);
        if (pic) {
            ui::set_t(ui::tTilePic0 + i, atlas);
            ui::set_n(ui::nTileCellX0 + i, -col * kCellW * ui::kTilePicScale);
            ui::set_n(ui::nTileCellY0 + i, -row * kCellH * ui::kTilePicScale);
        }
        ui::set_n(ui::nTilePic0 + i, pic ? 1.f : 0.f);
        ui::set_n(ui::nTileName0 + i, pic ? 0.f : 1.f);
    }
    const std::string tag = text_upper(library_name(items[static_cast<size_t>(e.item)]));
    ui::set_t(ui::tTag, tag);
    ui::set_t(ui::tLibCount, std::to_string(e.item + 1) + " / " + std::to_string(n));
    ui::set_n(ui::nLib, e.screen == Screen::Library ? 1.f : 0.f);
    ui::set_help({ui::hSelect, ui::hBack});
}

// ---- the world: what the buttons do ---------------------------------------------------------------------------
bool selected(int i) { return std::find(g_edit.sel.begin(), g_edit.sel.end(), i) != g_edit.sel.end(); }

// The objects the crosshair's object stands for: the selection, if it's one of them; else itself.
std::vector<int> group_at(int hover) {
    if (hover >= 0 && selected(hover) && g_edit.sel.size() > 1) return g_edit.sel;
    return {hover};
}

void world_frame(uint16_t press, uint16_t held, float dt) {
    Edit& e = g_edit;
    Cursor cur;
    {
        std::scoped_lock lk{g_mu};
        cur = g_cursor;
    }
    // a copy of the game's own object under the crosshair (Y with none of ours there), once worldmodels.cpp has it
    {
        std::string name, note;
        if (worldmodels_take_pick(&name, &note)) {
            if (!name.empty()) {
                load_library();
                hold_item(name);
                e.select_mode = false;
            } else {
                ui::toast(note, 3000);
            }
        }
    }
    if (press & kL3) set_orbit(!g_orbit.load());
    if (press & kView) {
        play_sound(Sound::Open);
        e.screen = Screen::Options;
        return;
    }
    if (e.held.on) {
        Held& h          = e.held;
        const float rate = 90.f * kSpeeds[e.speed];   // degrees a second
        const bool single = h.parts.size() == 1;
        auto turn = [&](int k, uint16_t minus, uint16_t plus) {
            if (e.step_rot) {
                const float d = (press & plus ? 1.f : 0.f) - (press & minus ? 1.f : 0.f);
                h.turn[k] = wrap360(h.turn[k] + d * static_cast<float>(e.step)), h.adjust[k] += d * static_cast<float>(e.step);
            } else {
                const float d = (held & plus ? 1.f : 0.f) - (held & minus ? 1.f : 0.f);
                h.turn[k] = wrap360(h.turn[k] + d * rate * dt), h.adjust[k] += d * rate * dt;
            }
        };
        turn(0, kLeft, kRight);
        turn(1, kDown, kUp), turn(2, kLB, kRB);   // a group pitches and rolls as one (held_parts_at)
        if (press & kR3) {   // straight: one object facing the view's way, a group as it was
            h.turn[0] = single ? wrap360(view_yaw_deg() - h.parts[0].rot[0]) : 0.f;
            h.turn[1] = h.turn[2] = 0, h.height = 0, h.picked = 0;
            h.adjust[0] = h.adjust[1] = h.adjust[2] = 0;
        }
        if (press & kA) place_held(cur);
        else if (press & kX) toggle_smash(e.held);
        else if (press & kB) drop_held();
        else if (press & kStart) e.screen = Screen::Library, play_sound(Sound::Open);
        return;
    }
    if (press & kStart) {
        play_sound(Sound::Open);
        e.screen = Screen::Library;
        return;
    }
    if (press & kR3) {
        e.select_mode = !e.select_mode;
        return;
    }
    if (press & kB) return ask_exit();
    if (!e.select_mode) {
        if (cur.hover >= 0 && (press & kA)) hold_props(group_at(cur.hover), true, cur.hit ? cur.pos[1] : -1e9f);
        else if (cur.hover >= 0 && (press & kX)) {
            world_delete(group_at(cur.hover));
            e.sel.clear();
            e.last_placed.clear();
        } else if (press & kY) {
            if (cur.hover >= 0) hold_props(group_at(cur.hover), false, cur.hit ? cur.pos[1] : -1e9f);
            else if (cur.hit) worldmodels_pick_at(cur.pos);   // the game's own object there, copied
        }
        return;
    }
    // selection mode
    const DWORD now = GetTickCount();
    if (press & kA) e.a_down = true, e.a_down_at = now, e.sphere = 0;
    if (e.a_down && (held & kA) && now - e.a_down_at > 350) e.sphere = std::min(40.f, e.sphere + dt * 8.f * kSpeeds[e.speed] + 0.05f);
    if (e.a_down && !(held & kA)) {
        e.a_down = false;
        if (e.sphere > 0.2f && cur.hit) {   // everything in the sphere
            const auto poses = world_poses();
            int added = 0;
            for (size_t i = 0; i < poses.size() && e.sel.size() < kMaxSelected; ++i) {
                float d2 = 0;
                for (int k = 0; k < 3; ++k) d2 += (poses[i].pos[k] - cur.pos[k]) * (poses[i].pos[k] - cur.pos[k]);
                if (d2 <= e.sphere * e.sphere && !selected(static_cast<int>(i))) e.sel.push_back(static_cast<int>(i)), ++added;
            }
            tracef("editor: sphere selection of %.1f m added %d", e.sphere, added);
        } else if (cur.hover >= 0 && !selected(cur.hover)) {
            if (e.sel.size() < kMaxSelected) e.sel.push_back(cur.hover);
            // L10N(max=90): a note at the bottom of the screen when the selection is full and A tries to add another object
            else ui::toast(FH2_TR(g_api, g_mod, "editor.toast.selection_full", "That's the most props a selection can have"));
        } else if (cur.hover >= 0) {   // one of the selection: the whole selection picked up, to move (A puts it down, B back)
            const std::vector<int> which = e.sel;
            e.sphere      = 0;
            e.select_mode = false;   // holding is creation mode (FH5)
            hold_props(which, true, cur.hit ? cur.pos[1] : -1e9f);
            tracef("editor: the selection (%zu) picked up to move", which.size());
            return;
        }
        e.sphere = 0;
    }
    if ((press & kX) && cur.hover >= 0) e.sel.erase(std::remove(e.sel.begin(), e.sel.end(), cur.hover), e.sel.end());
    if ((press & kY) && !e.sel.empty()) save_prefab(e.sel);
}

// ---- the screen ------------------------------------------------------------------------------------------------
// Where a point in the world is on the 1920 x 1080 HUD page, or false behind the camera. The game's field of view
// is taken as the vertical one ([Editor] FovAxis=h for the horizontal).
bool project(const Pose& p, float fov, const float w[3], float* sx, float* sy) {
    const float r[3] = {w[0] - p.pos[0], w[1] - p.pos[1], w[2] - p.pos[2]};
    const float z    = r[0] * p.fwd[0] + r[1] * p.fwd[1] + r[2] * p.fwd[2];
    if (z < 0.5f || !(fov > 0.01f)) return false;
    const float x = (r[0] * p.right[0] + r[1] * p.right[1] + r[2] * p.right[2]) / z;
    const float y = (r[0] * p.up[0] + r[1] * p.up[1] + r[2] * p.up[2]) / z;
    static const bool horizontal = ini_string("Editor", "FovAxis", "v") == "h";
    const float scale = (horizontal ? 960.f : 540.f) / std::tan(fov * 0.5f);
    *sx = 960 + x * scale, *sy = 540 - y * scale;
    return *sx > -50 && *sx < 1970 && *sy > -50 && *sy < 1130;
}

// An object's box (its world model's, or one round its radius) as its outline on screen: the box's edges cut where they
// pass behind the camera, projected, their convex hull, cut to a little past the screen. Empty when it's all behind.
using Pt = std::pair<float, float>;
std::vector<Pt> screen_hull(const Pose& p, float fov, const PropPose& pp) {
    float half[3], centre[3];
    if (!worldmodels_extent(pp.name, half, centre)) {
        const float rr = std::clamp(world_prop_radius(pp.name), 0.3f, 12.f);
        half[0] = half[2] = rr * 0.75f, half[1] = rr * 0.75f, centre[0] = centre[2] = 0, centre[1] = rr * 0.75f;
    }
    float rows[3][3];
    rot_matrix(pp.rot, rows);
    float cam[8][3];   // the corners from the camera: right, up, ahead
    for (int c = 0; c < 8; ++c) {
        float w[3];
        for (int k = 0; k < 3; ++k) {
            w[k] = pp.pos[k] - p.pos[k];
            for (int a = 0; a < 3; ++a) w[k] += rows[a][k] * (centre[a] + half[a] * ((c >> a) & 1 ? 1.f : -1.f));
        }
        cam[c][0] = w[0] * p.right[0] + w[1] * p.right[1] + w[2] * p.right[2];
        cam[c][1] = w[0] * p.up[0] + w[1] * p.up[1] + w[2] * p.up[2];
        cam[c][2] = w[0] * p.fwd[0] + w[1] * p.fwd[1] + w[2] * p.fwd[2];
    }
    static const bool horizontal = ini_string("Editor", "FovAxis", "v") == "h";
    const float scale = (horizontal ? 960.f : 540.f) / std::tan(fov * 0.5f);
    constexpr float kNear = 0.3f;
    std::vector<Pt> pts;
    auto put = [&](const float* v) { pts.emplace_back(960 + v[0] / v[2] * scale, 540 - v[1] / v[2] * scale); };
    for (int c = 0; c < 8; ++c) {
        if (cam[c][2] >= kNear) put(cam[c]);
        for (int a = 0; a < 3; ++a) {   // each edge once, from its corner with that bit clear
            const int d = c | (1 << a);
            if (d == c || (cam[c][2] >= kNear) == (cam[d][2] >= kNear)) continue;
            const float t = (kNear - cam[c][2]) / (cam[d][2] - cam[c][2]);
            float v[3];
            for (int k = 0; k < 3; ++k) v[k] = cam[c][k] + (cam[d][k] - cam[c][k]) * t;
            put(v);
        }
    }
    if (pts.size() < 3) return {};
    std::sort(pts.begin(), pts.end());
    std::vector<Pt> h(2 * pts.size());
    size_t k = 0;
    auto cross = [](const Pt& o, const Pt& a, const Pt& b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, lo = k + 1; i-- > 0;) {
        while (k >= lo && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k > 0 ? k - 1 : 0);
    // cut to a box a little past the screen, so the bars and triangles stay a sensible size
    const float lim[4] = {-300, -300, 2220, 1380};
    for (int side = 0; side < 4 && h.size() >= 3; ++side) {
        auto in = [&](const Pt& q) {
            const float v = side % 2 ? q.second : q.first;
            return side < 2 ? v >= lim[side] : v <= lim[side];
        };
        std::vector<Pt> out;
        for (size_t i = 0; i < h.size(); ++i) {
            const Pt& a = h[i];
            const Pt& b = h[(i + 1) % h.size()];
            if (in(a)) out.push_back(a);
            if (in(a) != in(b)) {
                const float av = side % 2 ? a.second : a.first, bv = side % 2 ? b.second : b.first;
                const float t  = (lim[side] - av) / (bv - av);
                out.emplace_back(a.first + (b.first - a.first) * t, a.second + (b.second - a.second) * t);
            }
        }
        h = std::move(out);
    }
    if (h.size() < 3) return {};
    return h;
}

// One of the outlines' triangles: the corner (0,0) (100,0) (0,100) onto a, b, c as turn, stretch, turn (the 2 x 2
// matrix's singular value decomposition) and a move.
void hi_tri(int t, const Pt& a, const Pt& b, const Pt& c) {
    const int n     = ui::hi_tri_n(t);
    const float m00 = b.first - a.first, m01 = c.first - a.first, m10 = b.second - a.second, m11 = c.second - a.second;
    const float E = (m00 + m11) / 2, F = (m00 - m11) / 2, G = (m10 + m01) / 2, H = (m10 - m01) / 2;
    const float Q = std::hypot(E, H), R = std::hypot(F, G);
    const float a1 = std::atan2(G, F), a2 = std::atan2(H, E);
    ui::set_n(n, (a2 - a1) / 2 * 57.29578f), ui::set_n_fine(n + 1, (Q + R) / 100), ui::set_n_fine(n + 2, (Q - R) / 100), ui::set_n(n + 3, (a2 + a1) / 2 * 57.29578f);
    ui::set_n(n + 4, a.first), ui::set_n(n + 5, a.second);
}
// One of the outlines' bars, from a to b (a bar's half width past each end, so the corners meet).
void hi_edge(int e, const Pt& a, const Pt& b) {
    const int n     = ui::hi_edge_n(e);
    const float len = std::hypot(b.first - a.first, b.second - a.second);
    if (len < 0.5f) return ui::set_n(n + 2, 0);
    const float ux = (b.first - a.first) / len, uy = (b.second - a.second) / len;
    ui::set_n(n, a.first - ux * 1.5f), ui::set_n(n + 1, a.second - uy * 1.5f), ui::set_n(n + 2, len + 3);
    ui::set_n(n + 3, std::atan2(uy, ux) * 57.29578f);
}

// The Blueprint Builder's HUD, each frame (only what changed reaches the game).
void draw(const Pose& pose) {
    Edit& e = g_edit;
    Cursor cur;
    {
        std::scoped_lock lk{g_mu};
        cur = g_cursor;
    }
    const bool world = e.screen == Screen::World && !ui::dialog_is_open();
    ui::set_n(ui::nTop, 1);
    ui::set_n(ui::nCross, world || e.screen == Screen::Library ? 1.f : 0.f);
    // L10N(max=20): the Blueprint Builder's mode, top left in large capitals: picking objects to group (R3 changes it)
    if (e.select_mode) ui::set_t(ui::tMode, FH2_TR(g_api, g_mod, "editor.mode.selection", "SELECTION MODE"));
    // L10N(max=20): the Blueprint Builder's mode, top left in large capitals: placing and editing objects (R3 changes it)
    else ui::set_t(ui::tMode, FH2_TR(g_api, g_mod, "editor.mode.creation", "CREATION MODE"));
    ui::set_t(ui::tCam, cam_name(g_orbit.load()));
    ui::set_shown(ui::nOrbit, ui::nNoOrbit, g_orbit.load());
    ui::set_shown(ui::nSelect, ui::nNoSelect, e.select_mode);
    const size_t props = world_prop_count();
    const float share  = std::min(1.f, static_cast<float>(props) / static_cast<float>(kBudget));
    ui::set_n(ui::nObjBar, share);
    ui::set_t(ui::tObjPct, std::to_string(static_cast<int>(std::lround(share * 100))) + "%");
    ui::set_t(ui::tSel, std::to_string(e.sel.size()) + "/" + std::to_string(kMaxSelected));
    ui::set_n(ui::nCard, e.held.on ? 1.f : 0.f);
    if (e.held.on) ui::set_t(ui::tCard, card_for(e.held)), ui::set_t(ui::tCardSmash, smash_text(e.held));
    {   // the card's picture: the library tile's (a prefab's photo, a prop's or model's picture)
        std::string sheet;
        int col = 0, row = 0;
        bool pic = false;
        if (e.held.on && e.screen != Screen::Library) {
            const std::string& it = e.held.item;
            if (!it.empty() && is_prefab(it)) pic = pictures_prefab_cell(it.substr(std::strlen(kPrefab)), &sheet, &col, &row);
            else if (e.held.parts.size() == 1) pic = art_prop_cell(e.held.parts[0].name, &sheet, &col, &row);
        }
        if (pic) {
            ui::set_t(ui::tCardPic, sheet);
            ui::set_n(ui::nCardCellX, -col * kCellW * ui::kTilePicScale), ui::set_n(ui::nCardCellY, -row * kCellH * ui::kTilePicScale);
        }
        ui::set_n(ui::nCardPic, pic ? 1.f : 0.f);
    }
    const bool hover = cur.hover >= 0 && !e.held.on;
    ui::set_shown(ui::nHand, ui::nNoHand, hover);
    {   // its name under the crosshair, so it's clear which one A, X or Y takes
        std::string name;
        if (hover) {
            const auto poses = world_poses();
            if (static_cast<size_t>(cur.hover) < poses.size()) name = library_name(poses[static_cast<size_t>(cur.hover)].name);
        }
        ui::set_t(ui::tHover, name);
        ui::set_n(ui::nHover, name.empty() ? 0.f : 1.f);
    }
    // the selection's markers
    const auto poses = world_poses();
    const float fov  = g_last_fov.load();
    {   // the hovered object's box on screen: its 8 corners projected, their extent
        float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
        if (hover && static_cast<size_t>(cur.hover) < poses.size()) {
            const PropPose& pp = poses[static_cast<size_t>(cur.hover)];
            float half[3], centre[3];
            if (!worldmodels_extent(pp.name, half, centre)) {
                const float rr = std::clamp(world_prop_radius(pp.name), 0.3f, 12.f);
                half[0] = half[2] = rr * 0.75f, half[1] = rr * 0.75f, centre[0] = centre[2] = 0, centre[1] = rr * 0.75f;
            }
            float rows[3][3];
            rot_matrix(pp.rot, rows);
            for (int c = 0; c < 8; ++c) {
                float w[3];
                for (int k = 0; k < 3; ++k) {
                    w[k] = pp.pos[k];
                    for (int a = 0; a < 3; ++a) w[k] += rows[a][k] * (centre[a] + half[a] * ((c >> a) & 1 ? 1.f : -1.f));
                }
                float sx, sy;
                if (!project(pose, fov, w, &sx, &sy)) continue;
                l = std::min(l, sx), r = std::max(r, sx), t = std::min(t, sy), b = std::max(b, sy);
            }
        }
        if (r < l) l = r = t = b = -200;
        l = std::clamp(l, -200.f, 2120.f), r = std::clamp(r, -200.f, 2120.f), t = std::clamp(t, -200.f, 1280.f), b = std::clamp(b, -200.f, 1280.f);
        ui::set_n(ui::nHoverBox0, std::round(l)), ui::set_n(ui::nHoverBox0 + 1, std::round(t));
        ui::set_n(ui::nHoverBox0 + 2, std::round(r)), ui::set_n(ui::nHoverBox0 + 3, std::round(b));
    }
    // the selected objects' outlines, as FH5's green ones: the nearest the crosshair first, while the bars and triangles
    // last; a marker for the rest
    const bool nodes_on = world && e.held.on && e.nodes;   // the held object's nodes take the outlines' slots
    ui::set_n(ui::nSelHi, world && !nodes_on ? 1.f : 0.f);
    if (world) ui::set_n(ui::nOutline, 0);   // the route outline's slots are the outlines' here
    std::vector<int> outlined;
    {
        struct Shape {
            int i;
            std::vector<Pt> h;
            float d;
        };
        std::vector<Shape> shapes;
        for (const int i : e.sel) {
            if (!world || nodes_on || i < 0 || static_cast<size_t>(i) >= poses.size() || !(fov > 0.01f)) continue;
            Shape s{i, screen_hull(pose, fov, poses[static_cast<size_t>(i)]), 0};
            if (s.h.empty()) continue;
            float cx = 0, cy = 0;
            for (const Pt& q : s.h) cx += q.first, cy += q.second;
            cx /= static_cast<float>(s.h.size()), cy /= static_cast<float>(s.h.size());
            s.d = (cx - 960) * (cx - 960) + (cy - 540) * (cy - 540);
            shapes.push_back(std::move(s));
        }
        std::sort(shapes.begin(), shapes.end(), [](const Shape& a, const Shape& b) { return a.d < b.d; });
        int edges = 0, tris = 0;
        for (const Shape& s : shapes) {
            const auto& h = s.h;
            const int n   = static_cast<int>(h.size());
            if (edges + n > ui::kHiEdges) continue;
            for (int j = 0; j < n; ++j) hi_edge(edges++, h[static_cast<size_t>(j)], h[static_cast<size_t>((j + 1) % n)]);
            if (tris + n - 2 <= ui::kHiTris)
                for (int j = 1; j + 1 < n; ++j) hi_tri(tris++, h[0], h[static_cast<size_t>(j)], h[static_cast<size_t>(j + 1)]);
            outlined.push_back(s.i);
        }
        if (nodes_on) edges = ui::kHiEdges, tris = ui::kHiTris;   // the slots are the nodes' (below)
        for (; edges < ui::kHiEdges; ++edges) ui::set_n(ui::hi_edge_n(edges) + 2, 0);
        // the rest off screen, small: a triangle drawn at no size at all isn't drawn again when it's given one
        for (; tris < ui::kHiTris; ++tris) {
            const int n = ui::hi_tri_n(tris);
            ui::set_n_fine(n + 1, 0.01f), ui::set_n_fine(n + 2, 0.01f), ui::set_n(n + 4, -500), ui::set_n(n + 5, -500);
        }
    }
    // FH5's spheres on the snapping points while holding a piece that snaps: its own attachment nodes (where it is now)
    // and those of the pieces near the crosshair it could go against (box_node: the middle of each side's top edge), the
    // nearest the camera first
    {
        int shown = 0;
        if (nodes_on && fov > 0.01f) {
            struct Node {
                float w[3];
                float d;
            };
            std::vector<Node> nodes;
            auto add_box = [&](const std::string& name, const float pos[3], const float rot[3]) {
                float h[3], c[3], m3[3][3];
                if (!worldmodels_extent(name, h, c)) return;
                rot_matrix(rot, m3);
                for (int a : {0, 2})
                    for (float s : {1.f, -1.f}) {
                        if (!node_axis(h, a)) continue;   // a thin piece: its ends only
                        Node n{};
                        box_node(pos, m3, h, c, a, s, n.w);
                        float dd = 0;
                        for (int k = 0; k < 3; ++k) dd += (n.w[k] - pose.pos[k]) * (n.w[k] - pose.pos[k]);
                        n.d = std::sqrt(dd);
                        nodes.push_back(n);
                    }
            };
            auto add_point = [&](const float w[3]) {
                Node n{};
                for (int k = 0; k < 3; ++k) n.w[k] = w[k];
                n.d = dist3(w, pose.pos);
                nodes.push_back(n);
            };
            const std::vector<GhostPart> held = held_now(cur);
            bool any = false;
            if (held.size() == 1 && track_ends(held[0].name)) {   // a track piece: its ends and the free ends near it
                for (const PackEnd& t : *track_ends(held[0].name)) add_point(end_in_world(held[0].pos, held[0].rot, t).point);
                for (const WorldEnd& f : free_ends(poses, held[0].pos, 250.f)) add_point(f.point);
            } else
                for (const GhostPart& g : held)
                    if (snappable(g.name) && !track_ends(g.name)) add_box(g.name, g.pos, g.rot), any = true;
            if (any && !held.empty())
                for (const PropPose& p : poses) {
                    const float dx = p.pos[0] - cur.pos[0], dz = p.pos[2] - cur.pos[2];
                    if (dx * dx + dz * dz < 40.f * 40.f && snappable(p.name) && !track_ends(p.name) && snap_family(p.name) == snap_family(held[0].name)) add_box(p.name, p.pos, p.rot);
                }
            std::sort(nodes.begin(), nodes.end(), [](const Node& a, const Node& b) { return a.d < b.d; });
            for (const Node& n : nodes) {
                if (shown >= ui::kNodes) break;
                float x, y;
                if (n.d < 0.5f || !project(pose, fov, n.w, &x, &y)) continue;
                ui::set_n(ui::node_n(shown, 0), x - 14), ui::set_n(ui::node_n(shown, 1), y - 14);
                ++shown;
            }
        }
        if (nodes_on)
            for (int k = shown; k < ui::kNodes; ++k) ui::set_n(ui::node_n(k, 0), -500), ui::set_n(ui::node_n(k, 1), -500);
        ui::set_n(ui::nNodes, nodes_on && shown ? 1.f : 0.f);
    }
    int m = 0;
    for (size_t k = 0; k < e.sel.size() && m < ui::kMarks; ++k) {
        const int i = e.sel[k];
        if (i < 0 || static_cast<size_t>(i) >= poses.size()) continue;
        if (std::find(outlined.begin(), outlined.end(), i) != outlined.end()) continue;
        float x, y;
        if (!project(pose, fov, poses[static_cast<size_t>(i)].pos, &x, &y)) continue;
        ui::set_n(2 * m, x - 15), ui::set_n(2 * m + 1, y - 15);
        ++m;
    }
    for (; m < ui::kMarks; ++m) ui::set_n(2 * m, -200), ui::set_n(2 * m + 1, -200);
    // the sphere: its radius on screen at the crosshair's distance (the ring is 200 across)
    float ring = 0;
    if (e.sphere > 0 && cur.hit && fov > 0.01f) {
        float d = 0;
        for (int k = 0; k < 3; ++k) d += (cur.pos[k] - pose.pos[k]) * (cur.pos[k] - pose.pos[k]);
        d    = std::max(1.f, std::sqrt(d));
        ring = std::min(14.f, e.sphere / d * (540.f / std::tan(fov * 0.5f)) * 2.f / 200.f);   // past the screen: it fills it
    }
    // never 0: a scale of 0 isn't drawn again when it's given a size (as the outlines' triangles); 0.01 is a dot under
    // the crosshair's
    ui::set_n_fine(ui::nSphere, std::max(0.01f, ring));
    // the tips: the library's until something's placed; cloning just after placing, with it under the crosshair
    const bool just_placed = !e.last_placed.empty() && cur.hover >= 0 &&
                             std::find(e.last_placed.begin(), e.last_placed.end(), cur.hover) != e.last_placed.end() &&
                             GetTickCount() - e.placed_at < 6000;
    ui::set_n(ui::nTipLib, world && !e.held.on && !e.placed_any && !e.select_mode ? 1.f : 0.f);
    ui::set_n(ui::nTipClone, world && !e.select_mode && just_placed ? 1.f : 0.f);
    ui::set_n(ui::nLib, e.screen == Screen::Library ? 1.f : 0.f);
    ui::set_n(ui::nList, e.screen == Screen::Options ? 1.f : 0.f);
    ui::set_b(ui::bList, e.screen == Screen::Options);
    ui::set_n(ui::nHelpX, 0);
    ui::set_n(ui::nCamMode, world ? 1.f : 0.f);
    if (!world) return;
    if (e.held.on) {
        ui::set_help({ui::hPlace, ui::hBack, ui::hMoreOptions, ui::hHeight, ui::hRotate, ui::hPitch, ui::hRoll, ui::hReset});
    } else if (e.select_mode) {
        if (e.sel.empty()) ui::set_help({ui::hLibrary, ui::hMoreOptions, ui::hCreationMode, ui::hExit, ui::hAdd, ui::hSphere, ui::hRemove});
        else if (hover && selected(cur.hover))   // A picks the selection up to move it (the bar has no "Move Selection")
            ui::set_help({ui::hLibrary, ui::hMoreOptions, ui::hCreationMode, ui::hExit, ui::hEdit, ui::hSphere, ui::hRemove, ui::hSavePrefab});
        else ui::set_help({ui::hLibrary, ui::hMoreOptions, ui::hCreationMode, ui::hExit, ui::hAdd, ui::hSphere, ui::hRemove, ui::hSavePrefab});
    } else if (hover) {
        ui::set_help({ui::hLibrary, ui::hMoreOptions, ui::hSelectionMode, ui::hExit, ui::hEdit, ui::hDelete, ui::hClone});
    } else {
        ui::set_help({ui::hLibrary, ui::hMoreOptions, ui::hSelectionMode, ui::hExit});
    }
}

// What's held, at the crosshair (world_ghosts), or nothing. The game counts its model's triangles in the world's
// collision, so the cursor's rays pass through the spheres round it (g_skip) or they'd climb it.
bool g_last_hit_ours = false;   // (testing) the last ray hit one of EventLab's own pieces' triangles
std::mutex g_skip_mu;
std::vector<Sphere> g_skip;
void ghost() {
    Cursor cur;
    {
        std::scoped_lock lk{g_mu};
        cur = g_cursor;
    }
    std::vector<GhostPart> parts = g_edit.screen == Screen::Photo ? std::vector<GhostPart>{} : held_now(cur);
    if (trace_on()) {   // (testing, status; Trace=1) a held track piece: where it is, and its nearest end's distance to a free end
        std::string info;
        if (parts.size() == 1 && track_ends(parts[0].name)) {
            float gap = 1e9f;
            const auto poses = world_poses();
            const auto free = free_ends(poses, parts[0].pos, 250.f);
            for (const PackEnd& e : *track_ends(parts[0].name))
                for (const WorldEnd& f : free) gap = std::min(gap, dist3(end_in_world(parts[0].pos, parts[0].rot, e).point, f.point));
            char b[256];
            std::snprintf(b, sizeof b, "held %s at (%.1f, %.1f, %.1f) turned (%.1f, %.1f, %.1f), crosshair (%.1f, %.1f, %.1f) %s; %zu free ends, nearest %.2f m",
                          parts[0].name.c_str(), parts[0].pos[0], parts[0].pos[1], parts[0].pos[2], parts[0].rot[0], parts[0].rot[1], parts[0].rot[2],
                          cur.pos[0], cur.pos[1], cur.pos[2], cur.hit ? "hit" : "no hit", free.size(), gap);
            info = b;
        } else if (parts.size() > 1) {   // a group (a prefab): each piece, and the crosshair
            char b[160];
            std::snprintf(b, sizeof b, "held group, crosshair (%.2f, %.2f, %.2f) %s:", cur.pos[0], cur.pos[1], cur.pos[2], cur.hit ? "hit" : "no hit");
            info = b;
            for (const GhostPart& g : parts) {
                std::snprintf(b, sizeof b, " [%s (%.2f, %.2f, %.2f) turned (%.1f, %.1f, %.1f)]", g.name.c_str(), g.pos[0], g.pos[1], g.pos[2], g.rot[0],
                              g.rot[1], g.rot[2]);
                info += b;
            }
        }
        std::scoped_lock lk{g_mu};
        g_held_info = info;
    }
    if (trace_on() && !parts.empty() && cur.hit) {   // (testing; Trace=1) a held object far from the crosshair's point: the facts, once a second
        const float dx = parts[0].pos[0] - cur.pos[0], dz = parts[0].pos[2] - cur.pos[2];
        static DWORD told = 0;
        if (dx * dx + dz * dz > 5.f * 5.f && GetTickCount() - told > 1000) {
            told = GetTickCount();
            Pose p;
            {
                std::scoped_lock lk{g_mu};
                p = g_pose;
            }
            float ext[3] = {}, ctr[3] = {};
            worldmodels_extent(parts[0].name, ext, ctr);
            tracef("editor: (testing) held %s at (%.1f, %.1f, %.1f), the crosshair's point (%.1f, %.1f, %.1f) on %s; camera (%.1f, %.1f, %.1f) "
                 "looking (%.2f, %.2f, %.2f); box half (%.1f, %.1f, %.1f) centre (%.1f, %.1f, %.1f); held height %.1f picked %.1f, nodes %s",
                 parts[0].name.c_str(), parts[0].pos[0], parts[0].pos[1], parts[0].pos[2], cur.pos[0], cur.pos[1], cur.pos[2],
                 g_last_hit_ours ? "an EventLab piece" : "the world", p.pos[0], p.pos[1], p.pos[2], p.fwd[0], p.fwd[1], p.fwd[2], ext[0], ext[1],
                 ext[2], ctr[0], ctr[1], ctr[2], g_edit.held.height, g_edit.held.picked, g_edit.nodes ? "on" : "off");
        }
    }
    std::vector<Sphere> skip;
    for (const GhostPart& g : parts) {
        // a world model's copy has no collision of its own the ray could climb (its stand-in body is a 0.24 m runway
        // light at its origin): only that is skipped. A sphere as big as the model let the ray through a sloping ramp
        // under it to the ground behind, the object went there, the ramp counted again, and it came back: held
        // barriers flicked between the crosshair and the field below the ramp.
        const float r = is_world_model(g.name) ? 0.6f : std::clamp(world_prop_radius(g.name), 0.5f, 30.f) * 1.25f + 0.5f;
        // its foot: no lower than the ground the crosshair's on (an object lowered into it with LT, the ground through it
        // was let through too, and the object flicked between there and what was behind)
        const float base = cur.hit ? std::max(g.pos[1], cur.pos[1]) : g.pos[1];
        skip.push_back({{g.pos[0], g.pos[1], g.pos[2]}, r, base + 0.15f});
    }
    {
        std::scoped_lock lk{g_skip_mu};
        g_skip = std::move(skip);
    }
    world_ghosts(std::move(parts));
}

void hud_show(bool on) {
    if (!g_hud_ok) return;
    if (on) {
        ui::clear();
        g_hud->hold_game_hud(g_mod, 1);
        g_hud->show_hud_layer(g_mod, FH2_HUD_PART_CANVAS);
    } else {
        ui::clear();
        ui::flush();
        g_hud->show_hud_layer(g_mod, 0);
        g_hud->hold_game_hud(g_mod, 0);
    }
}

void set_orbit(bool on) {
    Fly& f = g_fly;
    if (on && !g_orbit.load()) {   // the pivot: what the crosshair's on, or 20 m ahead
        Cursor cur;
        {
            std::scoped_lock lk{g_mu};
            cur = g_cursor;
        }
        const float sy = std::sin(f.yaw), cy = std::cos(f.yaw), sp = std::sin(f.pitch), cp = std::cos(f.pitch);
        const float fwd[3] = {cp * sy, sp, cp * cy};
        if (cur.hit) {
            for (int k = 0; k < 3; ++k) f.pivot[k] = cur.pos[k];
        } else {
            for (int k = 0; k < 3; ++k) f.pivot[k] = f.pos[k] + fwd[k] * 20;
        }
        double d = 0;
        for (int k = 0; k < 3; ++k) d += (f.pivot[k] - f.pos[k]) * (f.pivot[k] - f.pos[k]);
        f.dist = clampf(static_cast<float>(std::sqrt(d)), 4, 120);
        if (f.pitch > -0.15f) f.pitch = -0.35f;   // looking down on it
    }
    g_orbit = on;
    g_edit.hud_key.clear();
}

// ---- each camera update -----------------------------------------------------------------------------------
void frame(void* camera, float dt) {
    sounds_frame();   // on the game's UI thread: plays sounds asked for from the world update (route mode)
    if (!g_on.load()) {
        if (camera == g_want.load() && GetTickCount() - g_want_at.load() < kWantMs) begin(camera);
        if (!g_on.load()) return kbm_wants(KbmFrom::Editor, 0);
    }
    if (camera != g_cam.load()) return;
    if (!(dt > 0) || dt > 0.1f) dt = 1 / 60.0f;
    uint8_t* c  = static_cast<uint8_t*>(camera);
    double* pos = reinterpret_cast<double*>(c + CAM_POS);
    float* dir  = reinterpret_cast<float*>(c + CAM_DIR);
    Fly& f      = g_fly;
    Edit& e     = g_edit;
    if (!g_written.load() || pos[0] != f.written[0] || pos[1] != f.written[1] || pos[2] != f.written[2])
        for (int i = 0; i < 3; ++i) f.anchor[i] = pos[i];   // where the game put it: the car

    if (g_view_only.load()) {
        kbm_wants(KbmFrom::Editor, 0);   // route mode's page has the keys
        // 9 m behind the car and 3.5 m up, looking just past the point; eased there from where the camera was
        float at[3], yaw, span = 0;
        {
            std::scoped_lock lk{g_view_mu};
            std::memcpy(at, g_view_at, sizeof at);
            yaw = g_view_yaw;
            span = g_view_span;
        }
        // further back as the span widens, so both ends stay in the picture (about 70 degrees across, with room)
        const double back = std::max(9.0, span * 1.7 + 2.0), up = back * 0.39;
        const double want[3] = {f.anchor[0] - std::sin(yaw) * back, f.anchor[1] + up, f.anchor[2] - std::cos(yaw) * back};
        at[0] += std::sin(yaw) * 6, at[2] += std::cos(yaw) * 6;   // a little past it: the car low in the picture, the gate across it
        const float k = clampf(dt * 5, 0, 1);
        for (int i = 0; i < 3; ++i) f.pos[i] += (want[i] - f.pos[i]) * k;
        float d[3] = {at[0] - static_cast<float>(f.pos[0]), at[1] - static_cast<float>(f.pos[1]), at[2] - static_cast<float>(f.pos[2])};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int i = 0; i < 3; ++i) pos[i] = f.written[i] = f.pos[i], dir[i] = l > 0.01f ? d[i] / l : 0.f;
        g_written = true;
        brake_car(camera, dt);
        return;
    }
    const bool photo     = e.screen == Screen::Photo;
    const bool modal     = ui::dialog_is_open() || e.screen == Screen::Options || e.screen == Screen::Library;
    // a keyboard and mouse (kbm.cpp): the keys are the editor's; the mouse looks round, but in its menus; the wheel
    // steps through a menu (the library's row: left / right) or turns what's held
    kbm_wants(KbmFrom::Editor, modal ? EVENTLAB_WANTS_KEYS : EVENTLAB_WANTS_KEYS | EVENTLAB_WANTS_LOOK);
    // (its menus take the mouse: kbm_pointer)
    if (e.screen == Screen::Library && !ui::dialog_is_open()) kbm_poll(kLeft, kRight, true);
    else if (modal) kbm_poll(kUp, kDown, true);
    else if (photo) kbm_poll(0, 0);
    else kbm_poll(kLeft, kRight);
    Pad p;
    read_pad(&p);
    uint16_t press = p.buttons & ~f.buttons;
    f.buttons      = p.buttons;
    // a menu's (a dialog, MORE OPTIONS): the stick as the d-pad, a held direction repeating
    if (ui::dialog_is_open() || g_edit.screen == Screen::Options) press = ui::menu_press(p.buttons, press, p.lx, p.ly);

    // looking round, and flying (the sticks are the menus' while one's up)
    const float spd  = kSpeeds[e.speed];
    const float look = clampf(dt * 10, 0, 1);
    const float rx = modal ? 0 : axis(p.rx), ry = modal ? 0 : axis(p.ry);
    f.yaw_rate += (rx * kYawRate * std::sqrt(spd) - f.yaw_rate) * look;
    f.pitch_rate += (ry * kPitchRate * std::sqrt(spd) - f.pitch_rate) * look;
    float mouse_yaw = 0, mouse_pitch = 0;   // the mouse's look (kbm.cpp): straight on, as far as it moved
    kbm_look(&mouse_yaw, &mouse_pitch);
    if (modal) mouse_yaw = mouse_pitch = 0;
    f.yaw   = wrap(f.yaw + f.yaw_rate * dt + mouse_yaw);
    f.pitch = clampf(f.pitch + f.pitch_rate * dt + mouse_pitch, -kMaxPitch, kMaxPitch);
    // as FH5: what's held turns with the camera, so it keeps its heading to the view (yaw 0 faces +z, as the camera's)
    if (e.held.on && !photo && !modal) e.held.turn[0] = wrap360(e.held.turn[0] + (f.yaw_rate * dt + mouse_yaw) * 57.2957795f);
    const float sy = std::sin(f.yaw), cy = std::cos(f.yaw), sp = std::sin(f.pitch), cp = std::cos(f.pitch);
    const float fwd[3] = {cp * sy, sp, cp * cy}, right[3] = {cy, 0, -sy}, up[3] = {-sp * sy, cp, -sp * cy};
    const float mf = modal ? 0 : axis(p.ly), mr = modal ? 0 : axis(p.lx);
    float trig     = modal ? 0 : clampf(trigger(p.rt) - trigger(p.lt), -1, 1);
    if (e.held.on && !photo) {   // the triggers lift and lower what's held
        e.held.height = clampf(e.held.height + trig * 2.5f * spd * dt * std::max(1.f, std::fabs(e.held.height) / 10.f), -3.f, 2000.f);   // no 30 m maximum (the user's rule); faster the higher it is
        trig          = 0;
    }
    const float ease     = clampf(dt * 4, 0, 1);
    const float level[3] = {sy, 0, cy};
    if (g_orbit.load() && !photo) {
        // ORBIT CAM: the left stick moves the pivot over the ground, the triggers bring the camera nearer or further
        const float move = kSpeed * spd * kFlyBoost[e.speed] * std::max(0.5f, f.dist / 20.f);
        for (int i = 0; i < 3; ++i) {
            const float want = (level[i] * mf + right[i] * mr) * move;
            f.vel[i] += (want - f.vel[i]) * ease;
            if (i != 1) f.pivot[i] += f.vel[i] * dt;
        }
        f.dist = clampf(f.dist * (1 - trig * dt * 1.2f), 3, 150);
        const float g = g_pivot_ground.load();
        if (g > -1e8f) f.pivot[1] += (g - f.pivot[1]) * clampf(dt * 8, 0, 1);
        const double off[3] = {f.pivot[0] - f.anchor[0], f.pivot[1] - f.anchor[1], f.pivot[2] - f.anchor[2]};
        const double dd     = std::sqrt(off[0] * off[0] + off[2] * off[2]);
        if (dd > g_range.load() - 40)
            for (int i : {0, 2}) f.pivot[i] = f.anchor[i] + off[i] * ((g_range.load() - 40) / dd);
        for (int i = 0; i < 3; ++i) f.pos[i] = f.pivot[i] - fwd[i] * f.dist;
        for (int i = 0; i < 3; ++i) g_pivot_query[i] = f.pivot[i];
    } else {
        const float speed = kSpeed * spd * kFlyBoost[e.speed];
        for (int i = 0; i < 3; ++i) {
            const float want = (level[i] * mf + right[i] * mr + (i == 1 ? trig : 0)) * speed;
            f.vel[i] += (want - f.vel[i]) * ease;
            f.pos[i] += f.vel[i] * dt;
        }
    }
    const double off[3] = {f.pos[0] - f.anchor[0], f.pos[1] - f.anchor[1], f.pos[2] - f.anchor[2]};
    const double d      = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
    if (d > g_range.load())
        for (int i = 0; i < 3; ++i) f.pos[i] = f.anchor[i] + off[i] * (g_range.load() / d), f.vel[i] = 0;
    // never under the ground (the world's thread finds it under the camera)
    const float floor = g_floor.load();
    if (floor > -1e8f && f.pos[1] < floor + kMinHeight) {
        f.pos[1] = floor + kMinHeight;
        if (f.vel[1] < 0) f.vel[1] = 0;
    }
    for (int i = 0; i < 3; ++i) pos[i] = f.written[i] = f.pos[i], dir[i] = fwd[i];
    g_written = true;

    Pose pose;
    for (int i = 0; i < 3; ++i)
        pose.pos[i] = static_cast<float>(f.pos[i]), pose.fwd[i] = fwd[i], pose.right[i] = right[i], pose.up[i] = up[i];
    pose.valid = true;
    {
        std::scoped_lock lk{g_mu};
        g_pose = pose;
    }
    brake_car(camera, dt);
    if (photo) {   // PHOTO: framing the picture
        const float fl = g_floor.load();
        return photo_frame(press, p.buttons, dt, fl > -1e8f ? static_cast<float>(f.pos[1]) - fl : 0.f, f.pitch * 57.2958f, f.yaw * 57.2958f);
    }
    prefab_name_frame();
    ui::toast_frame();
    if (ui::dialog_is_open()) ui::dialog_frame(press);
    else if (e.screen == Screen::Options) options_frame(press);
    else if (e.screen == Screen::Library) library_frame(press, p.buttons);
    else world_frame(press, p.buttons, dt);
    if (!g_on.load()) return;   // ended (a dialog's choice)
    if (e.screen == Screen::Photo) return;
    if (e.screen == Screen::Options) options_frame(0);   // drawn as it opened
    draw(pose);
    ghost();
    ui::flush();
    if (g_hud_ok) g_hud->hud_status(g_mod);
}

void d_update(void* camera, float dt, uint8_t reset) {
    o_update(camera, dt, reset);
    static bool failed = false;
    if (failed || (!g_on.load() && !g_want.load()) || !mounted(camera)) return;
    struct A {
        void* c;
        float dt;
    } a{camera, dt};
    if (!call_guarded([](void* p) { frame(static_cast<A*>(p)->c, static_cast<A*>(p)->dt); }, &a)) {
        failed = true;
        end();
        logf("editor: crashed flying the camera; the editor is off until the game restarts");
    }
}

bool editing(void* camera) { return g_on.load() && camera == g_cam.load() && g_written.load(); }

void* d_view(void* camera, void* out) {
    if (!editing(camera)) return o_view(camera, out);
    uint8_t* c = static_cast<uint8_t*>(camera);
    const double* pos = reinterpret_cast<const double*>(c + CAM_POS);
    const __m128 eye  = _mm_setr_ps(static_cast<float>(pos[0]), static_cast<float>(pos[1]), static_cast<float>(pos[2]), 1.0f);
    const __m128 dir  = _mm_loadu_ps(reinterpret_cast<const float*>(c + CAM_DIR));
    __m128 up         = _mm_setr_ps(0, 1, 0, 0);
    if (g_photo_on.load() && g_roll.load() != 0) {   // PHOTO's roll: the world's up turned about where it looks
        float d[4];
        _mm_storeu_ps(d, dir);
        float r[3] = {d[2], 0, -d[0]};   // up x dir: the view's right, level
        const float l = std::sqrt(r[0] * r[0] + r[2] * r[2]);
        if (l > 1e-4f) {
            const float a = g_roll.load(), ca = std::cos(a), sa = std::sin(a);
            up = _mm_setr_ps(r[0] / l * sa, ca, r[2] / l * sa, 0);
        }
    }
    return reinterpret_cast<LookToFn>(g_base + kLookTo)(out, eye, dir, up);
}
float d_fov(void* camera) {
    float fov = o_fov(camera);
    if (editing(camera) && g_photo_on.load() && g_zoom.load() > 1.001f)   // PHOTO's zoom
        fov = 2 * std::atan(std::tan(fov / 2) / g_zoom.load());
    if (editing(camera) && g_view_only.load()) fov = std::min(1.6f, fov * 1.1f);   // the checkpoint: a wider view, as FH5's
    if (editing(camera)) g_last_fov = fov;
    return fov;
}
uint64_t d_collide(void* camera, void* a, uint8_t b, float fov, void* view, void* position) {
    if (editing(camera)) return 0;   // flies through the ground and buildings
    return o_collide(camera, a, b, fov, view, position);
}
template <int I> uint32_t d_slot(void* camera) { return editing(camera) ? kSlotEditing[I % kSlotCount] : o_slot[I](camera); }
template <int... I> constexpr auto slot_detours(std::integer_sequence<int, I...>) { return std::array<SlotFn, sizeof...(I)>{&d_slot<I>...}; }
constexpr auto kSlotDetours = slot_detours(std::make_integer_sequence<int, 3 * kSlotCount>{});

// ---- the input update: the car's driving input, starting and stopping --------------------------------------
struct Queue {
    void* proxy;
    uint8_t** blocks;
    std::size_t capacity, start, count;
};
uint32_t* permissions(const Queue& q, std::size_t i) {
    uint8_t* block = rd<uint8_t*>(q.blocks, static_cast<std::ptrdiff_t>((((q.start + i) / 2) & (q.capacity - 1)) * 8));
    return block ? reinterpret_cast<uint32_t*>(block + ((q.start + i) % 2) * 8 + 4) : nullptr;
}
bool queue_of(uint8_t* input, Queue* q) {
    if (!peek(input, 0x38, q)) return false;
    return q->count && q->blocks && q->capacity && q->capacity <= 4096 && !(q->capacity & (q->capacity - 1)) && q->count <= q->capacity * 2;
}

uint32_t* g_taken = nullptr;          // the permissions whose driving bit the editor holds
std::atomic<bool> g_hold{false};      // held for someone else (route mode's checkpoint and dialogs, naming)
std::atomic<bool> g_driving{false};   // the game takes driving input (or would, but for the editor)
void* g_switched = nullptr;
int g_prev_group = -1, g_my_group = -1;

void take_input(uint8_t* input) {
    Queue q;
    const bool ok   = input && queue_of(input, &q);
    uint32_t* front = ok ? permissions(q, 0) : nullptr;
    const bool hold = g_on.load() || g_hold.load();
    if (g_taken && (!hold || front != g_taken)) {
        if (ok)
            for (std::size_t i = 0; i < q.count; ++i)
                if (permissions(q, i) == g_taken) *g_taken |= 1;
        g_taken = nullptr;
    }
    g_driving = front && ((*front & 1) || front == g_taken);
    if (hold && !g_taken && front && (*front & 1)) g_taken = front;
    if (g_taken) *g_taken &= ~1u;
}

void restore_view() {
    void* d    = g_switched;
    g_switched = nullptr;
    if (d && director() == d && group_of(d) == g_my_group && set_group(d, g_prev_group)) tracef("editor: the view's back (group %d)", g_prev_group);
}

void start() {
    if (!g_driving.load()) {
        logf("editor: only while driving in free roam (a menu or an event is in front)");
        return;
    }
    if (!g_want_view.load() && !editor_screens_ok()) {   // its screens couldn't be seen, and it'd take every button
        logf("editor: the HUD layer is off this session, so the Blueprint Builder can't show; not started");
        return;
    }
    void* d      = director();
    void* camera = active_camera(d);
    if (!d) {
        logf("editor: no camera director");
        return;
    }
    if (!mounted(camera)) {
        const int g = mounted_group(d), prev = group_of(d);
        if (g < 0 || !set_group(d, g) || !mounted(camera = active_camera(d))) {
            logf("editor: couldn't change to a cockpit camera (from group %d)", prev);
            if (g >= 0 && group_of(d) == g) set_group(d, prev);
            return;
        }
        g_switched = d, g_prev_group = prev, g_my_group = g;
    }
    g_want_at = GetTickCount();
    g_want    = camera;
    world_unload_after_race(false);   // being edited: the layout stays after a race
}

void tick(void*) {
    uint8_t* all   = rd<uint8_t*>(reinterpret_cast<void*>(g_base + kInputs));
    uint8_t* input = rd<uint8_t*>(all, 0xAB28);
    take_input(input);
    route_input_tick(g_driving.load(), g_on.load() && !g_view_only.load() && g_taken != nullptr);   // the pad layers: open while driving, not in a menu
    // CREATE ROUTE: the pause menu closes, the game takes driving input again, and the editor starts
    if (const DWORD until = g_start_at.load(); until && g_driving.load() && !g_on.load() && !g_want.load()) {
        g_start_at = 0;
        if (static_cast<int32_t>(until - GetTickCount()) > 0) {
            logf("editor: started from the hub");
            start();
        }
    }
    if (g_toggle.exchange(false)) {
        if (g_on.load()) end();
        else if (!g_want.load()) start();
    }
    if (g_want.load() && GetTickCount() - g_want_at.load() > kWantMs) {
        g_want = nullptr;
        logf("editor: the cockpit camera didn't update; no editor");
        restore_view();
    }
    if (g_on.load() && g_written.load() && active_camera(director()) != g_cam.load()) end();   // an event, a replay
    if (g_ended.exchange(false)) restore_view();
    // the lease: the layer and the hold on the game's HUD stay while the editor's on (PHOTO and dialogs too)
    if (g_on.load() && g_hud_ok) g_hud->hud_status(g_mod);
}

// A press of the pad's buttons, as FH2 Mouse & Keyboard does it (its keys): after the game's input update, the bits
// ORed into the current player's input (the players' at [0x365D7C8], the current one at +0xAB28): its buttons
// (+0x78, XInput's bits) and its pad's raw XInput buttons (+0x70 +0x50). The game copies this reading to the last one
// (+0x128) before the next, so it's a press the first frame and held after.
std::atomic<uint32_t> g_press_bits{0};
std::atomic<DWORD> g_press_until{0};
void press_frame() {
    const DWORD until = g_press_until.load();
    if (!until) return;
    if (static_cast<int32_t>(GetTickCount() - until) >= 0) {
        g_press_until = 0;
        return;
    }
    uint8_t* all = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + kInputs), 0, nullptr);
    uint8_t* cur = peek_or<uint8_t*>(all, 0xAB28, nullptr);
    if (!cur) return;
    const uint32_t bits = g_press_bits.load();
    poke<uint64_t>(cur, 0x78, peek_or<uint64_t>(cur, 0x78, 0) | bits);
    poke<uint16_t>(cur, 0x70 + 0x50, static_cast<uint16_t>(peek_or<uint16_t>(cur, 0x70 + 0x50, 0) | bits));
}

uintptr_t d_input(void* inputs, float dt) {
    const uintptr_t r = o_input(inputs, dt);
    call_guarded([](void*) { press_frame(); }, nullptr);
    static bool failed = false;
    if (!failed && !call_guarded(tick, nullptr)) {
        failed = true;
        g_on   = false;
        g_taken = nullptr;
        logf("editor: crashed in the input update; the editor is off until the game restarts");
    }
    return r;
}

int d_polys(void* world, const float* box, int max, uint8_t** tris, uint8_t** verts, uint8_t flags) {
    g_coll_world.store(world, std::memory_order_relaxed);
    const int n = o_polys(world, box, max, tris, verts, flags);
    return n < 0 ? n : worldmodels_polys(box, max, tris, verts, n, __builtin_return_address(0), flags);   // EventLab's own triangles
}

// ---- the cursor: a ray through the world's triangles (the world's thread) ----------------------------------
uint8_t* g_tris[1024];
uint8_t* g_verts[1024];

// Where the ray o + t d (t in [t0, t1]) first meets a triangle outside `skip`, or -1.
float ray_segment(void* world, const float o[3], const float d[3], float t0, float t1, const std::vector<Sphere>& skip) {
    float a[3], b[3];
    for (int k = 0; k < 3; ++k) a[k] = o[k] + d[k] * t0, b[k] = o[k] + d[k] * t1;
    alignas(16) float box[8] = {std::min(a[0], b[0]) - 0.25f, std::min(a[1], b[1]) - 0.25f, std::min(a[2], b[2]) - 0.25f, 0,
                                std::max(a[0], b[0]) + 0.25f, std::max(a[1], b[1]) + 0.25f, std::max(a[2], b[2]) + 0.25f, 0};
    // the world's triangles and EventLab's own pieces' (worldmodels_polys, as the game's own queries get them in d_polys:
    // without them the crosshair went through EventLab's ramps and roads to the ground under them, and a held object
    // went there)
    int n = o_polys(world, box, 1024, g_tris, g_verts, 0);
    const int n_world = n;
    if (n >= 0) n = worldmodels_polys(box, 1024, g_tris, g_verts, n, nullptr);
    float best  = -1;
    int best_i  = -1;
    for (int i = 0; i < n && i < 1024; ++i) {
        const uint8_t* tri = g_tris[i];
        const float* v     = reinterpret_cast<const float*>(g_verts[i]);
        if (!tri || !v) continue;
        const uint32_t i0 = rd<uint32_t>(tri, 4), i1 = rd<uint32_t>(tri, 8), i2 = rd<uint32_t>(tri, 0xC);
        float p0[4], p1[4], p2[4];
        if (!peek(v + i0 * 4, 0, &p0) || !peek(v + i1 * 4, 0, &p1) || !peek(v + i2 * 4, 0, &p2)) continue;
        // Moller-Trumbore, both faces
        const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const float h[3]  = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
        const float det   = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
        if (std::fabs(det) < 1e-7f) continue;
        const float inv  = 1 / det;
        const float s[3] = {o[0] - p0[0], o[1] - p0[1], o[2] - p0[2]};
        const float u    = (s[0] * h[0] + s[1] * h[1] + s[2] * h[2]) * inv;
        if (u < 0 || u > 1) continue;
        const float q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0]};
        const float w    = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
        if (w < 0 || u + w > 1) continue;
        const float t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
        if (!(t >= t0 - 0.01f && t <= t1 + 0.01f && (best < 0 || t < best))) continue;
        bool skipped = false;
        for (const Sphere& sp : skip) {
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (o[k] + d[k] * t - sp.c[k]) * (o[k] + d[k] * t - sp.c[k]);
            if (d2 < sp.r * sp.r && o[1] + d[1] * t > sp.base) skipped = true;
        }
        if (!skipped) best = t, best_i = i;
    }
    if (best >= 0) g_last_hit_ours = best_i >= n_world;
    return best;
}

// (testing, "raytest x z") the cursor's ray straight down from 40 m over (x, z): where it stops, with and without
// EventLab's own pieces' triangles
std::string raytest_impl(float x, float z, float top) {
    void* world = g_coll_world.load();
    if (!world || !o_polys) return "no collision world yet";
    const float o[3] = {x, top, z}, d[3] = {0, -1, 0};
    char b[200];
    // with: as the cursor does now
    float with = -1;
    for (float t0 = 0; t0 < 80 && with < 0; t0 += 10) with = ray_segment(world, o, d, t0, t0 + 10, {}), with = with >= 0 ? with : -1;
    // without: the world's alone
    alignas(16) float box[8] = {x - 0.25f, top - 80, z - 0.25f, 0, x + 0.25f, top, z + 0.25f, 0};
    const int n = o_polys(world, box, 1024, g_tris, g_verts, 0);
    float lowest_ours = 1e9f;
    (void)lowest_ours;
    std::snprintf(b, sizeof b, "ray down at (%.1f, %.1f): stops at y %.2f (the world alone has %d triangles under it)", x, z, with >= 0 ? top - with : -999.f, n);
    return b;
}

void cursor_frame(void*) {
    Pose pose;
    {
        std::scoped_lock lk{g_mu};
        pose = g_pose;
    }
    Cursor cur;
    void* world = g_coll_world.load();
    float hit_t = kRayRange;
    std::vector<Sphere> skip;
    {
        std::scoped_lock lk{g_skip_mu};
        skip = g_skip;
    }
    if (pose.valid && world && o_polys) {
        for (float t0 = 0, step = 10; t0 < kRayRange; t0 += step, step = std::max(10.f, t0 * 0.1f)) {
            const float t = ray_segment(world, pose.pos, pose.fwd, t0, std::min(t0 + step, kRayRange), skip);
            if (t >= 0) {
                for (int k = 0; k < 3; ++k) cur.pos[k] = pose.pos[k] + pose.fwd[k] * t;
                cur.hit = true;
                hit_t   = t;
                if (!skip.empty()) {   // the held object's skip let the ray past something: said once a second (to check)
                    const float t_all = ray_segment(world, pose.pos, pose.fwd, t0, std::min(t0 + step, kRayRange), {});
                    static DWORD told = 0;
                    if (t_all >= 0 && t - t_all > 2.f && GetTickCount() - told > 1000)
                        told = GetTickCount(), tracef("editor: the held object's skip let the aim through %.1f m further", t - t_all);
                }
                g_air_t = t;
                break;
            }
        }
        if (!cur.hit) {   // nothing under the crosshair: in the air, as far along it as the last hit (never vanishes)
            for (int k = 0; k < 3; ++k) cur.pos[k] = pose.pos[k] + pose.fwd[k] * g_air_t;
            cur.hit = true;
            hit_t   = g_air_t;
        }
        const float down[3] = {0, -1, 0};
        // the ground under the camera, from the camera down: a ray that started above it took a roof, a tent or a
        // tower's next beam over the camera for the floor, and pushed the camera up it for good (the user saw it climb).
        // Only with nothing under it (gone below the terrain) is the ground looked for from 50 m higher.
        float t = ray_segment(world, pose.pos, down, 0, 60, skip);
        float floor_y = t >= 0 ? pose.pos[1] - t : -1e9f;
        if (t < 0) {
            const float above[3] = {pose.pos[0], pose.pos[1] + 50.f, pose.pos[2]};
            t = ray_segment(world, above, down, 0, 50, skip);
            if (t >= 0) floor_y = above[1] - t;
        }
        g_floor = floor_y;
        if (g_orbit.load()) {   // the ground under the orbit camera's pivot
            const float top[3] = {static_cast<float>(g_pivot_query[0]), static_cast<float>(g_pivot_query[1]) + 40.f, static_cast<float>(g_pivot_query[2])};
            const float tg     = ray_segment(world, top, down, 0, 120, skip);
            g_pivot_ground     = tg >= 0 ? top[1] - tg : -1e9f;
        }
    }
    // the object under the crosshair: the one whose own box the ray goes into first (a library model's box is its
    // mesh's, turned as it stands: a long fence's round bounding sphere took neighbours' clicks), else the nearest
    // along the ray whose bounding sphere it passes through (before the ground it hits), else the nearest to where it
    // hits the ground
    if (pose.valid) {
        const auto poses = world_poses();
        float best_t = 1e9f;
        for (size_t i = 0; i < poses.size(); ++i) {
            float half[3], centre[3];
            if (!worldmodels_extent(poses[i].name, half, centre)) continue;
            float rows[3][3];
            rot_matrix(poses[i].rot, rows);
            float o[3], d[3];   // the ray in the object's own space
            for (int a = 0; a < 3; ++a) {
                float rel = 0, dir = 0;
                for (int k = 0; k < 3; ++k) rel += (pose.pos[k] - poses[i].pos[k]) * rows[a][k], dir += pose.fwd[k] * rows[a][k];
                o[a] = rel - centre[a], d[a] = dir;
            }
            float t0 = 0, t1 = hit_t + 0.5f;
            bool in = true;
            for (int a = 0; a < 3 && in; ++a) {
                const float h = std::max(half[a], 0.15f) + 0.1f;
                if (std::fabs(d[a]) < 1e-6f) {
                    in = std::fabs(o[a]) <= h;
                    continue;
                }
                float ta = (-h - o[a]) / d[a], tb = (h - o[a]) / d[a];
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                in = t0 <= t1;
            }
            if (in && t0 < best_t) best_t = t0, cur.hover = static_cast<int>(i);
        }
        const bool boxed = cur.hover >= 0;
        for (size_t i = 0; i < poses.size() && !boxed; ++i) {
            if (worldmodels_extent(poses[i].name, nullptr, nullptr)) continue;   // a model's box said no
            const float r = std::clamp(world_prop_radius(poses[i].name), 0.4f, 12.f);
            float rel[3];
            for (int k = 0; k < 3; ++k) rel[k] = poses[i].pos[k] + (k == 1 ? r * 0.5f : 0.f) - pose.pos[k];
            const float t = rel[0] * pose.fwd[0] + rel[1] * pose.fwd[1] + rel[2] * pose.fwd[2];
            if (t < 0 || t > hit_t + r) continue;
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (rel[k] - pose.fwd[k] * t) * (rel[k] - pose.fwd[k] * t);
            if (d2 <= r * r && t < best_t) best_t = t, cur.hover = static_cast<int>(i);
        }
        if (cur.hover < 0 && cur.hit) {
            float best = 2.5f * 2.5f;
            for (size_t i = 0; i < poses.size(); ++i) {
                const float dx = poses[i].pos[0] - cur.pos[0], dz = poses[i].pos[2] - cur.pos[2];
                const float d2 = dx * dx + dz * dz;
                if (d2 < best) best = d2, cur.hover = static_cast<int>(i);
            }
        }
    }
    std::scoped_lock lk{g_mu};
    g_cursor = cur;
}

} // namespace

void editor_init_hud() {
    g_hud = static_cast<const FH2HudInterface*>(g_api->get_interface(FH2_HUD_INTERFACE, 3));
    if (!g_hud || g_hud->version < 3) {
        g_hud = nullptr;
        logf("editor: no HUD layer (platform 2.9.1 or later); the editor works without its HUD");
    } else {
        FH2HudLayer layer{};
        layer.size     = sizeof layer;
        layer.parts    = FH2_HUD_PART_BAR | FH2_HUD_PART_PANEL | FH2_HUD_PART_CANVAS | FH2_HUD_PART_TIP;
        layer.lease_ms = 3000;
        if (g_hud->add_hud_layer(g_mod, &layer)) {
            static const std::string xaml = ui::xaml();
            {   // its bindings: the platform leaves a canvas with more than 1024 out of the page altogether
                size_t b = 0;
                for (size_t at = xaml.find("{Binding"); at != std::string::npos; at = xaml.find("{Binding", at + 1)) ++b;
                logf("editor: the canvas has %zu bindings (at most 1024)", b);
            }
            FH2HudCanvas canvas{};
            canvas.size     = sizeof canvas;
            canvas.xaml     = xaml.c_str();
            canvas.numbers  = ui::kNumbers;
            canvas.switches = ui::kSwitches;
            canvas.texts    = ui::kTexts;
            // the game picked another language than its last (the page was written in that): the XAML again, in the
            // game's own (platform 2.9.3; an older one never asks)
            canvas.xaml_again = +[](void*) -> const char* {
                static std::string again;
                again = ui::xaml();
                tracef("editor: the HUD canvas again, in %s", g_api->language ? g_api->language() : "?");
                return again.c_str();
            };
            if (!g_hud->add_hud_canvas(g_mod, &canvas)) logf("editor: the HUD canvas wasn't taken (see the log above)");
            g_hud_ok = true;
        }
    }
    // No shortcut of its own (no hotkey rows under MODS): the Blueprint Builder opens from EventLab's pages only
}

bool editor_install() {
    struct F {
        uintptr_t rva;
        const char* name;
        void* detour;
        void** out;
    };
    const F fs[] = {
        {kCamUpdate, "the cockpit cameras' update (editor)", reinterpret_cast<void*>(&d_update), reinterpret_cast<void**>(&o_update)},
        {kCamView, "the cockpit cameras' view (editor)", reinterpret_cast<void*>(&d_view), reinterpret_cast<void**>(&o_view)},
        {kCamFov, "the cockpit cameras' field of view (editor)", reinterpret_cast<void*>(&d_fov), reinterpret_cast<void**>(&o_fov)},
        {kInputUpdate, "the input update (editor)", reinterpret_cast<void*>(&d_input), reinterpret_cast<void**>(&o_input)},
        {kGetPolys, "CollisionWorld::GetPolys (the editor's cursor)", reinterpret_cast<void*>(&d_polys), reinterpret_cast<void**>(&o_polys)},
    };
    std::vector<FH2Hook*> made;
    for (const F& f : fs) {
        FH2Hook* h = g_api->hook_function(g_mod, f.name, reinterpret_cast<void*>(g_base + f.rva), f.detour, f.out);
        if (!h) {
            logf("editor: the game's camera, input or collision code isn't as expected; no editor");
            for (FH2Hook* m : made) g_api->disable_hooks(g_mod, m);
            return false;
        }
        made.push_back(h);
    }
    for (FH2Hook* h : made) g_api->enable_hooks(g_mod, h);
    if (FH2Hook* h = g_api->hook_function(g_mod, "the cockpit cameras' collision (editor)", reinterpret_cast<void*>(g_base + kCamCollide),
                                          reinterpret_cast<void*>(&d_collide), reinterpret_cast<void**>(&o_collide)))
        g_api->enable_hooks(g_mod, h);
    int slots = 0;
    for (int v = 0; v < 3; ++v)
        for (int s = 0; s < kSlotCount; ++s) {
            const int i = v * kSlotCount + s;
            void** slot = reinterpret_cast<void**>(g_base + kVtables[v] + kSlots[s]);
            if (FH2Hook* h = g_api->hook_pointer(g_mod, "the cockpit cameras' car drawing (editor)", slot, reinterpret_cast<void*>(kSlotDetours[i]),
                                                 reinterpret_cast<void**>(&o_slot[i]))) {
                g_api->enable_hooks(g_mod, h);
                ++slots;
            }
        }
    if (slots < 3 * kSlotCount) logf("editor: %d of the car drawing slots couldn't be hooked; the car may look odd from the editor", 3 * kSlotCount - slots);
    g_hooked = true;
    logf("editor: ready (F9 or LB+RB+D-pad up)");
    return true;
}

// The world's collision triangles in a box, as the game has them (not EventLab's own): worldmodels.cpp's capture.
int editor_world_polys(const float box[8], int max, uint8_t** tris, uint8_t** verts) {
    void* world = g_coll_world.load();
    return world && o_polys ? o_polys(world, box, max, tris, verts, 0) : 0;
}

void editor_select_item(const std::string& item) {
    {
        std::scoped_lock lk{g_item_mu};
        g_item_wanted = item;
    }
    g_want_item = true;
}

const FH2HudInterface* editor_hud() { return g_hud_ok ? g_hud : nullptr; }
void editor_hold_input(bool on) { g_hold = on; }

bool editor_camera(float out[3]) {
    if (!editor_is_on()) return false;
    std::scoped_lock lk{g_mu};
    if (!g_pose.valid) return false;
    for (int k = 0; k < 3; ++k) out[k] = g_pose.pos[k];
    return true;
}
void editor_set_range(double m) { g_range = m; }
bool editor_is_on() { return g_on.load() || g_want.load() != nullptr; }
bool editor_hud_on_screen() { return g_hud_ok && g_hud && (g_hud->hud_status(g_mod) & FH2_HUD_ON_SCREEN) != 0; }
bool editor_screens_ok() { return g_hud_ok && g_hud && (g_hud->hud_status(g_mod) & FH2_HUD_AVAILABLE) != 0; }
bool editor_driving() { return g_driving.load(); }

void editor_press(uint32_t xinput_bits, unsigned long ms) {
    g_press_bits  = xinput_bits;
    g_press_until = GetTickCount() + ms;
}

// API 12's open_map and fast_travel: the game's map and fast travel, through the platform (it owns their hook)
bool api12(size_t end) { return g_api->api_version >= 12 && g_api->size >= end; }
void editor_open_map() {
    if (!api12(offsetof(FH2ModApi, open_map) + sizeof g_api->open_map) || !g_api->open_map || !g_api->open_map(g_mod))
        logf("route: VIEW MAP: the platform can't open the map");
}
bool editor_fast_travel(const float at[3]) {
    return api12(offsetof(FH2ModApi, fast_travel) + sizeof g_api->fast_travel) && g_api->fast_travel && g_api->fast_travel(g_mod, at);
}

void editor_start_when_driving() {
    if (g_hooked.load()) g_start_at = GetTickCount() + 5 * 60 * 1000;   // within five minutes
}

void editor_take_photo(const std::string& layout) {
    {
        std::scoped_lock lk{g_item_mu};
        g_photo_for = layout;
    }
    g_want_photo = true;
    editor_toggle();
}

void editor_view(bool on, const float at[3], float yaw, float span) {
    if (at) {
        g_view_span = span;
        std::scoped_lock lk{g_view_mu};
        std::memcpy(g_view_at, at, sizeof g_view_at);
        g_view_yaw = yaw;
    }
    if (!g_hooked.load()) return;
    if (on && !g_on.load() && !g_want.load()) g_want_view = true, g_toggle = true;
    if (!on && g_on.load() && g_view_only.load()) g_toggle = true;
}
bool editor_view_only() { return g_view_only.load() || g_want_view.load(); }

// The ground's surface (the collision triangle's word 0) under (x, z), near height y: false if there's none.
bool editor_surface_at(float x, float z, float y, uint32_t* surface, float* ground) {
    void* world = g_coll_world.load();
    if (!world || !o_polys) return false;
    alignas(16) float box[8] = {x - 0.2f, y - 6, z - 0.2f, 0, x + 0.2f, y + 6, z + 0.2f, 0};
    static uint8_t* tris[256];
    static uint8_t* verts[256];
    const int n = o_polys(world, box, 256, tris, verts, 0);
    float best = 1e9f;
    bool found = false;
    for (int i = 0; i < n && i < 256; ++i) {
        const uint8_t* t = tris[i];
        const float* v   = reinterpret_cast<const float*>(verts[i]);
        if (!t || !v) continue;
        float p[3][4];
        bool ok = true;
        for (int k = 0; k < 3; ++k) ok = ok && peek(v + rd<uint32_t>(t, 4 + 4 * k) * 4, 0, &p[k]);
        if (!ok) continue;
        // (x, z) in the triangle's ground plan, and its height there
        const float d  = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) + (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
        if (std::fabs(d) < 1e-6f) continue;   // a wall
        const float a  = ((p[1][2] - p[2][2]) * (x - p[2][0]) + (p[2][0] - p[1][0]) * (z - p[2][2])) / d;
        const float b  = ((p[2][2] - p[0][2]) * (x - p[2][0]) + (p[0][0] - p[2][0]) * (z - p[2][2])) / d;
        const float c  = 1 - a - b;
        if (a < 0 || b < 0 || c < 0) continue;
        const float h = a * p[0][1] + b * p[1][1] + c * p[2][1];
        if (std::fabs(h - y) < best) best = std::fabs(h - y), *surface = rd<uint32_t>(t, 0), *ground = h, found = true;
    }
    return found;
}

void editor_toggle() {
    if (g_hooked.load()) g_toggle = true;
}

// The world loads around the player's car: the editor's camera flown further than ~400 m from it saw haze, nothing
// drawn. The game's own streaming focus moves that: SetStreamingFocus 0xF92360(player, const float pos[4]) (the
// player's +0x430, told to its streamer at +0x358, vtable +0x270), as its fast travel loads the destination before
// moving the car (game+0x960824); 0xF922F0(player) gives it back to the car. While the camera's over 250 m from the car
// the focus follows it (set again once it's moved 40 m); back near the car, or the editor off, it's the car's again.
constexpr uintptr_t kSetFocus = 0xF92360, kClearFocus = 0xF922F0;
struct FocusCall {
    const float* at;   // null: back to the car
};
// the two functions' first bytes, checked once before either is called (another game build: never called)
bool focus_code_ok() {
    static const int ok = [] {
        static const uint8_t set[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0xC5, 0xF8, 0x28, 0x02, 0x48, 0x8B, 0xD9};
        static const uint8_t clr[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x89, 0x58, 0x03, 0x00, 0x00};
        const bool good = std::memcmp(reinterpret_cast<void*>(g_base + kSetFocus), set, sizeof set) == 0 &&
                          std::memcmp(reinterpret_cast<void*>(g_base + kClearFocus), clr, sizeof clr) == 0;
        if (!good) logf("editor: the game's streaming focus code isn't as expected; the world loads around the car only");
        return good ? 1 : 0;
    }();
    return ok != 0;
}
void focus_call(void* a) {
    if (!focus_code_ok()) return;
    const float* at = static_cast<FocusCall*>(a)->at;
    void* pm = rd<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager));
    void* player = pm ? reinterpret_cast<void* (*)(void*, int)>(g_base + rva::kLocalPlayer)(pm, 0) : nullptr;
    if (!player) return;
    if (at) {
        alignas(16) float p[4] = {at[0], at[1], at[2], 1};
        reinterpret_cast<void (*)(void*, const float*)>(g_base + kSetFocus)(player, p);
    } else {
        reinterpret_cast<void (*)(void*)>(g_base + kClearFocus)(player);
    }
}
void streaming_focus_frame(bool on) {
    static bool focused = false;
    static float last[3] = {};
    float cam[3], car[3], fwd[3];
    const bool away = on && editor_camera(cam) && world_car_pose(car, fwd) && std::hypot(cam[0] - car[0], cam[2] - car[2]) > 250.f;
    if (away) {
        if (!focused || std::hypot(cam[0] - last[0], cam[2] - last[2]) > 40.f) {
            FocusCall fc{cam};
            if (call_guarded(focus_call, &fc)) {
                if (!focused) tracef("editor: the world loads around the camera (%.0f m from the car)", std::hypot(cam[0] - car[0], cam[2] - car[2]));
                focused = true;
                std::memcpy(last, cam, sizeof last);
            }
        }
    } else if (focused) {
        FocusCall fc{nullptr};
        call_guarded(focus_call, &fc);
        focused = false;
        tracef("editor: the world loads around the car again");
    }
}

void editor_world_frame() {
    static bool was_on = false;
    env_world_frame();
    streaming_focus_frame(g_on.load() && !g_view_only.load());
    if (!g_on.load()) {
        if (was_on) world_ghosts({});   // the editor's gone: what it held too
        was_on = false;
        return;
    }
    was_on = true;
    if (g_view_only.load()) return;
    static bool failed = false;
    if (!failed && !call_guarded(cursor_frame, nullptr)) {
        failed = true;
        logf("editor: the cursor's ray crashed; no cursor until the game restarts");
    }
}

std::string editor_raytest(float x, float z, float top) { return raytest_impl(x, z, top); }

// (testing, "wallscan x z r") the world's collision triangles around (x, z), r metres each way, in 50 m tiles: per
// surface (the record's word 0), how many, how many stand upright, the tallest upright one's top and bottom and where
std::string editor_wallscan(float x, float z, float r) {
    void* world = g_coll_world.load();
    if (!world || !o_polys) return "no collision world yet";
    if (r < 0) {   // (wallscan x z -1) the raw records of the triangles in a 4 m box at the ground there
        std::vector<uint8_t*> tris(512), verts(512);
        alignas(16) float box[8] = {x - 2, -300, z - 2, 0, x + 2, 1500, z + 2, 0};
        const int n = o_polys(world, box, 512, tris.data(), verts.data(), 0);
        std::string out = "records:";
        char b[300];
        for (int i = 0; i < n && i < 24; ++i) {
            uint32_t w[8] = {};
            peek(tris[static_cast<size_t>(i)], 0, &w);
            float nn[3];
            std::memcpy(nn, &w[4], 12);
            std::snprintf(b, sizeof b, "\n  %08X  %u %u %u  n(%.2f %.2f %.2f)  w7 %08X  rec %p verts %p", w[0], w[1], w[2], w[3], nn[0], nn[1], nn[2], w[7],
                          static_cast<void*>(tris[static_cast<size_t>(i)]), static_cast<void*>(verts[static_cast<size_t>(i)]));
            out += b;
            const float* vv = reinterpret_cast<const float*>(verts[static_cast<size_t>(i)]);
            for (int k = 1; k <= 3; ++k) {
                float q[4] = {};
                peek(vv + w[k] * 4, 0, &q);
                { uint32_t wb; std::memcpy(&wb, &q[3], 4); std::snprintf(b, sizeof b, " (%.2f %.2f %.2f w %08X)", q[0], q[1], q[2], wb); }
                out += b;
            }
        }
        return out;
    }
    struct Stat {
        int n = 0, up = 0;
        float lo = 1e9f, hi = -1e9f, at[2] = {};
    };
    std::map<uint32_t, Stat> st;
    std::vector<uint8_t*> tris(10000), verts(10000);
    int dropped = 0;
    for (float tx = x - r; tx < x + r; tx += 50)
        for (float tz = z - r; tz < z + r; tz += 50) {
            alignas(16) float box[8] = {tx, -300, tz, 0, tx + 50, 1500, tz + 50, 0};
            const int n = o_polys(world, box, 10000, tris.data(), verts.data(), 0);
            {   // what the collision hook lets through of them now (the invisible walls taken out while Hot Wheels pieces are out)
                std::vector<uint8_t*> t2(tris.begin(), tris.begin() + std::max(0, n)), v2(verts.begin(), verts.begin() + std::max(0, n));
                dropped += n - worldmodels_filter_walls(n, t2.data(), v2.data());
            }
            for (int i = 0; i < n && i < 10000; ++i) {
                const uint8_t* t = tris[static_cast<size_t>(i)];
                const float* v   = reinterpret_cast<const float*>(verts[static_cast<size_t>(i)]);
                if (!t || !v) continue;
                const uint32_t surf = rd<uint32_t>(t, 0);
                const uint32_t i0 = rd<uint32_t>(t, 4), i1 = rd<uint32_t>(t, 8), i2 = rd<uint32_t>(t, 0xC);
                float p[3][4];
                if (!peek(v + i0 * 4, 0, &p[0]) || !peek(v + i1 * 4, 0, &p[1]) || !peek(v + i2 * 4, 0, &p[2])) continue;
                const float e1[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, e2[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
                const float nn[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
                const float len = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                Stat& q = st[surf];
                ++q.n;
                if (len > 1e-6f && std::fabs(nn[1] / len) < 0.2f) {
                    ++q.up;
                    const float lo = std::min({p[0][1], p[1][1], p[2][1]}), hi = std::max({p[0][1], p[1][1], p[2][1]});
                    if (hi - lo > q.hi - q.lo) q.lo = lo, q.hi = hi, q.at[0] = p[0][0], q.at[1] = p[0][2];
                }
            }
        }
    std::string out;
    char b[200];
    std::snprintf(b, sizeof b, "collision around (%.0f, %.0f) +-%.0f m (%d invisible-wall triangles taken out now):", x, z, r, dropped);
    out += b;
    for (const auto& [surf, q] : st) {
        std::snprintf(b, sizeof b, "\n  surface %08X: %d triangles, %d upright", surf, q.n, q.up);
        out += b;
        if (q.up) std::snprintf(b, sizeof b, "; tallest %.0f m (y %.0f..%.0f) at (%.0f, %.0f)", q.hi - q.lo, q.lo, q.hi, q.at[0], q.at[1]), out += b;
    }
    return out;
}

void editor_camto(const float pos[3], float yaw_deg, float pitch_deg) {   // (testing)
    Fly& f = g_fly;   // (racy: the camera's thread reads it; testing only)
    for (int k = 0; k < 3; ++k) f.pos[k] = pos[k];
    f.yaw = yaw_deg / 57.2957795f, f.pitch = pitch_deg / 57.2957795f, f.yaw_rate = f.pitch_rate = 0;
    for (float& v : f.vel) v = 0;
}
std::string editor_held_info() {   // (testing)
    if (float cam[3]; !editor_camera(cam)) return "";   // the editor's not open
    std::scoped_lock lk{g_mu};
    return g_held_info;
}

std::string editor_snaptest(const std::string& name, const float at[3], const float rot[3]) {   // (testing)
    float pos[3] = {at[0], at[1], at[2]}, r[3] = {rot[0], rot[1], rot[2]};
    char b[400];
    if (is_prefab(name)) {   // a prefab held there, turned so: where it snaps (its pieces' moves; as held_now)
        std::vector<Prop> props;
        const std::string err = prefab_load(name.substr(std::strlen(kPrefab)), &props);
        if (!err.empty() || props.empty()) return "prefab: " + (err.empty() ? std::string("empty") : err);
        Held h;
        for (const Prop& p : props) {
            Part q;
            q.name = p.name;
            std::memcpy(q.off, p.pos, sizeof q.off), std::memcpy(q.rot, p.rot, sizeof q.rot);
            h.parts.push_back(q);
        }
        std::memcpy(h.turn, r, sizeof h.turn);
        std::vector<GhostPart> parts = held_parts_at(h, pos);
        const std::vector<GhostPart> was = parts;
        const float none[3] = {};
        if (!snap_group(parts, 0, none)) return "prefab: no piece within reach of a snap";
        std::snprintf(b, sizeof b, "prefab snaps: moved (%.2f, %.2f, %.2f)", parts[0].pos[0] - was[0].pos[0], parts[0].pos[1] - was[0].pos[1],
                      parts[0].pos[2] - was[0].pos[2]);
        std::string out = b;
        for (const GhostPart& g : parts) {
            std::snprintf(b, sizeof b, "\n  %s at (%.2f, %.2f, %.2f)", g.name.c_str(), g.pos[0], g.pos[1], g.pos[2]);
            out += b;
        }
        return out;
    }
    if (support_piece(name)) {   // a support: where it goes under a track
        if (!attach_support(name, pos, pos, r)) return "support: no track piece's road within reach";
        std::snprintf(b, sizeof b, "support goes at (%.2f, %.2f, %.2f), turned %.1f", pos[0], pos[1], pos[2], r[0]);
        return b;
    }
    if (const auto* mine = track_ends(name)) {   // a track piece: where it joins, and how well (its end on the other's)
        if (!attach_track(name, pos, r, Pose{}, pos, r)) {
            std::snprintf(b, sizeof b, "track piece: no free end within %.0f m of its ends", kTrackReach);
            return b;
        }
        float gap = 1e9f, facing = 0, ups = 0;
        const auto poses = world_poses();
        for (const PackEnd& e : *mine) {
            const WorldEnd w = end_in_world(pos, r, e);
            for (const PropPose& p : poses)
                if (const auto* ends = track_ends(p.name))
                    for (const PackEnd& o : *ends) {
                        const WorldEnd t = end_in_world(p.pos, p.rot, o);
                        if (const float d = dist3(w.point, t.point); d < gap) gap = d, facing = dot3(w.out, t.out), ups = dot3(w.up, t.up);
                    }
        }
        std::snprintf(b, sizeof b, "track piece joins at (%.2f, %.2f, %.2f), turned (%.1f, %.1f, %.1f); ends %.3f m apart, facing %.4f (-1: straight on), ups %.4f",
                      pos[0], pos[1], pos[2], r[0], r[1], r[2], gap, facing, ups);
        return b;
    }
    if (!attach_box(name, pos, r, pos, r)) std::snprintf(b, sizeof b, "no snap from (%.2f, %.2f, %.2f)", at[0], at[1], at[2]);
    else std::snprintf(b, sizeof b, "snaps from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f), turned (%.0f, %.0f, %.0f)", at[0], at[1], at[2], pos[0], pos[1], pos[2], r[0], r[1], r[2]);
    return b;
}

std::string editor_aimtest(const std::string& name, const float o[3], const float d[3], const float rot[3]) {   // (testing)
    Pose pose;
    pose.valid = true;
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int k = 0; k < 3; ++k) pose.pos[k] = o[k], pose.fwd[k] = d[k] / l;
    float out[3] = {};
    char b[200];
    if (snap_aimed_ray(name, rot, pose, out)) std::snprintf(b, sizeof b, "aimed at a sphere: the piece goes to (%.2f, %.2f, %.2f)", out[0], out[1], out[2]);
    else std::snprintf(b, sizeof b, "no sphere on that line");
    return b;
}

} // namespace el
