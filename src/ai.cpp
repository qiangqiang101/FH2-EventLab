// The game's AI drivers, for the road line of a route drawn before EventLab recorded the line driven (ai_plan_line,
// gamerace.cpp). The game's AI drivers (Festival::Behavior) drive by mode (+0x280, set by 0x18E8320); modes 2-5 follow
// a list of road nodes ("targeted freeroam", the road trips' way, 0x18EA570), planned through the road network: the
// gates are snapped to road nodes (0x1917040), a Drivatar near the player is given them, and the road it planned is
// read back. (EventLab's old race of its own gave Drivatars routes to race this way: gone, with race.cpp.)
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

void d_set_mode(uint8_t* driver, int mode) {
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


std::atomic<bool> g_want_status{false};

float dist2d(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dz = a[2] - b[2];
    return std::sqrt(dx * dx + dz * dz);
}

} // namespace

void ai_request_status() { g_want_status = true; }

void ai_world_frame(const float player[3]) {
    if (g_want_status.exchange(false)) logf("ai:\n%s", ai_status(player).c_str());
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
        if (!driver_pos(d, p) || p[1] < -500) continue;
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
    FH2Hook* h = g_api->hook_function(g_mod, "AI driver's mode (the drivers seen, for planning a road line)", reinterpret_cast<void*>(g_base + kSetMode),
                                      reinterpret_cast<void*>(&d_set_mode), reinterpret_cast<void**>(&o_set_mode));
    if (!h || !g_api->enable_hooks(g_mod, h)) logf("ai: the AI drivers' code isn't as expected; no road lines planned by a Drivatar");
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
    return out.empty() ? "no AI drivers seen yet" : out;
}

} // namespace el
