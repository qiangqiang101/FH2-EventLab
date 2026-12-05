// World models as props: copies of the world's placed models (festival structures, ramps, barriers, stages).
//
// A copy is a prop named "model:<track>:<number>" (the map's media track: 542 the mainland, 549 Storm Island, as
// model numbers differ between them). world.cpp makes it as it makes a prop, but drawn with the world model
// (BindModel) and with no physics; it collides through the triangles this file adds to the world's collision queries.
//
// Where it comes from (the editor's L3, at the cursor): the world's placed models are CTrackPresentation's (`tp`,
// vtable 0x2EBFCD8; learnt from 0x132D540(tp, &collision index), called as the world streams in):
//   +0xFB78  render placements, 0x70 bytes each: model number +0x10, detail bits +0x1C (0x40000 the closest
//            detail level of the 4 a model comes in), position +0x38 (fp16 rotation after it)
//   +0xF630  their render instances by the same index, null while not loaded: world matrix +0x20..+0x5F (rows right,
//            up, forward, position), its inverse after
//   +0xF618  the model resources (Presentation11::TrackRenderModel11) by model number: +0x08, while it's loaded, an
//            array of 0x90-byte parts whose first has the model's box (3 axis rows, centre +0x30, half sizes +0x40)
//   +0xFB90  collision placements (0x70 each: matrix, world box +0x40 / +0x50, template +0x60): the mainland's are
//            whole 100 m chunks with no transform of their own, so a model's collision isn't a template of its own.
// So a copy's collision is the triangles the world's collision query gives inside the original's box (CollisionWorld::
// GetPolys 0x12CC730: pointers to 32-byte records, word 0 the surface, vertex indexes +4 / +8 / +0xC, the face's
// normal +0x10; and to their vertex arrays, world space), kept in the model's own space (a shape, in
// fh2-mods\EventLab\models\<track>-<number>.json) and added, moved to each copy, to every query whose box meets it
// (tested: a car drives up a ramp made of two such triangles). One-sided, as the game's: the normal is (b-a) x (c-a).
//
// Found through the deferred ITrackPresentation (vtable 0x2EBF590): its slots match CTrackPresentation's, and its
// params objects are named (Trinculo's IDA-made PDB): SetModelInstanceHidden slot 39 (0x134DDA0),
// SetModelInstanceTransform 43 (0x134DF60), EnableCollisionInstance 38 (0x1330390).
#include "worldmodels.hpp"

#include "editor.hpp"
#include "eventlab.hpp"
#include "gamerace.hpp"
#include "game.hpp"
#include "layout.hpp"
#include "world.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace el {
namespace {

constexpr uintptr_t kMakeCollisionInstance = 0x132D540;
constexpr uintptr_t kWorldTrack            = 0x365AD70;   // the loaded world: its media track at +8 (Extra Options)
std::atomic<uint8_t*> g_tp{nullptr};

using MakeCollFn = void (*)(uint8_t*, const uint32_t*);
MakeCollFn o_make_coll = nullptr;
void d_make_coll(uint8_t* tp, const uint32_t* idx) {
    if (g_tp.load(std::memory_order_relaxed) != tp) {
        g_tp = tp;
        logf("wm: track presentation %p", static_cast<void*>(tp));
    }
    o_make_coll(tp, idx);
}

int current_track() {
    uint8_t* w = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + kWorldTrack), 0, nullptr);
    return static_cast<int>(peek_or<uint32_t>(w, 8, 0));
}

struct Table {
    uint8_t* first;
    size_t count;
};
Table table(uint8_t* tp, std::ptrdiff_t at) {
    uint8_t* f = peek_or<uint8_t*>(tp, at, nullptr);
    uint8_t* l = peek_or<uint8_t*>(tp, at + 8, nullptr);
    return {f, f && l > f ? static_cast<size_t>(l - f) / 0x70 : 0};
}

// A model's box, in its own space, while it's loaded
struct Box {
    float axis[3][3];
    float centre[3], half[3];
};
bool model_box(uint8_t* tp, int model, Box* b) {
    uint8_t* res = peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF618, nullptr), model * 8, nullptr);
    uint8_t* d   = peek_or<uint8_t*>(res, 8, nullptr);
    if (!d) return false;
    float f[20];
    if (!peek(d, 0, &f)) return false;
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) b->axis[r][k] = f[r * 4 + k];
    for (int k = 0; k < 3; ++k) b->centre[k] = f[12 + k], b->half[k] = f[16 + k];
    return b->half[0] > 0 && b->half[1] >= 0 && b->half[2] > 0 && b->half[0] < 2000 && b->half[2] < 2000;
}
bool model_loaded(uint8_t* tp, int model) { Box b; return model_box(tp, model, &b); }

// Keeping a model loaded wherever its copies are: the game's own "permanent" byte, model +0x11 (what it sets for the
// models it loads for good as a track loads, CTrackPresentation vf127 0x13387B0), and texture +0x08 for each of its
// textures (the model's info, +0x08 -> +0x50..+0x58: texture numbers, low 24 bits, into tp+0xF790). The streamer then
// never unloads them (its unload, vf111 0x13B20F0, skips a model with +0x11 set; vf110 a texture with +0x08).
bool model_ready(uint8_t* tp, int model);
bool pin_model(uint8_t* tp, int model) {
    uint8_t* res  = peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF618, nullptr), model * 8, nullptr);
    uint8_t* info = peek_or<uint8_t*>(res, 8, nullptr);
    if (!info || !model_ready(tp, model)) return false;   // loaded, not only asked for (its textures with it)
    if (peek_or<uint8_t>(res, 0x11, 0)) return true;
    poke<uint8_t>(res, 0x11, 1);
    uint32_t* tb = peek_or<uint32_t*>(info, 0x50, nullptr);
    uint32_t* te = peek_or<uint32_t*>(info, 0x58, nullptr);
    uint8_t* texs = peek_or<uint8_t*>(tp, 0xF790, nullptr);
    int n = 0;
    for (uint32_t* t = tb; t && t < te && n < 256; ++t, ++n) {
        const uint32_t ti = peek_or<uint32_t>(t, 0, 0) & 0xFFFFFF;
        if (uint8_t* tex = peek_or<uint8_t*>(texs, static_cast<std::ptrdiff_t>(ti) * 8, nullptr)) poke<uint8_t>(tex, 8, 1);
    }
    logf("wm: world model %d kept loaded (%d textures)", model, n);
    return true;
}

// A copy far from its original, after a restart: its model isn't loaded there, so it isn't drawn. Its original's PVS
// zone is added to the zones the streamer loads (EnableCinematicPVSZone, ITrackPresentation slot 53, 0x1330100(tp,
// zone): the vector at tp+0x192D8), the model is kept loaded (pin_model) once it and its textures are in, and the zone
// is taken away again (DisableCinematicPVSZone, slot 54, 0x132F580(tp, zone)). The zone at a point:
// CHexZoneTopography vf5 0x1889D20(*(tp+0xF7E0), x, z), -1 for none. Done after the presentation's view update
// (CTrackPresentation vf90, 0x1359CD0, each frame; the streamer's own, vf91, runs only as zones change), on its
// thread: that's where the zones' vector is read (0x132C3B0). A view takes 10 cinematic zones
// at most (unchecked): EventLab has 3 at a time.
struct ZoneLoad {
    int model;
    float at[3];
    int zone    = -1;
    int state   = 0;     // 0 wanted, 1 its zone's in, 2 the model's in (textures get a moment)
    DWORD since = 0;
    bool pin    = true;  // kept loaded once it's in (a test's check only looks)
    int given   = -1;    // the zone to load it from, known (model_zones.tsv), not looked up from `at`
    bool tried_direct = false;   // loaded on its own first (direct_load); from its zone only if that can't be
};
std::mutex g_zl_mu;
std::vector<ZoneLoad> g_zl;
std::vector<int> g_zl_asked;   // models asked for (once, unless their zone didn't load)
std::map<int, int> g_zl_tries; // models whose zone didn't load: asked for again, 3 times at most
bool pin_model(uint8_t* tp, int model);
bool model_ready(uint8_t* tp, int model) {
    uint8_t* res = peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF618, nullptr), model * 8, nullptr);
    return res && peek_or<uint8_t*>(res, 8, nullptr) && reinterpret_cast<bool (*)(uint8_t*)>(g_base + 0x138D2B0)(res);
}
// ---- loading a model for good, with no zone (as the track's own load does it) --------------------------------
// CTrackPresentation vf127 (0x13387B0, as a track loads) loads the models it keeps for good, one by one: the same,
// for one model, works at any time and anywhere on the track, with no zone and nothing to unload (so a teleport or a
// race's start can't catch it half done). Its steps, for model m (its resource res = (tp+0xF618)[m]):
//   e = 0x1330940(tp, m | 0x4000000): the package it's in (one of 256; -1: none, and vf127 doesn't check)
//   src = 0x1333410(tp, &m, &k, &name, e, &e, 4): its package's archive (tp+0xAB70+e*8) and its file's entry in it,
//     k (-1 first), or, for a model with +0x10 set, its file's name (an MSVC std::string)
//   res->vf2(tp+0xA960, 0, tp+(e+0xE37)*16, src, name, k, 0, info, &m, 0x5FFFF, tp->vf139(), &zero, 7, 6), with
//     info = *(tp+0xFBA8) + m*0x90 (vf2 does nothing if res+8, where it keeps info, is set: asked for already)
//   res+0x11 = 1 (kept for good: the streamer's unload skips it)
//   the model queued for the renderer once: a 16-byte entry {0, 1, ..., m at +8} on the deque at tp+0xF698 (map +8,
//     its size +0x10, first +0x18, count +0x20; one entry a block, grown by 0x353F00(deque, 1)), with m's bit
//     (0x80 >> (m & 7)) in the bitset at *(tp+0xF738) set
//   each of its textures (info +0x50..+0x58, low 24 bits) not asked for (tex = (tp+0xF790)[t], tex+8 == 0): tex+8 = 1,
//     its name (8 hex digits of *(*(tp+0xFB60) + t*0x38)) put into the path 0x13213D0(&paths, tp+0xAAB0) made (the
//     second one if tex+0xA), and tex->vf5(tp+0xFCA4, 0, 0, tex+0xA ? tp+0xAB08 : tp+0xAB00, path, e, e, &t, mip,
//     mip, tp, &zero, 4, 3), mip = tex+9 (one less if *(tp+8)+0x2778 and it's over 2); tex+0xB = 0
// Run where the streamer runs (after the view update, d_tp_update, on its thread), inside call_guarded.
struct MsString {   // MSVC's std::string
    union {
        char buf[16];
        char* ptr;
    };
    size_t size = 0, cap = 15;
    MsString() { buf[0] = 0; }
    const char* c_str() const { return cap >= 16 ? ptr : buf; }
};
struct DirectLoad {
    uint8_t* tp;
    int model;
    int result = 0;   // 1 asked for, -1 can't be (no package, or not a model here)
};
void direct_load(void* a) {
    auto* dl     = static_cast<DirectLoad*>(a);
    uint8_t* tp  = dl->tp;
    const int m  = dl->model;
    dl->result   = -1;
    uint8_t* tbl = peek_or<uint8_t*>(tp, 0xF618, nullptr);
    uint8_t* end = peek_or<uint8_t*>(tp, 0xF620, nullptr);
    if (!tbl || m < 0 || static_cast<size_t>(m) >= static_cast<size_t>(end - tbl) / 8) return;
    uint8_t* res   = peek_or<uint8_t*>(tbl, static_cast<std::ptrdiff_t>(m) * 8, nullptr);
    uint8_t* infos = peek_or<uint8_t*>(tp, 0xFBA8, nullptr);
    if (!res || !infos) return;
    if (peek_or<uint8_t*>(res, 8, nullptr)) {   // asked for already (the streamer has it): kept once it's in
        dl->result = 1;
        return;
    }
    const int e = reinterpret_cast<int (*)(uint8_t*, int)>(g_base + 0x1330940)(tp, m | 0x4000000);
    if (e < 0 || e >= 256) {
        logf("wm: world model %d is in none of the track's packages: it can't be loaded on its own", m);
        return;
    }
    MsString name;
    int mm = m, k = -1, ee = e;
    void* src = reinterpret_cast<void* (*)(uint8_t*, int*, int*, MsString*, int, int*, int)>(g_base + 0x1333410)(tp, &mm, &k, &name, e, &ee, 4);
    uint8_t* info = infos + static_cast<std::ptrdiff_t>(m) * 0x90;
    void** tvt    = *reinterpret_cast<void***>(tp);
    void* q       = reinterpret_cast<void* (*)(uint8_t*)>(tvt[0x458 / 8])(tp);
    uint64_t zero = 0;
    int mi        = m;
    using LoadFn  = void (*)(uint8_t*, uint8_t*, uint64_t, uint8_t*, void*, const char*, int, uint64_t, uint8_t*, int*, int, void*, uint64_t*,
                            uint64_t, uint64_t);
    void** rvt = *reinterpret_cast<void***>(res);
    // as the streamer passes them (sub_141357880 +0x5E1..): the file's entry in its package, k (vf127's -1 left a
    // model with no name of its own with nothing to load: its resource failed, state 6); its two last bytes 7 and 6,
    // or 0x2F and 0x2F when tp+0xAAD0 is set; no batch (r8 0: the request goes on its own, as vf127's)
    const bool alt = peek_or<uint8_t>(tp, 0xAAD0, 0) != 0;
    reinterpret_cast<LoadFn>(rvt[2])(res, tp + 0xA960, 0, tp + (static_cast<std::ptrdiff_t>(e) + 0xE37) * 16, src, name.c_str(), k, 0, info, &mi,
                                     0x5FFFF, q, &zero, alt ? 0x2F : 7, alt ? 0x2F : 6);
    const bool long_name = name.cap >= 16;
    if (long_name) reinterpret_cast<void (*)(void*)>(g_base + 0x31C7B0)(name.ptr);
    poke<uint8_t>(res, 0x11, 1);
    // queued for the renderer, once
    if (uint8_t* bits = peek_or<uint8_t*>(tp, 0xF738, nullptr)) {
        const uint8_t mask = static_cast<uint8_t>(0x80u >> (m & 7));
        if (!(bits[m >> 3] & mask)) {
            uint8_t* dq = tp + 0xF698;
            auto& map   = *reinterpret_cast<uint8_t***>(dq + 8);
            auto& msize = *reinterpret_cast<size_t*>(dq + 0x10);
            auto& first = *reinterpret_cast<size_t*>(dq + 0x18);
            auto& count = *reinterpret_cast<size_t*>(dq + 0x20);
            if (msize <= count + 1) reinterpret_cast<void (*)(uint8_t*, size_t)>(g_base + 0x353F00)(dq, 1);
            const size_t mask_i = msize - 1;
            first &= mask_i;
            const size_t at = (first + count) & mask_i;
            if (!map[at]) map[at] = static_cast<uint8_t*>(reinterpret_cast<void* (*)(size_t)>(g_base + 0x3229C0)(0x10));
            if (map[at]) {
                uint8_t entry[16] = {};
                entry[1]          = 1;
                std::memcpy(entry + 8, &m, 4);
                std::memcpy(map[at], entry, 16);
                ++count;
                bits[m >> 3] |= mask;
            }
        }
    }
    // its textures
    uint32_t* tb    = peek_or<uint32_t*>(info, 0x50, nullptr);
    uint32_t* te    = peek_or<uint32_t*>(info, 0x58, nullptr);
    uint8_t* texs   = peek_or<uint8_t*>(tp, 0xF790, nullptr);
    uint8_t* hashes = peek_or<uint8_t*>(tp, 0xFB60, nullptr);
    int asked       = 0;
    if (tb && te && texs && hashes && te > tb && te - tb < 256) {
        alignas(16) uint8_t paths[0x400] = {};   // two cursors, then two 0x104-byte paths
        reinterpret_cast<void (*)(uint8_t*, uint8_t*)>(g_base + 0x13213D0)(paths, tp + 0xAAB0);
        const bool lower = peek_or<uint8_t>(peek_or<uint8_t*>(tp, 8, nullptr), 0x2778, 0) != 0;
        static const char hexd[] = "0123456789abcdef";
        for (uint32_t* t = tb; t < te; ++t) {
            int ti       = static_cast<int>(*t & 0xFFFFFF);
            uint8_t* tex = peek_or<uint8_t*>(texs, static_cast<std::ptrdiff_t>(ti) * 8, nullptr);
            if (!tex || peek_or<uint8_t>(tex, 8, 1)) continue;
            poke<uint8_t>(tex, 8, 1);
            const int which  = peek_or<uint8_t>(tex, 0xA, 0) ? 1 : 0;
            const uint32_t h = peek_or<uint32_t>(hashes, static_cast<std::ptrdiff_t>(ti) * 0x38, 0);
            char* hex        = *reinterpret_cast<char**>(paths + which * 8);
            if (!hex) continue;
            for (int j = 0; j < 8; ++j) hex[j] = hexd[(h >> (28 - 4 * j)) & 0xF];
            uint8_t mip = peek_or<uint8_t>(tex, 9, 0);
            if (lower && mip > 2) --mip;
            uint64_t tz = 0;
            using TexFn = void (*)(uint8_t*, uint8_t*, uint64_t, uint64_t, uint8_t*, uint8_t*, int, int, int*, uint64_t, uint64_t, uint8_t*,
                                   uint64_t*, uint64_t, uint64_t);
            void** xvt = *reinterpret_cast<void***>(tex);
            reinterpret_cast<TexFn>(xvt[0x28 / 8])(tex, tp + 0xFCA4, 0, 0, tp + (which ? 0xAB08 : 0xAB00), paths + 0x10 + which * 0x104, e, e, &ti,
                                                   mip, mip, tp, &tz, 4, 3);
            poke<uint8_t>(tex, 0xB, 0);
            ++asked;
        }
    }
    logf("wm: world model %d asked for on its own (package %d, %d textures asked for)", m, e, asked);
    dl->result = 1;
}

// (testing) a resource's name and source, as the loader's "Failed to load <name> (<source>)" has them: its vtable
// +0xC0(res, &string) and +0xB8(res)->vf0(&string), each giving back the string's address
struct ResNames {
    uint8_t* r;
    std::string name, source;
};
void res_names(void* a) {
    auto* rn  = static_cast<ResNames*>(a);
    void** vt = *reinterpret_cast<void***>(rn->r);
    MsString n;
    auto* got = reinterpret_cast<MsString* (*)(uint8_t*, MsString*)>(vt[0xC0 / 8])(rn->r, &n);
    if (got) rn->name = got->c_str();
    if (n.cap >= 16) reinterpret_cast<void (*)(void*)>(g_base + 0x31C7B0)(n.ptr);
    uint8_t* src = reinterpret_cast<uint8_t* (*)(uint8_t*)>(vt[0xB8 / 8])(rn->r);
    if (src) {
        MsString t;
        void** svt = *reinterpret_cast<void***>(src);
        auto* g2   = reinterpret_cast<MsString* (*)(uint8_t*, MsString*)>(svt[0])(src, &t);
        if (g2) rn->source = g2->c_str();
        if (t.cap >= 16) reinterpret_cast<void (*)(void*)>(g_base + 0x31C7B0)(t.ptr);
    }
}

void zone_step(void* a) {
    uint8_t* tp = static_cast<uint8_t*>(a);
    std::scoped_lock lk{g_zl_mu};
    const DWORD now = GetTickCount();
    int active      = 0;
    for (auto it = g_zl.begin(); it != g_zl.end();) {
        ZoneLoad& z = *it;
        bool done   = false;
        // A zone's only asked for once the world's settled: one taken in while the game was loading somewhere else
        // (a fast travel, a race's start) never loaded, and the game later crashed unloading it (game+0x137BB6C, the
        // zone's data not there). Not while a race on an EventLab route is set up or run, either.
        const bool settled = world_since_jump() > 8000 && !gamerace_armed();
        // First on its own, as the track's own load does it (no zone): kept for good once it's in.
        if (z.state == 0 && !z.tried_direct) {
            z.tried_direct = true;
            DirectLoad dl{tp, z.model};
            if (!call_guarded(direct_load, &dl)) logf("wm: world model %d: loading it on its own faulted", z.model);
            if (dl.result > 0) z.state = 1, z.since = now, z.zone = -1;
        }
        if (z.state == 0 && active < 3 && settled) {
            void* pvs = peek_or<void*>(tp, 0xF7E0, nullptr);
            z.zone    = z.given >= 0 ? z.given : pvs ? reinterpret_cast<int (*)(void*, float, float)>(g_base + 0x1889D20)(pvs, z.at[0], z.at[2]) : -1;
            if (z.zone < 0) {
                logf("wm: world model %d: no zone at its original (%.0f, %.0f)", z.model, z.at[0], z.at[2]);
                done = true;
            } else {
                reinterpret_cast<void (*)(uint8_t*, int)>(g_base + 0x1330100)(tp, z.zone);
                z.state = 1, z.since = now;
                logf("wm: loading world model %d (its original's zone %d)", z.model, z.zone);
            }
        } else if (z.state == 1 && model_ready(tp, z.model)) {
            z.state = 2, z.since = now;
        } else if (z.state == 2 && now - z.since > 4000) {   // its textures have had a moment
            if (z.pin) pin_model(tp, z.model);
            done = true;
        }
        // Not in after a minute: the zone's taken away (the game's unload of a zone that never loaded is guarded,
        // d_unload_zone) and the model asked for again later, three times at most.
        if (z.state >= 1 && !done && now - z.since > 60000) {
            logf("wm: world model %d didn't load (zone %d)", z.model, z.zone);
            done = true;
            if (++g_zl_tries[z.model] < 3) g_zl_asked.erase(std::remove(g_zl_asked.begin(), g_zl_asked.end(), z.model), g_zl_asked.end());
        }
        if (done && z.zone >= 0 && z.state >= 1) reinterpret_cast<void (*)(uint8_t*, int)>(g_base + 0x132F580)(tp, z.zone);
        if (z.state >= 1 && !done) ++active;
        it = done ? g_zl.erase(it) : it + 1;
    }
}
// The game's unload of a zone (TrackPresentation11 vf81, 0x137BB40(tp, zone), from the list of zones no longer
// needed at tp+0x28, 0x1341090) reads the zone's data at (tp+0x10)[zone] without a check. A zone asked for that never
// loaded (EventLab's, asked for while the game was loading elsewhere; a race's start then moved the view) has none:
// the game crashed there (reading +0x98). Its unload is skipped (nothing of it was loaded); if it loads later, it's
// unloaded as any other once it's no longer needed.
using UnloadZoneFn = void (*)(uint8_t* tp, int zone);
UnloadZoneFn o_unload_zone = nullptr;
void d_unload_zone(uint8_t* tp, int zone) {
    uint8_t* zones = peek_or<uint8_t*>(tp, 0x10, nullptr);
    if (zones && zone >= 0 && peek_or<uint8_t*>(zones, static_cast<std::ptrdiff_t>(zone) * 8, nullptr)) return o_unload_zone(tp, zone);
    static std::atomic<int> told{0};
    if (told.fetch_add(1) < 20) logf("wm: zone %d was to be unloaded but never loaded: skipped (the game crashed there)", zone);
}

using TpUpdateFn = void (*)(uint8_t*, void*, void*, void*);
TpUpdateFn o_tp_update = nullptr;
void d_tp_update(uint8_t* tp, void* a, void* b, void* c) {
    o_tp_update(tp, a, b, c);
    bool any;
    {
        std::scoped_lock lk{g_zl_mu};
        any = !g_zl.empty();
    }
    if (any) call_guarded(zone_step, tp);
}
// A zone each library object's model is listed in (tools/prop_pictures zones + propzones.py, from the track's pvsz
// files: their placements, or a template bundling the model): fh2-mods\EventLab\model_zones.tsv. Many models' one
// placement is a template's, with no position (0, 0), placed by the game's procedural templates: only the zones know.
std::map<int, int> g_model_zone;
bool g_model_zone_read = false;
int listed_zone(int model) {
    if (!g_model_zone_read) {
        g_model_zone_read = true;
        if (FILE* f = std::fopen((eventlab_folder("") + "\\model_zones.tsv").c_str(), "rb")) {
            int m, z;
            char kind[32];
            while (std::fscanf(f, "%d %d %31s", &m, &z, kind) == 3) g_model_zone[m] = z;
            std::fclose(f);
        }
        logf("wm: %zu models' zones", g_model_zone.size());
    }
    auto it = g_model_zone.find(model);
    return it == g_model_zone.end() ? -1 : it->second;
}

// whether a model's being loaded from its zone (the zone step pins it, once its textures have had a moment)
bool zone_loading(int model) {
    std::scoped_lock lk{g_zl_mu};
    for (const ZoneLoad& z : g_zl)
        if (z.model == model) return true;
    return false;
}
// (the world update) a far copy's model wanted: once a session
void want_model(int model, const float at[3], bool pin = true, int zone = -1) {
    std::scoped_lock lk{g_zl_mu};
    if (std::find(g_zl_asked.begin(), g_zl_asked.end(), model) != g_zl_asked.end()) return;
    g_zl_asked.push_back(model);
    ZoneLoad z;
    z.model = model;
    z.pin   = pin;
    z.given = zone;
    std::memcpy(z.at, at, sizeof z.at);
    g_zl.push_back(z);
}

float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// world point -> model space, through an instance's world matrix (rows right, up, forward, position)
void to_model(const float m[16], const float p[3], float out[3]) {
    const float d[3] = {p[0] - m[12], p[1] - m[13], p[2] - m[14]};
    for (int r = 0; r < 3; ++r) {
        const float* row = m + r * 4;
        const float l2   = dot3(row, row);
        out[r]           = l2 > 0 ? dot3(d, row) / l2 : 0;
    }
}
// model space -> world
void to_world(const float m[16], const float p[3], float out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
}
// whether a model-space point is in the box (with a margin)
bool in_box(const Box& b, const float p[3], float margin) {
    const float q[3] = {p[0] - b.centre[0], p[1] - b.centre[1], p[2] - b.centre[2]};
    for (int k = 0; k < 3; ++k)
        if (std::fabs(dot3(q, b.axis[k])) > b.half[k] + margin) return false;
    return true;
}

// ---- shapes: a copied model's triangles, in its own space ---------------------------------------------------
struct Shape {
    int track = 0, model = -1;
    Box box{};
    float at[3]   = {};            // where the original stands (its model loads with the zone there)
    bool have_at  = false;
    std::vector<float> v;          // x, y, z
    std::vector<uint32_t> tri;     // a, b, c, surface (the record's word 0)
};
std::mutex g_shapes_mu;
std::map<std::pair<int, int>, std::shared_ptr<const Shape>> g_shapes;   // (track, model)
bool g_shapes_loaded = false;

std::string shape_path(int track, int model) { return eventlab_folder("models") + "\\" + std::to_string(track) + "-" + std::to_string(model) + ".json"; }

// The file: {"format": "EventLab world model", "track": 542, "model": 7205, "axis": [9], "centre": [3], "half": [3],
// "verts": [x, y, z, ...], "tris": [a, b, c, surface, ...]}
bool numbers_after(const std::string& s, const char* key, std::vector<double>* out) {
    const size_t k = s.find(std::string("\"") + key + "\"");
    if (k == std::string::npos) return false;
    size_t i = s.find_first_of("[0123456789-", s.find(':', k));
    if (i == std::string::npos) return false;
    out->clear();
    if (s[i] != '[') {
        out->push_back(std::strtod(s.c_str() + i, nullptr));
        return true;
    }
    const char* p   = s.c_str() + i + 1;
    const char* end = s.c_str() + s.find(']', i);
    while (p < end) {
        char* q        = nullptr;
        const double v = std::strtod(p, &q);
        if (q == p) {
            ++p;
            continue;
        }
        out->push_back(v);
        p = q;
    }
    return true;
}
std::shared_ptr<const Shape> read_shape(const std::string& path) {
    FILE* f = _wfopen(std::wstring(path.begin(), path.end()).c_str(), L"rb");
    if (!f) return nullptr;
    std::string s;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    std::fclose(f);
    auto sh = std::make_shared<Shape>();
    std::vector<double> a;
    if (!numbers_after(s, "track", &a) || a.empty()) return nullptr;
    sh->track = static_cast<int>(a[0]);
    if (!numbers_after(s, "model", &a) || a.empty()) return nullptr;
    sh->model = static_cast<int>(a[0]);
    if (numbers_after(s, "axis", &a) && a.size() == 9)
        for (int i = 0; i < 9; ++i) sh->box.axis[i / 3][i % 3] = static_cast<float>(a[i]);
    if (numbers_after(s, "centre", &a) && a.size() == 3)
        for (int i = 0; i < 3; ++i) sh->box.centre[i] = static_cast<float>(a[i]);
    if (numbers_after(s, "half", &a) && a.size() == 3)
        for (int i = 0; i < 3; ++i) sh->box.half[i] = static_cast<float>(a[i]);
    if (numbers_after(s, "at", &a) && a.size() == 3) {
        for (int i = 0; i < 3; ++i) sh->at[i] = static_cast<float>(a[i]);
        sh->have_at = true;
    }
    if (numbers_after(s, "verts", &a))
        for (double x : a) sh->v.push_back(static_cast<float>(x));
    if (numbers_after(s, "tris", &a))
        for (double x : a) sh->tri.push_back(static_cast<uint32_t>(static_cast<int64_t>(x)));
    sh->v.resize(sh->v.size() / 3 * 3);
    sh->tri.resize(sh->tri.size() / 4 * 4);
    for (size_t i = 0; i < sh->tri.size(); i += 4)
        if (sh->tri[i] * 3 >= sh->v.size() || sh->tri[i + 1] * 3 >= sh->v.size() || sh->tri[i + 2] * 3 >= sh->v.size()) return nullptr;
    return sh;
}
std::string write_shape(const Shape& sh) {
    const std::string path = shape_path(sh.track, sh.model);
    FILE* f                = _wfopen(std::wstring(path.begin(), path.end()).c_str(), L"wb");
    if (!f) return "can't write " + path;
    std::fprintf(f, "{\n  \"format\": \"EventLab world model\",\n  \"version\": 1,\n  \"track\": %d,\n  \"model\": %d,\n", sh.track, sh.model);
    std::fprintf(f, "  \"axis\": [%g, %g, %g, %g, %g, %g, %g, %g, %g],\n", sh.box.axis[0][0], sh.box.axis[0][1], sh.box.axis[0][2], sh.box.axis[1][0],
                 sh.box.axis[1][1], sh.box.axis[1][2], sh.box.axis[2][0], sh.box.axis[2][1], sh.box.axis[2][2]);
    std::fprintf(f, "  \"at\": [%.2f, %.2f, %.2f],\n", sh.at[0], sh.at[1], sh.at[2]);
    std::fprintf(f, "  \"centre\": [%g, %g, %g],\n  \"half\": [%g, %g, %g],\n  \"verts\": [", sh.box.centre[0], sh.box.centre[1], sh.box.centre[2],
                 sh.box.half[0], sh.box.half[1], sh.box.half[2]);
    for (size_t i = 0; i < sh.v.size(); i += 3) std::fprintf(f, "%s\n    %.3f, %.3f, %.3f", i ? "," : "", sh.v[i], sh.v[i + 1], sh.v[i + 2]);
    std::fprintf(f, "\n  ],\n  \"tris\": [");
    for (size_t i = 0; i < sh.tri.size(); i += 4) std::fprintf(f, "%s\n    %u, %u, %u, %u", i ? "," : "", sh.tri[i], sh.tri[i + 1], sh.tri[i + 2], sh.tri[i + 3]);
    std::fprintf(f, "\n  ]\n}\n");
    std::fclose(f);
    return "";
}
void load_shapes() {
    if (g_shapes_loaded) return;
    g_shapes_loaded = true;
    const std::string dir = eventlab_folder("models");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    int n = 0;
    do {
        if (auto sh = read_shape(dir + "\\" + fd.cFileName)) g_shapes[{sh->track, sh->model}] = sh, ++n;
        else logf("wm: %s isn't a world model's shape", fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    logf("wm: %d world models' shapes", n);
}
// The library's world models (tools/prop_pictures: wmcatalog.py from the track's AssetManifest.xml): ramps, roads,
// buildings and the rest of FH5's Blueprint Builder tabs, fh2-mods\EventLab\worldmodels.tsv (track 542's: number,
// tab, name, a placement of it), their shapes made from their render meshes in fh2-mods\EventLab\worldmodels\
// (read when one is first used: there are hundreds), and their pictures beside the props'.
struct CatalogModel {
    int model = -1;
    std::string tab, name;
    int placement = -1;   // one of its render placements (the manifest's Instance Index): where an original stands
};
std::mutex g_catalog_mu;
std::map<int, CatalogModel> g_catalog;   // track 542's, by model number
bool g_catalog_loaded = false;
void load_catalog() {
    if (g_catalog_loaded) return;
    g_catalog_loaded = true;
    const std::string path = eventlab_folder("") + "\\worldmodels.tsv";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        // number, tab, name, max, placement, meshes...
        std::vector<std::string> p;
        std::string cur;
        for (const char* c = line; *c && *c != '\r' && *c != '\n'; ++c)
            if (*c == '\t') p.push_back(cur), cur.clear();
            else cur += *c;
        p.push_back(cur);
        if (p.size() < 5) continue;
        CatalogModel m;
        m.model     = std::atoi(p[0].c_str());
        m.tab       = p[1];
        m.name      = p[2];
        m.placement = std::atoi(p[4].c_str());
        g_catalog[m.model] = m;
    }
    std::fclose(f);
    logf("wm: %zu world models in the library's catalog", g_catalog.size());
}
const CatalogModel* catalog_of(int track, int model) {
    if (track != 542) return nullptr;
    std::scoped_lock lk{g_catalog_mu};
    load_catalog();
    auto it = g_catalog.find(model);
    return it == g_catalog.end() ? nullptr : &it->second;
}

std::shared_ptr<const Shape> shape_of(int track, int model) {
    std::scoped_lock lk{g_shapes_mu};
    load_shapes();
    auto it = g_shapes.find({track, model});
    if (it != g_shapes.end()) return it->second;
    // a catalog model's, read now (and kept, found or not)
    auto sh = read_shape(eventlab_folder("worldmodels") + "\\" + std::to_string(track) + "-" + std::to_string(model) + ".json");
    g_shapes[{track, model}] = sh;
    return sh;
}
// Where an original of the model stands: its shape's (a copy picked in the world), or its catalog placement's.
bool original_at(uint8_t* tp, int track, int model, float at[3]) {
    if (auto sh = shape_of(track, model); sh && sh->have_at) {
        std::memcpy(at, sh->at, sizeof sh->at);
        return true;
    }
    const CatalogModel* c = catalog_of(track, model);
    if (!c || c->placement < 0 || !tp) return false;
    const Table r = table(tp, 0xFB78);
    if (static_cast<size_t>(c->placement) >= r.count) return false;
    uint8_t* e = r.first + static_cast<size_t>(c->placement) * 0x70;
    if (static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF)) != model) return false;   // not the placement it was
    float pos[3];   // (at is a pointer here: peek reads what its type holds)
    if (!peek(e, 0x38, &pos)) return false;
    std::memcpy(at, pos, sizeof pos);
    return true;
}

// "model:<track>:<number>" (or "model:<number>": this map's)
bool parse_name(const std::string& name, int* track, int* model) {
    if (name.rfind("model:", 0) != 0) return false;
    const char* p = name.c_str() + 6;
    char* q       = nullptr;
    const long a  = std::strtol(p, &q, 10);
    if (q == p) return false;
    if (*q == ':') {
        *track = static_cast<int>(a);
        *model = std::atoi(q + 1);
    } else {
        *track = current_track();
        *model = static_cast<int>(a);
    }
    return *model >= 0;
}

// ---- the copies' triangles, built from the layout, read by the collision queries ----------------------------
struct alignas(16) Rec {
    uint32_t w[8];
};
struct Built {
    struct Copy {
        float lo[3], hi[3];
        size_t t0, t1;     // its records
        size_t v0;         // its vertices (vec4) start
    };
    std::vector<Copy> copies;
    std::vector<Rec> recs;
    std::vector<std::array<float, 4>> verts;
    std::vector<std::array<float, 6>> tri_box;   // each record's own box
};
std::shared_ptr<const Built> g_built;   // std::atomic_load / atomic_store
std::string g_built_sig;

void rot_rows(const float rot[3], float m[16]) {
    float r[3][3];
    rot_matrix(rot, r);
    for (int i = 0; i < 3; ++i) m[i * 4] = r[i][0], m[i * 4 + 1] = r[i][1], m[i * 4 + 2] = r[i][2], m[i * 4 + 3] = 0;
}

// Rebuilt when the layout's copies change (the world update; a new one replaces the old for the queries).
void rebuild_if_changed() {
    std::vector<Prop> copies;
    std::string sig;
    {
        std::scoped_lock lk{g_layout_mu};
        for (const Prop& p : g_layout)
            if (p.name.rfind("model:", 0) == 0) {
                copies.push_back(p);
                char b[160];
                std::snprintf(b, sizeof b, "%s %.3f %.3f %.3f %.2f %.2f %.2f;", p.name.c_str(), p.pos[0], p.pos[1], p.pos[2], p.rot[0], p.rot[1], p.rot[2]);
                sig += b;
            }
    }
    if (uint8_t* tp = g_tp.load())
        for (const Prop& p : copies) {   // their models kept loaded: once they're loaded here, or loaded from their original's zone
            const int model = worldmodels_model_of(p.name);
            if (model < 0 || zone_loading(model) || pin_model(tp, model)) continue;
            int track = 0, m = -1;
            parse_name(p.name, &track, &m);
            if (const int zone = listed_zone(m); zone >= 0) {
                const float none[3] = {};
                want_model(model, none, true, zone);
            } else if (float at[3]; original_at(tp, track, m, at)) want_model(model, at);
        }
    if (sig == g_built_sig) return;
    g_built_sig = sig;
    auto b      = std::make_shared<Built>();
    size_t thin = 0;   // thin panels' edges left out
    for (const Prop& p : copies) {
        int track = 0, model = -1;
        if (!parse_name(p.name, &track, &model)) continue;
        auto sh = shape_of(track, model);
        if (!sh || sh->tri.empty()) continue;
        float m[16];
        rot_rows(p.rot, m);
        m[12] = p.pos[0], m[13] = p.pos[1], m[14] = p.pos[2], m[15] = 1;
        Built::Copy c{};
        for (int k = 0; k < 3; ++k) c.lo[k] = 1e30f, c.hi[k] = -1e30f;
        c.v0 = b->verts.size();
        for (size_t i = 0; i < sh->v.size(); i += 3) {
            float w[3];
            to_world(m, &sh->v[i], w);
            b->verts.push_back({w[0], w[1], w[2], 1});
            for (int k = 0; k < 3; ++k) c.lo[k] = std::min(c.lo[k], w[k] - 0.3f), c.hi[k] = std::max(c.hi[k], w[k] + 0.3f);
        }
        c.t0 = b->recs.size();
        for (size_t i = 0; i < sh->tri.size(); i += 4) {
            // A thin panel's edges (a ramp plank is 11 cm thick), standing on their side and under 20 cm tall in the
            // model's own space, are left out: the shape is the drawn mesh's, and where pieces lie side by side or end to
            // end the edge of one is flush with the other's top, and the wheels caught on it (a bump on a flat surface).
            {
                const float* ma = &sh->v[sh->tri[i] * 3];
                const float* mb = &sh->v[sh->tri[i + 1] * 3];
                const float* mc = &sh->v[sh->tri[i + 2] * 3];
                const float mu[3] = {mb[0] - ma[0], mb[1] - ma[1], mb[2] - ma[2]}, mv[3] = {mc[0] - ma[0], mc[1] - ma[1], mc[2] - ma[2]};
                const float mn[3] = {mu[1] * mv[2] - mu[2] * mv[1], mu[2] * mv[0] - mu[0] * mv[2], mu[0] * mv[1] - mu[1] * mv[0]};
                const float ml    = std::sqrt(dot3(mn, mn));
                const float tall  = std::max({ma[1], mb[1], mc[1]}) - std::min({ma[1], mb[1], mc[1]});
                if (ml > 1e-8f && std::fabs(mn[1] / ml) < 0.5f && tall < 0.2f) {
                    ++thin;
                    continue;
                }
            }
            Rec r{};
            r.w[0] = sh->tri[i + 3];
            r.w[1] = sh->tri[i], r.w[2] = sh->tri[i + 1], r.w[3] = sh->tri[i + 2];
            const float* a = b->verts[c.v0 + r.w[1]].data();
            const float* q = b->verts[c.v0 + r.w[2]].data();
            const float* s = b->verts[c.v0 + r.w[3]].data();
            const float u[3] = {q[0] - a[0], q[1] - a[1], q[2] - a[2]}, v[3] = {s[0] - a[0], s[1] - a[1], s[2] - a[2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const float l = std::sqrt(dot3(n, n));
            if (l < 1e-8f) continue;
            for (float& x : n) x /= l;
            std::memcpy(&r.w[4], n, 12);
            b->recs.push_back(r);
            std::array<float, 6> tb;
            for (int k = 0; k < 3; ++k) tb[k] = std::min({a[k], q[k], s[k]}) - 0.05f, tb[3 + k] = std::max({a[k], q[k], s[k]}) + 0.05f;
            b->tri_box.push_back(tb);
        }
        c.t1 = b->recs.size();
        if (c.t1 > c.t0) b->copies.push_back(c);
    }
    const size_t n = b->recs.size(), nc = b->copies.size();
    std::atomic_store(&g_built, std::shared_ptr<const Built>(std::move(b)));
    logf("wm: %zu world model copies collide (%zu triangles; %zu thin edges left out)", nc, n, thin);
}

// ---- picking the world model at a point, and copying its shape --------------------------------------------
std::atomic<bool> g_want_pick{false};
std::atomic<int> g_pick_index{-1};   // wm copy <index>: that placement, not the one at a point
float g_pick_at[3];
std::mutex g_pick_mu;
std::string g_picked;           // the name of the one copied, for the editor ("" none)
std::string g_pick_note;

struct Picked {
    int index = -1, model = -1;
    float m[16];
    Box box;
};
// The placed model (closest detail level, drawn now) whose box has the point in it; the smallest if several.
bool pick(uint8_t* tp, const float at[3], Picked* out) {
    const Table r  = table(tp, 0xFB78);
    uint8_t* insts = peek_or<uint8_t*>(tp, 0xF630, nullptr);
    float best     = 1e30f;
    for (size_t i = 0; i < r.count; ++i) {
        uint8_t* e = r.first + i * 0x70;
        float pos[3];
        if (!peek(e, 0x38, &pos)) continue;
        const float dx = pos[0] - at[0], dz = pos[2] - at[2];
        if (dx * dx + dz * dz > 250.f * 250.f) continue;
        const uint32_t lod = peek_or<uint32_t>(e, 0x1C, 0);
        if ((lod & 0x003C0000) && !(lod & 0x00040000)) continue;   // a farther detail level
        uint8_t* in = peek_or<uint8_t*>(insts, static_cast<std::ptrdiff_t>(i * 8), nullptr);
        if (!in) continue;
        const int model = static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF));
        Box b;
        float m[16];
        if (model < 0 || !model_box(tp, model, &b) || !peek(in, 0x20, &m)) continue;
        // a real transform (some instances' are all zero): unit-ish axes, at the placement's position
        if (dot3(m, m) < 0.25f || dot3(m + 4, m + 4) < 0.25f || std::fabs(m[12] - pos[0]) > 1 || std::fabs(m[14] - pos[2]) > 1) continue;
        float lp[3];
        to_model(m, at, lp);
        if (!in_box(b, lp, 0.4f)) continue;
        const float vol = b.half[0] * b.half[1] * b.half[2];
        if (vol < best) {
            best       = vol;
            out->index = static_cast<int>(i), out->model = model, out->box = b;
            std::memcpy(out->m, m, sizeof m);
        }
    }
    if (out->index < 0) {   // why not: the placements nearest the point
        struct Cand {
            float d;
            size_t i;
        };
        std::vector<Cand> nearest;
        for (size_t i = 0; i < r.count; ++i) {
            float pos[3];
            if (!peek(r.first + i * 0x70, 0x38, &pos)) continue;
            const float dx = pos[0] - at[0], dy = pos[1] - at[1], dz = pos[2] - at[2], d = dx * dx + dy * dy + dz * dz;
            if (d < 60.f * 60.f) nearest.push_back({std::sqrt(d), i});
        }
        std::sort(nearest.begin(), nearest.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
        std::string log;
        for (size_t k = 0; k < nearest.size() && k < 8; ++k) {
            uint8_t* e        = r.first + nearest[k].i * 0x70;
            const int model   = static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF));
            uint8_t* in       = peek_or<uint8_t*>(insts, static_cast<std::ptrdiff_t>(nearest[k].i * 8), nullptr);
            Box b{};
            const bool loaded = model >= 0 && model_box(tp, model, &b);
            char t[200];
            std::snprintf(t, sizeof t, "  #%zu model %d %.1f m away, detail bits %08X, %s, box %.1f x %.1f x %.1f\n", nearest[k].i, model, nearest[k].d,
                          peek_or<uint32_t>(e, 0x1C, 0), in ? "drawn" : "not drawn", loaded ? b.half[0] * 2 : 0.f, loaded ? b.half[1] * 2 : 0.f,
                          loaded ? b.half[2] * 2 : 0.f);
            log += t;
        }
        logf("wm: nothing has (%.1f %.1f %.1f) in its box; the nearest placements:\n%s", at[0], at[1], at[2], log.c_str());
    }
    return out->index >= 0;
}

bool pick_index(uint8_t* tp, int i, Picked* out) {
    const Table r = table(tp, 0xFB78);
    if (i < 0 || static_cast<size_t>(i) >= r.count) return false;
    uint8_t* e  = r.first + static_cast<size_t>(i) * 0x70;
    uint8_t* in = peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF630, nullptr), static_cast<std::ptrdiff_t>(i) * 8, nullptr);
    out->index  = i;
    out->model  = static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF));
    return in && out->model >= 0 && model_box(tp, out->model, &out->box) && peek(in, 0x20, &out->m) && dot3(out->m, out->m) > 0.25f;
}

// Its triangles: the world's inside its box (the ground under it is left out where it reaches past the box).
std::string capture(const Picked& p, Shape* sh, float margin = 0.35f) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int c = 0; c < 8; ++c) {
        float q[3];
        for (int k = 0; k < 3; ++k) {
            q[k] = p.box.centre[k];
            for (int a = 0; a < 3; ++a) q[k] += p.box.axis[a][k] * p.box.half[a] * ((c >> a) & 1 ? 1.f : -1.f);
        }
        float w[3];
        to_world(p.m, q, w);
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], w[k]), hi[k] = std::max(hi[k], w[k]);
    }
    const float g = margin + 0.2f;
    alignas(16) const float box[8] = {lo[0] - g, lo[1] - g, lo[2] - g, 0, hi[0] + g, hi[1] + g, hi[2] + g, 0};
    static uint8_t* tris[2048];
    static uint8_t* verts[2048];
    const int n = editor_world_polys(box, 2048, tris, verts);
    if (n <= 0) return "the world has no collision there (not loaded?)";
    std::map<std::pair<uint8_t*, uint32_t>, uint32_t> index;
    for (int i = 0; i < n; ++i) {
        uint32_t r[4];
        if (!copy_safe(r, tris[i], 16)) continue;
        float local[3][3];
        bool inside = true;
        for (int k = 0; k < 3 && inside; ++k) {
            float w[4];
            if (!copy_safe(w, verts[i] + static_cast<size_t>(r[1 + k]) * 16, 16)) {
                inside = false;
                break;
            }
            to_model(p.m, w, local[k]);
            inside = in_box(p.box, local[k], margin);
        }
        if (!inside) continue;
        uint32_t ids[3];
        for (int k = 0; k < 3; ++k) {
            auto key = std::make_pair(verts[i], r[1 + k]);
            auto it  = index.find(key);
            if (it == index.end()) {
                it = index.emplace(key, static_cast<uint32_t>(sh->v.size() / 3)).first;
                sh->v.insert(sh->v.end(), {local[k][0], local[k][1], local[k][2]});
            }
            ids[k] = it->second;
        }
        sh->tri.insert(sh->tri.end(), {ids[0], ids[1], ids[2], r[0]});
    }
    return "";   // none: it has no collision of its own (a decoration: cars go through it, as through the original)
}

// wm list [metres]: the world objects around the player, their size and how many of their collision triangles
// (testing: which have collision of their own). Done in the world update.
std::atomic<float> g_want_list{0};
void list_frame() {
    const float rad = g_want_list.exchange(0);
    uint8_t* tp     = g_tp.load();
    if (rad <= 0 || !tp) return;
    float pl[3];
    world_player(pl);
    const Table r  = table(tp, 0xFB78);
    uint8_t* insts = peek_or<uint8_t*>(tp, 0xF630, nullptr);
    std::string log;
    int shown = 0;
    for (size_t i = 0; i < r.count && shown < 60; ++i) {
        uint8_t* e = r.first + i * 0x70;
        float pos[3];
        if (!peek(e, 0x38, &pos)) continue;
        const float dx = pos[0] - pl[0], dz = pos[2] - pl[2];
        if (dx * dx + dz * dz > rad * rad) continue;
        const uint32_t lod = peek_or<uint32_t>(e, 0x1C, 0);
        if ((lod & 0x003C0000) && !(lod & 0x00040000)) continue;
        uint8_t* in = peek_or<uint8_t*>(insts, static_cast<std::ptrdiff_t>(i * 8), nullptr);
        Picked p;
        p.index = static_cast<int>(i);
        p.model = static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF));
        if (!in || p.model < 0 || !model_box(tp, p.model, &p.box) || !peek(in, 0x20, &p.m)) continue;
        if (dot3(p.m, p.m) < 0.25f || std::fabs(p.m[12] - pos[0]) > 1 || std::fabs(p.m[14] - pos[2]) > 1) continue;
        Shape sh, sh1, sh3;
        capture(p, &sh);
        capture(p, &sh1, 1.0f);
        capture(p, &sh3, 3.0f);
        char b[200];
        std::snprintf(b, sizeof b, "  #%zu model %d at (%.1f %.1f %.1f): %.1f x %.1f x %.1f m, %zu triangles of its own (%zu with 1 m more, %zu with 3 m)\n", i, p.model, pos[0], pos[1],
                      pos[2], p.box.half[0] * 2, p.box.half[1] * 2, p.box.half[2] * 2, sh.tri.size() / 4, sh1.tri.size() / 4, sh3.tri.size() / 4);
        log += b;
        ++shown;
    }
    logf("wm: world objects within %.0f m:\n%s", rad, log.c_str());
}

void pick_frame() {
    if (!g_want_pick.exchange(false)) return;
    uint8_t* tp = g_tp.load();
    float at[3];
    {
        std::scoped_lock lk{g_pick_mu};
        std::memcpy(at, g_pick_at, sizeof at);
    }
    std::string note, name;
    Picked p;
    if (!tp) note = "The world's models aren't known yet: drive a little";
    else if (const int want = g_pick_index.exchange(-1); want >= 0 ? !pick_index(tp, want, &p) : !pick(tp, at, &p))
        note = "No world object there (point the cursor at it)";
    else {
        const int track = current_track();
        name            = "model:" + std::to_string(track) + ":" + std::to_string(p.model);
        auto have       = shape_of(track, p.model);
        if (!have) {
            Shape sh;
            sh.track = track, sh.model = p.model, sh.box = p.box;
            sh.at[0] = p.m[12], sh.at[1] = p.m[13], sh.at[2] = p.m[14], sh.have_at = true;
            std::string err = capture(p, &sh);
            if (err.empty()) err = write_shape(sh);
            if (!err.empty()) {
                note = "Couldn't copy it: " + err;
                name.clear();
            } else {
                {
                    std::scoped_lock lk{g_shapes_mu};
                    g_shapes[{track, p.model}] = std::make_shared<Shape>(sh);
                }
                logf("wm: copied world model %d (#%d): %zu triangles, box %.1f x %.1f x %.1f m", p.model, p.index, sh.tri.size() / 4, p.box.half[0] * 2,
                     p.box.half[1] * 2, p.box.half[2] * 2);
            }
        }
        if (!name.empty()) pin_model(tp, p.model);
        if (!name.empty()) {
            char b[160];
            auto sh = shape_of(track, p.model);
            std::snprintf(b, sizeof b, "Copied world object %d (%.0f x %.0f x %.0f m%s): A puts it down", p.model, p.box.half[0] * 2, p.box.half[1] * 2,
                          p.box.half[2] * 2, sh && sh->tri.empty() ? ", no collision of its own" : "");
            note = b;
        }
    }
    logf("wm: pick at (%.1f %.1f %.1f): %s", at[0], at[1], at[2], note.c_str());
    std::scoped_lock lk{g_pick_mu};
    g_picked    = name;
    g_pick_note = note;
}

} // namespace

bool worldmodels_install() {
    FH2Hook* h = g_api->hook_function(g_mod, "a collision placement streamed in (EventLab's world models)", reinterpret_cast<void*>(g_base + kMakeCollisionInstance),
                                      reinterpret_cast<void*>(&d_make_coll), reinterpret_cast<void**>(&o_make_coll));
    const bool ok = h && g_api->enable_hooks(g_mod, h);
    if (!ok) logf("wm: the collision placements' maker can't be hooked; no world models");
    FH2Hook* u = g_api->hook_function(g_mod, "the track's view update (EventLab's world models)", reinterpret_cast<void*>(g_base + 0x1359CD0),
                                      reinterpret_cast<void*>(&d_tp_update), reinterpret_cast<void**>(&o_tp_update));
    if (!u || !g_api->enable_hooks(g_mod, u)) logf("wm: the streaming update can't be hooked; copies far from their originals are drawn only once seen");
    // TrackPresentation11's vtable (0x2EC30C0), slot 81: the zone unload
    void** slot = reinterpret_cast<void**>(g_base + 0x2EC30C0 + 81 * 8);
    if (*slot != reinterpret_cast<void*>(g_base + 0x137BB40)) logf("wm: the zone unload's slot isn't the game's (%p): left alone", *slot);
    else if (FH2Hook* z = g_api->hook_pointer(g_mod, "a zone's unload (EventLab: one never loaded is skipped)", slot, reinterpret_cast<void*>(&d_unload_zone),
                                               reinterpret_cast<void**>(&o_unload_zone));
             !z || !g_api->enable_hooks(g_mod, z))
        logf("wm: the zone unload can't be hooked");
    return ok;
}

int worldmodels_polys(const float* box, int max, uint8_t** tris, uint8_t** verts, int n, void*) {
    const std::shared_ptr<const Built> b = std::atomic_load(&g_built);
    if (!b) return n;
    for (const Built::Copy& c : b->copies) {
        if (box[0] > c.hi[0] || box[4] < c.lo[0] || box[1] > c.hi[1] || box[5] < c.lo[1] || box[2] > c.hi[2] || box[6] < c.lo[2]) continue;
        uint8_t* vs = reinterpret_cast<uint8_t*>(const_cast<float*>(b->verts[c.v0].data()));
        for (size_t t = c.t0; t < c.t1 && n < max; ++t) {
            const auto& tb = b->tri_box[t];
            if (box[0] > tb[3] || box[4] < tb[0] || box[1] > tb[4] || box[5] < tb[1] || box[2] > tb[5] || box[6] < tb[2]) continue;
            tris[n]  = reinterpret_cast<uint8_t*>(const_cast<Rec*>(&b->recs[t]));
            verts[n] = vs;
            ++n;
        }
    }
    return n;
}

void worldmodels_world_frame() {
    pick_frame();
    list_frame();
    static int tick = 0;
    if (++tick % 10 == 0) rebuild_if_changed();
}

void worldmodels_pick_at(const float at[3]) {
    {
        std::scoped_lock lk{g_pick_mu};
        std::memcpy(g_pick_at, at, sizeof g_pick_at);
        g_picked.clear();
        g_pick_note.clear();
    }
    g_want_pick = true;
}
bool worldmodels_take_pick(std::string* name, std::string* note) {
    std::scoped_lock lk{g_pick_mu};
    if (g_pick_note.empty()) return false;
    *name = g_picked;
    *note = g_pick_note;
    g_picked.clear();
    g_pick_note.clear();
    return true;
}

std::vector<std::string> worldmodels_names() {
    std::vector<std::string> out;
    const int track = current_track();
    std::scoped_lock lk{g_shapes_mu};
    load_shapes();
    for (const auto& [key, sh] : g_shapes)
        if (key.first == track) out.push_back("model:" + std::to_string(key.first) + ":" + std::to_string(key.second));
    return out;
}

std::vector<std::pair<std::string, std::string>> worldmodels_catalog() {
    std::vector<std::pair<std::string, std::string>> out;
    if (current_track() != 542) return out;
    std::scoped_lock lk{g_catalog_mu};
    load_catalog();
    for (const auto& [n, m] : g_catalog) out.push_back({"model:542:" + std::to_string(n), m.tab});
    return out;
}
std::string worldmodels_tab(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return "";
    const CatalogModel* c = catalog_of(track, model);
    return c ? c->tab : "";
}
std::string worldmodels_display(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return "";
    const CatalogModel* c = catalog_of(track, model);
    return c ? c->name : "";
}

int worldmodels_model_of(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return -1;
    return track == current_track() ? model : -1;
}

bool worldmodels_extent(const std::string& name, float half[3], float centre[3]) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return false;
    auto sh = shape_of(track, model);
    if (!sh) return false;
    if (half && centre)
        for (int k = 0; k < 3; ++k) half[k] = sh->box.half[k], centre[k] = sh->box.centre[k];
    return true;
}

float worldmodels_radius(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return 0;
    auto sh = shape_of(track, model);
    if (!sh) return 0;
    return std::max({sh->box.half[0], sh->box.half[2], 0.5f});
}

// Spawning a copy (held or placed) of a model that isn't loaded draws nothing, for good: so it waits, and the model
// is asked for from its original's zone (the library's models are mostly far from the player).
bool worldmodels_ready(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return true;
    uint8_t* tp = g_tp.load();
    if (!tp || track != current_track()) return false;
    if (model_loaded(tp, model)) return true;
    if (!zone_loading(model)) {
        if (const int zone = listed_zone(model); zone >= 0) {
            const float none[3] = {};
            want_model(model, none, true, zone);
        } else if (float at[3]; original_at(tp, track, model, at)) {
            want_model(model, at);
        }
    }
    return false;
}

// Any model (a breakable prop's too): loaded and kept loaded, or false while it's being loaded from the zone of the
// nearest place the map uses it (tested: a barrel made at the airport, where no barrel is loaded, drew nothing at any
// height, though its physics was there).
bool worldmodels_model_ready(int model, const float around[3], bool pin) {
    uint8_t* tp = g_tp.load();
    if (!tp || model < 0) return true;   // nothing known: as before
    if (model_ready(tp, model)) {
        if (pin) pin_model(tp, model);
        return true;
    }
    if (zone_loading(model)) return false;
    {
        std::scoped_lock lk{g_zl_mu};
        if (std::find(g_zl_asked.begin(), g_zl_asked.end(), model) != g_zl_asked.end()) return true;   // tried: as it is
    }
    {
        std::scoped_lock lk{g_zl_mu};
        if (std::find(g_zl_asked.begin(), g_zl_asked.end(), model) != g_zl_asked.end()) return true;
    }
    if (const int zone = listed_zone(model); zone >= 0) {
        const float none[3] = {};
        want_model(model, none, pin, zone);
        return false;
    }
    const Table r = table(tp, 0xFB78);
    float best = 1e30f, at[3] = {};
    int uses = 0, zero = 0;
    for (size_t i = 0; i < r.count; ++i) {
        uint8_t* e = r.first + i * 0x70;
        if (static_cast<int>(peek_or<uint32_t>(e, 0x10, 0xFFFFFFFF)) != model) continue;
        ++uses;
        float pos[3];
        if (!peek(e, 0x38, &pos)) continue;
        if (std::fabs(pos[0]) < 1 && std::fabs(pos[2]) < 1) {   // no position of its own here
            if (zero++ < 2) {
                float w[16];
                std::string row;
                for (int k = 0; k < 16 && peek(e, k * 4, &w[k]); ++k) row += " " + std::to_string(w[k]);
                char b[64];
                std::snprintf(b, sizeof b, "wm: model %d placement %zu at 0,0:", model, i);
                logf("%s%s", b, row.c_str());
            }
            continue;
        }
        const float d = (pos[0] - around[0]) * (pos[0] - around[0]) + (pos[2] - around[2]) * (pos[2] - around[2]);
        if (d < best) best = d, std::memcpy(at, pos, sizeof at);
    }
    if (best > 1e29f) {   // the map doesn't place it anywhere: nothing to load it from
        logf("wm: model %d: %d placements, %d of them at 0,0; nowhere to load it from", model, uses, zero);
        std::scoped_lock lk{g_zl_mu};
        g_zl_asked.push_back(model);   // once
        return true;
    }
    want_model(model, at, pin);
    return false;
}

bool worldmodels_model_in(int model) {
    uint8_t* tp = g_tp.load();
    return tp && model >= 0 && model_ready(tp, model);
}

bool worldmodels_loaded(const std::string& name) {
    const int model = worldmodels_model_of(name);
    uint8_t* tp     = g_tp.load();
    return model >= 0 && tp && model_loaded(tp, model);
}

std::string worldmodels_command(const std::string& args) {
    uint8_t* tp = g_tp.load();
    if (!tp) return "no track presentation yet (drive a little: it's learnt as the world streams in)";
    char b[256];
    const Table r = table(tp, 0xFB78), c = table(tp, 0xFB90);
    std::snprintf(b, sizeof b, "track %d, presentation %p: %zu render placements, %zu collision placements", current_track(), static_cast<void*>(tp), r.count,
                  c.count);
    std::string log = b;
    if (args.rfind("put ", 0) == 0) {   // wm put <name> x y z [yaw]: a copy at a point (testing)
        char name[64] = {};
        float at[3] = {}, yaw = 0;
        if (std::sscanf(args.c_str() + 4, "%63s %f %f %f %f", name, &at[0], &at[1], &at[2], &yaw) < 4) return "wm put <name> x y z [yaw]";
        return log + (world_place_at(name, at, yaw) ? "; put down" : "; couldn't put it down");
    }
    if (args.rfind("res ", 0) == 0) {   // wm res <model>: its resource's state (testing the load on its own)
        const int m  = std::atoi(args.c_str() + 4);
        uint8_t* res = peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF618, nullptr), static_cast<std::ptrdiff_t>(m) * 8, nullptr);
        if (!res) return log + "; no such model";
        uint8_t* r1 = peek_or<uint8_t*>(res, 0x50, nullptr);
        uint8_t* r2 = peek_or<uint8_t*>(res, 0x90, nullptr);
        std::snprintf(b, sizeof b, "\nmodel %d res %p: +8 %p +10 %u +11 %u +12 %u +22 %u; +50 %p (state %u %u) +90 %p (state %u %u); ready %d", m,
                      static_cast<void*>(res), static_cast<void*>(peek_or<uint8_t*>(res, 8, nullptr)), peek_or<uint8_t>(res, 0x10, 0), peek_or<uint8_t>(res, 0x11, 0),
                      peek_or<uint16_t>(res, 0x12, 0), peek_or<uint8_t>(res, 0x22, 0), static_cast<void*>(r1), peek_or<uint8_t>(r1, 0x34, 255),
                      peek_or<uint8_t>(r1, 0x35, 255), static_cast<void*>(r2), peek_or<uint8_t>(r2, 0x34, 255), peek_or<uint8_t>(r2, 0x35, 255),
                      model_ready(tp, m) ? 1 : 0);
        log += b;
        for (uint8_t* rr : {r1, r2}) {
            if (!rr) continue;
            ResNames rn{rr, {}, {}};
            const bool ok = call_guarded(res_names, &rn);
            log += "\n  " + (ok ? rn.name + " (" + rn.source + ")" : std::string("(its names faulted)"));
        }
        uint8_t* bits = peek_or<uint8_t*>(tp, 0xF738, nullptr);
        std::snprintf(b, sizeof b, "\nqueued bit %d; deque count %zu", bits ? (bits[m >> 3] & (0x80 >> (m & 7))) != 0 : -1, peek_or<size_t>(tp, 0xF698 + 0x20, 0));
        log += b;
        return log;
    }
    if (args.rfind("objs", 0) == 0) {   // wm objs [metres]: the world's collidable objects near the player (testing)
        const float rad = args.size() > 5 ? static_cast<float>(std::atof(args.c_str() + 5)) : 25.f;
        uint8_t* mgr    = world_mgr();
        uint8_t* first  = peek_or<uint8_t*>(mgr, 0x290, nullptr);
        uint8_t* last   = peek_or<uint8_t*>(mgr, 0x298, nullptr);
        float pl[3];
        world_player(pl);
        int shown = 0;
        for (uint8_t** s = reinterpret_cast<uint8_t**>(first); first && s < reinterpret_cast<uint8_t**>(last) && shown < 30; ++s) {
            uint8_t* o = peek_or<uint8_t*>(s, 0, nullptr);
            float pos[4];
            if (!o || !peek(o, 0xA0, &pos)) continue;
            if (std::fabs(pos[0] - pl[0]) > rad || std::fabs(pos[2] - pl[2]) > rad) continue;
            std::snprintf(b, sizeof b, "\nslot %d def %08X state %d pos (%.1f %.1f %.1f) +B8 %08X +BC %d |", peek_or<int>(o, 0x128, -1),
                          peek_or<uint32_t>(o, 0x124, 0), peek_or<int>(o, 0x148, -1), pos[0], pos[1], pos[2], peek_or<uint32_t>(o, 0xB8, 0),
                          peek_or<int>(o, 0xBC, -1));
            log += b;
            for (int k = 0x50; k < 0xA0; k += 4) {
                std::snprintf(b, sizeof b, " %.2f", peek_or<float>(o, k, 0));
                log += b;
            }
            ++shown;
        }
        return log;
    }
    if (args.rfind("copy ", 0) == 0) {
        g_pick_index = std::atoi(args.c_str() + 5);
        g_want_pick  = true;
        return log + "; copying that placement (see platform.log)";
    }
    if (args.rfind("list", 0) == 0) {
        g_want_list = args.size() > 5 ? static_cast<float>(std::atof(args.c_str() + 5)) : 40.f;
        return log + "; the list goes to platform.log";
    }
    if (args.rfind("pick", 0) == 0) {   // wm pick: the object at the player's car (testing)
        float at[3];
        world_player(at);
        if (args.size() > 5) std::sscanf(args.c_str() + 5, "%f %f %f", &at[0], &at[1], &at[2]);
        worldmodels_pick_at(at);
        return log + "; picking at the point given (see platform.log)";
    }
    {   // the copies' models: asked for (+0x08), loaded (vf3), kept (+0x11); the zone loads waiting
        std::vector<std::string> names;
        {
            std::scoped_lock lk{g_layout_mu};
            for (const Prop& p : g_layout)
                if (p.name.rfind("model:", 0) == 0 && std::find(names.begin(), names.end(), p.name) == names.end()) names.push_back(p.name);
        }
        for (const std::string& n : names) {
            const int m  = worldmodels_model_of(n);
            uint8_t* res = m >= 0 ? peek_or<uint8_t*>(peek_or<uint8_t*>(tp, 0xF618, nullptr), m * 8, nullptr) : nullptr;
            std::snprintf(b, sizeof b, "; %s: %s%s%s", n.c_str(), peek_or<void*>(res, 8, nullptr) ? "asked" : "not asked",
                          m >= 0 && model_ready(tp, m) ? ", loaded" : "", peek_or<uint8_t>(res, 0x11, 0) ? ", kept" : "");
            log += b;
        }
        std::scoped_lock lk{g_zl_mu};
        for (const ZoneLoad& z : g_zl) {
            std::snprintf(b, sizeof b, "; zone load: model %d zone %d state %d", z.model, z.zone, z.state);
            log += b;
        }
    }
    const std::shared_ptr<const Built> bl = std::atomic_load(&g_built);
    std::snprintf(b, sizeof b, "; %zu copies collide (%zu triangles)", bl ? bl->copies.size() : 0, bl ? bl->recs.size() : 0);
    return log + b;
}

} // namespace el
