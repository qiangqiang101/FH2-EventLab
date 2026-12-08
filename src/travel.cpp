// Travel between the maps (Storm Island and the mainland) with the game's own trip: its state group track_swap
// (stateflow track_swap_flow.xml: root_island / root_mainland stop the car, fade, show the loading screen, swap the track,
// load the map's navigation, wait for its locators and drive on). A state is run the way the game runs its pause flow
// and free roam start, and suderek's TopGear its own (track_group.h, build_visit.py): an entity group of EventLab's own
// (EntityModel\entities_eventlab_<map>.xml, in the platform's override layer) with one entity whose
// GameStateMachineComponent starts the state itself (Autostart), loaded through the game's entity group manager:
// context 0x19242B0(nullptr), entity system 0x867DC0(context, &shared), group manager 0x52BAB0(system, &shared), load
// 0x50A6B0(manager, &receipt, &name, &parent, true, false). Called, never hooked (TopGear checks the bytes of some).
// Only from inside a running state flow: the context (0x19242B0) is the executing flow's, read from a thread-local
// (gs:[0x58][tls][0x148]+0x20) that's empty anywhere else; from the world update and from the hub's on_button it crashed.
// So the load runs in free roam's pause flow update (States::WaitForPause, vtable 0x2D2F6F8, update slot +0x70), the
// slot the platform's open_map / fast_travel hook too (hook_pointer joins them), after the update, when it took no
// transition itself (0x19281B0), as the platform does. The code at 0x964810 is TopGear's checked: only the slot's hooked.
#include "travel.hpp"

#include "eventlab.hpp"
#include "game.hpp"
#include "editor.hpp"
#include "worldmodels.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#include <string>

namespace el {
namespace {

struct Shared {
    uint8_t* p    = nullptr;
    uint8_t* ctrl = nullptr;
};
void release(Shared& s) {
    if (!s.ctrl) return;
    using Fn = void (*)(void*);
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(s.ctrl + 8)) == 0) {
        (*reinterpret_cast<Fn**>(s.ctrl))[0](s.ctrl);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(s.ctrl + 0xC)) == 0) (*reinterpret_cast<Fn**>(s.ctrl))[1](s.ctrl);
    }
    s = {};
}
struct NativeString {   // an MSVC std::string (0x20)
    char bytes[16] = {};
    size_t length   = 0;
    size_t capacity = 15;
};

// the group: one entity, its state machine starting the map's trip at once
std::string group_xml(const char* state) {
    return std::string("<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<entity_group id=\"eventlab_travel\">\r\n  <entity id=\"eventlab_travel\">\r\n"
                       "    <component type=\"GameStateMachineComponent\" id=\"eventlab_travel_flow\">\r\n      <property id=\"TargetFlow\" value=\"") +
           state + "\" />\r\n      <property id=\"Autostart\" value=\"true\" />\r\n    </component>\r\n  </entity>\r\n</entity_group>\r\n";
}
const char* group_name(int track) { return track == kTrackIsland ? "entities_eventlab_island" : "entities_eventlab_mainland"; }

std::atomic<int> g_want{0};         // the map asked for (its track id), 0 none
std::atomic<DWORD> g_want_until{0};  // given up after this (GetTickCount): not driving in free roam in time
Shared g_receipt;                   // the loaded group (held while it runs; let go at the next trip)
using UpdateFn = void (*)(void*);
UpdateFn o_wait_update = nullptr;
std::atomic<int> g_then_track{0};        // after the trip: once the player's driving on this map, g_then
std::atomic<DWORD> g_then_until{0};
void (*g_then)() = nullptr;

void load_group(int track) {
    using ContextFn = void* (*)(void*);
    using SharedFn  = Shared* (*)(void*, Shared*);
    using AssignFn  = void* (*)(NativeString*, const char*, size_t);
    using FreeFn    = void (*)(void*);
    using LoadFn    = Shared* (*)(void*, Shared*, NativeString*, Shared*, bool, bool);
    void* context = reinterpret_cast<ContextFn>(g_base + 0x19242B0)(nullptr);
    if (!context) return logf("travel: no state flow context on this thread: not now");
    Shared system, manager, parent;
    reinterpret_cast<SharedFn>(g_base + 0x867DC0)(context, &system);
    if (!system.p) return logf("travel: no entity system");
    reinterpret_cast<SharedFn>(g_base + 0x52BAB0)(system.p, &manager);
    if (!manager.p) {
        release(system);
        return logf("travel: no entity group manager");
    }
    release(g_receipt);   // the last trip's group
    NativeString name;
    const char* n = group_name(track);
    reinterpret_cast<AssignFn>(g_base + 0x22C300)(&name, n, std::strlen(n));
    reinterpret_cast<LoadFn>(g_base + 0x50A6B0)(manager.p, &g_receipt, &name, &parent, true, false);   // (takes the name and parent)
    if (name.capacity >= 16) {
        void* mem = nullptr;
        std::memcpy(&mem, name.bytes, sizeof mem);
        reinterpret_cast<FreeFn>(g_base + 0x31C7B0)(mem);
    }
    logf("travel: %s loaded%s: the game's trip to %s", n, g_receipt.ctrl ? "" : " (no receipt: refused?)", track == kTrackIsland ? "Storm Island" : "the mainland");
    release(manager);
    release(system);
}

void d_wait_update(void* self) {
    o_wait_update(self);
    if (const int then = g_then_track.load(); then && worldmodels_track() == then) {   // on the map (its loading screen may still be up)
        g_then_track = 0;
        // then once the player's driving there: the HUD on screen and the car taking input for 2 s on end (the map's
        // track id is the new one while its loading screen is still up: an event's objects were loaded into that)
        std::thread([] {
            const DWORD until = GetTickCount() + 2 * 60 * 1000;
            DWORD steady      = 0;
            while (static_cast<int32_t>(until - GetTickCount()) > 0) {
                Sleep(250);
                if (!editor_hud_on_screen() || !editor_driving()) steady = 0;
                else if (!steady) steady = GetTickCount();
                else if (GetTickCount() - steady >= 2000) {
                    if (g_then) g_then();
                    return;
                }
            }
            logf("travel: not driving on the new map in time: what was to follow the trip doesn't");
        }).detach();
    } else if (then && static_cast<int32_t>(g_then_until.load() - GetTickCount()) < 0) {
        g_then_track = 0;
        logf("travel: not on map %d in time: what was to follow the trip doesn't", then);
    }
    if (!g_want.load()) return;
    if (static_cast<int32_t>(g_want_until.load() - GetTickCount()) < 0) {
        g_want = 0;
        return logf("travel: not driving in free roam in time: no trip");
    }
    if (reinterpret_cast<bool (*)(void*)>(g_base + 0x19281B0)(self)) return;   // a transition taken this update: the next one
    const int want = g_want.exchange(0);
    if (want) load_group(want);
}

// at the first trip: at fh2mod_init the exe's tables aren't readable yet (the platform hooks the slot later too)
bool hook_update() {
    static std::mutex mu;
    static bool hooked = false;
    std::scoped_lock lk{mu};
    if (hooked) return true;
    void** slot = reinterpret_cast<void**>(g_base + 0x2D2F6F8 + 0x70);
    FH2Hook* h = g_api->hook_pointer(g_mod, "WaitForPause update (EventLab travel)", slot, reinterpret_cast<void*>(&d_wait_update),
                                     reinterpret_cast<void**>(&o_wait_update));
    hooked = h && g_api->enable_hooks(g_mod, h);
    if (!hooked) logf("travel: free roam's pause flow update couldn't be hooked: no trip");
    return hooked;
}

} // namespace

void travel_init() {
    for (int track : {kTrackIsland, kTrackMainland}) {
        const std::string xml = group_xml(track == kTrackIsland ? "track_swap.root_island" : "track_swap.root_mainland");
        const std::string path = std::string("EntityModel/") + group_name(track) + ".xml";
        if (!g_api->set_file(g_mod, path.c_str(), xml.data(), xml.size())) logf("travel: the platform didn't take %s", path.c_str());
    }
}

void travel_to(int track, void (*then)()) {
    if (!hook_update()) return;
    g_then         = then;
    g_then_until   = GetTickCount() + 3 * 60 * 1000;
    g_then_track   = then ? track : 0;
    g_want_until = GetTickCount() + 30 * 1000;
    g_want       = track;
}

} // namespace el
