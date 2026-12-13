// The world side of props: the game's catalog of breakable objects, spawning a layout's props, and keeping them there.
//
// A prop is a loose piece (state 5) of one of the game's breakable definitions, made as the game makes the pieces of
// a broken object (SpawnObject, then BindModel and AddPhysics, as WreckingBall does). It's drawn by its own object
// and a car knocks it over. (Made as a standing object instead, like the game's own props, it crashed the game when
// hit: those are drawn by a placed world model the game hides when one's hit, and ours has none. docs/design.md.)
//
// The game fades a loose piece once the player is ~150 m from where it "broke" (+0xB0/+0xB4, the prop's own spot
// here), so a layout is kept by spawning each prop again whenever the player is within 130 m and it isn't there,
// and a prop that's been knocked over is put back once the player is 80 m away. Everything that touches the world
// runs in the world update (0x384C00), on the game's own thread.
#include "world.hpp"
#include "evoptions.hpp"
#include "worldmodels.hpp"

#include "diag.hpp"
#include "eventlab.hpp"
#include "game.hpp"
#include "drivatars.hpp"
#include "editor.hpp"
#include "layout.hpp"
#include "route.hpp"
#include "ai.hpp"
#include "gamerace.hpp"
#include "smoke.hpp"
#include "travel.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace el {
void teleport_frame();   // below: the fast travel's second placement

namespace {

using WorldUpdateFn = void (*)(uint8_t* mgr, float a, float b);
using SpawnObjectFn = int (*)(uint8_t* mgr, uint8_t flag, uint32_t id, int slot, const float* pos, float* rot, int a7, void* key);
using RecycleSlotFn = int (*)(uint8_t* mgr);
using BindModelFn   = void (*)(uint8_t* mgr, int slot, uint8_t* obj, int model, const float* m);
using AddPhysicsFn  = void (*)(uint8_t* mgr, uint8_t* obj);
using DefLookupFn   = uint8_t* (*)(uint8_t* table, uint32_t id);
using DefModelFn    = int (*)(uint8_t* table, uint32_t id);
using NameHashFn    = uint32_t (*)(const char* s, bool caseless, uint32_t seed);
using BodyIntFn     = void (*)(void* body, int v);
using BodyWakeFn    = void (*)(void* body, int a, int b);
using MakeDynamicFn = void (*)(uint8_t* mgr, uint8_t* obj);

// Props are made within this of the player and kept on while they are ([Props] DrawDistance, 130 to 1000 m; 130 before
// 1.0.1: ordinary props went again at the game's own switch-off, 60 to 150 m, and popped in and out ahead and behind)
float g_spawn_radius = 250.f;
bool g_wake = false;                   // [Props] Wake: props are woken when made (they fall and settle)
float g_reset_radius = 80.f;           // a knocked prop is put back once the player is this far from it ([Props] ResetRadius)
constexpr int kSpawnsPerFrame = 4;

WorldUpdateFn o_world_update = nullptr;
MakeDynamicFn o_make_dynamic = nullptr;
using MakeBodyFn = uint64_t (*)(uint8_t* obj, void* world, void* def, int type);
MakeBodyFn o_make_body = nullptr;
std::atomic<uint8_t*> g_mgr{nullptr};
std::atomic<bool> g_spawn_off{false};

// ---- requests from other threads, done in the world update ---------------------------------------------------
std::mutex g_req_mu;
std::deque<std::string> g_place;              // place one of these ahead of the car
std::vector<Prop> g_retire;                   // spawned props no longer in the layout: fade them
std::atomic<bool> g_want_survey{false};

// ---- the catalog --------------------------------------------------------------------------------------------
// The names of the game's breakable objects (media\audio\AudioCollisionInfo.xml), and which of them this map has.
std::vector<std::string> g_names;
std::mutex g_cat_mu;
std::vector<CatalogItem> g_catalog;           // this map's, by name
uint8_t* g_cat_table = nullptr;               // the definition table it was made from
int g_cat_track = -1;                         // the map it was made on
size_t g_cat_defs = 0;                        // how many definitions the table had
DWORD g_cat_checked = 0;
std::unordered_map<std::string, int> g_cat_index;

void read_names() {
    char dir[MAX_PATH * 3] = {};
    WideCharToMultiByte(CP_UTF8, 0, g_api->game_dir, -1, dir, sizeof dir, nullptr, nullptr);
    const std::string path = std::string(dir) + "\\media\\audio\\AudioCollisionInfo.xml";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        logf("catalog: can't read %s; only props named by hand can be placed", path.c_str());
        return;
    }
    std::string text;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
    std::fclose(f);
    for (size_t at = 0; (at = text.find("<Smashable Name=\"", at)) != std::string::npos;) {
        at += 17;
        const size_t e = text.find('"', at);
        if (e == std::string::npos) break;
        g_names.push_back(text.substr(at, e - at));
        at = e;
    }
    logf("catalog: %zu prop names in the game's files", g_names.size());
}

bool is_def(uint8_t* d) { return d && peek_or<uintptr_t>(d, 0, 0) == g_base + rva::kDefVtable; }

// table+8 is the list; table+0x10 is its end only while it looks like one (WreckingBall: otherwise the list is
// walked until 64 entries in a row aren't definitions).
void def_list(uint8_t* table, std::vector<std::pair<uint32_t, int>>* hashes) {
    uint8_t* list = peek_or<uint8_t*>(table, 8, nullptr);
    uint8_t* end  = peek_or<uint8_t*>(table, 0x10, nullptr);
    if (!list) return;
    size_t count = 0x1000;
    if (end > list && static_cast<size_t>(end - list) % 8 == 0 && static_cast<size_t>(end - list) / 8 <= 0x1000)
        count = static_cast<size_t>(end - list) / 8;
    int misses = 0;
    for (size_t i = 0; i < count && misses < 64; ++i) {
        uint8_t* d = nullptr;
        if (!peek(list, static_cast<std::ptrdiff_t>(i * 8), &d)) break;
        if (!is_def(d)) {
            ++misses;
            continue;
        }
        misses = 0;
        hashes->push_back({peek_or<uint32_t>(d, off::kDefNameHash, 0), static_cast<int>(i)});
    }
}

// The catalog for the map whose definition table this is (made again when the map changes).
void refresh_catalog(uint8_t* table) {
    // Made again when the map changes. The table can stay where it is with the other map's definitions in it (the trip
    // to Storm Island: the mainland's numbers were kept, and a Street Light made a picnic table), so the map, and every 2 s
    // the table's count, are checked too.
    const int track = worldmodels_track();
    const DWORD now = GetTickCount();
    if (table == g_cat_table && track == g_cat_track && now - g_cat_checked < 2000) return;
    g_cat_checked = now;
    std::vector<std::pair<uint32_t, int>> hashes;
    def_list(table, &hashes);
    if (hashes.empty()) return;
    if (table == g_cat_table && track == g_cat_track && hashes.size() == g_cat_defs) return;
    std::unordered_map<uint32_t, int> by_hash;
    for (auto& h : hashes) by_hash.emplace(h.first, h.second);
    auto hash  = reinterpret_cast<NameHashFn>(g_base + rva::kNameHash);
    auto model = reinterpret_cast<DefModelFn>(g_base + rva::kDefModel);
    auto look  = reinterpret_cast<DefLookupFn>(g_base + rva::kDefLookup);
    std::vector<CatalogItem> cat;
    std::unordered_map<std::string, int> index;
    for (const std::string& n : g_names) {
        auto it = by_hash.find(hash(n.c_str(), true, 0x1505));
        if (it == by_hash.end() || index.count(n)) continue;
        CatalogItem c;
        c.name   = n;
        c.def    = it->second;
        const uint32_t id = 0xFFFF0000u | static_cast<uint32_t>(c.def);
        c.model  = model(table, id);
        uint8_t* d = look(table, id);
        c.radius = peek_or<float>(d, off::kDefRadius, 0);
        c.mass   = peek_or<float>(d, off::kDefMass, 0);
        index[n] = static_cast<int>(cat.size());
        cat.push_back(c);
    }
    {
        std::scoped_lock lk{g_cat_mu};
        g_catalog.swap(cat);
        g_cat_index.swap(index);
        g_cat_table = table;
        g_cat_track = track;
        g_cat_defs  = hashes.size();
    }
    logf("catalog: this map has %zu definitions, %zu of them named", hashes.size(), g_catalog.size());
}

int catalog_def(const std::string& name) {
    std::scoped_lock lk{g_cat_mu};
    auto it = g_cat_index.find(name);
    return it == g_cat_index.end() ? -1 : g_catalog[it->second].def;
}
// A world model as a prop ("model:<number>", worldmodels.cpp): its number, or -1. It's made with any smashable's
// definition standing in (the catalog's first), drawn with the world model, and has no physics: it collides through
// the triangles worldmodels.cpp adds to the world's collision queries.
int world_model_of(const std::string& name) { return worldmodels_model_of(name); }
// The stand-in is the map's smallest prop (its bounding radius): the copy's body (fixed, d_make_body: it's drawn
// where its body is) has the stand-in's shape, so the car could run into it on the copy; the catalog's first, used
// before, made invisible walls.
int standin_def() {
    std::scoped_lock lk{g_cat_mu};
    if (g_catalog.empty()) return -1;
    static const CatalogItem* told = nullptr;
    const CatalogItem* best        = &g_catalog.front();
    for (const CatalogItem& c : g_catalog)
        if (c.radius > 0.001f && (best->radius <= 0.001f || c.radius < best->radius)) best = &c;
    if (told != best) {
        told = best;
        logf("props: world model copies stand in for %s (radius %.2f m; the catalog's first, %s, %.2f m)", best->name.c_str(), best->radius,
             g_catalog.front().name.c_str(), g_catalog.front().radius);
    }
    return best->def;
}

// ---- spawning -----------------------------------------------------------------------------------------------
uint8_t* slot_obj(uint8_t* mgr, int slot) {
    uint8_t* first = peek_or<uint8_t*>(mgr, off::kMgrSlots, nullptr);
    uint8_t* last  = peek_or<uint8_t*>(mgr, off::kMgrSlots + 8, nullptr);
    if (!first || slot < 0 || static_cast<size_t>(slot) >= static_cast<size_t>(last - first) / 8) return nullptr;
    return peek_or<uint8_t*>(first, slot * 8, nullptr);
}

// The key of the game's own placed objects (WreckingBall's clean-up fades loose pieces with any other key).
void default_key(uint8_t key[16]) {
    const int32_t mark = peek_or<int32_t>(reinterpret_cast<void*>(g_base + rva::kDefaultKeyB), 0, -1);
    const int32_t k[4] = {-1, mark, -1, -1};
    std::memcpy(key, k, 16);
}

// Whether a prop's object is still in the world as we made it (the game reuses slots).
bool alive(uint8_t* mgr, const Prop& p) {
    if (!p.obj) return false;
    if (slot_obj(mgr, p.slot) != p.obj || peek_or<uint32_t>(p.obj, off::kObjDefId, 0) != p.id) return false;
    if (peek_or<uint16_t>(p.obj, off::kObjFade, 1) != 0) return false; // fading out
    float at[3];
    if (!peek(p.obj, off::kObjPos, &at)) return false;
    const float dx = at[0] - p.pos[0], dz = at[2] - p.pos[2];
    return dx * dx + dz * dz < 200.f * 200.f; // a slot reused for some other piece of the same kind
}

// Ours that mustn't move (world model copies, the held object): the body the game gives them is made fixed
// (d_make_body). Taken off the list as they go (fade), so a slot's object reused for one of the game's pieces is left
// as the game makes it. A set, not a ring: rings of 2048 and 512 wrapped round over objects still in the world (the
// editor's ghosts are made again up to 20 times a second while they move), and a placed temporary road piece left
// off them got a loose piece's body and flipped over where it stood.
std::mutex g_marks_mu;
std::unordered_set<const uint8_t*> g_bodiless, g_ours;
void mark(std::unordered_set<const uint8_t*>& set, const uint8_t* obj) {
    std::scoped_lock lk{g_marks_mu};
    set.insert(obj);
}
bool is_bodiless(const uint8_t* obj) {
    std::scoped_lock lk{g_marks_mu};
    return g_bodiless.count(obj) != 0;
}
void not_bodiless(const uint8_t* obj) {   // and not ours: it's going
    std::scoped_lock lk{g_marks_mu};
    g_bodiless.erase(obj);
    g_ours.erase(obj);
}

void fade(uint8_t* mgr, const Prop& p) {
    // off the lists only while the object is still this prop's (the pool may have handed it to another copy already)
    if (p.obj && slot_obj(mgr, p.slot) == p.obj && peek_or<uint32_t>(p.obj, off::kObjDefId, 0) == p.id) not_bodiless(p.obj);
    if (alive(mgr, p)) poke<uint16_t>(p.obj, off::kObjFade, 0x3800); // 0.5 s, as a half float; the game then frees it
}

bool is_ours(const uint8_t* obj) {
    std::scoped_lock lk{g_marks_mu};
    return g_ours.count(obj) != 0;
}

constexpr float kSolidMass = 100000.f;   // a solid prop's (see spawn_one)

struct SpawnCall {
    uint8_t* mgr;
    Prop* p;
    bool ok;
    bool ghost = false;   // the editor's preview: no physics (nothing hits it)
};

// Makes p's object. Runs inside call_guarded.
float g_player[3] = {};   // the player's car (the manager's, each world update)
void spawn_one(void* a) {
    auto* sc       = static_cast<SpawnCall*>(a);
    uint8_t* mgr   = sc->mgr;
    Prop& p        = *sc->p;
    uint8_t* table = peek_or<uint8_t*>(mgr, off::kMgrDefTable, nullptr);
    const int wmodel = world_model_of(p.name);
    if (wmodel >= 0 && !worldmodels_ready(p.name)) return;   // its model's being loaded: made once it is (drawn then)
    const int def    = wmodel >= 0 ? standin_def() : catalog_def(p.name);
    if (def < 0) return;
    const uint32_t id = 0xFFFF0000u | static_cast<uint32_t>(def);
    uint8_t* d        = reinterpret_cast<DefLookupFn>(g_base + rva::kDefLookup)(table, id);
    if (!is_def(d)) return;
    const int model = wmodel >= 0 ? wmodel : reinterpret_cast<DefModelFn>(g_base + rva::kDefModel)(table, id);
    if (wmodel < 0 && !worldmodels_model_ready(model, p.pos)) return;   // its model's being loaded: made once it is

    int slot       = -1;
    uint8_t* head  = peek_or<uint8_t*>(mgr, off::kMgrFreeSlots, nullptr);
    uint8_t* first = peek_or<uint8_t*>(head, 0, nullptr);
    if (head && first && first != head) slot = peek_or<int32_t>(first, 0x1C, -1);
    else slot = reinterpret_cast<RecycleSlotFn>(g_base + rva::kRecycleSlot)(mgr);
    if (slot < 0 || slot >= 0x1000) return;

    float m3[3][3];
    rot_matrix(p.rot, m3);
    alignas(16) float rot[12] = {m3[0][0], m3[0][1], m3[0][2], 0, m3[1][0], m3[1][1], m3[1][2], 0, m3[2][0], m3[2][1], m3[2][2], 0};
    alignas(16) float pos[4]  = {p.pos[0], p.pos[1], p.pos[2], 1};
    slot = reinterpret_cast<SpawnObjectFn>(g_base + rva::kSpawnObject)(mgr, 0, id, slot, pos, rot, 0, nullptr);
    if (slot < 0) return;
    uint8_t* obj = slot_obj(mgr, slot);
    if (!obj) return;

    uint8_t key[16];
    default_key(key);
    std::memcpy(obj + off::kObjKey, key, 16);
    *reinterpret_cast<int32_t*>(obj + off::kObjState) = 5;
    // The point the game fades a loose piece from (~150 m from where it "broke", to the player): its own spot, or, if
    // that's over 100 m from the player, 100 m from the player toward it. The player: the editor's camera while it
    // flies (the user's rule: the car doesn't move while building; the world follows the camera, and the game measured
    // the fade from there: pieces the camera flew 300 m and more from the car faded, were made again, and blinked),
    // else the car. Set as it's made: left at its spot until the next world frame moved it, a copy further off was
    // gone by then, made again 2 s later, gone again: it blinked.
    {
        float bx = p.pos[0], bz = p.pos[2], ref[3] = {g_player[0], g_player[1], g_player[2]};
        editor_camera(ref);
        const float dx = p.pos[0] - ref[0], dz = p.pos[2] - ref[2], d = std::hypot(dx, dz);
        if (d > 100.f) bx = p.pos[0] - dx * (d - 100.f) / d, bz = p.pos[2] - dz * (d - 100.f) / d;
        std::memcpy(obj + off::kObjBrokeX, &bx, 4);
        std::memcpy(obj + off::kObjBrokeZ, &bz, 4);
    }
    alignas(16) float m[16] = {rot[0], rot[1], rot[2], 0, rot[4], rot[5], rot[6], 0, rot[8], rot[9], rot[10], 0, pos[0], pos[1], pos[2], 1};
    reinterpret_cast<BindModelFn>(g_base + rva::kBindModel)(mgr, slot, obj, model, m);
    *reinterpret_cast<uint32_t*>(obj + off::kObjDefId) = id;
    if (sc->ghost || wmodel >= 0) {   // no physics: only drawn (a world model collides by its triangles)
        // ours too: if the game ever makes it loose (MakeDynamic), it's left alone; and its body's made fixed
        // (d_make_body: given its stand-in's small body as a loose piece, a world model's copy was knocked about)
        mark(g_ours, obj);
        mark(g_bodiless, obj);
        p.obj = obj, p.slot = slot, p.id = id;
        sc->ok = true;
        return;
    }
    {
        // A solid prop's body is made very heavy: the definition's mass is what the body takes as it's made, so it's
        // changed for that moment (the definition is shared). Tested: a car glances off a 100000 hay bale, which
        // moves 0.6 m; at its own mass it flies 46 m.
        const float heavy = p.solid ? kSolidMass : 0;
        float mass = 0;
        const bool swap = heavy > 0 && peek(d, off::kDefMass, &mass);
        if (swap) *reinterpret_cast<float*>(d + off::kDefMass) = heavy;   // the body takes its mass now
        reinterpret_cast<AddPhysicsFn>(g_base + rva::kAddPhysics)(mgr, obj);
        if (swap) *reinterpret_cast<float*>(d + off::kDefMass) = mass;
    }
    // Woken (as WreckingBall's loose pieces are), a prop falls straight away and a thin one (a fence) topples; left
    // asleep ([Props] Wake=0, the default), it stands where it's put until something hits it.
    if (g_wake)
        if (void* body = *reinterpret_cast<void**>(obj + off::kObjBody)) {
            void** vt = *reinterpret_cast<void***>(body);
            reinterpret_cast<BodyIntFn>(vt[0x70 / 8])(body, 7);
            reinterpret_cast<BodyWakeFn>(vt[0x128 / 8])(body, 0, 0);
        }
    mark(g_ours, obj);
    p.obj  = obj;
    p.slot = slot;
    p.id   = id;
    sc->ok = true;
}

bool spawn(uint8_t* mgr, Prop& p) {
    SpawnCall sc{mgr, &p, false};
    p.obj = nullptr;
    if (!call_guarded(spawn_one, &sc)) {
        g_spawn_off = true;
        logf("spawning %s crashed; props are off until the game restarts", p.name.c_str());
        return false;
    }
    if (!sc.ok) p.failed_at = GetTickCount();
    return sc.ok;
}

// ---- the player's car ---------------------------------------------------------------------------------------
// LocalPlayer(*[0x34ABA60], 0), then 0x2DA060(player, &car), which takes a reference (given back through the car's
// vtable +0x18). The car's body interface is *(car+0x4C08); its dynamics are 0x3A0 before it: position at +0x10,
// forward at +0x40 (FH2 Camera Mods, FH2 Mod Platform for .NET; checked in game). Game thread only.
bool car_pose(float pos[3], float fwd[3]) {
    using LocalPlayerFn = void* (*)(void* mgr, int index);
    using PlayerCarFn   = void (*)(void* player, uint8_t** car);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    if (!pm) return false;
    void* player = reinterpret_cast<LocalPlayerFn>(g_base + rva::kLocalPlayer)(pm, 0);
    if (!player) return false;
    uint8_t* car = nullptr;
    reinterpret_cast<PlayerCarFn>(g_base + rva::kPlayerCar)(player, &car);
    if (!car) return false;
    bool ok = false;
    if (uint8_t* body = peek_or<uint8_t*>(car, 0x4C08, nullptr)) {
        uint8_t* dyn = body - 0x3A0;
        ok = peek(dyn, 0x10, reinterpret_cast<float(*)[3]>(pos)) && peek(dyn, 0x40, reinterpret_cast<float(*)[3]>(fwd));
    }
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
        reinterpret_cast<void (*)(uint8_t*)>(release)(car);
    return ok;
}

// The player's car given a speed straight ahead (m/s): its dynamics' SetVelocity (vtable +0x290, 0x12E3CF0, as
// WreckingBall's speed loss uses it) at car+0x4C08.
struct PushCall {
    float speed;
    bool ok;
};
void car_push(void* a) {
    auto* c = static_cast<PushCall*>(a);
    using LocalPlayerFn = void* (*)(void* mgr, int index);
    using PlayerCarFn   = void (*)(void* player, uint8_t** car);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    if (!pm) return;
    void* player = reinterpret_cast<LocalPlayerFn>(g_base + rva::kLocalPlayer)(pm, 0);
    if (!player) return;
    uint8_t* car = nullptr;
    reinterpret_cast<PlayerCarFn>(g_base + rva::kPlayerCar)(player, &car);
    if (!car) return;
    if (uint8_t* iface = peek_or<uint8_t*>(car, 0x4C08, nullptr)) {
        void** dvt = peek_or<void**>(iface, 0, nullptr);
        float fwd[3];
        if (dvt && reinterpret_cast<uintptr_t>(dvt[0x290 / 8]) == g_base + 0x12E3CF0 && peek(iface - 0x3A0, 0x40, &fwd)) {
            alignas(16) float v[4] = {fwd[0] * c->speed, fwd[1] * c->speed, fwd[2] * c->speed, 0};
            reinterpret_cast<void (*)(void*, const float*)>(dvt[0x290 / 8])(iface, v);
            c->ok = true;
        }
    }
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
        reinterpret_cast<void (*)(uint8_t*)>(release)(car);
}

// The player's car put at a height (its x and z kept), stopped: its dynamics' position (+0x10) written and SetVelocity
// (as car_push) given 0. For a race's grid on EventLab's objects (gamerace.cpp): the game's start puts the car on the
// map's ground under them.
struct LiftCall {
    float y;
    bool ok;
};
void car_lift(void* a) {
    auto* c = static_cast<LiftCall*>(a);
    using LocalPlayerFn = void* (*)(void* mgr, int index);
    using PlayerCarFn   = void (*)(void* player, uint8_t** car);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    if (!pm) return;
    void* player = reinterpret_cast<LocalPlayerFn>(g_base + rva::kLocalPlayer)(pm, 0);
    if (!player) return;
    uint8_t* car = nullptr;
    reinterpret_cast<PlayerCarFn>(g_base + rva::kPlayerCar)(player, &car);
    if (!car) return;
    if (uint8_t* iface = peek_or<uint8_t*>(car, 0x4C08, nullptr)) {
        void** dvt = peek_or<void**>(iface, 0, nullptr);
        if (dvt && reinterpret_cast<uintptr_t>(dvt[0x290 / 8]) == g_base + 0x12E3CF0 && poke(iface - 0x3A0, 0x14, c->y)) {
            alignas(16) float v[4] = {0, 0, 0, 0};
            reinterpret_cast<void (*)(void*, const float*)>(dvt[0x290 / 8])(iface, v);
            c->ok = true;
        }
    }
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
        reinterpret_cast<void (*)(uint8_t*)>(release)(car);
}

struct PoseCall {
    float pos[3], fwd[3];
    bool ok;
};
void car_pose_call(void* a) {
    auto* pc = static_cast<PoseCall*>(a);
    pc->ok   = car_pose(pc->pos, pc->fwd);
}

// ---- each frame ---------------------------------------------------------------------------------------------
std::atomic<int> g_spawned_total{0};
float g_car_body[3] = {};   // (testing) the car body's position, each world update
// how far from the car (to their middles) the world model copies kept on are: the layout's, the editor's held ones
std::atomic<float> g_need_layout{0}, g_need_ghosts{0};
// (testing) the car body's last 20 s (each world update), for finding where it fell through something: "trail"; a drop
// of over 2 m in half a second is logged as it happens, with the copies under it
struct TrailPt {
    DWORD t;
    float p[3];
};
std::mutex g_trail_mu;
std::deque<TrailPt> g_trail;
DWORD g_drop_told = 0;
std::atomic<DWORD> g_bumprec_until{0};   // (testing, "bumprec <s>") the car's pose every frame to the log until then
void bumprec_frame() {
    if (GetTickCount() > g_bumprec_until.load()) return;
    using LocalPlayerFn = void* (*)(void* mgr, int index);
    using PlayerCarFn   = void (*)(void* player, uint8_t** car);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    void* player = pm ? reinterpret_cast<LocalPlayerFn>(g_base + rva::kLocalPlayer)(pm, 0) : nullptr;
    uint8_t* car = nullptr;
    if (player) reinterpret_cast<PlayerCarFn>(g_base + rva::kPlayerCar)(player, &car);
    if (!car) return;
    if (uint8_t* body = peek_or<uint8_t*>(car, 0x4C08, nullptr)) {
        float m[16] = {};
        peek(body - 0x3A0, 0x10, &m);
        logf("bump: %u pos %.3f %.3f %.3f r %.3f %.3f %.3f u %.3f %.3f %.3f f %.3f %.3f %.3f", static_cast<unsigned>(GetTickCount()), m[0], m[1], m[2], m[4],
             m[5], m[6], m[8], m[9], m[10], m[12], m[13], m[14]);
    }
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
        reinterpret_cast<void (*)(uint8_t*)>(release)(car);
}
void bumprec_start(int seconds) { g_bumprec_until = GetTickCount() + static_cast<DWORD>(seconds) * 1000; }

void trail_frame() {
    if (!trace_on()) return;   // (testing; Trace=1) the trail and bumprec commands, and the drop watch
    bumprec_frame();
    const DWORD now = GetTickCount();
    std::scoped_lock lk{g_trail_mu};
    g_trail.push_back({now, {g_car_body[0], g_car_body[1], g_car_body[2]}});
    while (!g_trail.empty() && now - g_trail.front().t > 20000) g_trail.pop_front();
    for (auto it = g_trail.rbegin(); it != g_trail.rend(); ++it) {
        if (now - it->t > 500) {
            const float drop = it->p[1] - g_car_body[1];
            const float side = std::hypot(it->p[0] - g_car_body[0], it->p[2] - g_car_body[2]);
            if (drop > 2.f && now - g_drop_told > 1500) {
                g_drop_told = now;
                std::string close_by;
                {
                    std::scoped_lock lk2{g_layout_mu};
                    for (size_t i = 0; i < g_layout.size(); ++i) {
                        const Prop& q = g_layout[i];
                        const float d = std::hypot(q.pos[0] - it->p[0], q.pos[2] - it->p[2]);
                        if (d < 10.f && close_by.size() < 400) {
                            char b[120];
                            std::snprintf(b, sizeof b, " #%zu %s (%.1f, %.1f, %.1f) rot %.1f %.1f %.1f;", i, q.name.c_str(), q.pos[0], q.pos[1], q.pos[2],
                                          q.rot[0], q.rot[1], q.rot[2]);
                            close_by += b;
                        }
                    }
                }
                logf("drop: the car fell %.1f m in 0.5 s (%.1f m sideways) from (%.2f, %.2f, %.2f) to (%.2f, %.2f, %.2f); copies within 10 m:%s",
                     drop, side, it->p[0], it->p[1], it->p[2], g_car_body[0], g_car_body[1], g_car_body[2], close_by.empty() ? " none" : close_by.c_str());
            }
            break;
        }
    }
}

void place_requests() {
    std::deque<std::string> want;
    {
        std::scoped_lock lk{g_req_mu};
        want.swap(g_place);
    }
    if (want.empty()) return;
    PoseCall pc{};
    if (!call_guarded(car_pose_call, &pc) || !pc.ok) {
        logf("place: couldn't read where the car is");
        return;
    }
    const float h = std::sqrt(pc.fwd[0] * pc.fwd[0] + pc.fwd[2] * pc.fwd[2]);
    const float fx = h > 0.1f ? pc.fwd[0] / h : 0, fz = h > 0.1f ? pc.fwd[2] / h : 1;
    const float ahead = ini_float("Place", "Ahead", 8.0f);
    std::scoped_lock lk{g_layout_mu};
    for (const std::string& name : want) {
        if (catalog_def(name) < 0 && world_model_of(name) < 0) {
            logf("place: no prop called %s on this map", name.c_str());
            continue;
        }
        Prop p;
        p.name   = name;
        p.pos[0] = pc.pos[0] + fx * ahead;
        p.pos[1] = pc.pos[1] - 0.45f; // the car's centre is about 0.45 m above the ground
        p.pos[2] = pc.pos[2] + fz * ahead;
        p.rot[0] = std::atan2(fx, fz) * 180.f / 3.14159265f;
        g_layout.push_back(p);
        logf("place: %s at (%.2f, %.2f, %.2f), facing %.0f; %zu props in the layout", name.c_str(), p.pos[0], p.pos[1], p.pos[2], p.rot[0],
             g_layout.size());
    }
    diag_arm(60000);
}

constexpr size_t kMaxGhostsForLimit = 24;   // the editor's held copies (kMaxGhosts, below)
// The loose pieces' body limit. CWorldCollObjMan keeps at most +0x268 (64) loose pieces with physics bodies: each
// Update (0x3851D3 -> 0x376F00) the ones over it lose theirs, those out of view first, then the furthest. World model
// copies are loose pieces to it, and a copy is drawn where its body is: with more than 64 (a layout of 76), some had
// none (not drawn) and some were left with a body that had been let go of and made again for another (drawn where
// that one was). The limit is the game's 64 and EventLab's copies on top, set each frame (the game's back when there
// are none).
int g_body_limit = -1;   // the game's own
void keep_body_limit(uint8_t* mgr) {
    const int now = peek_or<int32_t>(mgr, 0x268, -1);
    if (g_body_limit < 0) {
        if (now < 1 || now > 100000) return;
        g_body_limit = now;
    }
    // (every prop of the layout: with the draw distance, many more than the game's own loose pieces can be on at once)
    const int copies = static_cast<int>(g_layout.size());
    const int want = g_body_limit + copies + static_cast<int>(kMaxGhostsForLimit);
    if (now != want) {
        poke<int32_t>(mgr, 0x268, want);
        static int told = 0;
        if (told++ < 5) tracef("props: the loose pieces' body limit %d (the game's %d, EventLab's %d copies and held ones)", want, g_body_limit, copies);
    }
}

void keep_layout(uint8_t* mgr) {
    std::vector<Prop> retire;
    {
        std::scoped_lock lk{g_req_mu};
        retire.swap(g_retire);
    }
    for (const Prop& p : retire) fade(mgr, p);

    std::unique_lock lk{g_layout_mu, std::try_to_lock};
    if (!lk.owns_lock()) return; // a command has it: next frame
    keep_body_limit(mgr);
    int budget = kSpawnsPerFrame;
    const DWORD now = GetTickCount();
    float cam[3]        = {};
    const bool have_cam = editor_camera(cam);
    // During an EventLab race, its finish line counts as the car does: as the race ends the camera stays there with the
    // results while the car drives on (the game's AI at the wheel), and the props by the finish, measured from the car
    // alone, went in and out as it got 250 m away.
    float fin[3]        = {};
    const bool have_fin = !have_cam && gamerace_finish_point(fin);
    float need_on       = 0;   // how far from the car a kept copy's middle is (d_world_update keeps it on)
    // the layout's props, then the flags marking its route's gates
    for (size_t k = 0; k < g_layout.size() + g_gate_props.size(); ++k) {
        Prop& p = k < g_layout.size() ? g_layout[k] : g_gate_props[k - g_layout.size()];
        const float dx = p.pos[0] - g_player[0], dz = p.pos[2] - g_player[2];
        float d2 = dx * dx + dz * dz;
        // A world model's copy is as near as its nearest edge (the user's rule): the distance from the car, or from the
        // editor's camera while it flies, to its edge, not its middle (a 450 m loop's middle is far from the player on
        // its end; a piece in front of the editor's camera can be far from the car). It's made within the spawn radius
        // of that, and kept on while it is: the point the game fades a loose piece from (~150 m from where it "broke",
        // measured to the player: the camera while it flies) is kept 100 m from it toward the copy, and the distance the world update switches loose
        // objects off at (car to middle, mgr+0x4E0) is raised to take it in (need_on, d_world_update).
        // In CREATION MODE (the user's rule), no prop is hidden: every one of the layout's is made and kept, however
        // far from the car: its fade point kept 100 m from the camera toward it, and the switch-off distance taking it in.
        // While the editor's camera flies, the fade point's kept 100 m from the camera toward the copy (see spawn).
        const float rx = have_cam ? p.pos[0] - cam[0] : dx, rz = have_cam ? p.pos[2] - cam[2] : dz, rd = std::hypot(rx, rz);
        if (k < g_layout.size() && have_cam) {
            const float d = std::sqrt(d2);
            if (p.obj && alive(mgr, p) && rd > 100.f) {
                const float s = (rd - 100.f) / rd;
                const float bx = p.pos[0] - rx * s, bz = p.pos[2] - rz * s;
                std::memcpy(p.obj + off::kObjBrokeX, &bx, 4);
                std::memcpy(p.obj + off::kObjBrokeZ, &bz, 4);
            }
            // the switch-off distance: the camera's too (the user's rule: in CREATION MODE distances are the camera's)
            need_on = std::max({need_on, d, std::hypot(p.pos[0] - cam[0], p.pos[2] - cam[2])});
            d2      = 0;
        } else if (k < g_layout.size() && world_model_of(p.name) >= 0) {
            const float rad  = worldmodels_radius(p.name);
            const float d    = std::sqrt(d2);
            float edge       = std::max(0.f, d - rad);
            if (have_cam) edge = std::min(edge, std::max(0.f, std::hypot(p.pos[0] - cam[0], p.pos[2] - cam[2]) - rad));
            if (have_fin) edge = std::min(edge, std::max(0.f, std::hypot(p.pos[0] - fin[0], p.pos[2] - fin[2]) - rad));
            if (edge < g_spawn_radius) {
                if (p.obj && alive(mgr, p) && rd > 100.f) {
                    const float s = (rd - 100.f) / rd;
                    const float bx = p.pos[0] - rx * s, bz = p.pos[2] - rz * s;
                    std::memcpy(p.obj + off::kObjBrokeX, &bx, 4);
                    std::memcpy(p.obj + off::kObjBrokeZ, &bz, 4);
                }
                need_on = std::max(need_on, d);
                if (have_cam) need_on = std::max(need_on, std::hypot(p.pos[0] - cam[0], p.pos[2] - cam[2]));
            }
            d2 = edge * edge;
        } else if (k < g_layout.size()) {
            // an ordinary prop, kept on the same way within the draw distance: its fade point 100 m from the player
            // toward it, and the switch-off distance taking it in (left to the game, it went at 60 to 150 m)
            const float d  = std::sqrt(d2);
            const float dn = have_fin ? std::min(d, std::hypot(p.pos[0] - fin[0], p.pos[2] - fin[2])) : d;   // (or from the finish)
            d2             = dn * dn;
            if (dn < g_spawn_radius) {
                if (p.obj && alive(mgr, p) && rd > 100.f) {
                    const float s = (rd - 100.f) / rd;
                    const float bx = p.pos[0] - rx * s, bz = p.pos[2] - rz * s;
                    std::memcpy(p.obj + off::kObjBrokeX, &bx, 4);
                    std::memcpy(p.obj + off::kObjBrokeZ, &bz, 4);
                }
                need_on = std::max(need_on, d);
            }
        }
        // A copy that's kept (in reach, or anywhere in CREATION MODE) the game has started fading anyway: the fade
        // stopped. (The fade point above didn't hold for copies 350 m and more from the car: the game faded them, the
        // layout made each again 2 s later while the faded one was still there, and the two blinked against each other.)
        if (k < g_layout.size() && p.obj && d2 <= g_spawn_radius * g_spawn_radius && slot_obj(mgr, p.slot) == p.obj &&
            peek_or<uint32_t>(p.obj, off::kObjDefId, 0) == p.id) {
            if (const uint16_t f = peek_or<uint16_t>(p.obj, off::kObjFade, 0); f != 0) {
                static int told = 0;
                if (told++ < 3)
                    tracef("props: the game began fading %s (fade %04X, %.0f m from the car): stopped", p.name.c_str(), f,
                         std::hypot(p.pos[0] - g_player[0], p.pos[2] - g_player[2]));
                poke<uint16_t>(p.obj, off::kObjFade, 0);
            }
        }
        if (alive(mgr, p)) {
            // a world model's copy: its body's "touches nothing" field kept set (d_make_body sets it as the body's made;
            // kept in case the game sets it back: not seen yet in a long drive about the ramps)
            if (k < g_layout.size() && is_bodiless(p.obj))
                if (uint8_t* body = peek_or<uint8_t*>(p.obj, off::kObjBody, nullptr)) {
                    int* skip = reinterpret_cast<int*>(body - 0x20);
                    if (*skip != 1) {
                        static int told = 0;
                        if (told++ < 30) tracef("props: %s's body touched things again (field %d): set back", p.name.c_str(), *skip);
                        *skip = 1;
                    }
                }
            float at[3] = {};
            peek(p.obj, off::kObjPos, &at);
            std::memcpy(p.now, at, sizeof at);
            // where it settles 2 s after it's made is where it stands: it drops onto the ground, and props placed
            // into each other push apart, neither of which is being knocked over
            if (!p.rested) {
                if (now - p.spawned_at > 2000) {
                    std::memcpy(p.rest, at, sizeof at);
                    p.rested = true;
                }
                continue;
            }
            // knocked over or pushed away, and the player has gone: put it back
            const float mx = at[0] - p.rest[0], my = at[1] - p.rest[1], mz = at[2] - p.rest[2];
            // a world model's copy has no physics (d_make_body): if anything ever moves one, the trace says what it had
            if (mx * mx + my * my + mz * mz > 0.3f * 0.3f && world_model_of(p.name) >= 0) {
                static std::vector<uint8_t*> told;
                if (std::find(told.begin(), told.end(), p.obj) == told.end() && told.size() < 40) {
                    told.push_back(p.obj);
                    tracef("wm-move: %s slot %d moved %.1f m: body %p, state %d, +10 %p, def %08X, player %.0f m away", p.name.c_str(), p.slot,
                         std::sqrt(mx * mx + my * my + mz * mz), static_cast<void*>(peek_or<uint8_t*>(p.obj, off::kObjBody, nullptr)),
                         peek_or<int32_t>(p.obj, off::kObjState, -1), static_cast<void*>(peek_or<uint8_t*>(p.obj, 0x10, nullptr)),
                         peek_or<uint32_t>(p.obj, off::kObjDefId, 0), std::sqrt(d2));
                }
            }
            // A world model's copy is drawn by the loose piece and collides by EventLab's own shapes at the layout's place
            // (worldmodels.cpp): moved, what's seen and what's driven on part (the game once switched 30 ramp pieces'
            // "touches nothing" off at once mid-race; they fell, and the cars drove on the invisible ramp above them). So
            // one that's moved from its place is made again there at once, wherever the player is.
            if (world_model_of(p.name) >= 0 && now - p.spawned_at > 2000) {
                const float ex = at[0] - p.pos[0], ey = at[1] - p.pos[1], ez = at[2] - p.pos[2];
                if (ex * ex + ey * ey + ez * ez > 0.3f * 0.3f) {
                    static int told = 0;
                    if (told++ < 20)
                        tracef("props: %s moved %.1f m from its place (its collision stays there): made again there", p.name.c_str(),
                             std::sqrt(ex * ex + ey * ey + ez * ez));
                    fade(mgr, p);
                    p.obj = nullptr;
                    continue;
                }
            }
            if (mx * mx + my * my + mz * mz > 0.5f * 0.5f && d2 > g_reset_radius * g_reset_radius && now - p.spawned_at > 10000) {
                tracef("%s was knocked %.1f m; putting it back", p.name.c_str(), std::sqrt(mx * mx + my * my + mz * mz));
                fade(mgr, p);
                p.obj = nullptr;
            }
            continue;
        }
        // (gone: not taken off the lists here: the pool hands the same object to the next copy spawned, and taking it off
        // for the old one left the new one a loose piece's body; it fell through the map, its collision left behind)
        p.obj = nullptr;
        if (d2 > g_spawn_radius * g_spawn_radius || budget <= 0 || g_spawn_off) continue;
        if (p.failed_at && now - p.failed_at < 5000) continue;
        // a prop that keeps vanishing (the game taking its slot, say) is tried at most every 2 s
        if (p.spawns && now - p.spawned_at < 2000) continue;
        --budget;
        if (spawn(mgr, p)) {
            ++g_spawned_total;
            ++p.spawns;
            p.spawned_at = now;
            p.rested     = false;
            tracef("spawned %s in slot %d at (%.1f, %.1f, %.1f)", p.name.c_str(), p.slot, p.pos[0], p.pos[1], p.pos[2]);
        } else if (!g_spawn_off) {
            tracef("couldn't spawn %s (no free slot or unknown here); trying again in 5 s", p.name.c_str());
        }
    }
    g_need_layout.store(need_on, std::memory_order_relaxed);
}

void survey(void* a) {
    uint8_t* mgr   = static_cast<uint8_t*>(a);
    uint8_t* first = peek_or<uint8_t*>(mgr, off::kMgrSlots, nullptr);
    uint8_t* last  = peek_or<uint8_t*>(mgr, off::kMgrSlots + 8, nullptr);
    const size_t n = first && last > first ? static_cast<size_t>(last - first) / 8 : 0;
    int used = 0, ours = 0, loose = 0;
    for (size_t i = 0; i < n && i < 0x1000; ++i) {
        uint8_t* o = peek_or<uint8_t*>(first, static_cast<std::ptrdiff_t>(i * 8), nullptr);
        if (!o) continue;
        ++used;
        if (is_ours(o)) ++ours;
        if (peek_or<int32_t>(o, off::kObjState, 0) == 5) {
            ++loose;
            if (!is_ours(o)) {   // (testing) whose
                static int told = 0;
                float at[3] = {};
                peek(o, off::kObjPos, &at);
                if (told++ < 12)
                    logf("survey: a loose piece not ours: slot %zu def %08X at (%.1f, %.1f, %.1f), fade %04X, body %p", i, peek_or<uint32_t>(o, off::kObjDefId, 0),
                         at[0], at[1], at[2], peek_or<uint16_t>(o, off::kObjFade, 0), static_cast<void*>(peek_or<uint8_t*>(o, off::kObjBody, nullptr)));
            }
        }
    }
    logf("survey: %d of %zu slots in use, %d loose pieces, %d of them EventLab's; the manager's body limit (+0x268) %d", used, n, loose, ours,
         peek_or<int32_t>(mgr, 0x268, -1));
    // (testing) the layout's world model copies' bodies: none, or one another copy has too
    std::unique_lock lk{g_layout_mu, std::try_to_lock};
    if (!lk.owns_lock()) return;
    std::map<uint8_t*, int> uses;
    int copies = 0, no_body = 0, moved = 0, unmarked = 0;
    for (const Prop& p : g_layout) {
        if (!p.obj || world_model_of(p.name) < 0) continue;
        ++copies;
        if (!is_bodiless(p.obj) || !is_ours(p.obj)) ++unmarked;
        uint8_t* b = peek_or<uint8_t*>(p.obj, off::kObjBody, nullptr);
        if (!b) ++no_body;
        else ++uses[b];
        float at[3] = {};
        peek(p.obj, off::kObjPos, &at);
        if ((at[0] - p.pos[0]) * (at[0] - p.pos[0]) + (at[2] - p.pos[2]) * (at[2] - p.pos[2]) > 1.f) ++moved;
    }
    int shared = 0;
    for (auto& [b, c] : uses) shared += c > 1 ? c : 0;
    logf("survey: %d world model copies: %zu bodies, %d share a body with another, %d have none, %d not where placed, %d off the "
         "kept-still lists", copies, uses.size(), shared, no_body, moved, unmarked);
}

// ---- the editor's ghosts: what it holds, at the cursor, without physics --------------------------------------------
// The game can't draw a prop see-through (the fade at +0x120 leaves it solid below about 0.09 s and hides it for good
// above), so a held object is a solid copy with no physics, as FH5's held objects are. Moving it makes it again
// (bodies aren't moved), at most every kGhostEvery ms. Up to kMaxGhosts: a held group shows whole.
constexpr DWORD kGhostEvery = 50;
constexpr size_t kMaxGhosts = 24;
std::mutex g_ghost_mu;
std::vector<GhostPart> g_ghost_want;
Prop g_ghosts[kMaxGhosts];   // the game thread's
DWORD g_ghost_at = 0;

void ghost_gone(uint8_t* mgr, Prop& g) {
    // off the lists only while it's still the ghost's: the pool may have handed the object to a placed copy already
    if (g.obj && slot_obj(mgr, g.slot) == g.obj && peek_or<uint32_t>(g.obj, off::kObjDefId, 0) == g.id) {
        not_bodiless(g.obj);
        poke<uint16_t>(g.obj, off::kObjFade, 0x1C00);   // 0.004 s: gone at once
    }
    g.obj = nullptr;
    g.name.clear();
}

void ghost_frame(uint8_t* mgr) {
    std::vector<GhostPart> want;
    {
        std::scoped_lock lk{g_ghost_mu};
        want = g_ghost_want;
    }
    const DWORD now = GetTickCount();
    const bool due  = now - g_ghost_at >= kGhostEvery;
    bool made       = false;
    for (size_t i = 0; i < kMaxGhosts; ++i) {
        Prop& g = g_ghosts[i];
        if (i >= want.size()) {
            if (g.obj || !g.name.empty()) ghost_gone(mgr, g);
            continue;
        }
        const GhostPart& w = want[i];
        const bool here    = g.obj && slot_obj(mgr, g.slot) == g.obj && peek_or<uint32_t>(g.obj, off::kObjDefId, 0) == g.id;
        float d2 = 0, dr = 0;
        for (int k = 0; k < 3; ++k) d2 += (w.pos[k] - g.pos[k]) * (w.pos[k] - g.pos[k]), dr = std::max(dr, std::fabs(w.rot[k] - g.rot[k]));
        const bool moved = w.name != g.name || d2 > 0.12f * 0.12f || dr > 1.5f;
        if ((here && !moved) || !due) continue;
        if (g.obj) ghost_gone(mgr, g);
        g      = Prop{};
        g.name = w.name;
        std::memcpy(g.pos, w.pos, sizeof g.pos);
        std::memcpy(g.rot, w.rot, sizeof g.rot);
        SpawnCall sc{mgr, &g, false, true};
        if (!call_guarded(spawn_one, &sc) || !sc.ok) g.obj = nullptr;
        else mark(g_ours, g.obj);
        made = true;
    }
    if (made) g_ghost_at = now;
    // the held copies, kept on however far the car is (the editor's camera flies): the switch-off distance takes them in
    // (d_world_update), and the point the game fades a loose piece from (~150 m from where it "broke", to the player: the
    // camera while it flies) is kept 100 m from it toward the copy, as the layout's copies' (a held piece 205 m from the car, next to a loop, was
    // there but faded: not drawn)
    float need = 0;
    for (size_t i = 0; i < kMaxGhosts && i < want.size(); ++i) {
        Prop& g = g_ghosts[i];
        if (!g.obj || slot_obj(mgr, g.slot) != g.obj) continue;
        // never faded (the user's rule: in CREATION MODE nothing goes): a fade the game began, stopped, as the
        // layout's copies' (keep_layout)
        if (peek_or<uint32_t>(g.obj, off::kObjDefId, 0) == g.id && peek_or<uint16_t>(g.obj, off::kObjFade, 0) != 0)
            poke<uint16_t>(g.obj, off::kObjFade, 0);
        float ref[3] = {g_player[0], g_player[1], g_player[2]};
        editor_camera(ref);   // the camera, while it flies (the user's rule: distances are the camera's)
        // the switch-off distance taking it in from the camera and from the car (the game's own check)
        need = std::max({need, std::hypot(g.pos[0] - g_player[0], g.pos[2] - g_player[2]), std::hypot(g.pos[0] - ref[0], g.pos[2] - ref[2])});
        const float dx = g.pos[0] - ref[0], dz = g.pos[2] - ref[2], rd = std::hypot(dx, dz);
        if (rd > 100.f) {
            const float k = (rd - 100.f) / rd, bx = g.pos[0] - dx * k, bz = g.pos[2] - dz * k;
            std::memcpy(g.obj + off::kObjBrokeX, &bx, 4);
            std::memcpy(g.obj + off::kObjBrokeZ, &bz, 4);
        }
    }
    g_need_ghosts.store(need, std::memory_order_relaxed);
}

void survey_ghosts(uint8_t* mgr) {   // (testing) the held copies: where each should be, and where it is
    for (size_t i = 0; i < kMaxGhosts; ++i) {
        const Prop& g = g_ghosts[i];
        if (g.name.empty()) continue;
        float at[3] = {};
        const bool here = g.obj && slot_obj(mgr, g.slot) == g.obj;
        if (here) peek(g.obj, off::kObjPos, &at);
        logf("survey: held %zu %s: wanted (%.1f, %.1f, %.1f), %s (%.1f, %.1f, %.1f), body %p, state %d", i, g.name.c_str(), g.pos[0], g.pos[1], g.pos[2],
             here ? "is at" : "NOT in its slot", at[0], at[1], at[2], here ? static_cast<void*>(peek_or<uint8_t*>(g.obj, off::kObjBody, nullptr)) : nullptr,
             here ? peek_or<int32_t>(g.obj, off::kObjState, -1) : -1);
    }
}

std::atomic<DWORD> g_jump_at{0};   // when the player last jumped (fast travel, a race's start): the world's loading

void frame(void* a) {
    uint8_t* mgr = static_cast<uint8_t*>(a);
    const float was[3] = {g_player[0], g_player[1], g_player[2]};
    if (!peek(mgr, off::kMgrPlayerPos, &g_player)) return;
    {   // (testing) the car body's own position, for status: the manager's player position isn't its height
        float fwd[3];
        PoseCall pc{};
        if (call_guarded(car_pose_call, &pc) && pc.ok) std::memcpy(g_car_body, pc.pos, sizeof g_car_body), (void)fwd, trail_frame();
    }
    const float jx = g_player[0] - was[0], jz = g_player[2] - was[2];
    if (jx * jx + jz * jz > 60.f * 60.f) g_jump_at = GetTickCount();
    if (uint8_t* table = peek_or<uint8_t*>(mgr, off::kMgrDefTable, nullptr)) refresh_catalog(table);
    if (g_want_survey.exchange(false)) survey(mgr), survey_ghosts(mgr);
    check_frame(mgr);
    place_requests();
    keep_layout(mgr);
    teleport_frame();
    ghost_frame(mgr);
    editor_world_frame();
    route_world_frame();
    ai_world_frame(g_player);
    gamerace_world_frame(g_player);
    worldmodels_world_frame();
    creator_tick();
    const bool had_smoke = smoke_works();
    smoke_frame(g_player);
    if (had_smoke && !smoke_works()) {   // the flags stand in for the smoke
        Route r;
        {
            std::scoped_lock lk{g_layout_mu};
            r = g_route;
        }
        world_set_route(r);
    }
}

// The world update switches off (stops drawing) each loose object further from the player's car than a distance the
// manager keeps at +0x4E0 (squared: 60 m to 150 m, less with more objects about; set back into that range at the
// update's end, 0x3851D8), measured to the object's position (+0xA0): a copy's middle. EventLab's copies are kept by
// their nearest edge to the car or the editor's camera (keep_layout, ghost_frame): the distance is raised for the
// update's check to take in the farthest of those (every loose object that near stays on meanwhile). In CREATION
// MODE every one of the layout's copies is kept, however far.
void d_world_update(uint8_t* mgr, float a, float b) {
    // (8 km at most: the map's across; in CREATION MODE every prop's kept, however far)
    // (no maximum: the user's rule in CREATION MODE)
    const float need = std::max(g_need_layout.load(std::memory_order_relaxed), g_need_ghosts.load(std::memory_order_relaxed));
    if (need > 0) {
        const float want = (need + 20.f) * (need + 20.f);
        if (float cur; peek(mgr, 0x4E0, &cur) && cur < want) poke(mgr, 0x4E0, want);
    }
    o_world_update(mgr, a, b);
    evoptions_frame();
    diag_beat();
    g_mgr.store(mgr, std::memory_order_relaxed);
    static bool crashed = false;
    if (crashed) return;
    if (!call_guarded(frame, mgr)) {
        crashed = true;
        logf("the props' frame update crashed; props are off until the game restarts");
    }
}

// MakeDynamic: a standing object that's been hit starts moving. Ours are loose pieces, which never come here; if
// one ever does, the game would hide a placed model by a meaningless index (it crashed the game that way), so
// it's left as it is.
// A loose piece's body: CWorldCollObj vf28 (0x369940, vtable 0x2C6A208 slot 28: obj, the physics world, its
// definition, 6 or 0xA). CWorldCollObjMan::Update (0x384F33) gives one to each loose piece without one within its range
// of the player, every frame, and takes it away again out of range; AddPhysics (0x369E80) only jumps here. A world
// model's copy (and the held object) collides by its triangles: given its stand-in's small body as a loose piece, it
// moved with it (pieces placed into each other pushed apart; the car knocked them over). With no body at all it wasn't
// drawn (a loose piece is drawn where its body is). So it gets its body, made fixed as the game makes a standing
// object's (vf28's case for states 0, 1 and 4: body vtable +0x80 with 1; a loose piece's is 0, then woken, +0x130).
uint64_t d_make_body(uint8_t* obj, void* world, void* def, int type) {
    const uint64_t r = o_make_body(obj, world, def, type);
    if (is_bodiless(obj))
        if (void* body = *reinterpret_cast<void**>(obj + off::kObjBody)) {
            void** vt = *reinterpret_cast<void***>(body);
            reinterpret_cast<void (*)(void*, int)>(vt[0x80 / 8])(body, 1);
            // and it touches nothing: the stand-in's shape stood up through the copy (a runway light in the middle of
            // a ramp plank: the car stopped dead on it). Its +0x20-before field (CCollObj vf9, 0x12C6FB0) is 1: the
            // contact handler (0x12B4E00) skips any pair with such a body (tested: a car drives over it).
            *reinterpret_cast<int*>(static_cast<uint8_t*>(body) - 0x20) = 1;
        }
    return r;
}

void d_make_dynamic(uint8_t* mgr, uint8_t* obj) {
    if (!is_ours(obj)) return o_make_dynamic(mgr, obj);
    tracef("MakeDynamic for one of ours (%p): left alone", obj);
}

void on_fault() {
    logf("FAULT: EventLab has %zu props in its layout, %d spawned so far", g_layout.size(), g_spawned_total.load());
}

} // namespace

bool world_install() {
    read_names();
    g_reset_radius = ini_float("Props", "ResetRadius", 80.f);
    g_spawn_radius = std::clamp(ini_float("Props", "DrawDistance", 250.f), 130.f, 1000.f);
    g_wake         = ini_int("Props", "Wake", 0) != 0;
    FH2Hook* h = g_api->hook_function(g_mod, "CWorldCollObjMan::Update", reinterpret_cast<void*>(g_base + rva::kWorldUpdate),
                                      reinterpret_cast<void*>(d_world_update), reinterpret_cast<void**>(&o_world_update));
    if (!h || !g_api->enable_hooks(g_mod, h)) {
        logf("props: couldn't hook the world update; no props this session");
        return false;
    }
    FH2Hook* md = g_api->hook_function(g_mod, "CWorldCollObjMan::MakeDynamic", reinterpret_cast<void*>(g_base + rva::kMakeDynamic),
                                       reinterpret_cast<void*>(d_make_dynamic), reinterpret_cast<void**>(&o_make_dynamic));
    if (!md || !g_api->enable_hooks(g_mod, md)) {
        logf("props: couldn't hook MakeDynamic; no props this session");
        g_api->disable_hooks(g_mod, h);
        return false;
    }
    void** body_slot = reinterpret_cast<void**>(g_base + 0x2C6A208 + 28 * 8);   // CWorldCollObj's vtable, slot 28
    if (*body_slot != reinterpret_cast<void*>(g_base + 0x369940)) {
        logf("props: a loose piece's body slot isn't the game's (%p): world model copies may be knocked about", *body_slot);
    } else if (FH2Hook* mb = g_api->hook_pointer(g_mod, "CWorldCollObj: a loose piece's body (EventLab: none for a world model's copy)", body_slot,
                                                 reinterpret_cast<void*>(d_make_body), reinterpret_cast<void**>(&o_make_body));
               !mb || !g_api->enable_hooks(g_mod, mb)) {
        logf("props: couldn't hook a loose piece's body; world model copies may be knocked about");
    }
    diag_install(on_fault, [] { return !editor_driving(); });
    logf("props: ready");
    return true;
}

void world_place(const std::string& name) {
    std::scoped_lock lk{g_req_mu};
    g_place.push_back(name);
}

void world_retire(std::vector<Prop>&& gone) {
    std::scoped_lock lk{g_req_mu};
    for (Prop& p : gone)
        if (p.obj) g_retire.push_back(std::move(p));
}

void world_survey() { g_want_survey = true; }

// ---- testing: every library object's model loaded, one after another (fh2mod EventLab checkmodels) -----------------
struct ModelCheck {
    std::string name;
    int model     = -1;
    DWORD started = 0;
};
std::mutex g_check_mu;
std::vector<std::string> g_check_todo;
std::vector<ModelCheck> g_check_now;
int g_check_ok = 0, g_check_bad = 0;
std::vector<std::string> g_check_failed;
void world_check_models(int skip, int count) {
    std::vector<std::string> names;
    {
        std::scoped_lock lk{g_cat_mu};
        for (const CatalogItem& c : g_catalog) names.push_back(c.name);
    }
    for (const auto& [n, tab] : worldmodels_catalog()) names.push_back(n);
    std::sort(names.begin(), names.end());
    if (skip > 0) names.erase(names.begin(), names.begin() + std::min<size_t>(names.size(), static_cast<size_t>(skip)));
    if (count > 0 && names.size() > static_cast<size_t>(count)) names.resize(static_cast<size_t>(count));
    std::reverse(names.begin(), names.end());   // taken from the back: in order
    std::scoped_lock lk{g_check_mu};
    g_check_todo = names, g_check_now.clear(), g_check_ok = g_check_bad = 0, g_check_failed.clear();
    logf("check: %zu library objects", names.size());
}
void check_frame(uint8_t* mgr) {
    std::scoped_lock lk{g_check_mu};
    if (g_check_todo.empty() && g_check_now.empty()) return;
    uint8_t* table = peek_or<uint8_t*>(mgr, off::kMgrDefTable, nullptr);
    while (g_check_now.empty() && !g_check_todo.empty()) {   // one at a time
        ModelCheck c;
        c.name = g_check_todo.back();
        g_check_todo.pop_back();
        c.model = world_model_of(c.name);
        if (c.model < 0) {
            const int def = catalog_def(c.name);
            if (def >= 0 && table) c.model = reinterpret_cast<DefModelFn>(g_base + rva::kDefModel)(table, 0xFFFF0000u | static_cast<uint32_t>(def));
        }
        c.started = GetTickCount();
        logf("check: %s (model %d)", c.name.c_str(), c.model);
        g_check_now.push_back(c);
    }
    for (auto it = g_check_now.begin(); it != g_check_now.end();) {
        if (it->model >= 0) worldmodels_model_ready(it->model, g_player, false);   // asked for (not kept)
        const bool ready = worldmodels_model_in(it->model);
        if (ready || GetTickCount() - it->started > 70000 || it->model < 0) {
            if (ready) ++g_check_ok;
            else ++g_check_bad, g_check_failed.push_back(it->name + " (model " + std::to_string(it->model) + ")"), logf("check: %s (model %d) didn't load", it->name.c_str(), it->model);
            it = g_check_now.erase(it);
        } else {
            ++it;
        }
    }
    if (g_check_todo.empty() && g_check_now.empty()) logf("check: done: %d loaded, %d didn't", g_check_ok, g_check_bad);
}

bool world_place_at(const std::string& name, const float pos[3], float yaw, bool solid) {
    const float rot[3] = {yaw, 0, 0};
    return world_place_rot(name, pos, rot, solid) >= 0;
}
int world_place_rot(const std::string& name, const float pos[3], const float rot[3], bool solid) {
    if (catalog_def(name) < 0 && world_model_of(name) < 0) return -1;
    Prop p;
    p.name  = name;
    p.solid = solid;
    std::memcpy(p.pos, pos, sizeof p.pos);
    for (int k = 0; k < 3; ++k) p.rot[k] = std::fmod(rot[k] + 720.f, 360.f);
    std::scoped_lock lk{g_layout_mu};
    g_layout.push_back(p);
    diag_arm(60000);
    tracef("editor: placed %s at (%.2f, %.2f, %.2f) turned (%.0f, %.0f, %.0f)", name.c_str(), pos[0], pos[1], pos[2], p.rot[0], p.rot[1], p.rot[2]);
    return static_cast<int>(g_layout.size() - 1);
}
size_t world_prop_count() {
    std::scoped_lock lk{g_layout_mu};
    return g_layout.size();
}

// Moving a prop is making it again where it goes: its object fades out and keep_layout spawns the new one.
void world_move(const std::vector<int>& which, const float delta[3], float dyaw) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        for (int i : which) {
            if (i < 0 || static_cast<size_t>(i) >= g_layout.size()) continue;
            Prop& p = g_layout[i];
            if (p.obj) gone.push_back(p);
            for (int k = 0; k < 3; ++k) p.pos[k] += delta[k];
            p.rot[0] = std::fmod(p.rot[0] + dyaw + 360.f, 360.f);
            p.obj = nullptr;
            p.rested = false;
            p.spawns = 0; // a move isn't a respawn loop
            p.failed_at = 0;
        }
    }
    world_retire(std::move(gone));
    diag_arm(60000);
}

// The layout's props as saved (name, place, turn, solid), for the editor's undo; and putting them back.
std::vector<Prop> world_snapshot() {
    std::vector<Prop> out;
    std::scoped_lock lk{g_layout_mu};
    out.reserve(g_layout.size());
    for (const Prop& p : g_layout) {
        Prop q;
        q.name  = p.name;
        q.solid = p.solid;
        std::memcpy(q.pos, p.pos, sizeof q.pos);
        std::memcpy(q.rot, p.rot, sizeof q.rot);
        out.push_back(q);
    }
    return out;
}

void world_restore(std::vector<Prop> props) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        g_layout = std::move(props);
    }
    world_retire(std::move(gone));
    diag_arm(60000);
}

// Turns props about their middle (as a group): each one goes round it, and turns as much.
void world_turn(const std::vector<int>& which, float dyaw) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        float mid[3] = {};
        int n = 0;
        for (int i : which)
            if (i >= 0 && static_cast<size_t>(i) < g_layout.size()) {
                for (int k = 0; k < 3; ++k) mid[k] += g_layout[i].pos[k];
                ++n;
            }
        if (!n) return;
        for (float& m : mid) m /= n;
        // as yaw turns a prop: +z (yaw 0) towards +x (yaw 90)
        const float r = dyaw * 3.14159265f / 180.f, c = std::cos(r), s = std::sin(r);
        for (int i : which) {
            if (i < 0 || static_cast<size_t>(i) >= g_layout.size()) continue;
            Prop& p = g_layout[i];
            if (p.obj) gone.push_back(p);
            const float x = p.pos[0] - mid[0], z = p.pos[2] - mid[2];
            p.pos[0] = mid[0] + x * c + z * s;
            p.pos[2] = mid[2] - x * s + z * c;
            p.rot[0] = std::fmod(p.rot[0] + dyaw + 360.f, 360.f);
            p.obj = nullptr;
            p.rested = false;
            p.spawns = 0;
            p.failed_at = 0;
        }
    }
    world_retire(std::move(gone));
    diag_arm(60000);
}

// Solid or knockable: made again as that.
void world_set_solid(const std::vector<int>& which, bool solid) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        for (int i : which) {
            if (i < 0 || static_cast<size_t>(i) >= g_layout.size() || g_layout[i].solid == solid) continue;
            Prop& p = g_layout[i];
            if (p.obj) gone.push_back(p);
            p.solid  = solid;
            p.obj    = nullptr;
            p.rested = false;
            p.spawns = 0;
            p.failed_at = 0;
        }
    }
    world_retire(std::move(gone));
}

void world_delete(std::vector<int> which) {
    std::vector<Prop> gone;
    std::sort(which.begin(), which.end());
    which.erase(std::unique(which.begin(), which.end()), which.end());
    {
        std::scoped_lock lk{g_layout_mu};
        for (auto it = which.rbegin(); it != which.rend(); ++it) {
            if (*it < 0 || static_cast<size_t>(*it) >= g_layout.size()) continue;
            gone.push_back(g_layout[*it]);
            g_layout.erase(g_layout.begin() + *it);
        }
    }
    world_retire(std::move(gone));
}

std::vector<int> world_duplicate(const std::vector<int>& which, const float offset[3]) {
    std::vector<int> made;
    std::scoped_lock lk{g_layout_mu};
    for (int i : which) {
        if (i < 0 || static_cast<size_t>(i) >= g_layout.size()) continue;
        Prop p;
        p.name  = g_layout[i].name;
        p.solid = g_layout[i].solid;
        for (int k = 0; k < 3; ++k) p.pos[k] = g_layout[i].pos[k] + offset[k], p.rot[k] = g_layout[i].rot[k];
        g_layout.push_back(p);
        made.push_back(static_cast<int>(g_layout.size() - 1));
    }
    diag_arm(60000);
    return made;
}

std::vector<Prop> world_props(const std::vector<int>& which) {
    std::vector<Prop> out;
    std::scoped_lock lk{g_layout_mu};
    for (int i : which)
        if (i >= 0 && static_cast<size_t>(i) < g_layout.size()) {
            Prop p;
            p.name  = g_layout[i].name;
            p.solid = g_layout[i].solid;
            std::memcpy(p.pos, g_layout[i].pos, sizeof p.pos);
            std::memcpy(p.rot, g_layout[i].rot, sizeof p.rot);
            out.push_back(p);
        }
    return out;
}

float world_prop_radius(const std::string& name) {
    std::scoped_lock lk{g_cat_mu};
    auto it = g_cat_index.find(name);
    return it == g_cat_index.end() ? worldmodels_radius(name) : g_catalog[it->second].radius;
}

std::vector<PropPose> world_poses() {
    std::vector<PropPose> out;
    std::scoped_lock lk{g_layout_mu};
    out.reserve(g_layout.size());
    for (const Prop& p : g_layout) {
        PropPose q;
        std::memcpy(q.pos, p.pos, sizeof q.pos);
        q.yaw = p.rot[0];
        std::memcpy(q.rot, p.rot, sizeof q.rot);
        q.solid = p.solid;
        q.name  = p.name;
        out.push_back(q);
    }
    return out;
}

// The first of these this map has: the flags that mark a route's gates, one at each end of the line.
std::string first_known(std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (catalog_def(n) >= 0) return n;
    return "GEN_OBJ_TrafficCone_Medium";
}

// The flags for a route's gates; the caller holds g_layout_mu.
std::vector<Prop> gate_props_for(const Route& r) {
    std::vector<Prop> out;
    if (r.gates.empty()) return out;
    const std::string cp  = first_known({"GEN_OBJ_Flag_Teardrop_Horizon_Orange", "GEN_OBJ_Flag_Teardrop_Horizon_Navy", "GEN_OBJ_Flag_Teardrop", "GEN_OBJ_Flag_Sail_Green"});
    const std::string end = first_known({"GEN_OBJ_Flag_Teardrop_Horizon_Pink", "GEN_OBJ_Flag_Sail_Hub", "GEN_OBJ_Flag_Teardrop_Horizon_Orange",
                                         "GEN_OBJ_Flag_Sail_Green"});
    for (size_t i = 0; i < r.gates.size(); ++i) {
        const Gate& g = r.gates[i];
        const bool is_end = i == 0 || (r.type == kRouteSprint && i + 1 == r.gates.size());   // (the flags sank a little, and Drivatars knocked them over)
        if (smoke_works()) continue;   // the gates smoke (smoke.cpp: the start/finish blue); flags only if smoke can't be made
        const float y = g.yaw * 3.14159265f / 180.f, rx = std::cos(y), rz = -std::sin(y);   // the gate's right
        for (int side = -1; side <= 1; side += 2) {
            Prop p;
            p.name   = is_end ? end : cp;
            p.pos[0] = g.pos[0] + rx * g.half * side;
            p.pos[1] = g.pos[1];
            p.pos[2] = g.pos[2] + rz * g.half * side;
            p.rot[0] = g.yaw;
            out.push_back(p);
        }
    }
    return out;
}

void world_set_route(const Route& r) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        g_route = r;
        gone.swap(g_gate_props);
        g_gate_props = gate_props_for(g_route);
    }
    smoke_route_changed();
    world_retire(std::move(gone));
    diag_arm(60000);
}

// A layout loaded for a race (MY EVENTS' Race it / Full race) goes when the race is over: its props, gate flags and
// smoke, as the later games' events leave nothing behind. "Only load it", the editor and route mode keep it.
std::atomic<bool> g_unload_after_race{false};
void world_unload_after_race(bool on) { g_unload_after_race = on; }
void world_race_over() {
    if (!g_unload_after_race.exchange(false)) return;
    std::vector<Prop> gone;
    std::string name;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        name          = g_layout_name;
        g_layout_name = "untitled";
    }
    const size_t n = gone.size();
    world_retire(std::move(gone));
    world_set_route(Route{});
    logf("world: the race is over; %s's %zu props and its route are taken away", name.c_str(), n);
}

// Everything EventLab put in the world goes: the layout's props, the route's flags and smoke (any thread).
void world_unload_all() {
    std::vector<Prop> gone;
    std::string name;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        name          = g_layout_name;
        g_layout_name = "untitled";
    }
    const size_t n = gone.size();
    world_retire(std::move(gone));
    world_set_route(Route{});
    world_ghosts({});
    logf("world: %s's %zu props and its route are taken away", name.c_str(), n);
}

std::string world_load_layout(const std::string& name, const std::string& dir) {
    std::vector<Prop> loaded, gone;
    Route route;
    const std::string err = dir.empty() ? layout_load(name, &loaded, &route) : layout_load_in(dir, name, &loaded, &route);
    if (!err.empty()) return err;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        g_layout      = std::move(loaded);
        g_layout_name = name;
    }
    world_retire(std::move(gone));
    world_set_route(route);
    diag_arm(60000);
    logf("layout '%s' loaded", name.c_str());
    return "";
}

void world_ghost(const std::string& name, const float pos[3], float yaw) {
    std::vector<GhostPart> parts;
    if (!name.empty() && pos) {
        GhostPart g;
        g.name = name;
        std::memcpy(g.pos, pos, sizeof g.pos);
        g.rot[0] = yaw;
        parts.push_back(g);
    }
    world_ghosts(std::move(parts));
}
void world_ghosts(std::vector<GhostPart> parts) {
    if (parts.size() > kMaxGhosts) parts.resize(kMaxGhosts);
    std::scoped_lock lk{g_ghost_mu};
    g_ghost_want = std::move(parts);
}

// ---- the player's car, put somewhere else: the game's own fast travel ----------------------------------------
// (FH2-ModPlatform.NET's Player.TeleportTo) GetFastTravelModule 0x8CA820(eventBus [0x34C0F40], shared_ptr* out),
// FastTravelModule::DebugFastTravel 0x54EE40(module, const __m128*): the car on the road nearest the point, facing
// along it, stopped; the node at module+0x110. SetStreamingFocus 0xF92360(LocalPlayer, const __m128*) loads the
// world there; the car is placed again 1.5 s later, once it has.
std::atomic<bool> g_tp_want{false};
float g_tp_at[3] = {};
DWORD g_tp_again = 0;

struct TeleportCall {
    float at[3];
    bool ok;
};
void teleport_call(void* a) {
    auto* c = static_cast<TeleportCall*>(a);
    void* bus = *reinterpret_cast<void**>(g_base + 0x34C0F40);
    if (!bus) return;
    struct SharedPtr {
        uint8_t* p;
        uint8_t* ctrl;
    } sp{};
    reinterpret_cast<void* (*)(void*, SharedPtr*)>(g_base + 0x8CA820)(bus, &sp);
    if (!sp.p) return;
    alignas(16) float pos[4] = {c->at[0], c->at[1], c->at[2], 0};
    reinterpret_cast<void (*)(void*, const float*)>(g_base + 0x54EE40)(sp.p, pos);
    void* pm = *reinterpret_cast<void**>(g_base + rva::kPlayerManager);
    if (void* player = reinterpret_cast<void* (*)(void*, int)>(g_base + rva::kLocalPlayer)(pm, 0))
        reinterpret_cast<void (*)(void*, const float*)>(g_base + 0xF92360)(player, reinterpret_cast<const float*>(sp.p + 0x110));
    if (uint8_t* ctrl = sp.ctrl) {
        using Fn = void (*)(void*);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 8)) == 0) {
            (*reinterpret_cast<Fn**>(ctrl))[0](ctrl);
            if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 0xC)) == 0) (*reinterpret_cast<Fn**>(ctrl))[1](ctrl);
        }
    }
    c->ok = true;
}

// (Trace=1, research) the player's car dynamics: dumped, or put at a point facing a heading
std::atomic<int> g_carput_want{0};   // 1 dump, 2 put
float g_carput[4] = {};
struct CarputCall {
    int what;
    float a[4];
};
void carput_call(void* p) {
    auto* c = static_cast<CarputCall*>(p);
    using LocalPlayerFn = void* (*)(void* mgr, int index);
    using PlayerCarFn   = void (*)(void* player, uint8_t** car);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    void* player = pm ? reinterpret_cast<LocalPlayerFn>(g_base + rva::kLocalPlayer)(pm, 0) : nullptr;
    uint8_t* car = nullptr;
    if (player) reinterpret_cast<PlayerCarFn>(g_base + rva::kPlayerCar)(player, &car);
    if (!car) return;
    if (uint8_t* iface = peek_or<uint8_t*>(car, 0x4C08, nullptr)) {
        uint8_t* dyn = iface - 0x3A0;
        if (c->what == 2) {
            const float h = c->a[3] * 3.14159265f / 180.f, fx = std::sin(h), fz = std::cos(h);
            // rows as dumped: right +0x20, up +0x30, forward +0x40 (guess, checked by the dump after)
            const float right[4] = {fz, 0, -fx, 0}, up[4] = {0, 1, 0, 0}, fwd[4] = {fx, 0, fz, 0}, pos[4] = {c->a[0], c->a[1], c->a[2], 1};
            poke(dyn, 0x20, right), poke(dyn, 0x30, up), poke(dyn, 0x40, fwd), poke(dyn, 0x10, pos);
            void** dvt = peek_or<void**>(iface, 0, nullptr);
            if (dvt && reinterpret_cast<uintptr_t>(dvt[0x290 / 8]) == g_base + 0x12E3CF0) {
                alignas(16) float v[4] = {0, 0, 0, 0};
                reinterpret_cast<void (*)(void*, const float*)>(dvt[0x290 / 8])(iface, v);
            }
        }
        std::string s;
        for (int o = 0; o < 0x100; o += 16) {
            float f[4];
            if (!peek(dyn, o, &f)) break;
            char b[96];
            std::snprintf(b, sizeof b, " +%02X: %.3f %.3f %.3f %.3f;", o, f[0], f[1], f[2], f[3]);
            s += b;
        }
        logf("carput: dyn %p%s", static_cast<void*>(dyn), s.c_str());
    }
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
        reinterpret_cast<void (*)(uint8_t*)>(release)(car);
}

void teleport_frame() {
    if (const int w = g_carput_want.exchange(0)) {
        CarputCall c{w, {g_carput[0], g_carput[1], g_carput[2], g_carput[3]}};
        if (!call_guarded(carput_call, &c)) logf("carput: crashed");
    }
    if (g_tp_want.exchange(false)) {
        TeleportCall c{{g_tp_at[0], g_tp_at[1], g_tp_at[2]}, false};
        if (!call_guarded(teleport_call, &c)) logf("teleport: the game's fast travel crashed");
        else if (!c.ok) logf("teleport: no fast travel here (not in free roam?)");
        else g_tp_again = GetTickCount() + 1500;
    }
    if (g_tp_again && static_cast<int32_t>(GetTickCount() - g_tp_again) >= 0) {   // once the world has loaded there
        g_tp_again = 0;
        TeleportCall c{{g_tp_at[0], g_tp_at[1], g_tp_at[2]}, false};
        call_guarded(teleport_call, &c);
    }
}

void world_carput(int what, const float a[4]) {
    if (a) std::memcpy(g_carput, a, sizeof g_carput);
    g_carput_want = what;
}

void world_teleport(const float at[3]) {
    std::memcpy(g_tp_at, at, sizeof g_tp_at);
    g_tp_want = true;
}

bool world_car_lift(float y) {
    LiftCall c{y, false};
    return call_guarded(car_lift, &c) && c.ok;
}

bool world_car_push(float speed) {
    PushCall c{speed, false};
    return call_guarded(car_push, &c) && c.ok;
}

bool world_car_pose(float pos[3], float fwd[3]) {
    PoseCall pc{};
    if (!call_guarded(car_pose_call, &pc) || !pc.ok) return false;
    std::memcpy(pos, pc.pos, sizeof pc.pos);
    std::memcpy(fwd, pc.fwd, sizeof pc.fwd);
    return true;
}

// (testing) the stand-in definition's radius set for good: "standin <metres>"
std::string world_standin_radius(float r) {
    uint8_t* mgr   = g_mgr.load();
    uint8_t* table = peek_or<uint8_t*>(mgr, off::kMgrDefTable, nullptr);
    const int def  = standin_def();
    if (!table || def < 0) return "no stand-in yet";
    uint8_t* d = reinterpret_cast<DefLookupFn>(g_base + rva::kDefLookup)(table, 0xFFFF0000u | static_cast<uint32_t>(def));
    if (!is_def(d)) return "the stand-in's definition isn't there";
    float was = 0;
    peek(d, off::kDefRadius, &was);
    poke(d, off::kDefRadius, r);
    char b[96];
    std::snprintf(b, sizeof b, "the stand-in's radius %.2f -> %.2f m", was, r);
    return b;
}

void world_bumprec(int seconds) { bumprec_start(seconds); }

std::string world_trail() {
    std::scoped_lock lk{g_trail_mu};
    std::string out = "the car body, the last 20 s (every 0.25 s; seconds ago):";
    DWORD last = 0;
    const DWORD now = GetTickCount();
    for (const TrailPt& t : g_trail) {
        if (last && t.t - last < 250) continue;
        last = t.t;
        char b[96];
        std::snprintf(b, sizeof b, "\n%5.2f  %.2f %.2f %.2f", (now - t.t) / 1000.0, t.p[0], t.p[1], t.p[2]);
        out += b;
    }
    return out;
}

std::vector<CatalogItem> world_catalog() {
    std::scoped_lock lk{g_cat_mu};
    return g_catalog;
}

std::string world_status() {
    uint8_t* mgr = g_mgr.load();
    const uint32_t since = diag_ms_since_beat();
    if (!mgr || since == 0xFFFFFFFFu) return "world not running yet";
    size_t n = 0, in = 0;
    {
        std::scoped_lock lk{g_layout_mu};
        n = g_layout.size();
        for (const Prop& p : g_layout) in += p.obj != nullptr;
    }
    char buf[256];
    std::snprintf(buf, sizeof buf, "world update %u ms ago; player at (%.1f, %.1f, %.1f); layout '%s': %zu props, %zu in the world; %d spawns; props %s",
                  since, g_player[0], g_player[1], g_player[2], g_layout_name.c_str(), n, in, g_spawned_total.load(), g_spawn_off ? "OFF" : "on");
    std::string out = buf;
    std::snprintf(buf, sizeof buf, "; car body at (%.2f, %.2f, %.2f)", g_car_body[0], g_car_body[1], g_car_body[2]);
    out += buf;
    if (float cam[3]; editor_camera(cam)) {
        std::snprintf(buf, sizeof buf, "; editor camera at (%.1f, %.1f, %.1f), %.0f m from the car", cam[0], cam[1], cam[2],
                      std::hypot(cam[0] - g_car_body[0], cam[2] - g_car_body[2]));
        out += buf;
    }
    if (const std::string h = editor_held_info(); !h.empty()) out += "; " + h;
    if (uint8_t* g = g_ghosts[0].obj) {   // racy (the game thread's), but only read
        float at[3] = {};
        peek(g, off::kObjPos, &at);
        std::snprintf(buf, sizeof buf, "\nghost %s slot %d: wanted (%.1f, %.1f, %.1f), object at (%.1f, %.1f, %.1f), fade %04X, state %d",
                      g_ghosts[0].name.c_str(), g_ghosts[0].slot, g_ghosts[0].pos[0], g_ghosts[0].pos[1], g_ghosts[0].pos[2], at[0], at[1], at[2],
                      peek_or<uint16_t>(g, off::kObjFade, 0), peek_or<int32_t>(g, off::kObjState, -1));
        out += buf;
    }
    return out;
}

// where the player was at the last world update (any thread; a copy)
uint32_t world_since_jump() { return GetTickCount() - g_jump_at.load(); }
void world_player(float out[3]) { std::memcpy(out, g_player, sizeof g_player); }

// the world's collidable objects' manager (CWorldCollObjMan), once the world has run; any thread
uint8_t* world_mgr() { return g_mgr.load(); }

} // namespace el
