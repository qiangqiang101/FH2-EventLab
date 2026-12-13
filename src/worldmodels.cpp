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
#include "packs.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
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
        tracef("wm: track presentation %p", static_cast<void*>(tp));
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
    tracef("wm: world model %d kept loaded (%d textures)", model, n);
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
    int direct_tries  = 0;       // (on a map whose zone loads don't take, Storm Island's: tried again every 5 s)
    DWORD direct_at   = 0;
};
// Zone loads (0x1330100) only take on the mainland: on Storm Island the zone asked for never came in (tested
// 2026-12-09; the game's wanted-zones list at tp+0x192D8 stayed empty). There a model's only loaded on its own, and its
// package's index isn't always there when it's first asked for (the same models were "in none of the track's packages"
// one session and in package 0 the next): so it's asked for again, every 5 s for two minutes.
bool zones_load() { return current_track() == 542; }
constexpr int kDirectTries = 24;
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
void piece_info(uint8_t* info, int model);   // below: an add-on piece's slot record

// Storm Island names models for many props (their breakable definitions do: the Postbox's 164, the Apple Trees' 203,
// most road signs, the Bus Shelter) that none of its packages has: the island itself never draws those. They're loaded
// from the mainland's files (fh2-mods\EventLab\island_models\Test03out.NNNNN.modelbin, the mainland's file of the same
// mesh by the island's number; tools/prop_pictures island_models), put in game:\Media\tracks\Test03\patch_bin\ at the
// game's start and read for a model whose resource has +0x10 set, as the Hot Wheels pieces are; with the textures
// their materials name (g_island_tex) where the island has them.
// Textures the island has no pictures of can't be added (tested 2026-12-09): a track texture is only ever an entry of
// one of the track's archives (0x1391040: "<*>N" of the package), and Azimuth mounts the island as a content package
// (H:\media\tracks\test03\geochunkN.minizip) the override folder doesn't reach: a replaced ChunkMap3.dat was read
// (it's game:\), its archive wasn't, and a bigger one crashed Azimuth at start. The 32 borrowed props that need such
// textures drew black, so they're left out of the island's library (library_hidden_549.txt).
std::set<int> g_island_loose;
std::map<int, std::vector<uint32_t>> g_island_tex;   // the textures each loose file's materials name (their hashes)
bool island_loose(int m) { return current_track() == 549 && g_island_loose.count(m) > 0; }
std::atomic<int> g_swap_model{-1};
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
    // (testing, "wm swap <model>") that model read from its loose file instead of its package: a model resource whose
    // +0x10 is set is read from game:\Media\tracks\Anthem\patch_bin\Anthemout.NNNNN.modelbin (0x1333410's other branch,
    // so mediaoverride\tracks\anthem\patch_bin supplies it). Loaded that way it's the same resource and drawn the same
    // (tested: FH2's own Temporary Road, and an FH3 Hot Wheels loop made by tools/hw_convert)
    const bool loose = m == g_swap_model.load() || (current_track() == 542 && packs_piece(m)) || island_loose(m);   // an add-on piece (packs.cpp), an island one
    if (loose) poke<uint8_t>(res, 0x10, 1);
    int e = reinterpret_cast<int (*)(uint8_t*, int)>(g_base + 0x1330940)(tp, m | 0x4000000);
    if (loose && (e < 0 || e >= 256)) e = 0;   // a slot no package has: its loose file needs none
    // Storm Island lists many props' models (the breakables' definitions name them: the Prickly Pear's 875) that none of
    // its packages has: the island draws its own with a twin, another number with the same record (its bounds, the
    // first 0x50 bytes; 875's is 2207, keys 0x0400089F in GeoChunk0) that is in a package. The model's read from its
    // twin's file (the resource, its record and its textures stay its own).
    int from = m;
    if (!loose && (e < 0 || e >= 256)) {
        const size_t n = static_cast<size_t>(end - tbl) / 8;
        uint8_t mine[0x50];
        if (peek(infos + static_cast<std::ptrdiff_t>(m) * 0x90, 0, &mine))
            for (size_t t = 0; t < n; ++t) {
                if (static_cast<int>(t) == m) continue;
                uint8_t other[0x50];
                if (!peek(infos + static_cast<std::ptrdiff_t>(t) * 0x90, 0, &other) || std::memcmp(mine, other, sizeof mine) != 0) continue;
                const int te = reinterpret_cast<int (*)(uint8_t*, int)>(g_base + 0x1330940)(tp, static_cast<int>(t) | 0x4000000);
                if (te < 0 || te >= 256) continue;
                e = te, from = static_cast<int>(t);
                logf("wm: world model %d is in none of the track's packages: read from its twin %d (package %d)", m, from, e);
                break;
            }
    }
    if (e < 0 || e >= 256) {
        logf("wm: world model %d is in none of the track's packages: it can't be loaded on its own", m);
        return;
    }
    if (loose && current_track() == 542 && packs_piece(m)) piece_info(infos + static_cast<std::ptrdiff_t>(m) * 0x90, m);
    MsString name;
    int mm = from, k = -1, ee = e;
    void* src = reinterpret_cast<void* (*)(uint8_t*, int*, int*, MsString*, int, int*, int)>(g_base + 0x1333410)(tp, &mm, &k, &name, e, &ee, 4);
    if (loose) tracef("wm: model %d read from \"%s\" (entry %d, source %p)", m, name.c_str(), k, src);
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
    // an add-on piece: the textures its pack gives pictures of its own too (packs_textures), whichever piece comes
    // first. Each is a slot of the track's texture table no other model lists, its picture an entry the pack added to
    // a package (GeoChunk5, found by the slot's id as the game finds any texture's parts: 0x1331BE0), one part, one
    // size, uncompressed: its record (tp+0xFB60 + slot * 0x38: hash, ?, width | height << 16, levels << 16 | ?, size,
    // format, then a word a part, its levels in the top 4 bits) and its object's part count (+9) made to say so first.
    std::vector<std::pair<uint32_t, int>> list;   // slot, package (-1: the model's); the pack's first (a slot the
                                                  // model lists too is asked for once, the first time)
    const bool pack_piece = loose && current_track() == 542 && packs_piece(m);
    if (pack_piece && texs && hashes) {
        uint8_t* tend   = peek_or<uint8_t*>(tp, 0xF798, nullptr);
        const size_t nt = tend > texs ? static_cast<size_t>(tend - texs) / 8 : 0;
        for (const PackTexture& pt : packs_textures()) {
            if (pt.slot < 0 || static_cast<size_t>(pt.slot) >= nt) continue;
            uint8_t* rec = hashes + static_cast<std::ptrdiff_t>(pt.slot) * 0x38;
            if (peek_or<uint32_t>(rec, 0, 0) != pt.hash) {
                logf("wm: pack texture %08X isn't texture %d here (%08X): left out", pt.hash, pt.slot, peek_or<uint32_t>(rec, 0, 0));
                continue;
            }
            uint8_t* tex = peek_or<uint8_t*>(texs, static_cast<std::ptrdiff_t>(pt.slot) * 8, nullptr);
            if (!tex) continue;
            if (peek_or<uint32_t>(rec, 0x18, 0) != 0x10000000u) {   // its record, once
                uint32_t r[14] = {};
                peek(rec, 0, &r);
                r[2] = static_cast<uint32_t>(pt.width) | static_cast<uint32_t>(pt.height) << 16;
                r[3] = (1u << 16) | (r[3] & 0xFFFF);
                r[4] = static_cast<uint32_t>(pt.width * pt.height * 4);
                // the format word: the file header's bytes +0x4F, +0x50, +0x51 (as the game's own records have them): AD,
                // uncompressed R G B A in 8 x 8 tiles, and 01, as the pack's files (and the UI's pictures, pictures.cpp)
                r[5] = 0x1AD;
                r[6] = 0x10000000u;
                for (int k = 7; k < 14; ++k) r[k] = 0;
                poke(rec, 0, r);
                poke<uint8_t>(tex, 9, 1);
                poke<uint8_t>(tex, 0xA, 0);
                // the object keeps its own copy of the record's part words (+0x30: one a part)
                for (int k = 0; k < 8; ++k) poke<uint32_t>(tex, 0x30 + 4 * k, r[6 + k]);
                tracef("wm: texture %d (%08X) is the pack's (package %d, %d x %d)", pt.slot, pt.hash, pt.package, pt.width, pt.height);
            }
            list.push_back({static_cast<uint32_t>(pt.slot), pt.package});
        }
    }
    if (tb && te && te > tb && te - tb < 256)
        for (uint32_t* t = tb; t < te; ++t) list.push_back({*t, -1});
    // an island model from the mainland's file: the textures its materials name too, found by hash (the island's record
    // of the model can list others: the Umbrella Table's colour is 51BD0199 there, E9056F54 in the file, and the game
    // draws what the file names)
    if (island_loose(m) && hashes)
        if (auto it = g_island_tex.find(m); it != g_island_tex.end()) {
            uint8_t* tend   = peek_or<uint8_t*>(tp, 0xF798, nullptr);
            const size_t nt = texs && tend > texs ? static_cast<size_t>(tend - texs) / 8 : 0;
            for (const uint32_t h : it->second)
                for (size_t t = 0; t < nt; ++t)
                    if (peek_or<uint32_t>(hashes, static_cast<std::ptrdiff_t>(t) * 0x38, 0) == h) {
                        list.push_back({static_cast<uint32_t>(t), -1});
                        break;
                    }
        }
    if (!list.empty() && texs && hashes) {
        alignas(16) uint8_t paths[0x400] = {};   // two cursors, then two 0x104-byte paths
        reinterpret_cast<void (*)(uint8_t*, uint8_t*)>(g_base + 0x13213D0)(paths, tp + 0xAAB0);
        const bool lower = peek_or<uint8_t>(peek_or<uint8_t*>(tp, 8, nullptr), 0x2778, 0) != 0;
        static const char hexd[] = "0123456789abcdef";
        for (const auto& [slot, package] : list) {
            int ti = static_cast<int>(slot & 0xFFFFFF);
            // each texture from the package that has it (its part 0: 0x05000000 | slot << 4), else the model's: Storm
            // Island's added textures are in package 3 while the models that use them come from loose files
            int pe = package;
            if (pe < 0) {
                const int own = reinterpret_cast<int (*)(uint8_t*, int)>(g_base + 0x1330940)(tp, 0x05000000 | (ti << 4));
                pe            = own >= 0 && own < 256 ? own : e;
            }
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
            reinterpret_cast<TexFn>(xvt[0x28 / 8])(tex, tp + 0xFCA4, 0, 0, tp + (which ? 0xAB08 : 0xAB00), paths + 0x10 + which * 0x104, pe, pe, &ti,
                                                   mip, mip, tp, &tz, 4, 3);
            poke<uint8_t>(tex, 0xB, 0);
            ++asked;
        }
    }
    tracef("wm: world model %d asked for on its own (package %d, %d textures asked for)", m, e, asked);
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
        if (z.state == 0 && (!z.tried_direct || (!zones_load() && z.direct_tries < kDirectTries && now - z.direct_at > 5000))) {
            z.tried_direct = true;
            ++z.direct_tries, z.direct_at = now;
            DirectLoad dl{tp, z.model};
            if (!call_guarded(direct_load, &dl)) logf("wm: world model %d: loading it on its own faulted", z.model);
            if (dl.result > 0) z.state = 1, z.since = now, z.zone = -1;
            else if (!zones_load() && z.direct_tries >= kDirectTries) {
                logf("wm: world model %d couldn't be loaded on its own here after %d tries", z.model, z.direct_tries);
                done = true;
            }
        }
        if (z.state == 0 && !done && zones_load() && active < 3 && settled) {
            void* pvs = peek_or<void*>(tp, 0xF7E0, nullptr);
            z.zone    = z.given >= 0 ? z.given : pvs ? reinterpret_cast<int (*)(void*, float, float)>(g_base + 0x1889D20)(pvs, z.at[0], z.at[2]) : -1;
            if (z.zone < 0) {
                logf("wm: world model %d: no zone at its original (%.0f, %.0f)", z.model, z.at[0], z.at[2]);
                done = true;
            } else {
                reinterpret_cast<void (*)(uint8_t*, int)>(g_base + 0x1330100)(tp, z.zone);
                z.state = 1, z.since = now;
                tracef("wm: loading world model %d (its original's zone %d)", z.model, z.zone);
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
// files: their placements, or a template bundling the model), one list per map, since a model's number is the map's
// own: fh2-mods\EventLab\model_zones.tsv the mainland's, model_zones_549.tsv Storm Island's. (The mainland's list used
// on the island asked for mainland zone numbers there: the island's props never loaded, and the game crashed.) Many
// models' one placement is a template's, with no position (0, 0), placed by the game's procedural templates: only the
// zones know. A map with no list: the models are loaded from their placements in the map's own table.
std::mutex g_model_zone_mu;
std::map<int, std::map<int, int>> g_model_zone;   // by track
int listed_zone(int model) {
    const int track = current_track();
    if (track <= 0) return -1;
    std::scoped_lock lk{g_model_zone_mu};
    auto [list, fresh] = g_model_zone.try_emplace(track);
    if (fresh) {
        const std::string file = track == 542 ? "model_zones.tsv" : "model_zones_" + std::to_string(track) + ".tsv";
        if (FILE* f = std::fopen((eventlab_folder("") + "\\" + file).c_str(), "rb")) {
            int m, z;
            char kind[32];
            while (std::fscanf(f, "%d %d %31s", &m, &z, kind) == 3) list->second[m] = z;
            std::fclose(f);
        }
        logf("wm: track %d: %zu models' zones (%s)", track, list->second.size(), file.c_str());
    }
    auto it = list->second.find(model);
    return it == list->second.end() ? -1 : it->second;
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
    bool solid = false;            // a thin slab made a block (read_shape)
    bool keep_edges = false;       // "keep_edges": true: no thin edges left out (a Hot Wheels loop's steep track is all
                                   // short steep triangles, which the plank-edge rule below took for edges)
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
    sh->keep_edges = s.find("\"keep_edges\": true") != std::string::npos;
    if (numbers_after(s, "verts", &a))
        for (double x : a) sh->v.push_back(static_cast<float>(x));
    if (numbers_after(s, "tris", &a))
        for (double x : a) sh->tri.push_back(static_cast<uint32_t>(static_cast<int64_t>(x)));
    sh->v.resize(sh->v.size() / 3 * 3);
    sh->tri.resize(sh->tri.size() / 4 * 4);
    for (size_t i = 0; i < sh->tri.size(); i += 4)
        if (sh->tri[i] * 3 >= sh->v.size() || sh->tri[i + 1] * 3 >= sh->v.size() || sh->tri[i + 2] * 3 >= sh->v.size()) return nullptr;
    // The library's shapes were made from the drawn mesh with its shadow copy: every triangle twice (a Temporary Road's
    // top added up to twice its area). A collision query only takes so many triangles, so the copies are dropped: the same
    // three corners (to the millimetre) in the same turning order (its facing kept)
    {
        std::map<std::array<int32_t, 9>, int> seen;
        std::vector<uint32_t> kept;
        kept.reserve(sh->tri.size());
        for (size_t i = 0; i < sh->tri.size(); i += 4) {
            std::array<std::array<int32_t, 3>, 3> c;
            for (int k = 0; k < 3; ++k)
                for (int a = 0; a < 3; ++a) c[k][a] = static_cast<int32_t>(std::lround(sh->v[sh->tri[i + k] * 3 + a] * 1000.f));
            const int first = static_cast<int>(std::min_element(c.begin(), c.end()) - c.begin());   // the same start, turning kept
            std::array<int32_t, 9> key;
            for (int k = 0; k < 3; ++k)
                for (int a = 0; a < 3; ++a) key[k * 3 + a] = c[(first + k) % 3][a];
            if (seen.emplace(key, 1).second) kept.insert(kept.end(), sh->tri.begin() + static_cast<std::ptrdiff_t>(i), sh->tri.begin() + static_cast<std::ptrdiff_t>(i) + 4);
        }
        sh->tri.swap(kept);
    }
    // A thin slab (a Temporary Road is 8 cm thick) collides as a solid block with its top, 1 m deep: landing on one
    // from a jump, the car sank deeper than its thickness in a step and the game pushed it out of the bottom (tested
    // from the fall records: the car under a ramp slab's surface, then on the ground). 12 triangles, not its 76.
    if (!sh->keep_edges && !sh->v.empty()) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i < sh->v.size(); i += 3)
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], sh->v[i + a]), hi[a] = std::max(hi[a], sh->v[i + a]);
        if (hi[1] - lo[1] < 0.3f && hi[0] - lo[0] > 1.f && hi[2] - lo[2] > 1.f) {
            const uint32_t surf = sh->tri.empty() ? 8 : sh->tri[3];
            const float y0 = hi[1] - 1.f;
            sh->v = {lo[0], y0, lo[2], hi[0], y0, lo[2], hi[0], y0, hi[2], lo[0], y0, hi[2],
                     lo[0], hi[1], lo[2], hi[0], hi[1], lo[2], hi[0], hi[1], hi[2], lo[0], hi[1], hi[2]};
            // faces turning so (b-a) x (c-a) points out: top up, bottom down, the sides out
            static const uint32_t f[12][3] = {{4, 7, 6}, {4, 6, 5}, {0, 1, 2}, {0, 2, 3}, {0, 4, 5}, {0, 5, 1},
                                              {2, 6, 7}, {2, 7, 3}, {3, 7, 4}, {3, 4, 0}, {1, 5, 6}, {1, 6, 2}};
            sh->tri.clear();
            for (const auto& t : f) sh->tri.insert(sh->tri.end(), {t[0], t[1], t[2], surf});
            sh->solid = true;
        }
    }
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
    // the add-on pieces (packs.cpp): no original anywhere, loaded on their own from their loose files
    for (const PackPiece& p : packs_pieces()) {
        CatalogModel m;
        m.model     = p.slot;
        m.tab       = p.tab;
        m.name      = p.name;
        g_catalog[m.model] = m;
    }
    logf("wm: %zu world models in the library's catalog", g_catalog.size());
}
const CatalogModel* catalog_of(int track, int model) {
    if (track != 542) return nullptr;
    std::scoped_lock lk{g_catalog_mu};
    load_catalog();
    auto it = g_catalog.find(model);
    return it == g_catalog.end() ? nullptr : &it->second;
}

// A barrier (the library's WALLS & FENCES: crowd fences, railings, steel barriers, gates) collides as one solid block:
// its shape is its drawn mesh, hundreds to thousands of thin tubes, feet and banner edges facing every way, which a
// car touched dozens of at once: it bounced up and down on the feet, and slipped between the one-sided slivers (out
// the other side, or under the map). A block of its size, at least 30 cm thick (railings are 4 cm: a car went
// through in one step), as the game's own barriers are: 12 triangles. Only barrier-sized ones (under 3.5 m tall, one
// side under 1.5 m); walls and gates that are buildings keep their shapes.
std::shared_ptr<const Shape> barrier_block(std::shared_ptr<const Shape> sh, const std::string& tab) {
    if (!sh || sh->solid || tab != "WALLS & FENCES" || sh->v.empty() || sh->tri.size() / 4 <= 12) return sh;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < sh->v.size(); i += 3)
        for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], sh->v[i + a]), hi[a] = std::max(hi[a], sh->v[i + a]);
    const float dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
    if (dy < 0.3f || dy > 3.5f || std::min(dx, dz) > 1.5f || std::max(dx, dz) < 0.5f) return sh;
    for (int a : {0, 2})   // thin side: 30 cm at least, about its middle
        if (hi[a] - lo[a] < 0.3f) {
            const float m = (hi[a] + lo[a]) * 0.5f;
            lo[a] = m - 0.15f, hi[a] = m + 0.15f;
        }
    auto b         = std::make_shared<Shape>(*sh);
    const uint32_t surf = sh->tri[3];
    b->v = {lo[0], lo[1], lo[2], hi[0], lo[1], lo[2], hi[0], lo[1], hi[2], lo[0], lo[1], hi[2],
            lo[0], hi[1], lo[2], hi[0], hi[1], lo[2], hi[0], hi[1], hi[2], lo[0], hi[1], hi[2]};
    // faces turning so (b-a) x (c-a) points out (as read_shape's slab)
    static const uint32_t f[12][3] = {{4, 7, 6}, {4, 6, 5}, {0, 1, 2}, {0, 2, 3}, {0, 4, 5}, {0, 5, 1},
                                      {2, 6, 7}, {2, 7, 3}, {3, 7, 4}, {3, 4, 0}, {1, 5, 6}, {1, 6, 2}};
    b->tri.clear();
    for (const auto& t : f) b->tri.insert(b->tri.end(), {t[0], t[1], t[2], surf});
    b->solid = true;
    tracef("wm: model %d (a barrier, %zu triangles) collides as a block %.2f x %.2f x %.2f m", sh->model, sh->tri.size() / 4, hi[0] - lo[0], dy, hi[2] - lo[2]);
    return b;
}

std::shared_ptr<const Shape> shape_of(int track, int model) {
    const CatalogModel* cm = catalog_of(track, model);   // (its tab; before the shapes' lock)
    const std::string tab  = cm ? cm->tab : std::string();
    std::scoped_lock lk{g_shapes_mu};
    load_shapes();
    auto it = g_shapes.find({track, model});
    if (it != g_shapes.end()) {
        if (it->second && !it->second->solid && !tab.empty()) it->second = barrier_block(it->second, tab);   // (a copied one, read with the rest)
        return it->second;
    }
    // a catalog model's, read now (and kept, found or not); an add-on piece's from its pack
    const PackPiece* pp = track == 542 ? packs_piece(model) : nullptr;
    auto sh = barrier_block(read_shape(pp ? pp->shape : eventlab_folder("worldmodels") + "\\" + std::to_string(track) + "-" + std::to_string(model) + ".json"), tab);
    g_shapes[{track, model}] = sh;
    return sh;
}
void piece_info(uint8_t* info, int m) {
    if (auto sh = shape_of(542, m)) {
        // An add-on piece's slot keeps the record of the model it was (tp+0xFBA8 + m*0x90): its box, the centre at
        // +0x30 and half sizes at +0x40 (in the record's own axis order: z, y, x, as the Temporary Road's has them
        // against its shape), and its four detail levels' model numbers at +0x6C..+0x78. A slot's were a 2 cm box and
        // model 19 for every level: the game took the 100 m piece for a small thing and switched to model 19 (not
        // loaded: nothing drawn) a short way off. Its own box, and itself at every level.
        const float centre[3] = {sh->box.centre[2], sh->box.centre[1], sh->box.centre[0]};
        const float half[3]   = {sh->box.half[2], sh->box.half[1], sh->box.half[0]};
        poke(info, 0x30, centre);
        poke(info, 0x40, half);
        for (int l = 0; l < 4; ++l) poke<int32_t>(info, 0x6C + 4 * l, m);
        tracef("wm: piece %d: its box (%.1f x %.1f x %.1f m) and every detail level its own", m, half[2] * 2, half[1] * 2, half[0] * 2);
    }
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
std::atomic<bool> g_no_walls{false};   // a Hot Wheels piece is in the world: the invisible walls let through
// A collision vertex's 4th float: the game's are NaNs with something packed in their low bits (0x7FBFB81B, 0x7F80001C;
// the physics' own per-vertex data); ours was 1.0, read as that. (testing: Collision VertexW in EventLab.ini, hex bits)
float vertex_w() {
    static const uint32_t bits = static_cast<uint32_t>(std::strtoul(ini_string("Collision", "VertexW", "7FC00000").c_str(), nullptr, 16));
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
struct Built {
    struct Copy {
        float lo[3], hi[3];
        size_t t0, t1;     // its records
        size_t v0;         // its vertices (vec4) start
        // a big shape (a Hot Wheels loop has 55000 triangles) has its records sorted into a flat grid (x, z) by their
        // middles: a query reads the cells its box, grown by the biggest triangle there, meets. Records too big for a
        // cell come last, [big, t1), and are always read. No grid (cells 0): every record is read.
        float gx = 0, gz = 0, cell = 0, reach = 0;
        int nx = 0, nz = 0;
        std::vector<uint32_t> starts;   // nx * nz + 1, offsets from t0
        size_t big = 0;
    };
    std::vector<Copy> copies;
    std::vector<Rec> recs;
    std::vector<std::array<float, 4>> verts;
    std::vector<std::array<float, 6>> tri_box;   // each record's own box
    std::vector<uint8_t> thin;                   // a thin panel's edge: left out of the wheels' ground probes only
};
std::shared_ptr<const Built> g_built;   // std::atomic_load / atomic_store
std::string g_built_sig;

void rot_rows(const float rot[3], float m[16]) {
    float r[3][3];
    rot_matrix(rot, r);
    for (int i = 0; i < 3; ++i) m[i * 4] = r[i][0], m[i * 4 + 1] = r[i][1], m[i * 4 + 2] = r[i][2], m[i * 4 + 3] = 0;
}

// A copy's render instance (TrackRenderModelInstance11, vtable 0x2EC2150; tp+0xF630 by the placement index: the
// render placements, the dynamic ones, then the bound objects' slots) has a bounding sphere the frame's visibility
// pass tests (CTrackPresentation 0x1389830: centre vf16 +0x170, z stored negated, radius vf15 +0x180, sphere against
// the view 0x12515C0). Made from the mesh (a crowd fence's: its middle, 3.83 m), it drops the copy once the camera's
// beside that middle though the rest is in view: the fence by the car went from the picture's corner, its shadow
// stayed (tested: 50 m brought it back). So a copy's sphere is made at least twice its reach and 15 m.
void widen_spheres(uint8_t* tp, const std::vector<Prop>& copies) {
    uint8_t* inst = peek_or<uint8_t*>(tp, 0xF630, nullptr);
    if (!inst) return;
    const size_t base = table(tp, 0xFB78).count + table(tp, 0xFBC0).count;
    for (const Prop& p : copies) {
        if (!p.obj || p.slot < 0 || p.slot >= 0x1000) continue;
        int track = 0, model = -1;
        if (!parse_name(p.name, &track, &model)) continue;
        uint8_t* pl = peek_or<uint8_t*>(tp, 0x38 + p.slot * 8, nullptr);
        if (!pl || static_cast<int>(peek_or<uint32_t>(pl, 0x10, 0xFFFFFFFF)) != model) continue;   // not this copy's
        uint8_t* in = peek_or<uint8_t*>(inst, static_cast<std::ptrdiff_t>((base + static_cast<size_t>(p.slot)) * 8), nullptr);
        if (!in || peek_or<uintptr_t>(in, 0, 0) != g_base + 0x2EC2150) continue;
        const float reach = worldmodels_reach(p.name);
        const float want  = std::max(2.f * reach, 15.f);
        const float r     = peek_or<float>(in, 0x180, -1.f);
        if (!(r > 0.f) || r >= want) continue;
        float c[3];
        if (!peek(in, 0x170, &c)) continue;
        const float dx = c[0] - p.pos[0], dy = c[1] - p.pos[1], dz = -c[2] - p.pos[2];
        if (dx * dx + dy * dy + dz * dz > (reach + 1.f) * (reach + 1.f)) continue;   // its centre isn't by this copy
        poke<float>(in, 0x180, want);
    }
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
    if (uint8_t* tp = g_tp.load()) widen_spheres(tp, copies);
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
    // a Hot Wheels piece (an add-on pack's) in the world: the map's invisible walls are let through (worldmodels_polys)
    {
        bool hw = false;
        for (const Prop& p : copies) {
            int track = 0, model = -1;
            hw = hw || (parse_name(p.name, &track, &model) && track == 542 && packs_piece(model));
        }
        if (hw != g_no_walls.load()) logf("wm: the map's invisible walls are %s (Hot Wheels pieces %s)", hw ? "let through" : "back", hw ? "in the world" : "gone");
        g_no_walls = hw;
    }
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
            b->verts.push_back({w[0], w[1], w[2], vertex_w()});
            for (int k = 0; k < 3; ++k) c.lo[k] = std::min(c.lo[k], w[k] - 0.3f), c.hi[k] = std::max(c.hi[k], w[k] + 0.3f);
        }
        c.t0 = b->recs.size();
        for (size_t i = 0; i < sh->tri.size(); i += 4) {
            bool is_thin = false;
            // A thin panel's edges (a ramp plank is 11 cm thick), standing on their side and under 20 cm tall in the
            // model's own space, are marked: left out of the wheels' ground probes (worldmodels_polys). The shape is the drawn mesh's, and where pieces lie side by side or end to
            // end the edge of one is flush with the other's top, and the wheels caught on it (a bump on a flat surface).
            {
                const float* ma = &sh->v[sh->tri[i] * 3];
                const float* mb = &sh->v[sh->tri[i + 1] * 3];
                const float* mc = &sh->v[sh->tri[i + 2] * 3];
                const float mu[3] = {mb[0] - ma[0], mb[1] - ma[1], mb[2] - ma[2]}, mv[3] = {mc[0] - ma[0], mc[1] - ma[1], mc[2] - ma[2]};
                const float mn[3] = {mu[1] * mv[2] - mu[2] * mv[1], mu[2] * mv[0] - mu[0] * mv[2], mu[0] * mv[1] - mu[1] * mv[0]};
                const float ml    = std::sqrt(dot3(mn, mn));
                const float tall  = std::max({ma[1], mb[1], mc[1]}) - std::min({ma[1], mb[1], mc[1]});
                is_thin = !sh->keep_edges && ml > 1e-8f && std::fabs(mn[1] / ml) < 0.5f && tall < 0.2f;
                if (is_thin) ++thin;
            }
            Rec r{};
            // the surface (low 16 bits) and, above it, a number of the triangle's own: the game's triangles each have
            // one there (set as the track loads), and with all ours 0 a car on them bounced (pitch swinging 0.06 to 0.31
            // up a steady ramp; tested): the wheels' contacts are told apart by it
            r.w[0] = (sh->tri[i + 3] & 0xFFFF) | (static_cast<uint32_t>(b->recs.size() % 0xFFFF + 1) << 16);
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
            b->thin.push_back(is_thin ? 1 : 0);
        }
        c.t1 = b->recs.size();
        c.big = c.t1;
        if (c.t1 - c.t0 > 512) {   // the grid
            constexpr float kCell = 8.f;
            c.cell = kCell, c.gx = c.lo[0], c.gz = c.lo[2];
            c.nx = std::max(1, static_cast<int>((c.hi[0] - c.lo[0]) / kCell) + 1);
            c.nz = std::max(1, static_cast<int>((c.hi[2] - c.lo[2]) / kCell) + 1);
            const size_t cells = static_cast<size_t>(c.nx) * c.nz;
            std::vector<size_t> key(c.t1 - c.t0);
            for (size_t t = c.t0; t < c.t1; ++t) {
                const auto& tb = b->tri_box[t];
                if (tb[3] - tb[0] > kCell || tb[5] - tb[2] > kCell) { key[t - c.t0] = cells; continue; }   // big
                c.reach = std::max({c.reach, (tb[3] - tb[0]) / 2, (tb[5] - tb[2]) / 2});
                const int ix = std::clamp(static_cast<int>(((tb[0] + tb[3]) / 2 - c.gx) / kCell), 0, c.nx - 1);
                const int iz = std::clamp(static_cast<int>(((tb[2] + tb[5]) / 2 - c.gz) / kCell), 0, c.nz - 1);
                key[t - c.t0] = static_cast<size_t>(iz) * c.nx + ix;
            }
            std::vector<size_t> order(key.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return key[x] < key[y]; });
            std::vector<Rec> rs(order.size());
            std::vector<std::array<float, 6>> bs(order.size());
            std::vector<uint8_t> th(order.size());
            for (size_t i = 0; i < order.size(); ++i)
                rs[i] = b->recs[c.t0 + order[i]], bs[i] = b->tri_box[c.t0 + order[i]], th[i] = b->thin[c.t0 + order[i]];
            std::copy(rs.begin(), rs.end(), b->recs.begin() + c.t0);
            std::copy(bs.begin(), bs.end(), b->tri_box.begin() + c.t0);
            std::copy(th.begin(), th.end(), b->thin.begin() + c.t0);
            c.starts.assign(cells + 1, 0);
            for (size_t k : key) if (k < cells) ++c.starts[k + 1];
            for (size_t i = 0; i < cells; ++i) c.starts[i + 1] += c.starts[i];
            c.big = c.t0 + c.starts[cells];
        }
        if (c.t1 > c.t0) b->copies.push_back(std::move(c));
    }
    const size_t n = b->recs.size(), nc = b->copies.size();
    std::atomic_store(&g_built, std::shared_ptr<const Built>(std::move(b)));
    logf("wm: %zu world model copies collide (%zu triangles; %zu thin edges, left out of the wheels' ground probes)", nc, n, thin);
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
                tracef("wm: copied world model %d (#%d): %zu triangles, box %.1f x %.1f x %.1f m", p.model, p.index, sh.tri.size() / 4, p.box.half[0] * 2,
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

// (testing, "wm coll") the queries that met a copy: how many, how many came full of the world's own triangles already
// (EventLab's then had no room), how many of ours didn't fit, and the callers, their maxima and flags
struct CollStats {
    std::atomic<uint64_t> met{0}, full{0}, cut{0}, given{0}, evicted{0};   // evicted: the game's own, made room for nearer
    std::mutex mu;
    std::map<std::pair<void*, int>, uint64_t> callers;   // (caller, max) -> queries
    float big[3] = {};                                    // the biggest query box met
    std::map<std::pair<int, uint32_t>, uint64_t> heads;   // (query flags, a game triangle's first 4 bytes) -> seen
};
CollStats g_coll;
// The map's invisible walls: upright collision faces (the surface word's low byte 0x0C, a wall's) far taller than anything
// real, rising to the map's ceiling (y 351 m; at the airfield 241 to 249 m tall, material 0xA6 and 0x00, beside 50 m at
// most for the buildings, hangars and cliffs' walls). The Hot Wheels pieces are hundreds of metres long and go where the
// game fences players out: while any is in the world, every query has those faces taken out (the user's wish: driving
// on a long piece, the car hit them). Floors (low byte 0x08: ground, roads) are never touched.
constexpr float kInvisibleWallTall = 60.f;
int drop_invisible_walls(int n, uint8_t** tris, uint8_t** verts) {
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        const uint8_t* t = tris[i];
        const float* v   = reinterpret_cast<const float*>(verts[i]);
        bool wall        = false;
        if (t && v && (peek_or<uint32_t>(const_cast<uint8_t*>(t), 0, 0) & 0xFF) == 0x0C) {
            const uint32_t i0 = peek_or<uint32_t>(const_cast<uint8_t*>(t), 4, 0), i1 = peek_or<uint32_t>(const_cast<uint8_t*>(t), 8, 0),
                           i2 = peek_or<uint32_t>(const_cast<uint8_t*>(t), 0xC, 0);
            const float y0 = peek_or<float>(const_cast<float*>(v + i0 * 4), 4, 0), y1 = peek_or<float>(const_cast<float*>(v + i1 * 4), 4, 0),
                        y2 = peek_or<float>(const_cast<float*>(v + i2 * 4), 4, 0);
            wall = std::max({y0, y1, y2}) - std::min({y0, y1, y2}) > kInvisibleWallTall;
        }
        if (wall) continue;
        tris[kept] = tris[i], verts[kept] = verts[i];
        ++kept;
    }
    return kept;
}

int worldmodels_filter_walls(int n, uint8_t** tris, uint8_t** verts) {
    return g_no_walls.load(std::memory_order_relaxed) && n > 0 ? drop_invisible_walls(n, tris, verts) : n;
}

int worldmodels_polys(const float* box, int max, uint8_t** tris, uint8_t** verts, int n, void* caller, int qflags) {
    if (g_no_walls.load(std::memory_order_relaxed) && n > 0) n = drop_invisible_walls(n, tris, verts);
    const std::shared_ptr<const Built> b = std::atomic_load(&g_built);
    if (!b) return n;
    const int n_world = n;
    bool met = false;
    // the triangles met, all given if they fit; if not (a query takes 200, 512 or 2000, and a Hot Wheels loop's rails are
    // fine enough to fill 200 in a few metres), the nearest: those given first used to be whichever came first in memory,
    // so the ones under a wheel could be the ones left out
    struct Cand {
        float d2;
        uint8_t* r;
        uint8_t* vs;
    };
    // a triangle's distance (squared) from the query's middle: to its box, so a big triangle under the car is near;
    // across only for a tall column (a wheel's ground probe is 2000 m tall)
    const float qx = (box[0] + box[4]) / 2, qy = (box[1] + box[5]) / 2, qz = (box[2] + box[6]) / 2;
    const bool tall_query = box[5] - box[1] > 50.f;
    auto box_d2 = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        const float dx = std::max({x0 - qx, 0.f, qx - x1}), dz = std::max({z0 - qz, 0.f, qz - z1});
        const float dy = tall_query ? 0.f : std::max({y0 - qy, 0.f, qy - y1});
        return dx * dx + dy * dy + dz * dz;
    };
    thread_local std::vector<Cand> cand;
    cand.clear();
    // A thin panel's edges (a ramp plank is 11 cm thick; standing on their side, under 20 cm tall) are left out of the
    // wheels' ground probes, the tall columns (2000 m): where pieces lie side by side or end to end the edge of one is
    // flush with the other's top, and the wheels caught on it. The car's body still meets them: left out of every query
    // (as they were), a raised deck could be driven into from the side, the body sliding under it (tested: a 20 m ramp
    // bridge's deck 0.8 m up)
    const bool column = box[5] - box[1] > 50.f;
    int wanted = 0;
    for (const Built::Copy& c : b->copies) {
        if (box[0] > c.hi[0] || box[4] < c.lo[0] || box[1] > c.hi[1] || box[5] < c.lo[1] || box[2] > c.hi[2] || box[6] < c.lo[2]) continue;
        met = true;
        uint8_t* vs = reinterpret_cast<uint8_t*>(const_cast<float*>(b->verts[c.v0].data()));
        auto scan   = [&](size_t t0, size_t t1) {
            for (size_t t = t0; t < t1; ++t) {
                const auto& tb = b->tri_box[t];
                if (box[0] > tb[3] || box[4] < tb[0] || box[1] > tb[4] || box[5] < tb[1] || box[2] > tb[5] || box[6] < tb[2]) continue;
                if (column && b->thin[t]) continue;
                ++wanted;
                // how far it is from the query's middle (across only, for a tall column: a wheel's ground probe is
                // 2000 m tall), for choosing when they don't all fit
                cand.push_back({box_d2(tb[0], tb[1], tb[2], tb[3], tb[4], tb[5]), reinterpret_cast<uint8_t*>(const_cast<Rec*>(&b->recs[t])), vs});
            }
        };
        if (c.nx == 0) {
            scan(c.t0, c.t1);
            continue;
        }
        const int x0 = std::clamp(static_cast<int>((box[0] - c.reach - c.gx) / c.cell), 0, c.nx - 1);
        const int x1 = std::clamp(static_cast<int>((box[4] + c.reach - c.gx) / c.cell), 0, c.nx - 1);
        const int z0 = std::clamp(static_cast<int>((box[2] - c.reach - c.gz) / c.cell), 0, c.nz - 1);
        const int z1 = std::clamp(static_cast<int>((box[6] + c.reach - c.gz) / c.cell), 0, c.nz - 1);
        for (int z = z0; z <= z1; ++z) {
            const size_t row = static_cast<size_t>(z) * c.nx;
            scan(c.t0 + c.starts[row + x0], c.t0 + c.starts[row + x1 + 1]);   // a row's cells are contiguous
        }
        scan(c.big, c.t1);
    }
    // Not all fit: the game's own triangles (the query fills the list with them first: the runway alone nearly fills
    // 200) and EventLab's compete, the nearest kept. Taking only the room left, a slab under the wheels lost to the
    // runway 3 m below and the car fell through (tested: 10 million of a ramp's triangles left out in a short drive).
    const size_t room = max > n ? static_cast<size_t>(max - n) : 0;
    int ours = 0;
    if (cand.size() > room && max > 0) {
        for (int i = 0; i < n_world; ++i) {   // the game's: 32-byte records, vertex indexes +4 / +8 / +0xC into vec4s
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            for (int k = 0; k < 3; ++k) {
                const uint32_t vi = *reinterpret_cast<const uint32_t*>(tris[i] + 4 + 4 * k);
                const float* v    = reinterpret_cast<const float*>(verts[i] + static_cast<size_t>(vi) * 16);
                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], v[a]), hi[a] = std::max(hi[a], v[a]);
            }
            cand.push_back({box_d2(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]), tris[i], verts[i]});
        }
        const size_t keep = static_cast<size_t>(max);
        std::nth_element(cand.begin(), cand.begin() + static_cast<std::ptrdiff_t>(keep), cand.end(), [](const Cand& x, const Cand& y) { return x.d2 < y.d2; });
        n = 0;
        const uint8_t* r0 = reinterpret_cast<const uint8_t*>(b->recs.data());
        const uint8_t* r1 = r0 + b->recs.size() * sizeof(Rec);
        for (size_t i = 0; i < keep; ++i) {
            if (cand[i].r >= r0 && cand[i].r < r1) ++ours;
            tris[n] = cand[i].r, verts[n] = cand[i].vs, ++n;
        }
    } else {
        for (const Cand& c : cand) tris[n] = c.r, verts[n] = c.vs, ++n;
        ours = static_cast<int>(cand.size());
    }
    if (met && caller) {
        g_coll.met.fetch_add(1, std::memory_order_relaxed);
        if (n_world >= max) g_coll.full.fetch_add(1, std::memory_order_relaxed);
        g_coll.given.fetch_add(ours, std::memory_order_relaxed);
        if (wanted > ours) g_coll.cut.fetch_add(wanted - ours, std::memory_order_relaxed);
        if (n - ours < n_world) g_coll.evicted.fetch_add(n_world - (n - ours), std::memory_order_relaxed);
        if (g_coll.mu.try_lock()) {
            ++g_coll.callers[{caller, max}];
            for (int i = 0; i < n_world && i < 8; ++i)
                if (g_coll.heads.size() < 64 || g_coll.heads.count({qflags, *reinterpret_cast<const uint32_t*>(tris[i])}))
                    ++g_coll.heads[{qflags, *reinterpret_cast<const uint32_t*>(tris[i])}];
            for (int k = 0; k < 3; ++k) g_coll.big[k] = std::max(g_coll.big[k], box[4 + k] - box[k]);
            g_coll.mu.unlock();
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

// How far a copy reaches from its own origin (where it's placed): its box's farthest corner
float worldmodels_reach(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return 0;
    auto sh = shape_of(track, model);
    if (!sh) return 0;
    const float* c = sh->box.centre;
    const float* h = sh->box.half;
    return std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]) + std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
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
// (Not loaded: a model's farther detail levels, the other models in its record at +0x6C..+0x78, the Temporary Road's
// 7217. Copies are made from a 24 cm stand-in definition, and the game picks the level as for a thing that small: with
// 7217 loaded, a held Temporary Road showed it, nothing, a few metres off. With only the closest loaded, the game falls
// back to that one at every distance.)
bool worldmodels_ready(const std::string& name) {
    int track = 0, model = -1;
    if (!parse_name(name, &track, &model)) return true;
    uint8_t* tp = g_tp.load();
    if (!tp || track != current_track()) return false;
    if (model_loaded(tp, model)) return true;
    if (!zone_loading(model)) {
        const float none[3] = {};
        if (const int zone = listed_zone(model); zone >= 0) {
            want_model(model, none, true, zone);
        } else if (float at[3]; original_at(tp, track, model, at)) {
            want_model(model, at);
        } else if (track == 542 && packs_piece(model)) {
            want_model(model, none);   // an add-on piece: loaded on its own (direct_load), from its loose file
            // its material is the Temporary Road's (tools/hw_convert's template), whose textures the piece's slot doesn't
            // list: the Temporary Road kept loaded with them, and the models the pack names for the textures its
            // material uses instead (packs.cpp), or a piece far from any drew black
            want_model(7216, none);
            for (int tm : packs_texture_models()) want_model(tm, none);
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
    if (best > 1e29f) {   // the map places it nowhere itself (a template's, at 0,0): no zone to load it from, only on its own
        logf("wm: model %d: %d placements, %d of them at 0,0; loading it on its own only", model, uses, zero);
        const float none[3] = {};
        want_model(model, none, pin);
        return false;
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
    if (args.rfind("swap ", 0) == 0) {   // (testing) wm swap <model>: read it from its loose bin file
        g_swap_model = std::atoi(args.c_str() + 5);
        return log + "; model " + std::to_string(g_swap_model.load()) + " is read from its loose file when it's next loaded";
    }
    if (args.rfind("put ", 0) == 0) {   // wm put <name> x y z [yaw]: a copy at a point (testing)
        char name[64] = {};
        float at[3] = {}, yaw = 0;
        if (std::sscanf(args.c_str() + 4, "%63s %f %f %f %f", name, &at[0], &at[1], &at[2], &yaw) < 4) return "wm put <name> x y z [yaw]";
        return log + (world_place_at(name, at, yaw) ? "; put down" : "; couldn't put it down");
    }
    if (args.rfind("info ", 0) == 0) {   // wm info <model>: its record (tp+0xFBA8 + m*0x90) as floats and hex (testing)
        const int m    = std::atoi(args.c_str() + 5);
        uint8_t* infos = peek_or<uint8_t*>(tp, 0xFBA8, nullptr);
        if (!infos || m < 0) return log + "; no record";
        uint8_t* r = infos + static_cast<std::ptrdiff_t>(m) * 0x90;
        for (int o = 0; o < 0x90; o += 16) {
            std::snprintf(b, sizeof b, "\n  +%02X", o);
            log += b;
            for (int k = 0; k < 16; k += 4) {
                const uint32_t u = peek_or<uint32_t>(r, o + k, 0);
                float f;
                std::memcpy(&f, &u, 4);
                std::snprintf(b, sizeof b, "  %08X (%g)", u, f);
                log += b;
            }
        }
        return log;
    }
    if (args.rfind("tex", 0) == 0) {   // wm tex [hash]: the track's textures (testing: slots for add-on pieces' textures)
        uint8_t* texs = peek_or<uint8_t*>(tp, 0xF790, nullptr);
        uint8_t* tend = peek_or<uint8_t*>(tp, 0xF798, nullptr);
        uint8_t* recs = peek_or<uint8_t*>(tp, 0xFB60, nullptr);
        const size_t n = texs && tend > texs ? static_cast<size_t>(tend - texs) / 8 : 0;
        uint8_t* tbl  = peek_or<uint8_t*>(tp, 0xF618, nullptr);
        uint8_t* end  = peek_or<uint8_t*>(tp, 0xF620, nullptr);
        uint8_t* infos = peek_or<uint8_t*>(tp, 0xFBA8, nullptr);
        const size_t models = tbl && end > tbl ? static_cast<size_t>(end - tbl) / 8 : 0;
        std::vector<int> used(n, 0);
        for (size_t m = 0; infos && m < models; ++m) {
            uint8_t* info = infos + m * 0x90;
            uint32_t* tb = peek_or<uint32_t*>(info, 0x50, nullptr);
            uint32_t* te = peek_or<uint32_t*>(info, 0x58, nullptr);
            for (uint32_t* t = tb; t && t < te && t - tb < 256; ++t)
                if (const uint32_t ti = peek_or<uint32_t>(t, 0, 0) & 0xFFFFFF; ti < n) ++used[ti];
        }
        size_t unused = 0;
        for (size_t i = 0; i < n; ++i) unused += used[i] == 0;
        std::snprintf(b, sizeof b, "\n%zu textures (records %p), %zu listed by no model; sources tp+0xAB00 %p (-> %p), tp+0xAB08 %p (-> %p)", n,
                      static_cast<void*>(recs), unused, static_cast<void*>(tp + 0xAB00), peek_or<void*>(tp, 0xAB00, nullptr), static_cast<void*>(tp + 0xAB08),
                      peek_or<void*>(tp, 0xAB08, nullptr));
        log += b;
        auto show = [&](size_t i) {
            uint8_t* tex = peek_or<uint8_t*>(texs, static_cast<std::ptrdiff_t>(i) * 8, nullptr);
            uint32_t r[14] = {};
            peek(recs + i * 0x38, 0, &r);
            std::snprintf(b, sizeof b, "\n  %zu: used %d; tex %p +8..+B %02X %02X %02X %02X; record", i, used[i], static_cast<void*>(tex), peek_or<uint8_t>(tex, 8, 0xEE),
                          peek_or<uint8_t>(tex, 9, 0xEE), peek_or<uint8_t>(tex, 0xA, 0xEE), peek_or<uint8_t>(tex, 0xB, 0xEE));
            log += b;
            for (uint32_t v : r) std::snprintf(b, sizeof b, " %08X", v), log += b;
            if (void** vt = peek_or<void**>(tex, 0, nullptr)) {
                std::snprintf(b, sizeof b, "\n     vtable rva %llX; +0x28 rva %llX", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(vt) - reinterpret_cast<uintptr_t>(g_base)),
                              static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(peek_or<uint8_t*>(vt, 0x28, nullptr)) - reinterpret_cast<uintptr_t>(g_base)));
                log += b;
            }
        };
        uint32_t want = 0;
        int of_model = -1, parts_of = -1, idx = -1, dump = -1;
        if (std::sscanf(args.c_str() + 3, " dump %d", &dump) == 1 && dump >= 0 && static_cast<size_t>(dump) < n) {   // its object's bytes
            uint8_t* tex = peek_or<uint8_t*>(texs, static_cast<std::ptrdiff_t>(dump) * 8, nullptr);
            show(static_cast<size_t>(dump));
            for (int o = 0; tex && o < 0x2C0; o += 32) {
                std::snprintf(b, sizeof b, "\n  +%03X", o);
                log += b;
                for (int k = 0; k < 32; k += 4) std::snprintf(b, sizeof b, " %08X", peek_or<uint32_t>(tex, o + k, 0)), log += b;
            }
            return log;
        }
        if (std::sscanf(args.c_str() + 3, " idx %d", &idx) == 1 && idx >= 0 && static_cast<size_t>(idx) < n) {   // a texture and the models listing it
            show(static_cast<size_t>(idx));
            std::string who;
            for (size_t m = 0; infos && m < models; ++m) {
                uint32_t* mb = peek_or<uint32_t*>(infos + m * 0x90, 0x50, nullptr);
                uint32_t* me = peek_or<uint32_t*>(infos + m * 0x90, 0x58, nullptr);
                for (uint32_t* u = mb; u && u < me && u - mb < 256; ++u)
                    if ((peek_or<uint32_t>(u, 0, 0) & 0xFFFFFF) == static_cast<uint32_t>(idx)) {
                        const Table r = table(tp, 0xFB78);
                        int placed = 0;
                        for (size_t i = 0; i < r.count; ++i) placed += peek_or<uint32_t>(r.first + i * 0x70, 0x10, 0xFFFFFFFF) == m;
                        who += " " + std::to_string(m) + " (" + std::to_string(placed) + " placed, zone " + std::to_string(listed_zone(static_cast<int>(m))) + ")";
                        break;
                    }
            }
            return log + "\n     listed by" + who;
        }
        if (std::sscanf(args.c_str() + 3, " parts %d", &parts_of) == 1 && parts_of >= 0 && static_cast<size_t>(parts_of) < n) {
            // where each part of a texture is: its id (0x05000000 | t << 4 | part) in each package's table (0x1331BE0)
            show(static_cast<size_t>(parts_of));
            for (int e = 0; e < 256; ++e) {
                if (!peek_or<void*>(tp + (static_cast<std::ptrdiff_t>(e) + 0xE37) * 16, 8, nullptr)) continue;
                for (int part = 0; part < 4; ++part) {
                    const int id    = 0x5000000 + parts_of * 16 + part;
                    const int entry = reinterpret_cast<int (*)(uint8_t*, int, int)>(g_base + 0x1331BE0)(tp, id, e);
                    if (entry >= 0) std::snprintf(b, sizeof b, "\n     part %d: package %d entry %d (archive %p)", part, e, entry, peek_or<void*>(tp, 0xAB70 + e * 8, nullptr)), log += b;
                }
            }
            return log;
        }
        if (std::sscanf(args.c_str() + 3, " model %d", &of_model) == 1 && infos && of_model >= 0 && static_cast<size_t>(of_model) < models) {
            // a model's textures, and which other models list each
            uint8_t* info = infos + static_cast<std::ptrdiff_t>(of_model) * 0x90;
            uint32_t* tb = peek_or<uint32_t*>(info, 0x50, nullptr);
            uint32_t* te = peek_or<uint32_t*>(info, 0x58, nullptr);
            for (uint32_t* t = tb; t && t < te && t - tb < 64; ++t) {
                const uint32_t ti = peek_or<uint32_t>(t, 0, 0) & 0xFFFFFF;
                if (ti >= n) continue;
                show(ti);
                std::string who;
                int k = 0;
                for (size_t m = 0; m < models && k < 12; ++m) {
                    uint32_t* mb = peek_or<uint32_t*>(infos + m * 0x90, 0x50, nullptr);
                    uint32_t* me = peek_or<uint32_t*>(infos + m * 0x90, 0x58, nullptr);
                    for (uint32_t* u = mb; u && u < me && u - mb < 256; ++u)
                        if ((peek_or<uint32_t>(u, 0, 0) & 0xFFFFFF) == ti) {
                            who += " " + std::to_string(m), ++k;
                            break;
                        }
                }
                log += "\n     listed by" + who;
            }
        } else if (std::sscanf(args.c_str() + 3, "%u", &want) == 1) {
            for (size_t i = 0; i < n; ++i)
                if (peek_or<uint32_t>(recs, static_cast<std::ptrdiff_t>(i) * 0x38, 0) == want) show(i);
        } else {
            int shown = 0;
            for (size_t i = 0; i < n && shown < 12; ++i)
                if (!used[i]) show(i), ++shown;
        }
        // the two paths the loader fills with a texture's hash (direct_load): the package's and the loose one's (+0xA)
        alignas(16) uint8_t paths[0x400] = {};
        reinterpret_cast<void (*)(uint8_t*, uint8_t*)>(g_base + 0x13213D0)(paths, tp + 0xAAB0);
        for (int w = 0; w < 2; ++w) {
            std::snprintf(b, sizeof b, "\n  path %d: %.200s; cursor at +%lld; raw: ", w, reinterpret_cast<const char*>(paths + 0x10 + w * 0x104),
                          static_cast<long long>(*reinterpret_cast<uint8_t**>(paths + w * 8) - (paths + 0x10 + w * 0x104)));
            log += b;
            const uint8_t* raw = paths + 0x10 + w * 0x104;
            for (int k = 0; k < 0x60; ++k) {
                const uint8_t c = raw[k];
                if (c >= 32 && c < 127) log += static_cast<char>(c);
                else std::snprintf(b, sizeof b, "<%02X>", c), log += b;
            }
        }
        return log;
    }
    if (args.rfind("unused", 0) == 0) {   // wm unused: models no placement uses and no zone lists (slots for add-on pieces)
        const Table r = table(tp, 0xFB78);
        uint8_t* tbl  = peek_or<uint8_t*>(tp, 0xF618, nullptr);
        uint8_t* end  = peek_or<uint8_t*>(tp, 0xF620, nullptr);
        const size_t models = tbl && end > tbl ? static_cast<size_t>(end - tbl) / 8 : 0;
        std::vector<uint32_t> uses(models, 0);
        for (size_t i = 0; i < r.count; ++i) {
            const uint32_t m = peek_or<uint32_t>(r.first + i * 0x70, 0x10, 0xFFFFFFFF);
            if (m < models) ++uses[m];
        }
        uint8_t* infos = peek_or<uint8_t*>(tp, 0xFBA8, nullptr);
        std::vector<int> free;
        for (size_t m = 0; m < models; ++m) {
            if (uses[m] || listed_zone(static_cast<int>(m)) >= 0) continue;
            uint8_t* res = peek_or<uint8_t*>(tbl, static_cast<std::ptrdiff_t>(m) * 8, nullptr);
            if (!res || peek_or<uint8_t*>(res, 8, nullptr)) continue;   // loaded now: in use somewhere
            free.push_back(static_cast<int>(m));
        }
        std::snprintf(b, sizeof b, "\n%zu models, %zu render placements; %zu used by none and in no zone", models, r.count, free.size());
        log += b;
        for (size_t i = 0; i < free.size() && i < 400; ++i) {
            uint8_t* info = infos ? infos + static_cast<std::ptrdiff_t>(free[i]) * 0x90 : nullptr;
            const auto tb = peek_or<uint8_t*>(info, 0x50, nullptr), te = peek_or<uint8_t*>(info, 0x58, nullptr);
            std::snprintf(b, sizeof b, "%s%d/%d", i % 12 ? " " : "\n  ", free[i], tb && te >= tb ? static_cast<int>((te - tb) / 4) : -1);
            log += b;
        }
        return log;
    }
    if (args.rfind("coll", 0) == 0) {   // wm coll [reset]: the collision queries that met a copy (testing)
        if (args.find("reset") != std::string::npos) {
            g_coll.met = g_coll.full = g_coll.cut = g_coll.given = g_coll.evicted = 0;
            std::scoped_lock lk{g_coll.mu};
            g_coll.callers.clear();
            g_coll.heads.clear();
            g_coll.big[0] = g_coll.big[1] = g_coll.big[2] = 0;
            return log + "; counts reset";
        }
        std::snprintf(b, sizeof b, "\n%llu queries met a copy; %llu came full already; %llu of ours given, %llu didn't fit, %llu of the game's made room; biggest box %.1f x %.1f x %.1f",
                      static_cast<unsigned long long>(g_coll.met.load()), static_cast<unsigned long long>(g_coll.full.load()),
                      static_cast<unsigned long long>(g_coll.given.load()), static_cast<unsigned long long>(g_coll.cut.load()), static_cast<unsigned long long>(g_coll.evicted.load()), g_coll.big[0], g_coll.big[1],
                      g_coll.big[2]);
        log += b;
        std::scoped_lock lk{g_coll.mu};
        for (const auto& [k, v] : g_coll.heads) {
            std::snprintf(b, sizeof b, "\n  query flags %02X: game triangle head %08X x%llu", k.first, k.second, static_cast<unsigned long long>(v));
            log += b;
        }
        for (const auto& [k, v] : g_coll.callers) {
            std::snprintf(b, sizeof b, "\n  caller game+0x%llX max %d: %llu", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(k.first) - g_base), k.second,
                          static_cast<unsigned long long>(v));
            log += b;
        }
        return log;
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
        // (testing) the raw resource, and the renderer's entry the queue's handler (0x13B5E30) uses: *(tp+0x1AA50) + m*0xB8
        uint8_t* rm = peek_or<uint8_t*>(tp, 0x1AA50, nullptr);
        if (rm) rm += static_cast<std::ptrdiff_t>(m) * 0xB8;
        std::snprintf(b, sizeof b, "\nrender entry %p (%s the resource)", static_cast<void*>(rm), rm == res ? "is" : "isn't");
        log += b;
        auto dump = [&](const char* what, uint8_t* p, int n) {
            log += std::string("\n") + what + ":";
            for (int i = 0; p && i < n; i += 8) {
                std::snprintf(b, sizeof b, "%s%02x:%016llx", i % 32 ? " " : "\n  ", i, static_cast<unsigned long long>(peek_or<uint64_t>(p, i, 0xDEADDEADDEADDEADull)));
                log += b;
            }
        };
        dump("res", res, 0xB8);
        if (rm && rm != res) dump("render entry", rm, 0xB8);
        dump("res+58", peek_or<uint8_t*>(res, 0x58, nullptr), 0x60);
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

int worldmodels_track() { return current_track(); }

void worldmodels_install_files() {
    WIN32_FIND_DATAA fd;
    const std::string models = eventlab_folder("") + "\\island_models\\";
    HANDLE h = FindFirstFileA((models + "Test03out.*.modelbin").c_str(), &fd);
    int k = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const int m = std::atoi(fd.cFileName + 10);   // "Test03out." then the number
            std::string data;
            if (FILE* fp = std::fopen((models + fd.cFileName).c_str(), "rb")) {
                char buf[65536];
                for (size_t r; (r = std::fread(buf, 1, sizeof buf, fp)) > 0;) data.append(buf, r);
                std::fclose(fp);
            }
            const std::string media = std::string("media\\tracks\\test03\\patch_bin\\") + fd.cFileName;
            if (m > 0 && !data.empty() && g_api->set_file(g_mod, media.c_str(), data.data(), data.size())) {
                g_island_loose.insert(m), ++k;
                // its materials' textures: each path ".swatchbin" is followed by the path's hash
                for (size_t at = data.find(".swatchbin"); at != std::string::npos && at + 14 <= data.size(); at = data.find(".swatchbin", at + 1)) {
                    uint32_t h = 0;
                    std::memcpy(&h, data.data() + at + 10, 4);
                    g_island_tex[m].push_back(h);
                }
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    logf("wm: %d of Storm Island's missing models put in as loose files", k);
}

} // namespace el
