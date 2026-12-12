// CREATE ROUTE, as FH5's route creator (docs/fh5-creator.md): a custom race with only you in it. You drive the route;
// where you started is the start line.
//
//   X     place a checkpoint: the car stops, the left stick slides the gate across the road, RT / LT make it wider or
//         narrower, A confirms (driving carries on), B cancels
//   Y     the game's own rewind: what's driven after where it rewinds to is erased, and the checkpoints there with it
//   View  the Blueprint Builder (the editor); leaving it asks RESUME ROUTE
//   Menu  ROUTE OPTIONS: Place Finish Line, View Map, Blueprint Builder,
//         Delete All Objects, Redraw Route, Quit
// Driving back across the start line (two checkpoints and 300 m on) makes it a circuit. Either way: SAVE ROUTE (its
// outline on a blueprint, its name and length; A names it with the keyboard and saves it), then ROUTE CREATION
// COMPLETE: Create Event With This Route (the event page, EVENTLAB: name, description, route, event settings, custom
// flyer, test drive, publish), Edit Route, Quit. MY EVENTS' Edit Event opens the event page for a saved one.
//
// Its screens are the HUD layer's canvas (canvas.cpp). While a menu, a dialog or a checkpoint is up the car is held
// (no driving input, stopped) and the controller's buttons are a pad layer's, so the game doesn't see them; while
// driving, only X, Menu and View are. Presses are read with XInput in the world update, on the game's thread.
#include "sounds.hpp"
#include "community.hpp"
#include "route.hpp"

#include "canvas.hpp"
#include "kbm.hpp"
#include "editor.hpp"
#include "env.hpp"
#include "eventlab.hpp"
#include "fh2mod_pad.h"
#include "game.hpp"
#include "keyboard.hpp"
#include "layout.hpp"
#include "pictures.hpp"
#include "evoptions.hpp"
#include "gamerace.hpp"
#include "smoke.hpp"
#include "world.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace el {
namespace {

// the pad layers: while driving in route mode (X, Menu, View), while its menus are up (everything a menu needs), the
// editor's, and a race's (its d-pad)
constexpr uint32_t kDriveButtons = FH2_PAD_X | FH2_PAD_START | FH2_PAD_BACK;
constexpr uint32_t kMenuButtons  = FH2_PAD_A | FH2_PAD_B | FH2_PAD_X | FH2_PAD_Y | FH2_PAD_START | FH2_PAD_BACK | FH2_PAD_LB | FH2_PAD_RB |
                                  FH2_PAD_DPAD_UP | FH2_PAD_DPAD_DOWN | FH2_PAD_DPAD_LEFT | FH2_PAD_DPAD_RIGHT | FH2_PAD_LTHUMB | FH2_PAD_RTHUMB;
constexpr uint32_t kEditorButtons = FH2_PAD_START | FH2_PAD_A | FH2_PAD_B | FH2_PAD_X | FH2_PAD_Y | FH2_PAD_LB | FH2_PAD_RB | FH2_PAD_DPAD_UP |
                                    FH2_PAD_DPAD_DOWN | FH2_PAD_DPAD_LEFT | FH2_PAD_DPAD_RIGHT | FH2_PAD_BACK | FH2_PAD_LTHUMB |
                                    FH2_PAD_RTHUMB;
constexpr size_t kMaxCheckpoints = 250;
constexpr float kMaxLength       = 64400.f;   // metres: ROUTE LENGTH's bar, as FH5's
constexpr float kCircuitAfter    = 100.f;     // metres driven before the start line closes a circuit
constexpr float kCarHeight       = 0.45f;     // the car's middle above the ground
constexpr float kCarWidth = 2.f;   // metres, about a car's width
constexpr float kHalfDefault = 2.f * kCarWidth, kHalfMin = 1.5f, kHalfMax = 20.f;   // a gate's half width: 4 cars wide to start, at least a car's
// XInput's bits
constexpr uint16_t kUp = 0x1, kDown = 0x2, kLeft = 0x4, kRight = 0x8, kStart = 0x10, kView = 0x20, kA = 0x1000, kB = 0x2000, kX = 0x4000;

const FH2PadInterface* g_pad = nullptr;
bool g_pad_latch             = false;   // version 2: latched layers

enum class Mode { Off, Drive, Place, Save, Event };
std::atomic<bool> g_on{false};           // route mode (any of its screens)
std::atomic<int> g_mode_shared{0};       // g_mode, for other threads (the pad layers)
size_t layout_prop_count() {
    std::scoped_lock lk{g_layout_mu};
    return g_layout.size();
}
std::atomic<DWORD> g_start_until{0};     // the hub's CREATE ROUTE: start once driving
std::atomic<DWORD> g_event_until{0};     // MY EVENTS' Edit Event: the event page once driving
std::atomic<DWORD> g_rename_until{0};    // MY EVENTS' Rename race: the keyboard once driving

// ---- the world update's own -----------------------------------------------------------------------------------
Mode g_mode = Mode::Off;
Route g_r;
std::vector<size_t> g_gate_at;   // each gate's place on the line (its points then): a rewind past it takes it away
float g_len = 0;
float g_last[3] = {};
bool g_have_last = false;
Gate g_pend;                     // the checkpoint being placed (at the car)
float g_slide = 0;               // its middle, metres right of the car
float g_road_l = kHalfMax, g_road_r = kHalfMax;   // the road's edges, metres left and right of the car
int g_ev_row = 0;
bool g_shown = false;            // our layer's up
bool g_held  = false;            // we hold the car (editor_hold_input)
uint16_t g_pad_was = 0;
std::atomic<bool> g_testing{false};   // a test drive is on: the event page comes back after it
DWORD g_save_at    = 0;          // SAVE ROUTE shows from then (the finish's picture is taken first)
std::string layout_file();
void event_frame(uint16_t press);
void save_screen();

struct XPad {
    DWORD packet;
    uint16_t buttons;
    uint8_t lt, rt;
    int16_t lx, ly, rx, ry;
};
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XPad*);
XPad read_pad() {
    static XInputGetStateFn fn = nullptr;
    static bool tried          = false;
    if (!tried) {
        tried     = true;
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) m = LoadLibraryExW(L"xinput9_1_0.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m) fn = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
    }
    XPad all{};
    DWORD pid = 0;
    if (HWND w = GetForegroundWindow()) GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return all;
    for (DWORD i = 0; fn && i < 4; ++i) {
        XPad p{};
        if (fn(i, &p) != 0) continue;
        all.buttons |= p.buttons;
        all.lt = std::max(all.lt, p.lt), all.rt = std::max(all.rt, p.rt);
        if (std::abs(p.lx) > std::abs(all.lx)) all.lx = p.lx;
        if (std::abs(p.ly) > std::abs(all.ly)) all.ly = p.ly;
    }
    kbm_add(&all.buttons, &all.lt, &all.rt, &all.lx, &all.ly);   // FH2 Mouse & Keyboard's keys (kbm.cpp), polled each frame
    return all;
}
float stick(int16_t v) {
    const float f = v / 32767.f, a = std::fabs(f);
    return a < 0.25f ? 0.f : (a - 0.25f) / 0.75f * (f < 0 ? -1.f : 1.f);
}
float trig(uint8_t v) { return v > 30 ? (v - 30) / 225.f : 0.f; }


Gate gate_at_car(const float pos[3], const float fwd[3]) {
    Gate g;
    g.pos[0] = pos[0], g.pos[1] = pos[1] - kCarHeight, g.pos[2] = pos[2];
    g.yaw    = std::atan2(fwd[0], fwd[2]) * 180.f / 3.14159265f;
    g.half   = kHalfDefault;
    return g;
}

// Whether the car went forward across gate g between a and b, within its width.
bool crossed(const Gate& g, const float a[3], const float b[3]) {
    const float y = g.yaw * 3.14159265f / 180.f, fx = std::sin(y), fz = std::cos(y);
    const float sa = (a[0] - g.pos[0]) * fx + (a[2] - g.pos[2]) * fz, sb = (b[0] - g.pos[0]) * fx + (b[2] - g.pos[2]) * fz;
    if (!(sa < 0 && sb >= 0)) return false;
    const float t = sa / (sa - sb);
    const float x = a[0] + (b[0] - a[0]) * t - g.pos[0], z = a[2] + (b[2] - a[2]) * t - g.pos[2];
    const float side = x * fz - z * fx;   // across the gate
    return std::fabs(side) <= g.half + 2 && std::fabs(a[1] - g.pos[1]) < 20;
}

std::string default_title(int type) { return type == kRouteCircuit ? "EVENTLAB CIRCUIT" : "EVENTLAB SPRINT"; }
std::string upper(const std::string& s) { return text_upper(s); }
std::string km_text(float m) {
    // L10N(max=12): a route's length in kilometres, in capitals (the event page and the route's save screen); {km} is the number, one decimal
    return fh2_fill(FH2_TR(g_api, g_mod, "route.length.km", "{km} KM"), {{"km", fh2_number(g_api, m / 1000.f, 1)}});
}

void set_mode(Mode m) {
    g_mode        = m;
    g_mode_shared = static_cast<int>(m);
}

// the car held still (no driving input, no speed) while a screen's up
void hold_car(bool on) {
    if (on != g_held) editor_hold_input(on);
    g_held = on;
    if (on) world_car_push(0);
}

bool g_hiding = false;   // we hold the game's HUD hidden
void layer(bool on, bool hide_game_hud) {
    const FH2HudInterface* hud = editor_hud();
    if (!hud) return;
    if (on) {
        if (!g_shown) {
            ui::clear();
            hud->show_hud_layer(g_mod, FH2_HUD_PART_CANVAS);
            g_shown = true;
        }
        if (hide_game_hud != g_hiding) hud->hold_game_hud(g_mod, hide_game_hud ? 1 : 0), g_hiding = hide_game_hud;
        hud->hud_status(g_mod);
    } else {
        if (g_shown) {
            ui::clear();
            ui::flush();
            hud->show_hud_layer(g_mod, 0);
        }
        if (g_hiding) hud->hold_game_hud(g_mod, 0), g_hiding = false;
        g_shown = false;
    }
}

void save_now(const char* why) {
    std::string name, err;
    {
        std::scoped_lock lk{g_layout_mu};
        g_route = g_r;
        if (const float cut = route_untangle(g_route); cut > 0.f) logf("route: %.0f m of knots cut from the line", cut);
        name    = g_layout_name;
        if (name.empty() || name == "untitled") {
            SYSTEMTIME t;
            GetLocalTime(&t);
            char b[64];
            std::snprintf(b, sizeof b, "route-%04d%02d%02d-%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
            name = b;
        }
        err = layout_save(name);
        if (err.empty()) g_layout_name = name;
    }
    if (!err.empty()) {
        logf("route: couldn't save (%s): %s", why, err.c_str());
        // L10N(max=90): a message at the bottom of the screen in route mode
        ui::toast(FH2_TR(g_api, g_mod, "route.toast.saveFailed", "The route couldn't be saved"));
    }
}

// Route mode over. Unless `keep` (a test drive, which needs it), what it put in the world goes with it, as FH5 leaves
// free roam as it was: the props placed in the Blueprint Builder, the gates' flags and flares (saved: MY EVENTS has it).
void stop(const char* why, bool keep = false) {
    if (g_mode == Mode::Off) return;
    if (!keep) world_unload_all();
    if (g_mode == Mode::Place) world_ghosts({}), smoke_preview(nullptr, nullptr), editor_view(false, nullptr, 0);
    ui::dialog_close();
    env_restore();
    hold_car(false);
    layer(false, false);
    set_mode(Mode::Off);
    g_on = false;
    logf("route: off (%s)", why);
}

// ---- the keyboard's answers (on its thread) --------------------------------------------------------------------
enum class Ask { None, RouteName, EventName, Description, Rename };
std::atomic<int> g_kb{0};   // 1 asking, 2 typed, 3 kept
std::mutex g_kb_mu;
std::string g_kb_text;
Ask g_ask = Ask::None;
void ask(Ask what, const char* title, const char* desc, const std::string& text) {
    g_ask = what;
    g_kb  = 1;
    if (!keyboard_open(title, desc, text, [](void*, bool typed, const char* t) {
            {
                std::scoped_lock lk{g_kb_mu};
                g_kb_text = t ? t : "";
            }
            g_kb = typed ? 2 : 3;
        }))
        g_kb = 3;
}
// a race's name: capitals, the game's race names' letters, 22 at most
std::string race_name(const std::string& typed) {
    static const char kLetters[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-'&!.";
    std::string out;
    for (char c : typed) {
        const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (std::strchr(kLetters, u) && out.size() < 22) out += u;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(0, 1);
    return out;
}
void completed_dialog();
void open_event();
void keyboard_frame() {
    const int st = g_kb.load();
    if (st < 2) return;
    g_kb = 0;
    std::string typed;
    {
        std::scoped_lock lk{g_kb_mu};
        typed = g_kb_text;
    }
    const Ask what = g_ask;
    g_ask          = Ask::None;
    g_pad_was      = 0xFFFF;   // Enter's A (or the keyboard's) isn't a press for the page under it
    if (what == Ask::Description) {
        if (st == 2) g_r.description = typed.substr(0, 200), save_now("description");
        return;
    }
    if (what == Ask::None) return;
    const std::string name = st == 2 ? race_name(typed) : std::string();
    if (!name.empty()) g_r.title = name;
    if (g_r.title.empty()) g_r.title = default_title(g_r.type);
    save_now("name");
    logf("route: the race is named \"%s\"", g_r.title.c_str());
    if (what == Ask::RouteName) completed_dialog();
    if (what == Ask::Rename) stop("renamed");
}

// ---- the route --------------------------------------------------------------------------------------------------
void show_route() { world_set_route(g_r); }

// Its length along the line driven.
float line_length(const std::vector<float>& line) {
    float len = 0;
    for (size_t i = 3; i + 2 < line.size(); i += 3) {
        const float dx = line[i] - line[i - 3], dz = line[i + 2] - line[i - 1];
        len += std::sqrt(dx * dx + dz * dz);
    }
    return len;
}

// A rewind (or anything else that moves the car a long way at once): the line is cut back to where the car is now,
// and the checkpoints placed after that go with it.
void rewound(const float pos[3]) {
    auto& line     = g_r.line;
    const size_t n = line.size() / 3;
    size_t keep    = n;
    float best     = 40.f * 40.f;
    for (size_t k = 0; k < n; ++k) {
        const float ex = line[k * 3] - pos[0], ez = line[k * 3 + 2] - pos[2], e = ex * ex + ez * ez;
        if (e < best) best = e, keep = k + 1;
    }
    if (keep >= n) return;   // not back along the route: nothing to erase
    line.resize(keep * 3);
    size_t gates = g_r.gates.size();
    while (gates > 1 && g_gate_at.size() >= gates && g_gate_at[gates - 1] > keep) --gates;
    const size_t dropped = g_r.gates.size() - gates;
    g_r.gates.resize(gates);
    g_gate_at.resize(gates);
    g_len = line_length(line);
    show_route();
    logf("route: rewound: the line back to %zu points (%.0f m), %zu checkpoints taken away", keep, g_len, dropped);
}

void finish(int type, const float pos[3], const float fwd[3]) {
    if (type == kRouteSprint) {
        g_r.gates.push_back(gate_at_car(pos, fwd));
        g_gate_at.push_back(g_r.line.size() / 3);
    }
    g_r.type   = type;
    g_r.length = g_len;
    show_route();
    save_now("finish");   // its file (named route-<date>), and its picture: the road ahead at the finish
    pictures_take("layouts", layout_file());
    g_save_at = GetTickCount() + 600;
    set_mode(Mode::Save);
    logf("route: %s finished: %zu checkpoints, %.0f m", type == kRouteCircuit ? "circuit" : "sprint", g_r.gates.size() - 1, g_len);
}

// Back to driving it (EDIT ROUTE, B on SAVE ROUTE): a sprint's finish line goes, and it's open again.
void reopen() {
    if (g_r.type == kRouteSprint && g_r.gates.size() > 1) g_r.gates.pop_back(), g_gate_at.resize(g_r.gates.size());
    g_r.type    = kRouteNone;
    g_have_last = false;
    show_route();
    set_mode(Mode::Drive);
}

void start_drive(const float pos[3], const float fwd[3]) {
    g_r = Route{};
    g_r.gates.push_back(gate_at_car(pos, fwd));   // the start line
    g_gate_at   = {0};
    g_len       = 0;
    g_have_last = false;
    world_unload_after_race(false);   // it's being made: it stays
    show_route();
    set_mode(Mode::Drive);
    g_on = true;
    logf("route: started at (%.1f, %.1f, %.1f)", pos[0], pos[1], pos[2]);
}

// CREATE ROUTE (and CREATE/CHOOSE ROUTE for an event with no route yet): route mode with no start line. Drive where
// the route should start (the Blueprint Builder works meanwhile) and place it with X, as a checkpoint is placed; the
// route's drawn from there. An event's name and description are kept.
void start_free() {
    const std::string title = g_r.title, desc = g_r.description;
    g_r             = Route{};
    g_r.title       = title, g_r.description = desc;
    g_gate_at       = {};
    g_len           = 0;
    g_have_last     = false;
    world_unload_after_race(false);   // it's being made: it stays
    show_route();
    set_mode(Mode::Drive);
    g_on = true;
    // L10N(max=90): a message at the bottom of the screen as route mode starts; X is the pad's X button
    ui::toast(FH2_TR(g_api, g_mod, "route.toast.driveToStart", "Drive to where your route starts and press X to place the start line"), 5000);
    logf("route: started, no start line yet");
}

// ---- ROUTE OPTIONS and its dialogs --------------------------------------------------------------------------
void finish_dialog() {
    // L10N(max=90): a message at the bottom of the screen; X is the pad's X button
    if (g_r.gates.empty()) return ui::toast(FH2_TR(g_api, g_mod, "route.toast.startFirst", "Place the start line first (X)"), 3000);
    if (g_r.gates.size() < 2 && g_len < 100)
        // L10N(max=90): a message at the bottom of the screen, when the finish line is asked for too soon
        return ui::toast(FH2_TR(g_api, g_mod, "route.toast.tooShort", "Place a checkpoint or drive on a little first"), 3000);
    // L10N(max=28): a dialog's title, in capitals
    ui::dialog_open(FH2_TR(g_api, g_mod, "route.finish.title", "FINISH ROUTE"),
                    // L10N(max=200): the FINISH ROUTE dialog's message; Blueprint Builder is EventLab's object editor
                    FH2_TR(g_api, g_mod, "route.finish.message",
                           "Are you sure you want to place the finish line and continue? You can edit your route later, including any objects added "
                           "in Blueprint Builder."),
                    // L10N(max=24): a dialog's choice, in capitals
                    {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"),
                     // L10N(max=24): a dialog's choice, in capitals
                     FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                    [](int y) {
                        float pos[3], fwd[3];
                        if (y == 0 && world_car_pose(pos, fwd)) finish(kRouteSprint, pos, fwd);
                    });
}
// The route drawn again from its start line, the car there (its name and description kept).
// CREATE/CHOOSE ROUTE on an event with a route: the whole route goes, its start/finish line too, from where it
// started; the new start line's placed with X (start_free). REDRAW ROUTE keeps its start line.
bool g_redraw_free = false;
void redraw_here() {
    if (g_redraw_free) {
        g_redraw_free = false;
        start_free();
        return;
    }
    const Gate s = g_r.gates[0];
    const float fwd[3] = {std::sin(s.yaw * 3.14159265f / 180.f), 0, std::cos(s.yaw * 3.14159265f / 180.f)};
    const float pos[3] = {s.pos[0], s.pos[1] + kCarHeight, s.pos[2]};
    const std::string title = g_r.title, desc = g_r.description;
    start_drive(pos, fwd);
    g_r.title = title, g_r.description = desc;
}
// Back to the start line with the game's own fast travel (its loading screen); route mode waits (off, the world kept)
// and draws the route again from there once the car's down and the loading screen has gone (frame: g_travel_until):
// back on during the fast travel, creating's hold on the free-roam Drivatars kept the game's ai_spawning_disable_and_wait
// from ever finishing (tested: the loading screen stayed). Without it (an older platform):
// put there at once, as before.
std::atomic<DWORD> g_travel_until{0};
// The fast travel after the event page's CREATE/CHOOSE ROUTE dialog waits for the dialog's and the page's fades (0.2 s)
// to be over: the fast travel hides the canvas at once, and the game played the fades only when it showed again, the
// dialog and the page's dimming flashing up over route mode after the loading screen.
constexpr DWORD kDialogGone = 350;
std::atomic<DWORD> g_redraw_at{0};
DWORD g_travel_from = 0;   // when it was asked for: the HUD seen after that, the loading screen's gone
float g_travel_to[3] = {};
bool g_travel_blueprint = false;   // EDIT BLUEPRINT: the event page and the Blueprint Builder there, not the route drawn again
float g_travel_near = 60.f;        // how near the car has to come down to count as there (the road nearest the point)
void redraw() {
    // L10N(max=90): a message at the bottom of the screen (REDRAW ROUTE with no start line); X is the pad's X button
    if (g_r.gates.empty()) return ui::toast(FH2_TR(g_api, g_mod, "route.toast.noStartLine", "There's no start line yet: drive there and press X"), 3000);
    const Gate s = g_r.gates[0];
    std::memcpy(g_travel_to, s.pos, sizeof g_travel_to);
    g_travel_blueprint = false, g_travel_near = 60.f;
    // not saved: the route being drawn is thrown away, and the event's saved one stays until a new one is finished (a
    // redraw just after CREATE/CHOOSE ROUTE saved an empty route over the event's, its title with it); g_r, kept
    // through the fast travel, has the start line to draw from
    if (editor_fast_travel(s.pos)) {
        stop("to the start line", true);
        g_travel_until = GetTickCount() + 120 * 1000;
        g_travel_from  = GetTickCount();
        return;
    }
    world_teleport(s.pos);
    redraw_here();
}
// QUIT, saving the objects: a route not finished isn't saved, an event's own route (CREATE/CHOOSE ROUTE) stays as it was
// saved, and a new one's objects become an event with no route yet (MY EVENTS: Edit Event draws its route later).
void quit_saving() {
    std::string name, err;
    {
        std::scoped_lock lk{g_layout_mu};
        if (g_route.type == kRouteNone) g_route.title = g_r.title, g_route.description = g_r.description;
        name = g_layout_name;
        if (name.empty() || name == "untitled") {
            SYSTEMTIME t;
            GetLocalTime(&t);
            char b[64];
            std::snprintf(b, sizeof b, "route-%04d%02d%02d-%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
            name = b;
        }
        err = layout_save(name);
        if (err.empty()) g_layout_name = name;
    }
    if (!err.empty()) {
        logf("route: couldn't save the objects (%s)", err.c_str());
        // L10N(max=90): a message at the bottom of the screen (QUIT, SAVE AND QUIT)
        return ui::toast(FH2_TR(g_api, g_mod, "route.toast.objectsSaveFailed", "The objects couldn't be saved"));
    }
    logf("route: quit, the objects saved (%s)", name.c_str());
    world_set_route(Route{});
    stop("quit, objects saved");
}
void discard() {
    Route saved;
    std::vector<Prop> unused;
    std::string name;
    {
        std::scoped_lock lk{g_layout_mu};
        name = g_layout_name;
    }
    // the route as it was saved, or none
    if (name.empty() || name == "untitled" || !layout_load(name, &unused, &saved).empty()) saved = Route{};
    world_set_route(saved);
    stop("discarded");   // (the route as it was saved goes too: it's in MY EVENTS)
}
void route_options() {
    // L10N(max=28): the route mode menu's title (Start button), in capitals
    ui::dialog_open(FH2_TR(g_api, g_mod, "route.options.title", "ROUTE OPTIONS"), "",
                    // L10N(max=24): a choice in ROUTE OPTIONS, in capitals
                    {FH2_TR(g_api, g_mod, "route.options.finish", "PLACE FINISH LINE"),
                     // L10N(max=24): a choice in ROUTE OPTIONS (opens the game's map), in capitals
                     FH2_TR(g_api, g_mod, "route.options.map", "VIEW MAP"),
                     // L10N(max=24): a choice in ROUTE OPTIONS (EventLab's object editor), in capitals
                     FH2_TR(g_api, g_mod, "route.options.builder", "BLUEPRINT BUILDER"),
                     // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                     FH2_TR(g_api, g_mod, "route.options.deleteAll", "DELETE ALL OBJECTS"),
                     // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                     FH2_TR(g_api, g_mod, "route.options.redraw", "REDRAW ROUTE"),
                     // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                     FH2_TR(g_api, g_mod, "route.options.quit", "QUIT")},
                    [](int c) {
                        switch (c) {
                            case 0: return finish_dialog();
                            case 1:   // the game's map, as its map button opens it (route mode carries on when it closes)
                                return editor_open_map();
                            case 2: return editor_toggle();
                            case 3:
                                // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                                return ui::dialog_open(FH2_TR(g_api, g_mod, "route.options.deleteAll", "DELETE ALL OBJECTS"),
                                                       // L10N(max=200): the DELETE ALL OBJECTS dialog's message
                                                       FH2_TR(g_api, g_mod, "route.deleteAll.message",
                                                              "Are you sure you want to delete all of the objects placed in Blueprint Builder?"),
                                                       // L10N(max=24): a dialog's choice, in capitals
                                                       {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"),
                                                        // L10N(max=24): a dialog's choice, in capitals
                                                        FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                                                       [](int y) {
                                                           // L10N(max=90): a message at the bottom of the screen
                                                           if (y == 0) world_restore({}), ui::toast(FH2_TR(g_api, g_mod, "route.toast.allDeleted", "All objects deleted"));
                                                       });
                            case 4:
                                // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                                return ui::dialog_open(FH2_TR(g_api, g_mod, "route.options.redraw", "REDRAW ROUTE"),
                                                       // L10N(max=200): the REDRAW ROUTE dialog's message
                                                       FH2_TR(g_api, g_mod, "route.redraw.message",
                                                              "Are you sure you want to redraw your route? You'll go back to the start line."),
                                                       // L10N(max=24): a dialog's choice, in capitals
                                                       {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"),
                                                        // L10N(max=24): a dialog's choice, in capitals
                                                        FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                                                       [](int y) {
                                                           if (y == 0) redraw();
                                                       });
                            case 5:
                                // L10N(max=24): a choice in ROUTE OPTIONS and its dialog's title, in capitals
                                return ui::dialog_open(FH2_TR(g_api, g_mod, "route.options.quit", "QUIT"),
                                                       // L10N(max=200): the QUIT dialog's message; MY EVENTS and Edit Event are EventLab's menu and its choice
                                                       FH2_TR(g_api, g_mod, "route.quit.message",
                                                              "Do you want to save your objects before you quit? A route that isn't finished isn't saved: "
                                                              "MY EVENTS keeps the objects, and Edit Event there draws the route later."),
                                                       // L10N(max=24): a choice in the QUIT dialog, in capitals
                                                       {FH2_TR(g_api, g_mod, "route.quit.save", "SAVE AND QUIT"),
                                                        // L10N(max=24): a choice in the QUIT dialog, in capitals
                                                        FH2_TR(g_api, g_mod, "route.quit.discard", "QUIT WITHOUT SAVING"),
                                                        // L10N(max=24): a choice in the QUIT dialog, in capitals
                                                        FH2_TR(g_api, g_mod, "route.quit.cancel", "CANCEL")},
                                                       [](int y) {
                                                           if (y == 0) quit_saving();
                                                           else if (y == 1) discard();
                                                       });
                        }
                    });
}

void completed_dialog() {
    // L10N(max=28): a dialog's title once the finish line's placed and the route named, in capitals
    ui::dialog_open(FH2_TR(g_api, g_mod, "route.complete.title", "ROUTE CREATION COMPLETE"),
                    // L10N(max=200): the ROUTE CREATION COMPLETE dialog's message
                    FH2_TR(g_api, g_mod, "route.complete.message", "What would you like to do next?"),
                    // L10N(max=32): a choice in ROUTE CREATION COMPLETE, in capitals (opens the event page); keep it as short as you can
                    {FH2_TR(g_api, g_mod, "route.complete.createEvent", "CREATE EVENT WITH THIS ROUTE"),
                     // L10N(max=24): a choice in ROUTE CREATION COMPLETE, in capitals
                     FH2_TR(g_api, g_mod, "route.complete.edit", "EDIT ROUTE"),
                     // L10N(max=24): a choice in ROUTE CREATION COMPLETE, in capitals
                     FH2_TR(g_api, g_mod, "route.options.quit", "QUIT")},
                    [](int c) {
                        if (c == 0) open_event();
                        else if (c == 1) reopen();
                        else stop("route saved");
                    },
                    false);
}

// ---- the event page --------------------------------------------------------------------------------------------
// the rows' labels (as ui::kEvLabels, here in the game's language)
const char* ev_label(int row) {
    switch (row) {
        // L10N(max=24): the event page's row (renames the event), in capitals; also the name keyboard's title
        case 0: return FH2_TR(g_api, g_mod, "event.Name.label", "EDIT NAME");
        // L10N(max=24): the event page's row, in capitals; also the description keyboard's title
        case 1: return FH2_TR(g_api, g_mod, "event.Description.label", "DESCRIPTION");
        // L10N(max=24): the event page's row (draws the event's route), in capitals; also its dialog's title
        case 2: return FH2_TR(g_api, g_mod, "event.Route.label", "CREATE/CHOOSE ROUTE");
        // L10N(max=24): the event page's row (what racers' EVENT OPTIONS is locked at), in capitals; also its dialog's title
        case 3: return FH2_TR(g_api, g_mod, "event.Settings.label", "EVENT SETTINGS");
        // L10N(max=24): the event page's row (the event's objects in Blueprint Builder), in capitals
        case 4: return FH2_TR(g_api, g_mod, "event.Blueprint.label", "EDIT BLUEPRINT");
        // L10N(max=24): the event page's row (takes the event's flyer photo), in capitals
        case 5: return FH2_TR(g_api, g_mod, "event.Flyer.label", "CUSTOM FLYER");
        // L10N(max=24): the event page's row (drives the event as a race), in capitals; also its dialog's title
        case 6: return FH2_TR(g_api, g_mod, "event.TestDrive.label", "TEST DRIVE");
        // L10N(max=24): the event page's row, in capitals; also its dialog's title
        case 7: return FH2_TR(g_api, g_mod, "event.Publish.label", "PUBLISH");
    }
    return "";
}
// the rows' descriptions, under the page
const char* ev_desc(int row) {
    switch (row) {
        // L10N(max=300): the EDIT NAME row's description on the event page
        case 0: return FH2_TR(g_api, g_mod, "event.Name.description", "Change the name of your Event.");
        // L10N(max=300): the DESCRIPTION row's description on the event page
        case 1: return FH2_TR(g_api, g_mod, "event.Description.description", "Add a description of your Event.");
        // L10N(max=300): the CREATE/CHOOSE ROUTE row's description on the event page
        case 2: return FH2_TR(g_api, g_mod, "event.Route.description", "Drive your route again.");
        // L10N(max=300): the EVENT SETTINGS row's description on the event page; EVENT OPTIONS is the game's page before a race
        case 3: return FH2_TR(g_api, g_mod, "event.Settings.description", "Change the weather conditions, time of day and other settings: what racers' EVENT OPTIONS is set to.");
        case 4:
            // L10N(max=300): the EDIT BLUEPRINT row's description on the event page
            return FH2_TR(g_api, g_mod, "event.Blueprint.description",
                          "Add, move or remove your Event's objects in Blueprint Builder. You come back here when you leave it.");
        // L10N(max=300): the CUSTOM FLYER row's description on the event page; MY EVENTS is EventLab's list of events
        case 5: return FH2_TR(g_api, g_mod, "event.Flyer.description", "Take a photo for your Event's flyer: MY EVENTS shows it.");
        case 6:
            // L10N(max=300): the TEST DRIVE row's description on the event page
            return FH2_TR(g_api, g_mod, "event.TestDrive.description",
                          "Drive your Event, to make sure it can be finished. You have to complete a test drive before you can publish.");
        // L10N(max=300): the PUBLISH row's description on the event page; keep the folder name as it is
        case 7: return FH2_TR(g_api, g_mod, "event.Publish.description", "Publish your Event: it's put in fh2-mods\\EventLab\\published, ready to share.");
    }
    return "";
}
void open_event() {
    set_mode(Mode::Event);
    g_ev_row = 0;
    logf("route: the event page");
}

// SHARE (from PUBLISH's box): the event on the community server (community.cpp), test driven first
void share_event() {
            if (!g_r.tested)
                return ui::dialog_open(FH2_TR(g_api, g_mod, "event.Share.label", "SHARE"),
                                       // L10N(max=200): the SHARE dialog's message before a test drive's been completed
                                       FH2_TR(g_api, g_mod, "event.Share.untested", "Complete a test drive of your Event before you share it."),
                                       {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
            if (const std::string why = community_can_share(); !why.empty())
                return ui::dialog_open(FH2_TR(g_api, g_mod, "event.Share.label", "SHARE"), why, {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
            {
                std::string name;
                {
                    std::scoped_lock lk{g_layout_mu};
                    name = g_layout_name;
                }
                if (const std::string code = community_own_share_code("event", name); !code.empty())
                    // shared before by this player: its new version can replace it (its share code, downloads and favourites kept)
                    return ui::dialog_open(FH2_TR(g_api, g_mod, "event.Share.label", "SHARE"),
                                           // L10N(max=200): the SHARE dialog's message when the player shared this Event before; {code} is its share code (9 digits: 482 913 057); UPDATE and SHARE AS NEW are its choices
                                           fh2_fill(FH2_TR(g_api, g_mod, "event.Share.again", "You shared this Event before (share code {code}). UPDATE replaces it in COMMUNITY EVENTS, keeping its share code, downloads and favorites. SHARE AS NEW shares it again as another Event."),
                                                    {{"code", community_code_text(code)}}),
                                           // L10N(max=24): the SHARE dialog's choice that replaces the player's shared Event with this version, in capitals
                                           {FH2_TR(g_api, g_mod, "event.Share.update", "UPDATE"),
                                            // L10N(max=24): the SHARE dialog's choice that shares the Event again as a new one, in capitals
                                            FH2_TR(g_api, g_mod, "event.Share.asnew", "SHARE AS NEW"),
                                            FH2_TR(g_api, g_mod, "route.choice.cancel", "CANCEL")},
                                           [](int y) {
                                               if (y != 0 && y != 1) return;
                                               save_now("share");
                                               std::string n;
                                               {
                                                   std::scoped_lock lk{g_layout_mu};
                                                   n = g_layout_name;
                                               }
                                               community_share("event", n, y == 0);
                                               ui::toast(FH2_TR(g_api, g_mod, "event.Share.sending", "Sharing your Event..."));
                                           });
            }
            return ui::dialog_open(FH2_TR(g_api, g_mod, "event.Share.label", "SHARE"),
                                   // L10N(max=200): the SHARE dialog's message
                                   FH2_TR(g_api, g_mod, "event.Share.confirm", "Share your Event? Everyone on the community server can download and drive it."),
                                   {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"), FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                                   [](int y) {
                                       if (y != 0) return;
                                       save_now("share");
                                       std::string name;
                                       {
                                           std::scoped_lock lk{g_layout_mu};
                                           name = g_layout_name;
                                       }
                                       community_share("event", name);
                                       // L10N(max=90): a note at the bottom of the screen while SHARE uploads the event
                                       ui::toast(FH2_TR(g_api, g_mod, "event.Share.sending", "Sharing your Event..."));
                                   });
}

void publish() {
    std::string name;
    {
        std::scoped_lock lk{g_layout_mu};
        name = g_layout_name;
    }
    const std::string from = eventlab_folder("layouts"), to = eventlab_folder("published");
    CreateDirectoryA(to.c_str(), nullptr);
    g_r.published = true;
    save_now("publish");
    const bool ok = CopyFileA((from + "\\" + name + ".json").c_str(), (to + "\\" + name + ".json").c_str(), FALSE) != 0;
    CopyFileA((from + "\\" + name + ".swatchbin").c_str(), (to + "\\" + name + ".swatchbin").c_str(), FALSE);
    logf("route: %s published%s", name.c_str(), ok ? "" : " (couldn't copy its file)");
    if (ok)
        // L10N(max=28): a dialog's title after PUBLISH, in capitals
        ui::dialog_open(FH2_TR(g_api, g_mod, "event.published.title", "EVENT PUBLISHED"),
                        // L10N(max=200): the EVENT PUBLISHED dialog's message; keep the folder and file names (.json, .swatchbin, layouts) as they are
                        FH2_TR(g_api, g_mod, "event.published.message",
                               "Your Event is in fh2-mods\\EventLab\\published. Share its .json and .swatchbin files; others put them in their layouts folder."),
                        // L10N(max=24): a dialog's only choice, in capitals
                        {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
    else
        // L10N(max=28): a dialog's title when PUBLISH fails, in capitals
        ui::dialog_open(FH2_TR(g_api, g_mod, "event.publishFailed.title", "COULDN'T PUBLISH"),
                        // L10N(max=200): the COULDN'T PUBLISH dialog's message; keep the folder name as it is
                        FH2_TR(g_api, g_mod, "event.publishFailed.message", "The Event's file couldn't be copied to fh2-mods\\EventLab\\published."),
                        // L10N(max=24): a dialog's only choice, in capitals
                        {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
}

std::string layout_file() {
    std::scoped_lock lk{g_layout_mu};
    return g_layout_name;
}

// TEST DRIVE: the game's own race on the route, alone; the event page again after it (gamerace.cpp)
void test_drive() {
    if (!gamerace_available())
        return ui::dialog_open(ev_label(6),
                               // L10N(max=200): the TEST DRIVE dialog's message, when the Extra Options mod isn't installed; Extra Options is the mod's name
                               FH2_TR(g_api, g_mod, "event.TestDrive.needsExtraOptions2",
                                      "The test drive is the game's own race, which needs the Extra Options mod."),
                               // L10N(max=24): a dialog's only choice, in capitals
                               {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
    save_now("test drive");
    stop("test drive", true);
    g_testing = true;
    world_unload_after_race(false);
    gamerace_test_drive();
}

// EVENT SETTINGS: what the race's EVENT OPTIONS is set to and locked at (evoptions.cpp), a row each, d-pad left/right
// to change it; ANY or CURRENT leaves the row to the racer
std::string utf8_of(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
// L10N(max=24): EVENT SETTINGS' value of a setting left to the racer, in capitals
const char* setting_any() { return FH2_TR(g_api, g_mod, "event.Settings.any", "ANY"); }
std::string setting_value(int row) {
    switch (row) {
        case 0: {
            static const char* const kClasses[] = {"D", "C", "B", "A", "S1", "S2"};
            return g_r.car_class >= 0 && g_r.car_class < 6 ? kClasses[g_r.car_class] : setting_any();
        }
        case 1:
            for (const EvDivision& d : evoptions_divisions())
                if (d.id == g_r.car_division) {   // (in capitals, as the other values)
                    std::wstring w = d.name;
                    CharUpperBuffW(w.data(), static_cast<DWORD>(w.size()));
                    return utf8_of(w);
                }
            return setting_any();
        case 2: return g_r.race_drivatars >= 0 ? std::to_string(g_r.race_drivatars) : setting_any();
        case 3:
            switch (g_r.race_weather) {
                // L10N(max=24): EVENT SETTINGS' weather (as the game's EVENT OPTIONS has them), in capitals
                case 1: return FH2_TR(g_api, g_mod, "event.Settings.clear", "CLEAR");
                // L10N(max=24): EVENT SETTINGS' weather (as the game's EVENT OPTIONS has them), in capitals
                case 2: return FH2_TR(g_api, g_mod, "event.Settings.wet", "WET");
                // L10N(max=24): EVENT SETTINGS' weather (as the game's EVENT OPTIONS has them), in capitals
                case 3: return FH2_TR(g_api, g_mod, "event.Settings.rain", "RAIN");
                // L10N(max=24): EVENT SETTINGS' weather (as the game's EVENT OPTIONS has them), in capitals
                case 4: return FH2_TR(g_api, g_mod, "event.Settings.storm", "STORM");
            }
            // L10N(max=24): EVENT SETTINGS' weather or time of day left to the racer (the game's EVENT OPTIONS calls it Current), in capitals
            return FH2_TR(g_api, g_mod, "event.Settings.current", "CURRENT");
        case 4:
            switch (g_r.race_tod) {
                // L10N(max=24): EVENT SETTINGS' time of day (as the game's EVENT OPTIONS has them), in capitals
                case 1: return FH2_TR(g_api, g_mod, "event.Settings.sunrise", "SUNRISE");
                // L10N(max=24): EVENT SETTINGS' time of day (as the game's EVENT OPTIONS has them), in capitals
                case 2: return FH2_TR(g_api, g_mod, "event.Settings.midday", "MIDDAY");
                // L10N(max=24): EVENT SETTINGS' time of day (as the game's EVENT OPTIONS has them), in capitals
                case 3: return FH2_TR(g_api, g_mod, "event.Settings.sunset", "SUNSET");
                // L10N(max=24): EVENT SETTINGS' time of day (as the game's EVENT OPTIONS has them), in capitals
                case 4: return FH2_TR(g_api, g_mod, "event.Settings.midnight", "MIDNIGHT");
            }
            return FH2_TR(g_api, g_mod, "event.Settings.current", "CURRENT");
    }
    return {};
}
// EVENT SETTINGS: MORE OPTIONS' list (canvas.cpp list()) over the event page, a row each: d-pad left/right changes it,
// B closes it (and saves)
constexpr int kSetRows = 5;
bool g_settings_open   = false;
int g_set_row          = 0;
// The list's texts are the flyer's too (canvas.cpp fly_settings): whichever's hidden as they're set misses them, and
// showing it again with the same values told it nothing (the list came up empty). For a moment after the list opens
// or closes they're blanked, then set again, so the one coming up is told them.
DWORD g_set_blank_until = 0;
const char* setting_label(int row);
void set_setting_texts() {
    const bool blank = static_cast<int32_t>(g_set_blank_until - GetTickCount()) > 0;
    for (int i = 0; i < kSetRows; ++i) {
        ui::set_t(ui::list_lab_t(i), blank ? " " : setting_label(i));
        ui::set_t(ui::list_val_t(i), blank ? " " : setting_value(i));
    }
}
const char* setting_label(int row) {
    switch (row) {
        // L10N(max=20): EVENT SETTINGS' row (the game's EVENT OPTIONS row of that name), in capitals
        case 0: return FH2_TR(g_api, g_mod, "event.Settings.class", "CAR CLASS");
        // L10N(max=20): EVENT SETTINGS' row (the game's EVENT OPTIONS row of that name), in capitals
        case 1: return FH2_TR(g_api, g_mod, "event.Settings.division", "CAR DIVISION");
        // L10N(max=20): EVENT SETTINGS' row (the game's EVENT OPTIONS row of that name), in capitals
        case 2: return FH2_TR(g_api, g_mod, "event.Settings.drivatars", "DRIVATAR COUNT");
        // L10N(max=20): EVENT SETTINGS' row (the game's EVENT OPTIONS row of that name), in capitals
        case 3: return FH2_TR(g_api, g_mod, "event.Settings.weather", "WEATHER");
        // L10N(max=20): EVENT SETTINGS' row (the game's EVENT OPTIONS row of that name), in capitals
        default: return FH2_TR(g_api, g_mod, "event.Settings.tod", "TIME OF DAY");
    }
}
const char* setting_desc(int row) {
    switch (row) {
        // L10N(max=200): EVENT SETTINGS' description of CAR CLASS; EVENT OPTIONS is the game's page before a race, ANY the value that leaves it to racers
        case 0: return FH2_TR(g_api, g_mod, "event.Settings.class.desc", "The class of car racers drive. It's locked on their EVENT OPTIONS; ANY lets them choose.");
        // L10N(max=200): EVENT SETTINGS' description of CAR DIVISION; ANY the value that leaves it to racers
        case 1: return FH2_TR(g_api, g_mod, "event.Settings.division.desc", "The car division racers drive: only its cars can enter. ANY lets them choose.");
        // L10N(max=200): EVENT SETTINGS' description of DRIVATAR COUNT; ANY the value that leaves it to racers
        case 2: return FH2_TR(g_api, g_mod, "event.Settings.drivatars.desc", "How many Drivatars race. ANY lets racers choose.");
        // L10N(max=200): EVENT SETTINGS' description of WEATHER; CURRENT the value that leaves it to racers
        case 3: return FH2_TR(g_api, g_mod, "event.Settings.weather.desc", "The weather the race is run in. CURRENT lets racers choose.");
        // L10N(max=200): EVENT SETTINGS' description of TIME OF DAY; CURRENT the value that leaves it to racers
        default: return FH2_TR(g_api, g_mod, "event.Settings.tod.desc", "The time of day the race is run at. CURRENT lets racers choose.");
    }
}
void setting_change(int row, int dir) {
    auto step = [dir](int v, int lo, int hi) { return v + dir < lo ? hi : v + dir > hi ? lo : v + dir; };
    switch (row) {
        case 0: g_r.car_class = step(g_r.car_class, -1, 5); break;
        case 1: {
            const std::vector<EvDivision>& ds = evoptions_divisions();
            int at = -1;
            for (size_t i = 0; i < ds.size(); ++i)
                if (ds[i].id == g_r.car_division) at = static_cast<int>(i);
            at = step(at, -1, static_cast<int>(ds.size()) - 1);
            g_r.car_division = at < 0 ? 0 : ds[static_cast<size_t>(at)].id;
            break;
        }
        case 2: g_r.race_drivatars = step(g_r.race_drivatars, -1, 11); break;
        case 3: g_r.race_weather = step(g_r.race_weather, 0, 4); break;
        case 4: g_r.race_tod = step(g_r.race_tod, 0, 4); break;
    }
}
void event_settings() {
    g_settings_open   = true;
    g_set_row         = 0;
    g_set_blank_until = GetTickCount() + 200;
    play_sound(Sound::PopUpOpen);
}
void settings_close() {
    g_settings_open   = false;
    g_set_blank_until = GetTickCount() + 200;
    ui::set_b(ui::bList, false);
    ui::set_n(ui::nList, 0);
    save_now("event settings");
}
void settings_frame(uint16_t press) {
    // the mouse (kbm.cpp): the row under the cursor is chosen; a click on its value's left or right half changes it
    if (const KbmPointer m = kbm_pointer(); m.shown && (m.moved || m.click)) {
        int side    = 0;
        const int r = ui::list_row_at(m.x, m.y, &side);
        if (r >= 0 && r < kSetRows && r != g_set_row) g_set_row = r, play_sound(Sound::Move);
        if (r >= 0 && r < kSetRows && m.click && side) press |= side < 0 ? kLeft : kRight;
    }
    if (press & (kUp | kDown)) play_sound(Sound::Move);
    if (press & kUp) g_set_row = ui::menu_step(g_set_row, kSetRows, -1);
    if (press & kDown) g_set_row = ui::menu_step(g_set_row, kSetRows, 1);
    if (press & (kLeft | kRight)) setting_change(g_set_row, (press & kRight) ? 1 : -1), play_sound(Sound::Scroll);
    if (press & kB) {
        play_sound(Sound::Back);
        return settings_close();
    }
    ui::set_n(ui::nList, 1);
    ui::set_b(ui::bList, true);
    ui::set_t(ui::tListTitle, FH2_TR(g_api, g_mod, "event.Settings.label", "EVENT SETTINGS"));
    set_setting_texts();
    for (int i = 0; i < ui::kListRows; ++i) ui::set_n(ui::list_row_n(i), i < kSetRows ? 1.f : 0.f);
    ui::set_t(ui::tListDesc, setting_desc(g_set_row));
    ui::rows_focus(ui::kGroupList, g_set_row);
    ui::set_help({ui::hBack});
}

// EVENT SETTINGS' row value: the settings set, as FH5's ("B / JDM ICONS / SUNSET"); none: the racers choose
std::string settings_summary() {
    std::string out;
    auto add = [&](int row) { out += (out.empty() ? "" : " / ") + setting_value(row); };
    if (g_r.car_class >= 0) add(0);
    if (g_r.car_division > 0) add(1);
    if (g_r.race_drivatars >= 0)
        // L10N(max=20): EVENT SETTINGS' row value part: a set number of Drivatars; {n} is the number
        out += (out.empty() ? "" : " / ") + fh2_fill(FH2_TR(g_api, g_mod, "event.Settings.value.drivatars", "{n} DRIVATARS"), {{"n", std::to_string(g_r.race_drivatars)}});
    if (g_r.race_weather > 0) add(3);
    if (g_r.race_tod > 0) add(4);
    // L10N(max=30): the EVENT SETTINGS row's value on the event page when every setting is left to the racers
    return out.empty() ? std::string(FH2_TR(g_api, g_mod, "event.Settings.value.none", "Racers choose")) : out;
}

void event_action(int row) {
    switch (row) {
        case 0:
            return ask(Ask::EventName, ev_label(0),
                       // L10N(max=200): the on-screen keyboard's description when renaming the event (EDIT NAME)
                       FH2_TR(g_api, g_mod, "event.Name.keyboard", "The game's race shows this name."), g_r.title);
        case 1:
            return ask(Ask::Description, ev_label(1),
                       // L10N(max=200): the on-screen keyboard's description when typing the event's description
                       FH2_TR(g_api, g_mod, "event.Description.keyboard", "What your Event is about."), g_r.description);
        case 2:
            if (g_r.type == kRouteNone || g_r.gates.empty())
                return ui::dialog_open(ev_label(2),
                                       // L10N(max=200): the CREATE/CHOOSE ROUTE dialog's message on an event with no route yet
                                       FH2_TR(g_api, g_mod, "event.Route.create", "Create your route? Drive to where it starts and place its start line."),
                                       // L10N(max=24): a dialog's choice, in capitals
                                       {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"),
                                        // L10N(max=24): a dialog's choice, in capitals
                                        FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                                       [](int y) {
                                           if (y == 0) env_restore(), start_free();
                                       });
            return ui::dialog_open(ev_label(2),
                                   // L10N(max=200): the CREATE/CHOOSE ROUTE dialog's message on an event with a route; X is the pad's X button
                                   FH2_TR(g_api, g_mod, "event.Route.recreate",
                                          "Create your route again? Its start/finish line and checkpoints are taken away, and you're taken to where it "
                                          "started: place the new start line with X."),
                                   // L10N(max=24): a dialog's choice, in capitals
                                   {FH2_TR(g_api, g_mod, "route.choice.yes", "YES"),
                                    // L10N(max=24): a dialog's choice, in capitals
                                    FH2_TR(g_api, g_mod, "route.choice.no", "NO")},
                                   [](int y) {
                                       if (y == 0) env_restore(), g_redraw_free = true, g_redraw_at = GetTickCount() + kDialogGone;
                                   });
        case 3:
            return event_settings();
        case 4: {   // the Blueprint Builder on the event's objects, taken there first (the game's fast travel, as CREATE/CHOOSE
                    // ROUTE); this page again when it's left (editor.cpp's ask_exit)
            save_now("edit blueprint");
            float at[3] = {g_r.gates.empty() ? 0.f : g_r.gates[0].pos[0], g_r.gates.empty() ? 0.f : g_r.gates[0].pos[1],
                           g_r.gates.empty() ? 0.f : g_r.gates[0].pos[2]};
            {
                std::scoped_lock lk{g_layout_mu};
                if (!g_layout.empty()) {
                    float sum[3] = {};
                    for (const Prop& pr : g_layout)
                        for (int k = 0; k < 3; ++k) sum[k] += pr.pos[k];
                    for (int k = 0; k < 3; ++k) at[k] = sum[k] / static_cast<float>(g_layout.size());
                }
            }
            float pos[3], fwd[3];
            const bool here = world_car_pose(pos, fwd) && (pos[0] - at[0]) * (pos[0] - at[0]) + (pos[2] - at[2]) * (pos[2] - at[2]) < 150.f * 150.f;
            if (here || g_r.gates.empty()) return editor_toggle();
            std::memcpy(g_travel_to, at, sizeof g_travel_to);
            g_travel_blueprint = true, g_travel_near = 250.f;   // objects may stand off the road: the road near them
            if (!editor_fast_travel(at)) return editor_toggle();   // no fast travel (an older platform): where you are
            stop("to the event's objects", true);
            g_travel_until = GetTickCount() + 120 * 1000;
            g_travel_from  = GetTickCount();
            return;
        }
        case 5:
            save_now("flyer");
            return editor_take_photo(layout_file());   // PHOTO; the event page comes back after it
        case 6: {   // the game's own race on the route, alone; the event page again after it (gamerace.cpp)
            if (g_r.type == kRouteNone)
                return ui::dialog_open(ev_label(6),
                                       // L10N(max=200): the TEST DRIVE dialog's message on an event with no route; CREATE/CHOOSE ROUTE is the event page's row
                                       FH2_TR(g_api, g_mod, "event.TestDrive.noRoute", "Your Event has no route yet: create it first (CREATE/CHOOSE ROUTE)."),
                                       // L10N(max=24): a dialog's only choice, in capitals
                                       {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
            return test_drive();
        }
        case 7:
            if (!g_r.tested)
                return ui::dialog_open(ev_label(7),
                                       // L10N(max=200): the PUBLISH dialog's message before a test drive's been completed
                                       FH2_TR(g_api, g_mod, "event.Publish.untested", "Complete a test drive of your Event before you publish it."),
                                       // L10N(max=24): a dialog's only choice, in capitals
                                       {FH2_TR(g_api, g_mod, "route.choice.ok", "OK")}, [](int) {}, false);
            // PUBLISH (the published folder) or SHARE (the community server, community.cpp): one row's box (an 8th row took
            // the HUD canvas over its 1024 bindings)
            return ui::dialog_open(ev_label(7),
                                   // L10N(max=200): the PUBLISH dialog's message; PUBLISH and SHARE are its choices, CommunityGarage a mod's name
                                   FH2_TR(g_api, g_mod, "event.Publish.choose2", "PUBLISH puts your Event in fh2-mods\\EventLab\\published. SHARE puts it in COMMUNITY EVENTS for every EventLab player (sharing needs the CommunityGarage mod)."),
                                   // L10N(max=24): a dialog's choice, in capitals
                                   {FH2_TR(g_api, g_mod, "event.Publish.label", "PUBLISH"),
                                    // L10N(max=24): the PUBLISH dialog's choice that uploads the event to the community server, in capitals
                                    FH2_TR(g_api, g_mod, "event.Share.label", "SHARE"),
                                    // L10N(max=24): a dialog's choice, in capitals
                                    FH2_TR(g_api, g_mod, "route.choice.cancel", "CANCEL")},
                                   [](int y) {
                                       if (y == 0) publish();
                                       else if (y == 1) share_event();
                                   });
    }
}

void event_frame(uint16_t press) {
    if (g_redraw_at.load()) return;   // leaving for the start line: the page fades with the dialog first (g_redraw_at)
    if (g_settings_open) return settings_frame(press);
    // the mouse (kbm.cpp): the row under the cursor is chosen, a click on one takes it (A, next frame)
    if (const KbmPointer m = kbm_pointer(); m.shown && (m.moved || m.click) && g_mode == Mode::Event && !ui::dialog_is_open()) {
        const int r = ui::ev_row_at(m.x, m.y);
        if (r >= 0 && r != g_ev_row) g_ev_row = r, play_sound(Sound::Move);
        if (r >= 0 && m.click) kbm_press(kA);
    }
    if (press & (kUp | kDown)) play_sound(Sound::Move);   // the game's menu sounds
    if (press & kUp) g_ev_row = ui::menu_step(g_ev_row, ui::kEvRows, -1);
    if (press & kDown) g_ev_row = ui::menu_step(g_ev_row, ui::kEvRows, 1);
    if (press & kA) play_sound(Sound::Select), event_action(g_ev_row);
    if (g_mode != Mode::Event || g_kb.load() == 1) return;
    if (press & kB) {
        play_sound(Sound::Back);
        save_now("event page");
        return stop("event page closed");
    }
    const int64_t props = static_cast<int64_t>(layout_prop_count());
    const std::string vals[ui::kEvRows] = {
        g_r.title.empty() ? default_title(g_r.type) : g_r.title,
        // L10N(max=30): the DESCRIPTION row's value on the event page when there's none
        g_r.description.empty() ? std::string(FH2_TR(g_api, g_mod, "event.Description.value.none", "No description")) : g_r.description,
        g_r.type == kRouteNone
            // L10N(max=30): the CREATE/CHOOSE ROUTE row's value on the event page when the event has no route
            ? std::string(FH2_TR(g_api, g_mod, "event.Route.value.none", "No route yet"))
            : g_r.type == kRouteCircuit
                  // L10N(max=30): the CREATE/CHOOSE ROUTE row's value for a circuit (laps); {length} is its length, as 1.2 KM
                  ? fh2_fill(FH2_TR(g_api, g_mod, "event.Route.value.circuit", "Circuit, {length}"), {{"length", km_text(g_r.length)}})
                  // L10N(max=30): the CREATE/CHOOSE ROUTE row's value for a sprint (start to finish); {length} is its length, as 1.2 KM
                  : fh2_fill(FH2_TR(g_api, g_mod, "event.Route.value.sprint", "Sprint, {length}"), {{"length", km_text(g_r.length)}}),
        settings_summary(),
        // L10N(max=30): the EDIT BLUEPRINT row's value on the event page: how many objects the event has
        fh2_fill(FH2_TR_PLURAL(g_api, g_mod, "event.Blueprint.value", "{n} object", "{n} objects", props), {{"n", std::to_string(props)}}),
        // L10N(max=30): the CUSTOM FLYER row's value on the event page
        FH2_TR(g_api, g_mod, "event.Flyer.value", "Photo"),
        // L10N(max=30): the TEST DRIVE row's value: a test drive's been completed / not yet
        g_r.tested ? FH2_TR(g_api, g_mod, "event.TestDrive.value.done", "Completed")
                   // L10N(max=30): the TEST DRIVE row's value: no test drive completed yet
                   : FH2_TR(g_api, g_mod, "event.TestDrive.value.notYet", "Not driven yet"),
        // L10N(max=30): the PUBLISH row's value once published
        g_r.published ? FH2_TR(g_api, g_mod, "event.Publish.value.published", "Published")
        // L10N(max=30): the PUBLISH row's value: test driven, can be published
        : g_r.tested ? FH2_TR(g_api, g_mod, "event.Publish.value.ready", "Ready")
                     // L10N(max=30): the PUBLISH row's value: can't be published before a test drive
                     : FH2_TR(g_api, g_mod, "event.Publish.value.locked", "Locked")};
    for (int i = 0; i < ui::kEvRows; ++i) ui::set_t(ui::ev_val_t(i), vals[i]), ui::set_t(ui::ev_lab_t(i), ev_label(i));
    if (const std::string n = community_take_note(); !n.empty()) ui::toast(n);   // SHARE's outcome
    ui::set_t(ui::tEvDesc, ev_desc(g_ev_row));
    ui::rows_focus(ui::kGroupEv, g_ev_row);
    ui::set_n(ui::nEvTick, g_r.tested ? 1.f : 0.f);
    ui::set_n(ui::nEvLock, g_r.tested ? 0.f : 1.f);
    ui::set_n(ui::nEvPub, g_r.published ? 1.f : 0.f);
    // L10N(max=40): the event page's flyer, above the event's name, in capitals; {name} is the player's (creator's) name
    ui::set_t(ui::tFlyBy, fh2_fill(FH2_TR(g_api, g_mod, "event.flyer.presents", "{name} PRESENTS"), {{"name", upper(creator_name())}}));
    ui::set_t(ui::tFlyName, g_r.title.empty() ? default_title(g_r.type) : g_r.title);
    // the flyer's EVENT SETTINGS: the list's label and value texts (canvas.cpp fly_settings), as EVENT SETTINGS has them
    set_setting_texts();
    ui::set_t(ui::tFlyInfo, g_r.type == kRouteNone
                                // L10N(max=30): the event page's flyer when the event has no route, in capitals
                                ? std::string(FH2_TR(g_api, g_mod, "event.flyer.noRoute", "NO ROUTE YET"))
                                : g_r.type == kRouteCircuit
                                      // L10N(max=30): the event page's flyer for a circuit, in capitals; {length} is its length, as 1.2 KM
                                      ? fh2_fill(FH2_TR(g_api, g_mod, "event.flyer.circuit", "CIRCUIT  {length}"), {{"length", km_text(g_r.length)}})
                                      // L10N(max=30): the event page's flyer for a sprint, in capitals; {length} is its length, as 1.2 KM
                                      : fh2_fill(FH2_TR(g_api, g_mod, "event.flyer.sprint", "SPRINT  {length}"), {{"length", km_text(g_r.length)}}));
    ui::set_t(ui::tFlyDesc, g_r.description);
    ui::set_n(ui::nEvent, 1);
    ui::set_b(ui::bPage, true);
    std::vector<float> gxz;
    for (const Gate& g : g_r.gates) gxz.push_back(g.pos[0]), gxz.push_back(g.pos[2]);
    ui::outline(g_r.line, gxz);
    ui::outline_at(680, 220, 1.f / 3.f);
    ui::set_help({ui::hSelect, ui::hBack});
}

// The road's edges either side of a gate's middle: from the car outwards across the road, 0.5 m at a time, until the
// ground's surface (the collision triangle's word 0, its low 16 bits: tested, 0x0008 on the festival's asphalt and
// 0x000C on a mountain road, another value past each edge; the high 16 change from triangle to triangle) isn't the road's, or there's none, or it steps more than a metre.
// kHalfMax either side when the road can't be read.
void measure_road(const Gate& g, float* left, float* right) {
    const float y = g.yaw * 3.14159265f / 180.f, rx = std::cos(y), rz = -std::sin(y);
    uint32_t road = 0;
    float h0 = 0;
    if (!editor_surface_at(g.pos[0], g.pos[2], g.pos[1], &road, &h0)) {
        *left = *right = kHalfMax;
        logf("route: the road under the car can't be read; gates up to %.0f m", 2 * kHalfMax);
        return;
    }
    float edge[2];
    uint32_t beyond[2] = {};
    for (int side = 0; side < 2; ++side) {
        const float sgn = side ? 1.f : -1.f;
        float d = 0, h = h0;
        for (float t = 0.5f; t <= 2 * kHalfMax; t += 0.5f) {
            uint32_t s = 0;
            float hh   = 0;
            if (!editor_surface_at(g.pos[0] + rx * t * sgn, g.pos[2] + rz * t * sgn, h, &s, &hh) || (s & 0xFFFF) != (road & 0xFFFF) || std::fabs(hh - h) > 1.f) {
                beyond[side] = s;
                break;
            }
            d = t, h = hh;
        }
        edge[side] = d + 0.25f;
    }
    *left = std::min(kHalfMax * 2, edge[0]), *right = std::min(kHalfMax * 2, edge[1]);
    tracef("route: the road (surface %04X) is %.1f m left and %.1f m right of the car (beyond: %04X, %04X)", road & 0xFFFF, *left, *right, beyond[0] & 0xFFFF, beyond[1] & 0xFFFF);
}


// ---- each world update ------------------------------------------------------------------------------------------
void save_screen() {
    ui::set_n(ui::nSave, 1);
    ui::set_b(ui::bPage, true);
    // L10N(max=30): the route's save screen (after the finish line), its name before it has one, in capitals
    ui::set_t(ui::tSaveName, g_r.title.empty() ? std::string(FH2_TR(g_api, g_mod, "route.save.newFile", "NEW FILE")) : g_r.title);
    // L10N(max=30): the route's save screen, in capitals; {length} is the route's length, as 1.2 KM
    ui::set_t(ui::tSaveLen, fh2_fill(FH2_TR(g_api, g_mod, "route.save.length", "ROUTE LENGTH  {length}"), {{"length", km_text(g_len)}}));
    std::vector<float> gxz;
    for (const Gate& gt : g_r.gates) gxz.push_back(gt.pos[0]), gxz.push_back(gt.pos[2]);
    ui::outline(g_r.line, gxz);
    ui::outline_at(120, 170, 1);
    ui::set_help({ui::hSelect, ui::hBack});
}

void drive_hud() {
    const size_t cps = g_r.gates.empty() ? 0 : g_r.gates.size() - 1;
    ui::set_n(ui::nRoute, 1);
    ui::set_n(ui::nRouteBar, std::min(1.f, g_len / kMaxLength));
    // L10N(max=20): route mode's HUD, the route's length so far out of the most it can be; {km} and {max} are kilometres, one decimal
    ui::set_t(ui::tRouteLen, fh2_fill(FH2_TR(g_api, g_mod, "route.hud.length", "{km}/{max} km"),
                                      {{"km", fh2_number(g_api, g_len / 1000.f, 1)}, {"max", fh2_number(g_api, kMaxLength / 1000.f, 1)}}));
    ui::set_t(ui::tRouteCps, std::to_string(cps) + "/" + std::to_string(kMaxCheckpoints));
}

// a saved route, taken up again (MY EVENTS' Edit Event and Rename race)
bool take_saved(bool no_route_ok = false) {
    std::scoped_lock lk{g_layout_mu};
    if (g_route.type == kRouteNone && !(no_route_ok && !g_layout_name.empty() && g_layout_name != "untitled")) return false;
    g_r   = g_route;
    g_len = g_r.length;
    g_gate_at.assign(g_r.gates.size(), 0);
    g_on = true;
    return true;
}

void frame(void*) {
    const DWORD now = GetTickCount();
    keyboard_frame();
    // the hub's and MY EVENTS' requests, once driving
    const bool can_start = g_mode == Mode::Off && editor_driving() && !editor_is_on();
    const bool builder   = editor_is_on() && !editor_view_only();   // the Blueprint Builder has the screen
    // Without the HUD layer (left out this session) route mode's screens can't be seen, and its pad layers would take
    // every button: the requests are dropped (the hub says so before it makes one)
    if (can_start && (g_start_until.load() || g_event_until.load() || g_rename_until.load()) && !editor_screens_ok()) {
        g_start_until = 0, g_event_until = 0, g_rename_until = 0;
        logf("route: the HUD layer is off this session, so route mode can't show; not started");
    }
    if (const DWORD at = g_redraw_at.load(); at && static_cast<int32_t>(now - at) >= 0) g_redraw_at = 0, redraw();
    if (const DWORD until = g_start_until.load(); until && can_start) {
        g_start_until = 0;
        float pos[3], fwd[3];
        if (static_cast<int32_t>(until - now) > 0 && world_car_pose(pos, fwd)) g_r = Route{}, start_free();
    }
    if (const DWORD until = g_travel_until.load(); until && g_mode == Mode::Off && editor_driving() && !editor_is_on()) {   // back at the start
        float pos[3], fwd[3];
        if (static_cast<int32_t>(until - now) < 0) {
            g_travel_until = 0;
            logf("route: the fast travel didn't come back to the start line; route mode stays off");
        } else if (now - g_travel_from > 3000 && editor_hud_on_screen() && world_car_pose(pos, fwd)) {
            const float ex = pos[0] - g_travel_to[0], ez = pos[2] - g_travel_to[2];
            if (ex * ex + ez * ez < g_travel_near * g_travel_near && (g_travel_blueprint ? take_saved() : !g_r.gates.empty())) {
                g_travel_until = 0;
                if (g_travel_blueprint) {   // EDIT BLUEPRINT: the event page under the Blueprint Builder
                    open_event();
                    g_ev_row = 4;
                    editor_toggle();
                    logf("route: at the event's objects; the Blueprint Builder");
                } else {
                    redraw_here();
                    logf("route: back at the start line; the route's drawn again from here");
                }
            }
        }
    }
    if (const DWORD until = g_event_until.load(); until && can_start) {
        g_event_until = 0;
        if (static_cast<int32_t>(until - now) > 0 && take_saved(true)) open_event();
    }
    if (const DWORD until = g_rename_until.load(); until && can_start) {
        g_rename_until = 0;
        if (static_cast<int32_t>(until - now) > 0 && take_saved()) {
            set_mode(Mode::Event);   // held, with only the keyboard over it
            // L10N(max=28): the on-screen keyboard's title for MY EVENTS' Rename race, in capitals
            ask(Ask::Rename, FH2_TR(g_api, g_mod, "route.rename.title", "NAME YOUR RACE"),
                // L10N(max=200): the on-screen keyboard's description for Rename race; Enter and Esc are keyboard keys
                FH2_TR(g_api, g_mod, "route.rename.description", "The game's race shows this name. Enter saves it; Esc keeps the one it had."), g_r.title);
        }
    }
    if (g_mode == Mode::Off) return kbm_wants(KbmFrom::Route, 0);
    // the Blueprint Builder (or its PHOTO) has the screen and the buttons while it's on
    if (builder) {
        kbm_wants(KbmFrom::Route, 0);
        g_shown = false;   // the editor took the layer; ours comes back after
        if (g_held) editor_hold_input(false), g_held = false;
        g_have_last = false;
        g_pad_was   = 0xFFFF;   // the button that leaves the editor isn't a press here
        return;
    }
    if (!editor_driving() && !g_held && !editor_view_only()) {   // a menu (the pause menu, the map, the rewind) is in front
        kbm_wants(KbmFrom::Route, 0);
        g_have_last = g_have_last && g_mode == Mode::Drive;
        return;
    }
    // a keyboard and mouse (kbm.cpp): driving, X, Y, View and Menu (its Pause key) are ours and the rest the game's;
    // on the menus and pages, all its keys (none while the on-screen keyboard's up: that's typed into)
    if (g_kb.load() == 1 || g_ask == Ask::Rename) kbm_wants(KbmFrom::Route, 0);
    else if (g_mode == Mode::Drive && !ui::dialog_is_open()) kbm_wants(KbmFrom::Route, EVENTLAB_WANTS_DRIVE);
    else kbm_wants(KbmFrom::Route, EVENTLAB_WANTS_KEYS);
    if (g_mode == Mode::Place && !ui::dialog_is_open()) kbm_poll(0, 0);
    else kbm_poll(kUp, kDown, ui::dialog_is_open() || g_mode == Mode::Event);   // (a dialog and the event page take the mouse)
    const XPad p         = read_pad();
    // the pad, and FH2 Mouse & Keyboard's keys through kbm.cpp: EventLab reads no keys itself (the user's choice)
    uint16_t press = static_cast<uint16_t>(p.buttons & ~g_pad_was);
    g_pad_was      = p.buttons;
    // a menu's (a dialog, the event page, EVENT SETTINGS): the stick as the d-pad, a held direction repeating
    if (ui::dialog_is_open() || g_mode == Mode::Event) press = ui::menu_press(static_cast<uint16_t>(p.buttons), press, p.lx, p.ly);
    const bool typing    = g_kb.load() == 1;
    if (g_ask == Ask::Rename) {   // only the keyboard
        hold_car(true);
        layer(false, false);
        return;
    }
    const bool menu = ui::dialog_is_open() || g_mode != Mode::Drive || typing;
    hold_car(menu);
    layer(true, g_mode == Mode::Save || g_mode == Mode::Event);
    ui::set_n(ui::nRoute, 0), ui::set_n(ui::nSave, 0), ui::set_n(ui::nEvent, 0), ui::set_n(ui::nList, 0), ui::set_n(ui::nOutline, 0);
    ui::set_b(ui::bPage, false), ui::set_b(ui::bList, false);   // what this frame draws turns them on
    ui::set_n(ui::nHelpX, 0);
    ui::toast_frame();
    if (typing) {
        ui::set_help({});
        ui::flush();
        return;
    }
    if (ui::dialog_is_open()) {   // the screen under it stays, as FH5's
        if (g_mode == Mode::Drive || g_mode == Mode::Place) drive_hud();
        else if (g_mode == Mode::Event) event_frame(0);
        else if (g_mode == Mode::Save) save_screen();
        ui::dialog_frame(press);
        ui::flush();
        return;
    }
    float pos[3], fwd[3];
    const bool have_car = world_car_pose(pos, fwd);
    switch (g_mode) {
        case Mode::Drive: {
            if (!have_car) break;
            if (g_have_last && !g_r.gates.empty()) {
                const float dx = pos[0] - g_last[0], dy = pos[1] - g_last[1], dz = pos[2] - g_last[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > 8.f) {
                    rewound(pos);   // a rewind (or a jump): what's ahead of here is erased
                } else {
                    // the line driven, every 2 m (the game's race's AI track, and the route's length)
                    auto& line = g_r.line;
                    if (line.empty()) line.insert(line.end(), {g_r.gates[0].pos[0], g_r.gates[0].pos[1], g_r.gates[0].pos[2]});
                    // reversing: the line backed over is taken away (not a part of the route there and back again)
                    if (dx * fwd[0] + dz * fwd[2] < 0)
                        while (line.size() / 3 > 1 + (g_gate_at.empty() ? 0 : g_gate_at.back())) {
                            const float* q = &line[line.size() - 6];
                            const float* e = &line[line.size() - 3];
                            const float cx = pos[0] - q[0], cz = pos[2] - q[2], sx = e[0] - q[0], sz = e[2] - q[2];
                            if (cx * cx + cz * cz >= sx * sx + sz * sz) break;   // not back past its last point yet
                            g_len -= std::sqrt(sx * sx + sz * sz);
                            line.resize(line.size() - 3);
                        }
                    const float* lp = &line[line.size() - 3];
                    const float lx = pos[0] - lp[0], lz = pos[2] - lp[2];
                    if (lx * lx + lz * lz >= 2.f * 2.f) {
                        line.insert(line.end(), {pos[0], pos[1] - kCarHeight, pos[2]});
                        g_len += std::sqrt(lx * lx + lz * lz);
                    }
                    // back across the start line: a circuit
                    // (one checkpoint at least: a lap that went through the start line with none, and on round
                    // again to its checkpoints, crossed its own finish mid-lap, and the race called it a missed
                    // checkpoint and put the car back, again and again)
                    if (g_len > kCircuitAfter && crossed(g_r.gates[0], g_last, pos)) {
                        if (g_r.gates.size() >= 2) {
                            tracef("route: crossed the start line: a circuit");
                            finish(kRouteCircuit, pos, fwd);
                        } else {
                            // L10N(max=90): a message at the bottom of the screen when the car crosses the start line with no checkpoint; X is the pad's X button
                            ui::toast(FH2_TR(g_api, g_mod, "route.toast.circuitNeedsCheckpoint",
                                             "Place a checkpoint (X) before you come back to the start line: a circuit needs one"),
                                      5000);
                            tracef("route: crossed the start line with no checkpoint: not a circuit yet");
                        }
                    }
                }
            }
            std::memcpy(g_last, pos, sizeof pos);
            g_have_last = true;
            if (g_mode != Mode::Drive) break;
            if (press & kX) {
                if (!g_r.gates.empty() && g_r.gates.size() - 1 >= kMaxCheckpoints) {
                    // L10N(max=90): a message at the bottom of the screen when there's no room for another checkpoint
                    ui::toast(FH2_TR(g_api, g_mod, "route.toast.maxCheckpoints", "That's the most checkpoints a route can have"));
                } else {
                    g_pend = gate_at_car(pos, fwd);
                    measure_road(g_pend, &g_road_l, &g_road_r);
                    // four cars wide, its middle at the car (narrower if the road is), kept on the road
                    g_pend.half = std::clamp(kHalfDefault, kHalfMin, std::max(kHalfMin, (g_road_l + g_road_r) / 2));
                    g_slide     = std::clamp(0.f, -g_road_l + g_pend.half, std::max(-g_road_l + g_pend.half, g_road_r - g_pend.half));
                    set_mode(Mode::Place);
                }
            } else if (press & kStart) {
                route_options();
            } else if (press & kView) {
                editor_toggle();   // the Blueprint Builder
            }
            drive_hud();
            ui::set_n(ui::nHelpX, 330);   // right of the game's minimap
            if (g_r.gates.empty()) ui::set_help({ui::hStartLine, ui::hBuilder, ui::hRouteOptions});
            else ui::set_help({ui::hCheckpoint, ui::hRewind, ui::hBuilder, ui::hRouteOptions});
            break;
        }
        case Mode::Place: {
            // the left stick slides it across, the triggers make it narrower or wider: at least a car's width, at most
            // the road's, and never past its edges
            const float dt      = 1 / 60.f;
            const float widest  = std::max(kHalfMin, (g_road_l + g_road_r) / 2);
            g_pend.half         = std::clamp(g_pend.half + (trig(p.rt) - trig(p.lt)) * 6.f * dt, kHalfMin, widest);
            const float lo = -g_road_l + g_pend.half, hi = g_road_r - g_pend.half;
            g_slide        = lo <= hi ? std::clamp(g_slide + stick(p.lx) * 8.f * dt, lo, hi) : (lo + hi) / 2;
            Gate g         = g_pend;
            const float y  = g.yaw * 3.14159265f / 180.f;
            g.pos[0] += std::cos(y) * g_slide, g.pos[2] -= std::sin(y) * g_slide;
            editor_view(true, g.pos, y, std::fabs(g_slide) + g.half);   // the camera pulled back (further as it widens), looking at it (FH5's)
            if (press & (kA | kB)) world_ghosts({}), smoke_preview(nullptr, nullptr), editor_view(false, nullptr, 0);
            if (press & kA) {
                const bool start = g_r.gates.empty();   // the start line: the route's drawn from here
                if (start) g_r.line.clear(), g_len = 0;
                g_r.gates.push_back(g);
                g_gate_at.push_back(start ? 0 : g_r.line.size() / 3);
                show_route();
                set_mode(Mode::Drive);
                g_have_last = false;
                if (start) tracef("route: start line at (%.1f, %.1f, %.1f)", g.pos[0], g.pos[1], g.pos[2]);
                else tracef("route: checkpoint %zu", g_r.gates.size() - 1);
                break;
            }
            if (press & kB) {
                show_route();
                set_mode(Mode::Drive);
                g_have_last = false;
                break;
            }
            {   // its two red flares at its ends, as FH5 shows them: made once and moved with it (smoke.cpp), so they leave
                // no trail
                const float rx = std::cos(y), rz = -std::sin(y);
                const float l[3] = {g.pos[0] - rx * g.half, g.pos[1], g.pos[2] - rz * g.half};
                const float r[3] = {g.pos[0] + rx * g.half, g.pos[1], g.pos[2] + rz * g.half};
                smoke_preview(l, r);
            }
            drive_hud();
            ui::set_help({ui::hConfirm, ui::hCancel, ui::hMoveGate, ui::hGateWidth});
            break;
        }
        case Mode::Save: {
            if (static_cast<int32_t>(now - g_save_at) < 0) break;   // the finish's picture first
            if (press & kA) {
                // L10N(max=28): the on-screen keyboard's title after the finish line, in capitals
                ask(Ask::RouteName, FH2_TR(g_api, g_mod, "route.name.title", "NAME YOUR ROUTE"),
                    // L10N(max=200): the on-screen keyboard's description after the finish line
                    FH2_TR(g_api, g_mod, "route.name.description", "Your Event's name: the game's race shows it."), g_r.title);
                break;
            }
            if (press & kB) {
                reopen();
                break;
            }
            save_screen();
            break;
        }
        case Mode::Event: event_frame(press); break;
        case Mode::Off: break;
    }
    ui::flush();
}

} // namespace

void route_init() {
    g_pad = static_cast<const FH2PadInterface*>(g_api->get_interface(FH2_PAD_INTERFACE, 1));
    if (!g_pad) {
        logf("route: no pad layers (platform 2.9.0 or later); route mode's buttons also reach the game");
        return;
    }
    if (g_pad->version < 2) {
        logf("route: pad layers without latching (platform 2.9.1 or later); route mode's buttons also reach the game");
        return;
    }
    // Not FH2_PAD_LAYER_WORLD: the platform's idea of the driving view was "not on screen" while driving with other
    // HUD mods in (FH2 ANNA), so the layer never opened. They're opened from the input update instead, only while the
    // game takes driving input (route_input_tick), which closes them the frame a menu comes in front.
    auto add = [](const char* key, uint32_t buttons) {
        FH2PadLayer l{};
        l.size     = sizeof l;
        l.key      = key;
        l.buttons  = buttons;
        l.flags    = FH2_PAD_LAYER_LATCH;
        l.on_press = [](void*, const char*, uint32_t) {};   // EventLab reads the controller itself
        return g_pad->add_layer(g_mod, &l) != 0;
    };
    g_pad_latch = add("Route", kDriveButtons) && add("RouteMenu", kMenuButtons) && add("Editor", kEditorButtons);
    if (!g_pad_latch) logf("route: the pad layers weren't taken (see above); their buttons also reach the game");
}

// Each input update (every frame, menus too): the layers open while their mode has the driving input, and closed
// the frame anything else comes in front. set_open(1) lasts 2 s, so it's repeated twice a second while open.
void route_input_tick(bool driving, bool editor_has_input) {
    if (!g_pad_latch) return;
    struct Latch {
        const char* key;
        DWORD at;
        bool was;
    };
    static Latch drive{"Route", 0, false}, menu{"RouteMenu", 0, false}, editor{"Editor", 0, false};
    const DWORD now = GetTickCount();
    auto set = [&](Latch& l, bool open) {
        if (open == l.was && (!open || now - l.at < 500)) return;
        const int r = g_pad->set_open(g_mod, l.key, open ? 1 : 0);
        if (open != l.was || !r) tracef("pad layer %s: set_open(%d) -> %d", l.key, open ? 1 : 0, r);
        l.at = now, l.was = open;
    };
    const Mode m       = static_cast<Mode>(g_mode_shared.load());
    const bool ours    = g_on.load() && driving && !(editor_is_on() && !editor_view_only()) && !keyboard_is_open();
    const bool in_menu = ours && (m != Mode::Drive || ui::dialog_is_open());
    set(drive, ours && m == Mode::Drive && !in_menu);
    set(menu, in_menu);
    set(editor, editor_has_input);
}

// Testing: what the platform reads from the controller for a few seconds (fh2mod EventLab padprobe).
void route_pad_probe() {
    if (!g_pad) return;
    CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        uint32_t last = 0xFFFFFFFFu;
        int reads = 0, ok = 0;
        for (int i = 0; i < 300; ++i) {
            uint32_t held = 0;
            const int r = g_pad->buttons(&held);
            ++reads, ok += r != 0;
            if (r && held != last) logf("padprobe: buttons %04X", held), last = held;
            Sleep(10);
        }
        logf("padprobe: %d of %d reads worked", ok, reads);
        return 0;
    }, nullptr, 0, nullptr);
}

bool route_crossed(const Gate& g, const float a[3], const float b[3]) { return crossed(g, a, b); }

void route_rename_when_driving() { g_rename_until = GetTickCount() + 5 * 60 * 1000; }
bool route_is_naming() { return g_kb.load() == 1; }
void route_event_when_driving() { g_event_until = GetTickCount() + 5 * 60 * 1000; }
void route_race_over() {
    if (g_testing.exchange(false)) route_event_when_driving();   // a test drive: back to its event page
}

void route_start_when_driving() { g_start_until = GetTickCount() + 5 * 60 * 1000; }
bool route_is_on() { return g_on.load(); }
bool route_on_event_page() { return g_on.load() && g_mode == Mode::Event; }


std::atomic<bool> g_want_probe{false};
void route_probe_surfaces() { g_want_probe = true; }

void route_world_frame() {
    if (g_want_probe.exchange(false)) {   // testing: the ground's surfaces across the road at the car
        float pos[3], fwd[3];
        if (world_car_pose(pos, fwd)) {
            const Gate g = gate_at_car(pos, fwd);
            const float y = g.yaw * 3.14159265f / 180.f, rx = std::cos(y), rz = -std::sin(y);
            std::string line;
            for (float t = -20; t <= 20; t += 1) {
                uint32_t s = 0;
                float h = 0;
                char b[48];
                if (editor_surface_at(g.pos[0] + rx * t, g.pos[2] + rz * t, g.pos[1], &s, &h)) std::snprintf(b, sizeof b, "%+.0f:%08X/%.1f ", t, s, h);
                else std::snprintf(b, sizeof b, "%+.0f:- ", t);
                line += b;
            }
            logf("route: surfaces %s", line.c_str());
        }
    }
    static bool failed = false;
    if (!failed && !call_guarded(frame, nullptr)) {
        failed = true;
        g_on   = false;
        logf("route: crashed; route mode is off until the game restarts");
    }
}

} // namespace el
