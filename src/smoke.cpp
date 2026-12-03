// Checkpoint smoke. The game's route checkpoints (the CheckpointFX part of a route, 0x4C4540) make a particle
// system for each side of a gate with
//   0x12840C0(particleManager [0x367A7B0], shared_ptr* out, const std::string& instance "Checkpoint_FX",
//             const std::string& effect "SMOKE_Flare_Smoke", const Matrix44* where, bool 0)
// and then (0x4B5E80) apply an overrides block to it: 0x288000 initialises one, +0x3D/+0x3E set to 1,
// 0x2996D0(ps + 0x2E0, &block), the block's std::function at +0x170 destroyed by 0x107D360; then the particle
// system's +0x9E = 0, +0x9F = 1, u16 +0x9B = 1. Letting go of the shared_ptr (0x4AAB30) takes the smoke away.
// EventLab does the same for the gates near the player. The block's +0x140/+0x150 (a flag and RGBA, (1,1,1,1) by
// default) doesn't tint the flare (tested: blue, green, yellow and grey all stayed red).
#include "smoke.hpp"

#include "eventlab.hpp"
#include "game.hpp"
#include "layout.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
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

struct Side {
    float pos[3];
    SharedPtr sp;
    DWORD tried = 0;   // the game made none: not again for a while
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
};

void create_call(void* a) {
    auto* c = static_cast<CreateCall*>(a);
    void* pm = *reinterpret_cast<void**>(g_base + kParticleManager);
    if (!pm) return;
    MsvcString inst, effect;
    make_string(&inst, "Checkpoint_FX");
    make_string(&effect, "SMOKE_Flare_Smoke");
    alignas(16) float where[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, c->pos[0], c->pos[1], c->pos[2], 1};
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
    for (const Gate& g : g_route.gates) {
        const float y = g.yaw * 3.14159265f / 180.f, rx = std::cos(y), rz = -std::sin(y);   // the gate's right
        for (int side = -1; side <= 1; side += 2) {
            Side s{};
            s.pos[0] = g.pos[0] + rx * g.half * side;
            s.pos[1] = g.pos[1];
            s.pos[2] = g.pos[2] + rz * g.half * side;
            for (Side& o : old) {
                if (o.sp.p && std::fabs(o.pos[0] - s.pos[0]) < 0.05f && std::fabs(o.pos[1] - s.pos[1]) < 0.05f &&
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

void smoke_route_changed() { g_changed = true; }

bool smoke_works() { return !g_broken; }
void smoke_only(int a, int b) {
    g_only_a = a;
    g_only_b = b;
}

void smoke_frame(const float player[3]) {
    if (g_broken) return;
    preview_frame();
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
        if (a != -2 && gate != a && gate != b) want = false;
        if (!want && s.sp.p) release(s);   // passed in a race, or far away: it fades as the game's do
        if (want && !s.sp.p && static_cast<size_t>(g_alive) < kMax && (!s.tried || GetTickCount() - s.tried > 3000)) {
            s.tried = 0;
            CreateCall c{};
            std::memcpy(c.pos, s.pos, sizeof c.pos);
            if (!call_guarded(create_call, &c)) {
                g_broken = true;
                logf("smoke: making checkpoint smoke faulted; the gates get flags instead");
                g_changed = false;
                return;
            }
            if (!c.out.p) {
                static int misses = 0;
                if (++misses == 1) logf("smoke: the game made no SMOKE_Flare_Smoke (not loaded here?)");
                s.tried = GetTickCount() | 1;
                continue;
            }
            s.sp = c.out;
            ++g_alive;
        }
    }
}

} // namespace el
