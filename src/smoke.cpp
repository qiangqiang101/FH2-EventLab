// Checkpoint smoke. The game's route checkpoints (the CheckpointFX part of a route, 0x4C4540) make a particle
// system for each side of a gate with
//   0x12840C0(particleManager [0x367A7B0], shared_ptr* out, const std::string& instance "Checkpoint_FX",
//             const std::string& effect "SMOKE_Flare_Smoke", const Matrix44* where, bool 0)
// and then (0x4B5E80) apply an overrides block to it: 0x288000 initialises one, +0x3D/+0x3E set to 1,
// 0x2996D0(ps + 0x2E0, &block), the block's std::function at +0x170 destroyed by 0x107D360; then the particle
// system's +0x9E = 0, +0x9F = 1, u16 +0x9B = 1. Letting go of the shared_ptr (0x4AAB30) takes the smoke away.
// EventLab does the same for the gates near the player. The block's +0x140/+0x150 (a flag and RGBA, (1,1,1,1) by
// default) doesn't tint the flare (tested: blue, green, yellow and grey all stayed red). Other colours are other
// effects (tested with "smoketest"): SMOKE_AviationDisplay_Colour2 is blue (Colour1 and Italy_White white, Colour3
// pink, Italy_Green green), but they're aircraft display smoke: standing still they lie flat along the ground. The
// start/finish (gate 0, and a sprint's last) gets a real blue flare instead: see smoke_init. The checkpoints stay red.
//
// The blue flare. SMOKE_Flare_Smoke's red is its two materials' tint (Particles.zip Materials\SMOKE_Flare_Initial
// and SMOKE_Flare_Linger.materialbin: after the shader's path, a count and (u16 2, u32 id, u8 type, value) entries;
// id 0x57C321A6, type 1, four floats: (0.83, 0.08, 0.05, 1)); set blue there, the flare is a blue column (tested).
// So EventLab adds a blue copy of the effect to the game's particle library (media\fxparticles\xboxone\
// ParticlesLibrary.fxb, "FxBk"): the library's records point at each other by file offset; its header has the file's
// size at +0x0C, the string table at +0x14 .. +0x18 and the effect dictionary (sorted (name, effect) pairs) at +0x4C ..
// +0x54. An effect's record: its name, ..., its child count at +0x24 and its first child at +0x28 (children follow one
// another: [type][0][time][flag][property count][begin][0][end][0][0], then (property, value) pairs from begin to
// end). The flare's record and children are copied to the end of the file (pointers into the copy moved with it),
// its smoke emitters' Particle.Appearance.Material (property record 0x2E030) pointed at blue copies of the materials
// (SMOKE_Flare_Blue_Initial / _Linger, written beside the game's), its glow's Light.Color (0x2E200, 0xFFF02659) made
// blue, and an effect no race uses (kTakenOver, a test of the exhaust smoke; the game's code never names it) made the
// copy. The rest of the file is as it was. Everything is checked as it goes; if anything isn't as expected (another
// game version, or another mod replacing the library) the start/finish smokes with the flat blue display smoke.
#include "smoke.hpp"

#include "eventlab.hpp"
#include "game.hpp"
#include "layout.hpp"
#include "world.hpp"
#include "intro.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace el {
namespace {

constexpr uintptr_t kParticleManager = 0x367A7B0; // global
constexpr uintptr_t kParticleCreate  = 0x12840C0;
constexpr uintptr_t kOverridesInit   = 0x0288000;
constexpr uintptr_t kOverridesApply  = 0x02996D0;
constexpr uintptr_t kFunctionDtor    = 0x107D360;

constexpr float kNear   = 260.f; // smoke within this of the player
constexpr float kFar    = 320.f; // and goes beyond this
constexpr size_t kMax   = 40;    // smoke at most this many gate sides at once

struct MsvcString {
    union {
        char buf[16];
        const char* ptr;
    };
    size_t size;
    size_t cap;
};
static_assert(sizeof(MsvcString) == 0x20);

void make_string(MsvcString* s, const char* text) {
    std::memset(s, 0, sizeof *s);
    const size_t n = std::strlen(text);
    if (n < 16) std::memcpy(s->buf, text, n + 1), s->cap = 15;
    else s->ptr = text, s->cap = n;
    s->size = n;
}

struct SharedPtr {
    uint8_t* p = nullptr;
    uint8_t* ctrl = nullptr;
};

constexpr const char* kCheckpointFx = "SMOKE_Flare_Smoke";
constexpr const char* kTakenOver    = "Particle_SMOKE_Idle_Exhaust_Smoke_Test";   // the blue flare's name
const char* kEndFx                  = "SMOKE_AviationDisplay_Colour2";            // flat blue smoke, until smoke_init

struct Side {
    float pos[3];
    SharedPtr sp;
    DWORD tried = 0;      // the game made none: not again for a while
    bool end    = false;  // the start/finish (or a sprint's finish): blue
};

std::atomic<bool> g_changed{true};


std::atomic<int> g_only_a{-2}, g_only_b{-2};
std::vector<Side> g_sides;   // two per gate, game thread only
std::atomic<bool> g_restart{false};
bool g_broken = false;
int g_alive   = 0;

struct CreateCall {
    float pos[3];
    SharedPtr out;
    const char* effect = kCheckpointFx;
    int turn = 0;   // the effect's axes: 0 as the world's; see kTurns
};
// Rotations for an effect made to trail behind a moving aircraft (rows: its x, y and z axes in the world): 1 its z up,
// 2 its z down, 3 its x up, 4 its x down, 5 its y down.
constexpr float kTurns[6][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1},  {1, 0, 0, 0, 0, -1, 0, 1, 0}, {1, 0, 0, 0, 0, 1, 0, -1, 0},
                                {0, 1, 0, -1, 0, 0, 0, 0, 1}, {0, -1, 0, 1, 0, 0, 0, 0, 1}, {1, 0, 0, 0, -1, 0, 0, 0, -1}};

void create_call(void* a) {
    auto* c = static_cast<CreateCall*>(a);
    void* pm = *reinterpret_cast<void**>(g_base + kParticleManager);
    if (!pm) return;
    MsvcString inst, effect;
    make_string(&inst, "Checkpoint_FX");
    make_string(&effect, c->effect);
    const float* t = kTurns[c->turn];
    alignas(16) float where[16] = {t[0], t[1], t[2], 0, t[3], t[4], t[5], 0, t[6], t[7], t[8], 0, c->pos[0], c->pos[1], c->pos[2], 1};
    alignas(16) SharedPtr out{};
    using CreateFn = void* (*)(void*, SharedPtr*, const MsvcString*, const MsvcString*, const float*, uint8_t);
    reinterpret_cast<CreateFn>(g_base + kParticleCreate)(pm, &out, &inst, &effect, where, 0);
    c->out = out;
    if (!out.p) return;
    alignas(16) uint8_t block[0x200] = {};
    reinterpret_cast<void (*)(void*)>(g_base + kOverridesInit)(block);
    block[0x3D] = 1;
    block[0x3E] = 1;

    reinterpret_cast<void (*)(void*, void*)>(g_base + kOverridesApply)(out.p + 0x2E0, block);
    reinterpret_cast<void (*)(void*)>(g_base + kFunctionDtor)(block + 0x170);
    out.p[0x9E] = 0;
    out.p[0x9F] = 1;
    *reinterpret_cast<uint16_t*>(out.p + 0x9B) = 1;
}

// Letting a flare go as the game's checkpoints do (0x4C4830): stop it emitting, 0x12984B0(ps) (its emitters' +0x38
// set; what's out fades over a few seconds), then the reference. Only dropping the reference left it burning for good
// (tested: a quit route's flares stayed). The game can also kill one at once, 0x1284790(ps) (+0x5F1), but after
// that and the reference going the game crashed in its particle update (a pure virtual call), so it isn't used.
struct ReleaseCall {
    uint8_t* ps;
};
void stop_call(void* a) {
    auto* r = static_cast<ReleaseCall*>(a);
    reinterpret_cast<void (*)(void*)>(g_base + 0x12984B0)(r->ps);
}
void release_call(void* a) {
    uint8_t* ctrl = static_cast<uint8_t*>(a);
    using Fn = void (*)(void*);
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 8)) == 0) {
        (*reinterpret_cast<Fn**>(ctrl))[0](ctrl);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 0xC)) == 0) (*reinterpret_cast<Fn**>(ctrl))[1](ctrl);
    }
}

void release(Side& s) {
    if (s.sp.p) {
        ReleaseCall r{s.sp.p};
        if (!call_guarded(stop_call, &r)) logf("smoke: stopping one faulted");
    }
    if (s.sp.ctrl) {
        if (!call_guarded(release_call, s.sp.ctrl)) logf("smoke: letting go of one faulted");
        --g_alive;
    }
    s.sp = {};
}

// The new gates' sides; a side that hasn't moved keeps its smoke (restarting it would puff).
void rebuild() {
    std::unique_lock lk{g_layout_mu, std::try_to_lock};
    if (!lk.owns_lock()) {
        g_changed = true;   // next time
        return;
    }
    std::vector<Side> old;
    old.swap(g_sides);
    for (size_t i = 0; i < g_route.gates.size(); ++i) {
        const Gate& g  = g_route.gates[i];
        const bool end = i == 0 || (g_route.type == kRouteSprint && i + 1 == g_route.gates.size());
        const float y = g.yaw * 3.14159265f / 180.f, rx = std::cos(y), rz = -std::sin(y);   // the gate's right
        for (int side = -1; side <= 1; side += 2) {
            Side s{};
            s.end    = end;
            s.pos[0] = g.pos[0] + rx * g.half * side;
            s.pos[1] = g.pos[1];
            s.pos[2] = g.pos[2] + rz * g.half * side;
            for (Side& o : old) {
                if (o.sp.p && o.end == s.end && std::fabs(o.pos[0] - s.pos[0]) < 0.05f && std::fabs(o.pos[1] - s.pos[1]) < 0.05f &&
                    std::fabs(o.pos[2] - s.pos[2]) < 0.05f) {
                    s.sp = o.sp, o.sp = {};
                    break;
                }
            }
            g_sides.push_back(s);
        }
    }
    lk.unlock();
    for (Side& o : old) release(o);
}

} // namespace

// The gate being placed (route.cpp): its two flares, made once and moved as it moves. A particle system keeps its
// place in four matrices, their position rows at +0x110, +0x150, +0x190 and +0x1D0 (found by looking for the point it
// was made at); moved there, it carries on emitting from the new place, so there's no trail of puffs.
constexpr std::ptrdiff_t kPlaces[4] = {0x110, 0x150, 0x190, 0x1D0};
std::mutex g_preview_mu;
bool g_preview_on = false;
float g_preview_pos[2][3] = {};
Side g_preview[2];   // the game thread's

void smoke_preview(const float left[3], const float right[3]) {
    std::scoped_lock lk{g_preview_mu};
    g_preview_on = left && right;
    if (g_preview_on) std::memcpy(g_preview_pos[0], left, 12), std::memcpy(g_preview_pos[1], right, 12);
}

void preview_frame() {
    bool on;
    float at[2][3];
    {
        std::scoped_lock lk{g_preview_mu};
        on = g_preview_on;
        std::memcpy(at, g_preview_pos, sizeof at);
    }
    for (int i = 0; i < 2; ++i) {
        Side& s = g_preview[i];
        if (!on) {
            if (s.sp.p) release(s);
            continue;
        }
        if (!s.sp.p) {
            CreateCall c{};
            std::memcpy(c.pos, at[i], sizeof c.pos);
            if (!call_guarded(create_call, &c) || !c.out.p) continue;
            s.sp = c.out;
            ++g_alive;
        }
        for (std::ptrdiff_t off : kPlaces) poke<float[3]>(s.sp.p, off, at[i]);
    }
}

// (testing, "smoketest <effect>") an effect 12 m ahead of the car for 20 s, to see its colour
std::mutex g_test_mu;
std::string g_test_want;
Side g_test;
DWORD g_test_at = 0;
std::string g_test_name;
void smoke_test(const std::string& effect) {
    std::scoped_lock lk{g_test_mu};
    g_test_want = effect;
}
void smoke_test_frame(const float player[3]) {
    std::string want;
    {
        std::scoped_lock lk{g_test_mu};
        want.swap(g_test_want);
    }
    if (g_test.sp.p && (!want.empty() || GetTickCount() - g_test_at > 20000)) release(g_test);
    if (want.empty()) return;
    int turn = 0;   // "<effect> <turn>"
    if (const size_t sp = want.find(' '); sp != std::string::npos) turn = std::atoi(want.c_str() + sp + 1) % 6, want.resize(sp);
    g_test_name = want;
    CreateCall c{};
    float pos[3], fwd[3] = {0, 0, 1};
    if (!world_car_pose(pos, fwd)) std::memcpy(pos, player, sizeof pos);
    c.pos[0] = pos[0] + fwd[0] * 12.f, c.pos[1] = pos[1] - 0.5f, c.pos[2] = pos[2] + fwd[2] * 12.f;
    c.effect = g_test_name.c_str();
    c.turn   = turn;
    const bool ok = call_guarded(create_call, &c);
    logf("smoke: test %s: %s", want.c_str(), !ok ? "faulted" : c.out.p ? "made" : "the game made none");
    if (ok && c.out.p) g_test.sp = c.out, g_test_at = GetTickCount(), ++g_alive;
}

void smoke_route_changed() { g_changed = true; }

bool smoke_works() { return !g_broken; }
void smoke_only(int a, int b) {
    g_only_a = a;
    g_only_b = b;
}

void smoke_frame(const float player[3]) {
    if (g_broken) return;
    preview_frame();
    smoke_test_frame(player);
    if (g_restart.exchange(false))
        for (Side& s : g_sides) release(s);
    if (g_changed.exchange(false)) rebuild();
    const int a = g_only_a.load(), b = g_only_b.load();
    for (size_t i = 0; i < g_sides.size(); ++i) {
        Side& s = g_sides[i];
        const int gate = static_cast<int>(i / 2);
        const float dx = s.pos[0] - player[0], dy = s.pos[1] - player[1], dz = s.pos[2] - player[2];
        const float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
        bool want = d < (s.sp.p ? kFar : kNear);
        if (a == -3) want = want && s.end;   // the game's race (its own red checkpoint flares): only the blue ones
        else if (a != -2 && gate != a && gate != b) want = false;
        if (!want && s.sp.p) release(s);   // passed in a race, or far away: it fades as the game's do
        if (want && !s.sp.p && static_cast<size_t>(g_alive) < kMax && (!s.tried || GetTickCount() - s.tried > 3000)) {
            s.tried = 0;
            CreateCall c{};
            std::memcpy(c.pos, s.pos, sizeof c.pos);
            c.effect = s.end ? kEndFx : kCheckpointFx;
            if (!call_guarded(create_call, &c)) {
                g_broken = true;
                logf("smoke: making checkpoint smoke faulted; the gates get flags instead");
                g_changed = false;
                return;
            }
            if (!c.out.p) {
                static int misses = 0;
                if (++misses == 1) logf("smoke: the game made no %s (not loaded here?)", c.effect);
                s.tried = GetTickCount() | 1;
                continue;
            }
            s.sp = c.out;
            ++g_alive;
        }
    }
}


// ---- The blue flare (see the top) -------------------------------------------------------------------------------
namespace {

uint32_t rd32(const std::string& d, size_t o) {
    uint32_t v = 0;
    if (o + 4 <= d.size()) std::memcpy(&v, d.data() + o, 4);
    return v;
}
void wr32(std::string& d, size_t o, uint32_t v) { std::memcpy(&d[o], &v, 4); }

std::string read_file(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string out;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < (64 << 20)) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        if (!ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) || got != out.size()) out.clear();
    }
    CloseHandle(f);
    return out;
}

// A material with its tint (id 0x57C321A6, four floats) blue; "" if it hasn't one.
std::string blue_material(std::string m) {
    const size_t sh = m.find(".shaderbin");
    if (sh == std::string::npos) return {};
    size_t o = sh + 10;
    while (o < m.size() && m[o] == 0) ++o;
    if (o >= m.size()) return {};
    const int count = static_cast<uint8_t>(m[o++]);
    bool done = false;
    for (int i = 0; i < count && o + 7 <= m.size(); ++i) {
        uint16_t kind = 0;
        std::memcpy(&kind, m.data() + o, 2);
        const uint32_t id = rd32(m, o + 2);
        const uint8_t type = static_cast<uint8_t>(m[o + 6]);
        const size_t n = type == 1 ? 16 : type == 2 ? 4 : type == 0xB ? 8 : 0;
        if (kind != 2 || !n || o + 7 + n > m.size()) return {};
        if (id == 0x57C321A6u && type == 1) {
            const float blue[4] = {0.06f, 0.28f, 0.83f, 1.f};
            std::memcpy(&m[o + 7], blue, sizeof blue);
            done = true;
        }
        o += 7 + n;
    }
    return done ? m : std::string{};
}

// The library with the blue copy of SMOKE_Flare_Smoke as kTakenOver, or "" (why in *why).
std::string blue_library(std::string d, std::string* why) {
    auto fail = [&](const char* w) { *why = w; return std::string{}; };
    if (d.size() < 0x60 || d.compare(0, 4, "FxBk") != 0 || rd32(d, 0xC) != d.size()) return fail("not the library expected");
    const uint32_t s0 = rd32(d, 0x14), s1 = rd32(d, 0x18), db = rd32(d, 0x4C), de = rd32(d, 0x54);
    if (s0 >= s1 || s1 > d.size() || db >= de || de > d.size() || (de - db) % 8) return fail("its tables aren't where expected");
    auto str_at = [&](const char* s) -> uint32_t {   // a string's offset in the string table
        const std::string key = std::string(s) + '\0';
        for (size_t at = d.find(key, s0); at != std::string::npos && at < s1; at = d.find(key, at + 1))
            if (at == s0 || d[at - 1] == 0) return static_cast<uint32_t>(at);
        return 0;
    };
    auto entry = [&](uint32_t name) -> size_t {   // its dictionary entry
        for (size_t o = db; o < de; o += 8)
            if (rd32(d, o) == name) return o;
        return 0;
    };
    const uint32_t n_flare = str_at(kCheckpointFx), n_taken = str_at(kTakenOver);
    const uint32_t n_init = str_at("SMOKE_Flare_Initial.material"), n_ling = str_at("SMOKE_Flare_Linger.material");
    const size_t e_flare = n_flare ? entry(n_flare) : 0, e_taken = n_taken ? entry(n_taken) : 0;
    if (!e_flare || !e_taken || !n_init || !n_ling) return fail("the flare or the effect to take over isn't in it");
    const uint32_t E = rd32(d, e_flare + 4);
    if (rd32(d, E) != n_flare || rd32(d, E + 0x28) != E + 0x38) return fail("the flare's record isn't as expected");
    const uint32_t children = rd32(d, E + 0x24);
    uint32_t end = E + 0x38;
    for (uint32_t i = 0; i < children; ++i) {
        const uint32_t cnt = rd32(d, end + 0x10), b = rd32(d, end + 0x14), e = rd32(d, end + 0x1C);
        if (b != end + 0x28 || e != b + 8 * cnt || e > d.size()) return fail("the flare's parts aren't as expected");
        end = e;
    }
    while (d.size() % 16) d.push_back('\0');
    const uint32_t base = static_cast<uint32_t>(d.size()), delta = base - E;
    std::string blk = d.substr(E, end - E);
    for (size_t p = 0; p + 4 <= blk.size(); p += 4)
        if (const uint32_t v = rd32(blk, p); v >= E && v < end) wr32(blk, p, v + delta);
    d += blk;
    auto add = [&](const char* s) {
        const uint32_t at = static_cast<uint32_t>(d.size());
        d += s;
        d += '\0';
        return at;
    };
    const uint32_t b_init = add("SMOKE_Flare_Blue_Initial.material"), b_ling = add("SMOKE_Flare_Blue_Linger.material");
    while (d.size() % 16) d.push_back('\0');
    int mats = 0;
    for (size_t p = base; p + 8 <= base + blk.size(); p += 4) {
        const uint32_t k = rd32(d, p), v = rd32(d, p + 4);
        if (k == 0x2E030 && v == n_init) wr32(d, p + 4, b_init), ++mats;
        else if (k == 0x2E030 && v == n_ling) wr32(d, p + 4, b_ling), ++mats;
        else if (k == 0x2E200 && v == 0xFFF02659u) wr32(d, p + 4, 0xFF2659F0u);
    }
    if (mats < 2) return fail("the flare's smoke materials aren't where expected");
    wr32(d, base, n_taken);         // the copy's name: the entry's
    wr32(d, e_taken + 4, base);     // the entry: the copy
    wr32(d, 0xC, static_cast<uint32_t>(d.size()));
    return d;
}

} // namespace

void smoke_init() {
    const wchar_t* game = g_api->game_dir;
    if (!game || !*game) return logf("smoke: the game's folder isn't known; the start/finish smoke is the flat blue one");
    std::string why;
    const std::string lib = blue_library(read_file(std::wstring(game) + L"\\media\\fxparticles\\xboxone\\ParticlesLibrary.fxb"), &why);
    const std::string init = blue_material(media_zip_file("Particles.zip", "Materials/SMOKE_Flare_Initial.materialbin"));
    const std::string ling = blue_material(media_zip_file("Particles.zip", "Materials/SMOKE_Flare_Linger.materialbin"));
    if (lib.empty() || init.empty() || ling.empty())
        return logf("smoke: no blue flare (%s); the start/finish smoke is the flat blue one", lib.empty() ? why.c_str() : "the flare's materials aren't as expected");
    const bool a = g_api->set_file(g_mod, "Particles/Materials/SMOKE_Flare_Blue_Initial.materialbin", init.data(), init.size()) != 0;
    const bool b = g_api->set_file(g_mod, "Particles/Materials/SMOKE_Flare_Blue_Linger.materialbin", ling.data(), ling.size()) != 0;
    const bool c = a && b && g_api->set_file(g_mod, "fxparticles/xboxone/ParticlesLibrary.fxb", lib.data(), lib.size()) != 0;
    if (!c) return logf("smoke: the blue flare's files couldn't be written (another mod's?); the start/finish smoke is the flat blue one");
    kEndFx = kTakenOver;
    logf("smoke: the blue flare added to the game's particles (as %s): the start/finish smokes blue", kTakenOver);
}

} // namespace el
