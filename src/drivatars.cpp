// No free-roam Drivatars while creating (route mode and the Blueprint Builder): they'd drive through the route and
// knock the props about while they're placed.
//
// EntityModel::FreeroamDrivatarComponent's update, 0x55E9A0(component, dt), fills the free-roam Drivatar pool
// (Extra Options' world_drivatars.c, which can turn them off the same way): +0xB0 MinDrivatarsForFreeroam, +0xF0
// MaxDrivatarsToAcquire, +0x130 ForceDrivatarsDuringIE; the vector<int> of acquired ids at +0x218..+0x220, with
// +0x210 marking it ready. While creating, the limits are 0 and the list empty, so the pool drains; afterwards the
// limits come back and +0x188 (a refresh timer) is set high, so the game acquires them again at once.
// Hooked through the platform, so it chains with Extra Options' own patch of the component's vtable slot (which
// calls this function).
// Road traffic too: the traffic manager's and the festival manager's GetMaxActive (their vtable slots 0x2CF61D0 and
// 0x2CF60E0, both the same function, 0x83EC00: [this+0x38]+0x14; TrafficDensity hooks the slots and calls it) gives 0
// while creating, so no more traffic cars are loaded; the ones about are taken away (below).
#include "drivatars.hpp"

#include "editor.hpp"
#include "eventlab.hpp"
#include "game.hpp"
#include "route.hpp"

#include "NitroSystemControl.h"
#include "fh2anna.h"

#include <cstddef>
#include <cstring>

namespace el {
namespace {

using MaxActiveFn = int (*)(void* manager);
MaxActiveFn o_max_active = nullptr;
int d_max_active(void* manager) {
    const int n = o_max_active(manager);
    return editor_is_on() || route_is_on() ? 0 : n;
}

// The cars already about: as the game clears the roads for an event, CarSpawnModule::DespawnTraffic (0x7257E0) and
// DespawnFestival (0x7257A0: the free-roam Drivatars) (false: at once, seen or not, where true left them driving about)
// when creating starts, and their spawn (0x7258E0: sub_725810(module, festival 1, traffic 1)) when it's over. (The
// Drivatars were stopped and given their driving back instead; once they could be despawned while stopped, giving it
// back called into a deleted driver and the game aborted: a pure virtual call in 0x18E8320.) The module is
// CarSpawnModule::Update's (0x729A70, each frame, the game's thread).
using SpawnUpdateFn = void (*)(uint8_t* module, float dt);
SpawnUpdateFn o_spawn_update = nullptr;
bool g_cleared               = false;
void d_spawn_update(uint8_t* module, float dt) {
    o_spawn_update(module, dt);
    const bool creating = editor_is_on() || route_is_on();
    if (creating == g_cleared) return;
    g_cleared = creating;
    struct Call {
        uint8_t* m;
        uintptr_t fn;
    } c{module, creating ? 1u : 0u};
    // the spawn mode first, as the game's own flow does (global.xml: ai_spawning_mode_none, then ai_despawn_both):
    // CarSpawnModule +0x1DC, bit 0 traffic, bit 1 festival (the free-roam Drivatars); SetSpawnMode's enter 0x92EAF0
    // writes it. Left as it was, the despawned Drivatars spawned straight back
    static uint8_t mode_was = 3;
    if (creating) mode_was = module[0x1DC], module[0x1DC] = 0;
    else module[0x1DC] = mode_was;
    const bool ok = call_guarded(
        [](void* a) {
            auto* k = static_cast<Call*>(a);
            if (k->fn) {
                reinterpret_cast<void (*)(uint8_t*, bool)>(g_base + 0x7257E0)(k->m, false);   // the traffic
                reinterpret_cast<void (*)(uint8_t*, bool)>(g_base + 0x7257A0)(k->m, false);   // the Drivatars
            } else {
                reinterpret_cast<void (*)(uint8_t*)>(g_base + 0x7258E0)(k->m);   // both back
            }
        },
        &c);
    logf(creating ? "drivatars: creating: the traffic and Drivatars are cleared%s" : "drivatars: creating's over: the traffic and Drivatars are back%s",
         ok ? "" : " (failed)");
}

using UpdateFn = void (*)(uint8_t* component, float dt);
UpdateFn o_update = nullptr;

struct Saved {
    uint8_t* component = nullptr;
    int minimum = 0, maximum = 0;
    uint8_t force = 0;
};
Saved g_saved[8];

Saved* find(uint8_t* c, bool make) {
    Saved* empty = nullptr;
    for (Saved& s : g_saved) {
        if (s.component == c) return &s;
        if (!s.component && !empty) empty = &s;
    }
    return make ? empty : nullptr;
}

void suppress(uint8_t* p) {
    const bool creating = editor_is_on() || route_is_on();
    Saved* s = find(p, creating);
    if (creating && s) {
        if (!s->component) {
            *s = {p, *reinterpret_cast<int*>(p + 0xB0), *reinterpret_cast<int*>(p + 0xF0), p[0x130]};
            logf("drivatars: none while creating (they were %d to %d)", s->minimum, s->maximum);
        }
        *reinterpret_cast<int*>(p + 0xB0) = 0;
        *reinterpret_cast<int*>(p + 0xF0) = 0;
        p[0x130] = 0;
        *reinterpret_cast<void**>(p + 0x220) = *reinterpret_cast<void**>(p + 0x218);   // the list of ids: empty (ints, nothing owned)
        p[0x210] = 1;
    } else if (s && s->component) {
        *reinterpret_cast<int*>(p + 0xB0) = s->minimum;
        *reinterpret_cast<int*>(p + 0xF0) = s->maximum;
        p[0x130]                           = s->force;
        *reinterpret_cast<float*>(p + 0x188) = 1e30f;
        logf("drivatars: back (%d to %d)", s->minimum, s->maximum);
        s->component = nullptr;
    }
}

struct Call {
    uint8_t* p;
};
void d_update(uint8_t* component, float dt) {
    static bool failed = false;
    if (!failed) {
        Call c{component};
        if (!call_guarded([](void* a) { suppress(static_cast<Call*>(a)->p); }, &c)) {
            failed = true;
            logf("drivatars: crashed; they're left to the game until it restarts");
        }
    }
    o_update(component, dt);
}

} // namespace

// Other mods while creating: NitroSystem's NOS blocked (its NitroSystem.Control interface: gauge hidden, button
// does nothing), FH2 ANNA blocked (interface version 7: hidden, closed, its d-pad the game's) and told a mod holds the
// driving input on purpose in the Blueprint Builder (hold_input), so its autodrive doesn't take that for a menu. Looked up on first use: every mod has started by then.
void creator_tick() {
    static const NitroSystemControl* nos = nullptr;
    static const FH2AnnaApi* anna        = nullptr;
    static bool looked = false, was = false;
    if (!looked) {
        looked = true;
        nos    = static_cast<const NitroSystemControl*>(g_api->get_interface(NITROSYSTEM_CONTROL_NAME, NITROSYSTEM_CONTROL_VERSION));
        anna   = static_cast<const FH2AnnaApi*>(g_api->get_interface(FH2ANNA_INTERFACE, 5));   // 7 for set_blocked
        logf("creating: NitroSystem %s, FH2 ANNA %s", nos ? "found" : "not installed", anna ? "found" : "not installed (or older than 1.1)");
    }
    // ANNA's hold is for a mod that has the driving input: the Blueprint Builder has it, route mode doesn't (the
    // player drives)
    const bool editing = editor_is_on();
    static bool held = false;
    if (anna && editing != held && anna->size >= offsetof(FH2AnnaApi, hold_input) + sizeof(anna->hold_input)) anna->hold_input(editing ? 1 : 0);
    held = editing;
    const bool creating = editing || route_is_on();
    if (creating == was) return;
    was = creating;
    if (nos) nos->set_blocked("EventLab", creating ? 1 : 0);
    // FH2 ANNA with interface version 7: blocked while creating, as NitroSystem's NOS is
    if (anna && anna->size >= offsetof(FH2AnnaApi, set_blocked) + sizeof(anna->set_blocked) && anna->set_blocked)
        anna->set_blocked("EventLab", creating ? 1 : 0);
    logf("creating %s: NitroSystem's NOS %s", creating ? "on" : "off", creating ? "blocked" : "allowed again");
}

void drivatars_install() {
    FH2Hook* h = g_api->hook_function(g_mod, "FreeroamDrivatarComponent update (none while creating)", reinterpret_cast<void*>(g_base + 0x55E9A0),
                                      reinterpret_cast<void*>(&d_update), reinterpret_cast<void**>(&o_update));
    if (!h || !g_api->enable_hooks(g_mod, h)) logf("drivatars: the free-roam Drivatars' code isn't as expected; they stay while creating");
    FH2Hook* t = g_api->hook_function(g_mod, "traffic GetMaxActive (none while creating)", reinterpret_cast<void*>(g_base + 0x83EC00),
                                      reinterpret_cast<void*>(&d_max_active), reinterpret_cast<void**>(&o_max_active));
    if (!t || !g_api->enable_hooks(g_mod, t)) logf("drivatars: the traffic code isn't as expected; traffic stays while creating");
    FH2Hook* u = g_api->hook_function(g_mod, "CarSpawnModule update (traffic cleared while creating)", reinterpret_cast<void*>(g_base + 0x729A70),
                                      reinterpret_cast<void*>(&d_spawn_update), reinterpret_cast<void**>(&o_spawn_update));
    if (!u || !g_api->enable_hooks(g_mod, u)) logf("drivatars: the car spawner's code isn't as expected; traffic about stays while creating");
}

} // namespace el
