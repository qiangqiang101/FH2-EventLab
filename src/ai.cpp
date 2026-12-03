// Drivatars on an EventLab route (prototype). The game's AI drivers (Festival::Behavior) drive by mode (+0x280, set
// by 0x18E8320); modes 2-5 follow a list of road nodes ("targeted freeroam", the road trips' way, 0x18EA570), planned
// through the road network. So: the gates are snapped to road nodes (0x1917040), and Drivatars nearest the player get
// them as their targets, in mode 3 (RaceTargetedFreeroam: racing speeds). See docs/design.md (stage 8).
//
// A driver (all [C] from the exe, 2026-12-02):
//   +0x18   an object whose vtable +0x28 (this, float4* out) gives the car's position (returns out)
//   +0x28   its driving profile; 0x18E8710(+0x28, n) picks profile n (0..7)
//   +0xF0   0x18EEFE0(+0xF0, float4* pos), as the game does before new targets
//   +0x150 + mode*16  each mode's track-matrix updater; mode 3's at +0x180, cast to TargetedFreeroamTrackMatrix-
//           Updater with 0xF17D4C(p, 0, 0x349BD70, 0x349BDC0, 0) (the game's dynamic_cast)
//   +0x290/+0x298/+0x2A0/+0x2A8  road speeds for modes 2/3/4/5
//   +0x2B0, +0x2BC  bytes cleared before new targets
// The updater: vtable +0x30 (this, int start) starts it; +0x80 its RoutePlanner, whose +0x10 is an object with
// navWorld + 0x20 at its +0x10 (0x1914270). SetTargets 0x18E8BD0(updater, const vector<Node*>*, bool, RoadSpeeds*)
// copies the list. A node's position is at +0x14 (x, y, z floats).
#include "ai.hpp"

#include "eventlab.hpp"
#include "route.hpp"
#include "editor.hpp"
#include "game.hpp"
#include "layout.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace el {
namespace {

constexpr uintptr_t kSetMode     = 0x18E8320; // void(driver, int mode)
constexpr uintptr_t kSetProfile  = 0x18E8710; // void(driver + 0x28, int)
constexpr uintptr_t kNearPos     = 0x18EEFE0; // ?(driver[+0xF0], float4*)
constexpr uintptr_t kCast        = 0xF17D4C;  // void*(p, int, type*, type*, int)
constexpr uintptr_t kCastFrom    = 0x349BD70, kCastTo = 0x349BDC0;
constexpr uintptr_t kSetTargets  = 0x18E8BD0; // void(updater, const vector<Node*>*, bool, RoadSpeeds*)
constexpr uintptr_t kSnap        = 0x1917040; // Node*(navWorld, const float4*)

using SetModeFn = void (*)(uint8_t* driver, int mode);
SetModeFn o_set_mode = nullptr;

struct Known {
    uint8_t* driver = nullptr;
    void* vtable    = nullptr;
};
std::mutex g_mu;
Known g_known[96];
int g_next_known = 0;

// The drivers racing a route (ai_race): the game's other changes of their mode are refused while they race (and
// logged, with who asked), so free roam doesn't take them back.
std::mutex g_racing_mu;
std::vector<uint8_t*> g_racing;
std::atomic<bool> g_hold{true};

bool is_racing(uint8_t* driver) {
    std::scoped_lock lk{g_racing_mu};
    return std::find(g_racing.begin(), g_racing.end(), driver) != g_racing.end();
}

// Free roam parks a Drivatar it no longer wants (far from the player): an AI car object flags itself (+0x92) and
// counts down (+0x94, 0x18EFA40), then 0x18D5300(car object) switches the driver off (its +0x38, mode 0), and parks
// the car (its +0x10). 0x18D52F0(car object, 0) goes straight there. A racing Drivatar's is refused, and its flag
// cleared, so it carries on racing however far it gets from the player.
using ParkFn = void (*)(uint8_t* car_ai);
ParkFn o_park = nullptr;
void d_park(uint8_t* car_ai) {
    uint8_t* driver = peek_or<uint8_t*>(car_ai, 0x38, nullptr);
    if (driver && g_hold.load() && is_racing(driver)) {
        car_ai[0x92] = 0;
        static int logged = 0;
        if (logged++ < 10) logf("ai: free roam wanted racing Drivatar %p parked; it races on", static_cast<void*>(driver));
        return;
    }
    o_park(car_ai);
}

void d_set_mode(uint8_t* driver, int mode) {
    if (mode != 3 && g_hold.load()) {
        std::scoped_lock lk{g_racing_mu};
        if (std::find(g_racing.begin(), g_racing.end(), driver) != g_racing.end()) {
            static int logged = 0;
            if (logged++ < 20) {
                // the game's code has no unwind data here, so the stack is scanned: values that point into the game
                // just after a call instruction (E8 rel32, FF /2) are likely return addresses
                std::string chain;
                char b[32];
                const uintptr_t* sp = static_cast<const uintptr_t*>(__builtin_frame_address(0));
                int found = 0;
                for (int i = 0; i < 0x300 && found < 14; ++i) {
                    uintptr_t a = 0;
                    if (!peek(sp, i * 8, &a) || a < g_base + 0x1000 || a >= g_base + kGameImageSize) continue;
                    uint8_t c[6] = {};
                    if (!copy_safe(c, reinterpret_cast<const void*>(a - 6), 6)) continue;
                    const bool call = c[1] == 0xE8 || (c[4] == 0xFF && (c[5] & 0x38) == 0x10) || (c[3] == 0xFF && (c[4] & 0x38) == 0x10) ||
                                      (c[0] == 0xFF && (c[1] & 0x38) == 0x10);
                    if (!call) continue;
                    std::snprintf(b, sizeof b, " 0x%llX", static_cast<unsigned long long>(a - g_base));
                    chain += b;
                    ++found;
                }
                logf("ai: mode %d for racing driver %p refused (game code:%s)", mode, static_cast<void*>(driver), chain.c_str());
            }
            return;
        }
    }
    {
        std::scoped_lock lk{g_mu};
        bool have = false;
        for (Known& k : g_known)
            if (k.driver == driver) have = true;
        if (!have) {
            g_known[g_next_known % 96] = {driver, peek_or<void*>(driver, 0, nullptr)};
            ++g_next_known;
        }
    }
    o_set_mode(driver, mode);
}

std::vector<uint8_t*> drivers() {
    std::vector<uint8_t*> out;
    std::scoped_lock lk{g_mu};
    for (const Known& k : g_known)
        if (k.driver && peek_or<void*>(k.driver, 0, nullptr) == k.vtable && k.vtable) out.push_back(k.driver);
    return out;
}

// ---- calls (each inside call_guarded) -----------------------------------------------------------------------
struct PosCall {
    uint8_t* driver;
    float pos[3];
    bool ok;
};
void pos_call(void* a) {
    auto* c       = static_cast<PosCall*>(a);
    uint8_t* obj  = *reinterpret_cast<uint8_t**>(c->driver + 0x18);
    if (!obj) return;
    alignas(16) float out[4] = {};
    using Fn = float* (*)(void*, float*);
    const float* r = reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[0x28 / 8])(obj, out);
    std::memcpy(c->pos, r, sizeof c->pos);
    c->ok = true;
}
bool driver_pos(uint8_t* d, float pos[3]) {
    PosCall c{d, {}, false};
    if (!call_guarded(pos_call, &c) || !c.ok) return false;
    std::memcpy(pos, c.pos, sizeof c.pos);
    return true;
}

uint8_t* updater_of(uint8_t* d, int mode) {
    void* slot = *reinterpret_cast<void**>(d + 0x150 + mode * 16);
    if (!slot) return nullptr;
    using CastFn = void* (*)(void*, int, void*, void*, int);
    return static_cast<uint8_t*>(reinterpret_cast<CastFn>(g_base + kCast)(slot, 0, reinterpret_cast<void*>(g_base + kCastFrom),
                                                                          reinterpret_cast<void*>(g_base + kCastTo), 0));
}

struct NavCall {
    uint8_t* driver;
    uint8_t* nav;
};
void nav_call(void* a) {
    auto* c = static_cast<NavCall*>(a);
    for (int mode : {3, 2, 4, 5}) {
        uint8_t* u = updater_of(c->driver, mode);
        if (!u) continue;
        uint8_t* planner = *reinterpret_cast<uint8_t**>(u + 0x80);
        if (!planner) continue;
        uint8_t* inner = *reinterpret_cast<uint8_t**>(planner + 0x10);
        if (!inner) continue;
        uint8_t* nav20 = *reinterpret_cast<uint8_t**>(inner + 0x10);
        if (nav20) {
            c->nav = nav20 - 0x20;
            return;
        }
    }
}

struct SnapCall {
    uint8_t* nav;
    float pos[3];
    uint8_t* node;
    float at[3];
};
void snap_call(void* a) {
    auto* c = static_cast<SnapCall*>(a);
    alignas(16) float p[4] = {c->pos[0], c->pos[1], c->pos[2], 1};
    using Fn = uint8_t* (*)(void*, const float*);
    c->node = reinterpret_cast<Fn>(g_base + kSnap)(c->nav, p);
    if (c->node) std::memcpy(c->at, c->node + 0x14, sizeof c->at);
}

struct MsvcVector {
    void** first;
    void** last;
    void** end;
};

struct DriveCall {
    uint8_t* driver;
    const std::vector<void*>* nodes;
    int profile;
    bool ok;
};
void drive_call(void* a) {
    auto* c     = static_cast<DriveCall*>(a);
    uint8_t* d  = c->driver;
    d[0x2BC] = 0;
    d[0x2B0] = 0;
    o_set_mode(d, 3);
    if (c->profile >= 0) reinterpret_cast<void (*)(void*, int)>(g_base + kSetProfile)(d + 0x28, c->profile);
    float pos[3];
    PosCall pc{d, {}, false};
    pos_call(&pc);
    std::memcpy(pos, pc.pos, sizeof pos);
    alignas(16) float p4[4] = {pos[0], pos[1], pos[2], 1};
    reinterpret_cast<void (*)(void*, float*)>(g_base + kNearPos)(*reinterpret_cast<void**>(d + 0xF0), p4);
    uint8_t* u = updater_of(d, 3);
    if (!u) return;
    MsvcVector v{const_cast<void**>(c->nodes->data()), const_cast<void**>(c->nodes->data()) + c->nodes->size(),
                 const_cast<void**>(c->nodes->data()) + c->nodes->size()};
    reinterpret_cast<void (*)(void*, const MsvcVector*, bool, void*)>(g_base + kSetTargets)(u, &v, true, *reinterpret_cast<void**>(d + 0x298));
    reinterpret_cast<void (*)(void*, int)>((*reinterpret_cast<void***>(u))[0x30 / 8])(u, 0);
    c->ok = true;
}


// ---- a race: the drivers racing, and how far each has got ---------------------------------------------------
struct Racer {
    uint8_t* driver = nullptr;
    int passed      = 0;      // gates of the race's sequence behind it
    bool out        = false;  // the game took it away (despawned), or it's gone
    float pos[3]    = {};
};
std::vector<Racer> g_field;      // the world update's own
std::vector<Gate> g_seq;         // the gates in the order they're driven (all laps), after the start line
// where the Drivatars go through each of them: its road node (they drive the road), or the gate itself; and
// whether it's theirs at all (no road within 150 m: they don't go there)
struct Mark {
    float at[3];
    bool theirs;
};
std::vector<Mark> g_marks;

std::atomic<int> g_want_count{0}, g_want_profile{-1};
std::atomic<bool> g_want_status{false};
std::atomic<bool> g_want_gather{false};

// The `count` drivers nearest `player` (within `radius` m) get the sequence's road nodes. Returns how many, or -1.
int give_route(const float player[3], int count, int profile, float radius, std::string* log) {
    std::vector<std::pair<float, uint8_t*>> nearest;
    for (uint8_t* d : drivers()) {
        float p[3];
        if (!driver_pos(d, p) || p[1] < -500) continue;   // parked (not in the world)
        const float dx = p[0] - player[0], dz = p[2] - player[2], d2 = dx * dx + dz * dz;
        if (d2 < radius * radius) nearest.push_back({d2, d});
    }
    std::sort(nearest.begin(), nearest.end());
    if (nearest.empty()) {
        *log += "no Drivatars near\n";
        return 0;
    }
    NavCall nc{nearest[0].second, nullptr};
    if (!call_guarded(nav_call, &nc) || !nc.nav) {
        *log += "couldn't find the road network from a driver\n";
        return -1;
    }
    std::vector<void*> nodes;
    char b[160];
    g_marks.clear();
    for (const Gate& g : g_seq) {
        g_marks.push_back({{g.pos[0], g.pos[1], g.pos[2]}, false});
        SnapCall sc{nc.nav, {g.pos[0], g.pos[1], g.pos[2]}, nullptr, {}};
        if (!call_guarded(snap_call, &sc) || !sc.node) continue;
        const float dx = sc.at[0] - g.pos[0], dz = sc.at[2] - g.pos[2];
        if (dx * dx + dz * dz > 150.f * 150.f) {
            std::snprintf(b, sizeof b, "gate (%.0f, %.0f): no road within 150 m, left out\n", g.pos[0], g.pos[2]);
            *log += b;
            continue;
        }
        if (nodes.empty() || nodes.back() != sc.node) nodes.push_back(sc.node);
        g_marks.back() = {{sc.at[0], sc.at[1], sc.at[2]}, true};
    }
    if (nodes.empty()) {
        *log += "no road near the gates\n";
        return -1;
    }
    int given = 0;
    for (size_t k = 0; k < nearest.size() && given < count; ++k) {
        DriveCall dc{nearest[k].second, &nodes, profile, false};
        if (!call_guarded(drive_call, &dc)) {
            *log += "giving a driver the route crashed\n";
            break;
        }
        if (!dc.ok) continue;
        ++given;
        Racer r;
        r.driver = nearest[k].second;
        g_field.push_back(r);
        std::scoped_lock lk{g_racing_mu};
        g_racing.push_back(r.driver);
    }
    std::snprintf(b, sizeof b, "%d Drivatars given %zu road nodes", given, nodes.size());
    *log += b;
    return given;
}

void make_sequence(const Route& r, int laps) {
    g_seq.clear();
    for (int lap = 0; lap < laps; ++lap) {
        for (size_t i = 1; i < r.gates.size(); ++i) g_seq.push_back(r.gates[i]);
        if (r.type == kRouteCircuit) g_seq.push_back(r.gates[0]);
    }
}

float dist2d(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

void ai_request(int count, int profile) {
    g_want_profile = profile;
    g_want_count   = count;
}
void ai_request_status() { g_want_status = true; }
void ai_request_gather() { g_want_gather = true; }

// While creating (route mode, the Blueprint Builder): free roam gets no new Drivatars (drivatars.cpp), and the ones
// already about, within 400 m, have their drivers switched off (mode 0, as free roam parking does: their cars roll to
// a stop) so they don't smash the props or hit the player's car. Their modes come back after. Again each second, in
// case free roam sets one again. A racing Drivatar (EventLab's race) is left alone.
struct Stilled {
    uint8_t* driver;
    int mode;
    void* vtable;   // its class's: a driver the game has deleted since has another (a base class's, whose calls abort)
};
std::vector<Stilled> g_stilled;
[[maybe_unused]] void hold_still(const float player[3]) {
    static DWORD last = 0;
    const DWORD now   = GetTickCount();
    if (now - last < 1000) return;
    last                = now;
    const bool creating = editor_is_on() || route_is_on();
    auto set_mode       = [](uint8_t* d, int m) { (o_set_mode ? o_set_mode : reinterpret_cast<SetModeFn>(g_base + kSetMode))(d, m); };
    if (!creating) {
        if (g_stilled.empty()) return;
        int back = 0;
        for (const Stilled& s : g_stilled)
            if (s.vtable && peek_or<void*>(s.driver, 0, nullptr) == s.vtable && peek_or<int>(s.driver, 0x280, -1) == 0) {   // still there, still off
                struct Call {
                    uint8_t* d;
                    int m;
                    void (*fn)(uint8_t*, int);
                } c{s.driver, s.mode, o_set_mode ? o_set_mode : reinterpret_cast<SetModeFn>(g_base + kSetMode)};
                if (call_guarded([](void* a) { auto* k = static_cast<Call*>(a); k->fn(k->d, k->m); }, &c)) ++back;
            }
        logf("ai: creating's over: %d Drivatars drive again", back);
        g_stilled.clear();
        return;
    }
    int n = 0;
    for (const Known& k : g_known) {
        if (!k.driver || peek_or<void*>(k.driver, 0, nullptr) != k.vtable || is_racing(k.driver)) continue;
        float pos[3];
        if (!driver_pos(k.driver, pos)) continue;
        const float dx = pos[0] - player[0], dz = pos[2] - player[2];
        (void)dx, (void)dz;   // every Drivatar the game has, near or far: none drive while creating
        const int mode = peek_or<int>(k.driver, 0x280, 0);
        if (mode == 0) continue;
        if (std::none_of(g_stilled.begin(), g_stilled.end(), [&](const Stilled& s) { return s.driver == k.driver; }))
            g_stilled.push_back({k.driver, mode, k.vtable});
        struct Call {
            uint8_t* d;
            void (*fn)(uint8_t*, int);
        } c{k.driver, o_set_mode ? o_set_mode : reinterpret_cast<SetModeFn>(g_base + kSetMode)};
        if (call_guarded([](void* a) { auto* q = static_cast<Call*>(a); q->fn(q->d, 0); }, &c)) ++n;
    }
    if (n) logf("ai: creating: %d Drivatars nearby stopped", n);
    (void)set_mode;
}

void ai_world_frame(const float player[3]) {
    ai_race_tick();
    // (hold_still stopped Drivatars while creating; with the spawn mode set to None they're despawned: drivatars.cpp)
    if (g_want_gather.exchange(false)) {
        Route r;
        {
            std::scoped_lock lk{g_layout_mu};
            r = g_route;
        }
        ai_race_gather(r, player, 3);
    }
    if (g_want_status.exchange(false)) logf("ai:\n%s", ai_status(player).c_str());
    if (const int n = g_want_count.exchange(0)) {   // testing: the loaded route, from where they are
        Route r;
        {
            std::scoped_lock lk{g_layout_mu};
            r = g_route;
        }
        if (r.gates.size() < 2) {
            logf("ai: the layout has no route");
            return;
        }
        ai_race_stop();
        make_sequence(r, r.type == kRouteCircuit ? std::max(1, r.laps) : 1);
        std::string log;
        give_route(player, n, g_want_profile.load(), 400.f, &log);
        logf("ai: race:\n%s", log.c_str());
    }
}

// Before the start: the Drivatars near the player drive to the start line (a one-gate route), to wait there.
int ai_race_gather(const Route& r, const float player[3], int count) {
    ai_race_stop();
    if (r.gates.empty() || count <= 0) return 0;
    g_seq.assign(1, r.gates[0]);
    std::string log;
    const int n = give_route(player, count, -1, 400.f, &log);
    logf("ai: to the start line:\n%s", log.c_str());
    return n < 0 ? 0 : n;
}

int ai_race_start(const Route& r, int laps, const float player[3], int count) {
    ai_race_stop();
    if (r.gates.size() < 2 || count <= 0) return 0;
    make_sequence(r, laps);
    std::string log;
    const int n = give_route(player, count, -1, 250.f, &log);
    logf("ai: race start:\n%s", log.c_str());
    return n < 0 ? 0 : n;
}

void ai_race_tick() {
    for (Racer& r : g_field) {
        if (r.out || r.passed >= static_cast<int>(g_seq.size())) continue;
        float p[3];
        if (!driver_pos(r.driver, p) || p[1] < -500 || peek_or<int>(r.driver, 0x280, -1) != 3) {
            r.out = true;   // taken away by the game (free roam keeps Drivatars near the player)
            logf("ai: a Drivatar is out of the race after %d gates", r.passed);
            continue;
        }
        std::memcpy(r.pos, p, sizeof p);
        // through a gate: near where they go through it (its road node), the next or one a little further on (a gate
        // they missed, or one off the road, they don't come back for); gates that aren't theirs are counted as they pass
        // the next one that is
        const size_t n = std::min(g_marks.size(), g_seq.size());
        for (size_t k = static_cast<size_t>(r.passed); k < n && k < static_cast<size_t>(r.passed) + 4; ++k) {
            if (!g_marks[k].theirs) continue;
            if (dist2d(p, g_marks[k].at) < g_seq[k].half + 15) {
                r.passed = static_cast<int>(k) + 1;
                break;
            }
        }
    }
}

int ai_race_position(int player_passed, const float player[3]) {
    if (g_field.empty()) return 0;
    const size_t n = g_seq.size();
    auto ahead_of_player = [&](const Racer& r) {
        if (r.out) return false;
        if (r.passed != player_passed) return r.passed > player_passed;
        if (static_cast<size_t>(r.passed) >= n) return false;
        const Gate& g = g_seq[static_cast<size_t>(r.passed)];
        return dist2d(r.pos, g.pos) < dist2d(player, g.pos);
    };
    int place = 1;
    for (const Racer& r : g_field)
        if (ahead_of_player(r)) ++place;
    return place;
}

int ai_race_field() {
    int n = 1;
    for (const Racer& r : g_field) n += !r.out;
    return n;
}

int ai_race_finished() {
    int n = 0;
    for (const Racer& r : g_field) n += !r.out && r.passed >= static_cast<int>(g_seq.size());
    return n;
}

void ai_race_stop() {
    std::vector<uint8_t*> back;
    {
        std::scoped_lock lk{g_racing_mu};
        back.swap(g_racing);
    }
    // back to free roam: mode 1 (as the game's own free-roam code sets them, 0x728503)
    for (uint8_t* d : back) {
        struct C {
            uint8_t* d;
        } c{d};
        if (peek_or<int>(d, 0x280, -1) == 3)
            call_guarded([](void* a) { o_set_mode(static_cast<C*>(a)->d, 1); }, &c);
    }
    if (!g_field.empty()) logf("ai: %zu Drivatars back to free roam", g_field.size());
    g_field.clear();
}

// The road line of a route, from the game's own planning: one Drivatar near the player is given the gates (the start
// line first) as targets, the road route its updater planned is read back (TargetedFreeroam updater +0x88, a
// Navigation::Route: its nodes at +0x18/+0x20, a node's position at +0x14), and the Drivatar goes back to free roam.
// The plan starts where the Drivatar was: it's cut to start at the road node nearest the start line.
struct PlanCall {
    uint8_t* updater;
    std::vector<float>* xyz;
};
void plan_read(void* a) {
    auto* c = static_cast<PlanCall*>(a);
    uint8_t* route = *reinterpret_cast<uint8_t**>(c->updater + 0x88);
    if (!route) return;
    uint8_t** first = *reinterpret_cast<uint8_t***>(route + 0x18);
    uint8_t** last  = *reinterpret_cast<uint8_t***>(route + 0x20);
    if (!first || last < first || last - first > 200000) return;
    for (uint8_t** n = first; n < last; ++n) {
        if (!*n) continue;
        const float* p = reinterpret_cast<const float*>(*n + 0x14);
        c->xyz->insert(c->xyz->end(), p, p + 3);
    }
}

bool ai_plan_line(const Route& r, const float player[3], std::vector<float>* xyz, std::string* log) {
    xyz->clear();
    if (r.gates.size() < 2) return false;
    std::vector<std::pair<float, uint8_t*>> nearest;
    for (uint8_t* d : drivers()) {
        float p[3];
        if (!driver_pos(d, p) || p[1] < -500 || is_racing(d)) continue;
        nearest.push_back({dist2d(p, player), d});
    }
    std::sort(nearest.begin(), nearest.end());
    if (nearest.empty()) {
        *log += "no Drivatar near to plan the road with\n";
        return false;
    }
    uint8_t* d = nearest[0].second;
    NavCall nc{d, nullptr};
    if (!call_guarded(nav_call, &nc) || !nc.nav) {
        *log += "couldn't find the road network\n";
        return false;
    }
    std::vector<void*> nodes;
    float start_at[3] = {}, next_at[3] = {};
    auto add = [&](const Gate& g, bool start) {
        SnapCall sc{nc.nav, {g.pos[0], g.pos[1], g.pos[2]}, nullptr, {}};
        if (!call_guarded(snap_call, &sc) || !sc.node) return;
        if (start) std::memcpy(start_at, sc.at, sizeof start_at);
        // the first gate well clear of the start line: which way round the planned road goes is told by it
        else if (!next_at[0] && !next_at[2] && dist2d(sc.at, start_at) > 80) std::memcpy(next_at, sc.at, sizeof next_at);
        if (nodes.empty() || nodes.back() != sc.node) nodes.push_back(sc.node);
    };
    add(r.gates[0], true);
    for (size_t i = 1; i < r.gates.size(); ++i) add(r.gates[i], false);
    if (r.type == kRouteCircuit) add(r.gates[0], false);
    if (nodes.size() < 2) {
        *log += "the gates aren't near roads\n";
        return false;
    }
    DriveCall dc{d, &nodes, -1, false};
    if (!call_guarded(drive_call, &dc) || !dc.ok) {
        *log += "planning crashed\n";
        return false;
    }
    std::vector<float> all;
    PlanCall pc{updater_of(d, 3), &all};
    if (pc.updater) call_guarded(plan_read, &pc);
    struct C {
        uint8_t* d;
    } c{d};
    call_guarded([](void* a) { o_set_mode(static_cast<C*>(a)->d, 1); }, &c);   // back to free roam
    const size_t n = all.size() / 3;
    if (n < 2) {
        *log += "the game planned no road\n";
        return false;
    }
    // The route's nodes come back in either order (seen: the destination first, so a line written as it came ran
    // backwards: the race reset cars facing the wrong way and called every checkpoint missed). Both orders are tried:
    // from each road node near the start line, the one that reaches the first gate soonest is the way round.
    std::vector<float> rev(all.size());
    for (size_t i = 0; i < n; ++i) std::memcpy(&rev[i * 3], &all[(n - 1 - i) * 3], 3 * sizeof(float));
    const std::vector<float>* best_list = nullptr;
    size_t best_from = 0, best_steps = ~size_t(0);
    for (const std::vector<float>* list : {&all, &rev}) {
        for (size_t i = 0; i < n; ++i) {
            if (dist2d(&(*list)[i * 3], start_at) > 40) continue;   // a node at the start line
            size_t steps = ~size_t(0);
            float near_next = 1e9f;
            for (size_t k = i; k < n; ++k) {
                const float dd = dist2d(&(*list)[k * 3], next_at);
                if (dd < near_next) near_next = dd, steps = k - i;
            }
            if (near_next < 60 && steps < best_steps) best_steps = steps, best_list = list, best_from = i;
        }
    }
    // The route passes near its start more than once (a circuit; a road back past it): the earliest start that reaches
    // the next gate about as soon, so the line keeps all of the route.
    if (best_list)
        for (size_t i = 0; i < best_from; ++i) {
            if (dist2d(&(*best_list)[i * 3], start_at) > 40) continue;
            size_t steps = ~size_t(0);
            float near_next = 1e9f;
            for (size_t k = i; k < n; ++k) {
                const float dd = dist2d(&(*best_list)[k * 3], next_at);
                if (dd < near_next) near_next = dd, steps = k - i;
            }
            if (near_next < 60 && steps <= best_steps + 30) {
                best_from = i;
                break;
            }
        }
    if (!best_list) best_list = &all, best_from = 0;
    xyz->assign(best_list->begin() + static_cast<std::ptrdiff_t>(best_from * 3), best_list->end());
    char b[128];
    std::snprintf(b, sizeof b, "the game planned %zu road nodes (%s, %zu before the start line left out)\n", n - best_from,
                  best_list == &rev ? "reversed: they came destination first" : "in order", best_from);
    *log += b;
    return true;
}

void ai_install() {
    FH2Hook* h = g_api->hook_function(g_mod, "AI driver's mode (Drivatars on EventLab routes)", reinterpret_cast<void*>(g_base + kSetMode),
                                      reinterpret_cast<void*>(&d_set_mode), reinterpret_cast<void**>(&o_set_mode));
    if (!h || !g_api->enable_hooks(g_mod, h)) logf("ai: the AI drivers' code isn't as expected; no Drivatars on routes");
    FH2Hook* p = g_api->hook_function(g_mod, "AI car parked (racing Drivatars stay)", reinterpret_cast<void*>(g_base + 0x18D5300),
                                      reinterpret_cast<void*>(&d_park), reinterpret_cast<void**>(&o_park));
    if (!p || !g_api->enable_hooks(g_mod, p)) logf("ai: the AI cars' parking code isn't as expected; far racing Drivatars drop out");
}

std::string ai_status(const float player[3]) {
    std::string out;
    char b[160];
    for (uint8_t* d : drivers()) {
        float p[3];
        if (!driver_pos(d, p)) continue;
        const float dx = p[0] - player[0], dz = p[2] - player[2];
        std::snprintf(b, sizeof b, "driver %p mode %d at (%.0f, %.0f, %.0f), %.0f m\n", static_cast<void*>(d), peek_or<int>(d, 0x280, -1), p[0], p[1],
                      p[2], std::sqrt(dx * dx + dz * dz));
        out += b;
    }
    for (const Racer& r : g_field) {
        std::snprintf(b, sizeof b, "racing %p: %d of %zu gates%s\n", static_cast<void*>(r.driver), r.passed, g_seq.size(), r.out ? ", out" : "");
        out += b;
    }
    return out.empty() ? "no AI drivers seen yet" : out;
}

} // namespace el
