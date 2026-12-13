// The game's own race on an EventLab route (experiment): the route written as the game's race files, under the name
// of a stock race's route, so starting that race runs the game's race flow (grid, countdown, Drivatars, checkpoints,
// results) on EventLab's route. Formats from docs/fh2-ai-race-navigation.md (Trinculo54):
//   Route<id>.nt   XML <TrackLocators>: start_location_NNN (the grid), route_waypoint_NNN, route_checkpoint_NNN
//                  (+_left/_right), finish_line, end_position_NNN; a SceneTransform's rows are right, up, forward,
//                  position
//   Route<id>.owt  'FTWO' v3: 16-byte header (magic, version, hash (not checked), payload size), the payload (a
//                  32-byte root, 48-byte segments, 48-byte points), the header again. A point: pos xyz 0, side xyz 0
//                  (left, its length the road's half-width), i16 chi[8] (/32767: 0 and 1 lanes -0.5/+0.5, 2 the
//                  racing line, then 0, 0, 0, +1, -1); 2 m apart.
// The files go into the platform's override layer (set_file), not the game's own folders; the database isn't
// touched. Stock race 201 (track 1003, route 4999: 11 Drivatars, its start at (5920, -5942)) is the one taken over.
#include "gamerace.hpp"
#include "offline.hpp"
#include "evoptions.hpp"
#include "intro.hpp"

#include "ai.hpp"
#include "eventlab.hpp"
#include "editor.hpp"
#include "game.hpp"
#include "world.hpp"
#include "layout.hpp"
#include "route.hpp"
#include "smoke.hpp"
#include "travel.hpp"
#include "worldmodels.hpp"

#include <array>
#include <map>
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace el {
namespace {

// The route id EventLab's files are served as: a new one each time (9900, 9901, ...), never a stock race's. The
// game keeps a route file it has read: with stock race 201's id (4999) a race read the stock file it had loaded
// before (the grid on race 201's start line, its checkpoints: "return to race route" on EventLab's).
std::atomic<int> g_route_id{9900};
int g_route_next = 9900;   // the pool's next (kPoolFirst .. kPoolFirst + kPoolSize - 1)
constexpr float kHalfWidth   = 5.5f;    // the road's half-width the AI keeps within (stock 2-7 m)
constexpr float kFlareInset  = 2.197f;  // how far inside a checkpoint's ends the game's race draws its flares
constexpr float kSpacing     = 2.0f;
constexpr int kGridSlots     = 16;   // as stock routes have
constexpr float kGridStep    = 10.f; // metres from one car to the next back (two lanes: 20 m between rows), as stock

std::atomic<int> g_want{0};   // 1: write the files from the loaded layout's route; 2: take them away

// Any race started while armed runs on the route: a race's preparation (CareerRaceOptionsComponent::PrepareRaceOptions
// 0x47E570) writes the race's ROUTE id (the Tracks row's Route, as the agent's "track id" turned out to be: 1381 is
// track 934's route; writing a track id, 1003, made the game look for Route1003 and put every car in one place out of
// the world) into CGameOptions (*(*(0x34D6348)+0xB0), vtable 0x2D36810; the id at +0x148,
// read by vfunc 0x1E 0x17D8B70, set by vfunc 0x1F 0x17D9E60 > 0x181DF60), which the race's route entity reads
// (0x61DF90) to name its route files. A thread looks at it every 20 ms: the free-roam value is noted when armed, and
// any other one (a race's) becomes track 1003, whose route files are EventLab's.
std::atomic<bool> g_armed{false};
std::atomic<bool> g_swapped{false};   // a race is running on EventLab's route
// the event page's TEST DRIVE (see gamerace_test_drive)
std::atomic<bool> g_test{false};
bool g_test_done     = false;   // the game's thread
int g_test_next      = 1;       // the gate to cross next
bool g_test_have     = false;
float g_test_last[3] = {};
void set_low_byte(uint8_t* o, std::ptrdiff_t off, uint8_t v) {
    const uint32_t was = peek_or<uint32_t>(o, off, 0);
    if ((was & 0xFFFFFF00u) == 0x11111100u) poke<uint32_t>(o, off, (was & 0xFFFFFF00u) | v);
}
std::atomic<int> g_free_roam_track{-1};
uint8_t* options() {
    uint8_t* holder = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + 0x34D6348), 0, nullptr);
    uint8_t* o      = peek_or<uint8_t*>(holder, 0xB0, nullptr);
    // CGameOptions or a class of it (free roam's is vtable 0x2D3D318): its vfunc 0x1E is the route id's getter
    const uintptr_t vt = peek_or<uintptr_t>(o, 0, 0);
    return vt && peek_or<uintptr_t>(reinterpret_cast<void*>(vt), 0x1E * 8, 0) == g_base + 0x17D8B70 ? o : nullptr;
}
// The getter itself (vfunc 0x1E, 0x17D8B70: mov eax, [rcx+0x148]; ret) is hooked too, so every read while armed
// gets EventLab's route at once: the thread below alone was 20 ms late at best, and a race set up in that time read
// its own route for some parts (the grid: the player started at the race's own start line) and EventLab's for others.
using GetRouteFn = int (*)(void* options);
GetRouteFn o_get_route = nullptr;
int d_get_route(void* options) {
    const int v = o_get_route(options);
    if (!g_armed.load()) return v;
    const int free_roam = g_free_roam_track.load();
    if (free_roam < 0 || v == free_roam || v == g_route_id.load() || v < 0) return v;
    return g_route_id.load();
}

// A test drive's race has no Drivatars: the game options' getters of the Drivatar count (vfunc 0x17D8A50, +0x248) and
// the car count (0x17D8A70, +0x228, one more) answer 0 and 1 while it's EventLab's (the fields alone weren't enough:
// the grid still had 11).
// An event's race (Enter Event) has what EVENT OPTIONS says: those are the player's to choose.
using CountFn = uint32_t (*)(void* options);
CountFn o_ai_count = nullptr, o_car_count = nullptr;
uint32_t d_ai_count(void* o) { return g_test.load() && g_swapped.load() ? 0 : o_ai_count(o); }
uint32_t d_car_count(void* o) { return g_test.load() && g_swapped.load() ? 1 : o_car_count(o); }

// Where the player's car is for 20 s after a race took EventLab's route (the log: where the grid put it).
std::atomic<DWORD> g_trace_until{0};

DWORD WINAPI watch_thread(LPVOID) {
    for (;;) {
        Sleep(20);
        if (!g_armed.load()) continue;
        uint8_t* o = options();
        if (!o) continue;
        const int now = peek_or<int>(o, 0x148, -1);
        // a test drive: no Drivatars, whatever EVENT OPTIONS wrote as Start was pressed (it comes after the route's
        // taken, so it's set again every time round while the race is EventLab's)
        if (g_test.load() && g_swapped.load()) set_low_byte(o, 0x248, 0), set_low_byte(o, 0x228, 1), set_low_byte(o, 0x438, 1);
        if (g_free_roam_track.load() < 0) {
            g_free_roam_track = now;
            logf("gamerace: armed; free roam's route id is %d", now);
            continue;
        }
        if (g_swapped.load() && now == g_free_roam_track.load()) {   // the race is over: back to free roam
            g_swapped = false;
            g_want    = 3;   // the start point let go of, on the game's thread (the next world update)
            logf("gamerace: the race is over; races are the game's own again");
            continue;
        }
        if (now != g_free_roam_track.load() && now != g_route_id.load() && now >= 0) {
            if (g_test.load()) logf("gamerace: test drive: no Drivatars");
            smoke_only(-3, -3);   // the game's race has its own (red) checkpoint flares: only EventLab's blue start/finish ones
            g_swapped = true;
            g_trace_until = GetTickCount() + 20000;
            poke<int>(o, 0x148, g_route_id.load());
            logf("gamerace: a race's route %d made EventLab's (route %d)", now, g_route_id.load());
        }
    }
}

void put_u32(std::vector<uint8_t>& b, uint32_t v) { b.insert(b.end(), reinterpret_cast<uint8_t*>(&v), reinterpret_cast<uint8_t*>(&v) + 4); }
void put_u64(std::vector<uint8_t>& b, uint64_t v) { b.insert(b.end(), reinterpret_cast<uint8_t*>(&v), reinterpret_cast<uint8_t*>(&v) + 8); }
void put_f32(std::vector<uint8_t>& b, float v) { b.insert(b.end(), reinterpret_cast<uint8_t*>(&v), reinterpret_cast<uint8_t*>(&v) + 4); }
void put_i16(std::vector<uint8_t>& b, int16_t v) { b.insert(b.end(), reinterpret_cast<uint8_t*>(&v), reinterpret_cast<uint8_t*>(&v) + 2); }

// The road line, every 2 m along it.
std::vector<float> resample(const std::vector<float>& xyz) {
    std::vector<float> out;
    const size_t n = xyz.size() / 3;
    if (n < 2) return out;
    out.insert(out.end(), xyz.begin(), xyz.begin() + 3);
    float carry = 0;   // metres along the current piece to the next point
    for (size_t i = 0; i + 1 < n; ++i) {
        const float* a = &xyz[i * 3];
        const float* b = &xyz[(i + 1) * 3];
        const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2], len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 1e-3f) continue;
        float t = kSpacing - carry;
        while (t <= len) {
            const float f = t / len;
            out.push_back(a[0] + dx * f), out.push_back(a[1] + dy * f), out.push_back(a[2] + dz * f);
            t += kSpacing;
        }
        carry = len - (t - kSpacing);
    }
    return out;
}

std::vector<uint8_t> make_owt(const std::vector<float>& pts, bool circuit) {
    const uint32_t n = static_cast<uint32_t>(pts.size() / 3);
    std::vector<uint8_t> payload;
    // root
    put_u64(payload, 0), put_u64(payload, 0), put_u32(payload, 1), put_u32(payload, n), put_u32(payload, 0xFFFFFFFFu), put_u32(payload, 0);
    // one segment: all the points; a circuit goes on into itself
    put_u64(payload, 0);
    put_u64(payload, circuit ? 0 : ~0ull), put_u64(payload, ~0ull), put_u64(payload, ~0ull);
    put_u32(payload, n), put_u32(payload, circuit ? 1 : 0), put_u32(payload, 1), put_u32(payload, 0);
    // the points
    for (uint32_t i = 0; i < n; ++i) {
        const float* p = &pts[i * 3];
        const float* a = &pts[(i ? i - 1 : 0) * 3];
        const float* b = &pts[(i + 1 < n ? i + 1 : i) * 3];
        float tx = b[0] - a[0], tz = b[2] - a[2];
        const float tl = std::sqrt(tx * tx + tz * tz);
        if (tl > 1e-4f) tx /= tl, tz /= tl;
        else tx = 0, tz = 1;
        // side = travel x up, pointing left, as long as the half-width
        const float sx = -tz * kHalfWidth, sz = tx * kHalfWidth;
        put_f32(payload, p[0]), put_f32(payload, p[1]), put_f32(payload, p[2]), put_f32(payload, 0);
        put_f32(payload, sx), put_f32(payload, 0), put_f32(payload, sz), put_f32(payload, 0);
        const int16_t chi[8] = {-16384, 16384, 0, 0, 0, 0, 32767, -32767};
        for (int16_t c : chi) put_i16(payload, c);
    }
    while (payload.size() % 16) payload.push_back(0);
    std::vector<uint8_t> header;
    header.insert(header.end(), {'F', 'T', 'W', 'O'});
    put_u32(header, 3), put_u32(header, 0x45564C42u /* any: not checked for .owt */), put_u32(header, static_cast<uint32_t>(payload.size()));
    std::vector<uint8_t> out = header;
    out.insert(out.end(), payload.begin(), payload.end());
    out.insert(out.end(), header.begin(), header.end());
    return out;
}

void locator(std::string& x, const std::string& name, const float pos[3], float yaw_deg) {
    const float y = yaw_deg * 3.14159265f / 180.f;
    const float fx = std::sin(y), fz = std::cos(y), rx = std::cos(y), rz = -std::sin(y);
    const float m[16] = {rx, 0, rz, 0, 0, 1, 0, 0, fx, 0, fz, 0, pos[0], pos[1], pos[2], 1};
    char b[1024];
    // as the stock route files are written (Version '2', GUID '0', no byte-order mark: a file written as TopGear's
    // tool writes it, Version "3" with a byte-order mark, put every car in one place out of the world)
    int n = std::snprintf(b, sizeof b, "\t\t<Locator Version='2'>\r\n\t\t\t<Name value='%s'/>\r\n\t\t\t<GUID value='0'/>\r\n\t\t\t<SceneTransform",
                          name.c_str());
    for (int i = 0; i < 16; ++i) n += std::snprintf(b + n, sizeof b - n, " value._%d%d=\"%g\"", i / 4 + 1, i % 4 + 1, m[i]);
    std::snprintf(b + n, sizeof b - n, " />\r\n\t\t\t<AttachTo/>\r\n\t\t</Locator>\r\n");
    x += b;
}

// The gates the race's checkpoints are, in its order (indexes in r.gates; a circuit's last is its start/finish,
// gate 0): see make_nt.
std::vector<size_t> checkpoint_order(const Route& r, bool log) {
    const size_t lp       = r.line.size() / 3;
    const bool along_line = r.type == kRouteCircuit && lp >= 30;
    const size_t n        = r.gates.size();
    std::vector<size_t> order;
    // A circuit's checkpoint on the grid's stretch before the finish is left out: the cars line up past it, and the
    // game called it missed and put the car back on the grid, again and again (a checkpoint 20 m before the line).
    const float grid_span = 15.f + kGridStep * static_cast<float>(kGridSlots - 1) + 10.f;
    auto to_finish = [&](const Gate& g) {   // metres along the line from the gate to the finish
        size_t best = 0;
        float bd    = 1e30f;
        for (size_t k = 0; k < lp; ++k) {
            const float dx = r.line[k * 3] - g.pos[0], dz = r.line[k * 3 + 2] - g.pos[2];
            if (dx * dx + dz * dz < bd) bd = dx * dx + dz * dz, best = k;
        }
        float run = 0.f;
        for (size_t k = best + 1; k < lp; ++k)
            run += std::hypot(r.line[k * 3] - r.line[(k - 1) * 3], r.line[k * 3 + 2] - r.line[(k - 1) * 3 + 2]);
        return run;
    };
    for (size_t i = 1; i < n; ++i) {
        if (along_line && n > 2 && to_finish(r.gates[i]) < grid_span && !(order.empty() && i == n - 1)) {
            if (log) logf("gamerace: checkpoint %zu is %.0f m before the finish, on the grid: left out of the race", i, to_finish(r.gates[i]));
            continue;
        }
        order.push_back(i);
    }
    if (r.type == kRouteCircuit) order.push_back(0);
    return order;
}

// The grid's slots as written (make_nt), for putting the car back on one (gamerace_world_frame)
std::array<std::array<float, 3>, kGridSlots> g_slots{};
std::mutex g_finish_mu;
float g_finish_pt[3] = {};   // the race's finish line (gamerace_finish_point)

std::string make_nt(const Route& r) {
    std::string x = "\t<TrackLocators>\r\n";
    char name[64];
    const Gate& start = r.gates[0];
    const float y = start.yaw * 3.14159265f / 180.f, fx = std::sin(y), fz = std::cos(y), rx = std::cos(y), rz = -std::sin(y);
    // the grid: staggered as the stock ones are (route 2121's, 2261's): two lanes 5 m apart, each car 10 m behind the one
    // before it (20 m between rows). With rows 8 m apart the cars, put back behind their slots and driven in as the
    // countdown comes, ran into each other bumper to bumper. A circuit's start line is its finish (the last
    // checkpoint), which the cars cross as the race starts, as on the stock circuits (their front row 12 to 34 m behind
    // it; EventLab's 15 m). (Tested: with the grid past the line the game wanted the line crossed first, and called
    // every checkpoint missed.) The AI line starts before the grid (where the .owt is made).
    // A circuit driven in route mode: the grid goes back along the line the lap comes in on (straight back, the back
    // rows of a lap that turns in were up to 28 m off it).
    const size_t lp       = r.line.size() / 3;
    const bool along_line = r.type == kRouteCircuit && lp >= 30;
    auto back_along = [&](float back, float out[3], float* yaw) {   // `back` metres before the line's end (the finish)
        for (size_t k = lp - 1; k > 0; --k) {
            const float* b = &r.line[k * 3];
            const float* a = &r.line[(k - 1) * 3];
            const float sx = b[0] - a[0], sz = b[2] - a[2], len = std::sqrt(sx * sx + sz * sz);
            if (len > 1e-3f && back <= len) {
                const float t = 1.f - back / len;
                for (int j = 0; j < 3; ++j) out[j] = a[j] + (b[j] - a[j]) * t;
                *yaw = std::atan2(sx, sz) * 180.f / 3.14159265f;
                return true;
            }
            back -= len;
        }
        return false;
    };
    for (int i = 0; i < kGridSlots; ++i) {
        const float back = (r.type == kRouteCircuit ? 15.f : 6.f) + kGridStep * static_cast<float>(i);
        const float across = (i % 2 ? -1.f : 1.f) * 2.5f;
        float p[3] = {start.pos[0] - fx * back + rx * across, start.pos[1] + 0.5f, start.pos[2] - fz * back + rz * across};
        float yaw  = start.yaw;
        if (float on[3]; along_line && back_along(back, on, &yaw)) {
            const float wy = yaw * 3.14159265f / 180.f;
            p[0] = on[0] + std::cos(wy) * across, p[1] = on[1] + 0.5f, p[2] = on[2] - std::sin(wy) * across;
        }
        std::snprintf(name, sizeof name, "start_location_%03d", i);
        locator(x, name, p, yaw);
        g_slots[static_cast<size_t>(i)] = {p[0], p[1], p[2]};
    }
    // the checkpoints in the order the game's own routes have them (all 160 stock .nt files): the
    // first checkpoint is the first gate after the start, never at the grid, and the last one is on finish_line. So a
    // sprint's start line isn't a checkpoint (its last gate is the finish), and a circuit's comes last, as the line
    // each lap ends on. (The start line written first left the game's lap count waiting for a gate it had already
    // taken: after the first lap no checkpoint showed and the race couldn't be finished.)
    const size_t n                  = r.gates.size();
    const std::vector<size_t> order = checkpoint_order(r, true);
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t i = k;   // the checkpoint's number
        const Gate& g  = r.gates[order[k]];
        const float gy = g.yaw * 3.14159265f / 180.f, grx = std::cos(gy), grz = -std::sin(gy);
        std::snprintf(name, sizeof name, "route_checkpoint_%03zu", i);
        locator(x, name, g.pos, g.yaw);
        // the game draws each flare CheckpointFXInset (2.197 m, templates_races.xml; 0x4B5CA2) inside its end: the ends
        // that much further out put the flares where the route creator showed them (the gate counts that far past
        // them, as EventLab's own races do: route_crossed)
        const float hw = g.half + kFlareInset;
        const float l[3] = {g.pos[0] - grx * hw, g.pos[1], g.pos[2] - grz * hw}, rr[3] = {g.pos[0] + grx * hw, g.pos[1], g.pos[2] + grz * hw};
        std::snprintf(name, sizeof name, "route_checkpoint_%03zu_left", i);
        locator(x, name, l, g.yaw);
        std::snprintf(name, sizeof name, "route_checkpoint_%03zu_right", i);
        locator(x, name, rr, g.yaw);
    }
    // the waypoints: a circuit's are a loop from the start/finish line round to it again, as every stock circuit's
    // (waypoint 000 and the last on finish_line; tested: with the first at the next gate, the game called the
    // checkpoint missed as the race started); a sprint's are its gates after the start, as its checkpoints.
    // Between the gates, a waypoint every 100 m along the line driven in route mode: the game takes a car far from the
    // waypoints' path for going the wrong way and puts it back, so off the road (where the game has no road to go by)
    // a curve between two far gates was "wrong way" (stock routes, on roads, have one every 250 m or so).
    struct Way {
        float pos[3];
        float yaw;
    };
    std::vector<Way> way;
    auto gate_way = [&](size_t i) { way.push_back({{r.gates[i].pos[0], r.gates[i].pos[1], r.gates[i].pos[2]}, r.gates[i].yaw}); };
    if (lp < 30) {   // no line driven: the gates
        if (r.type == kRouteCircuit) gate_way(0);
        for (size_t i = 1; i < n; ++i) gate_way(i);
        if (r.type == kRouteCircuit) gate_way(0);
    } else {
        auto at = [&](size_t k) { return &r.line[k * 3]; };
        auto near_gate = [&](const float* q) {
            for (size_t i = 0; i < n; ++i) {
                const float dx = q[0] - r.gates[i].pos[0], dz = q[2] - r.gates[i].pos[2];
                if (dx * dx + dz * dz < 40.f * 40.f) return true;
            }
            return false;
        };
        if (r.type == kRouteCircuit) gate_way(0);
        size_t next_gate = 1;
        float run = 0.f;
        for (size_t k = 1; k < lp; ++k) {
            const float* a = at(k - 1);
            const float* b = at(k);
            run += std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[2] - a[2]) * (b[2] - a[2]));
            // a gate the line has reached (through it: within its half-width and 10 m): its own waypoint, in order
            if (next_gate < n) {
                const float gx = b[0] - r.gates[next_gate].pos[0], gz = b[2] - r.gates[next_gate].pos[2];
                const float reach = r.gates[next_gate].half + 10.f;
                // (and at its height: a line spiralling up passes over it a level up or down)
                if (gx * gx + gz * gz < reach * reach && std::fabs(b[1] - r.gates[next_gate].pos[1]) < 4.f) {
                    gate_way(next_gate++);
                    run = 0.f;
                    continue;
                }
            }
            if (run >= 100.f && k + 1 < lp && !near_gate(b)) {
                const float* c = at(k + 1);
                way.push_back({{b[0], b[1], b[2]}, std::atan2(c[0] - b[0], c[2] - b[2]) * 180.f / 3.14159265f});
                run = 0.f;
            }
        }
        while (next_gate < n) gate_way(next_gate++);   // gates the line didn't come near (shouldn't happen)
        if (r.type == kRouteCircuit) gate_way(0);
    }
    for (size_t k = 0; k < way.size(); ++k) {
        std::snprintf(name, sizeof name, "route_waypoint_%03zu", k);
        locator(x, name, way[k].pos, way[k].yaw);
    }
    const Gate& fin = r.type == kRouteCircuit ? r.gates[0] : r.gates[n - 1];
    locator(x, "finish_line", fin.pos, fin.yaw);
    // where cars park after the finish (and the driver stands for the results): on the line driven in route mode, so on
    // the ground: a sprint's 25 m and more before its finish (its line ends there), a circuit's 25 m and more on from
    // its start/finish (the next lap's road), three across. Straight on from the finish at its height they hung in the
    // air where the road fell away after it (the driver figure floating over the results).
    const float fy = fin.yaw * 3.14159265f / 180.f, ffx = std::sin(fy), ffz = std::cos(fy), frx = std::cos(fy), frz = -std::sin(fy);
    auto on_line = [&](float dist, float out[3], float* yaw_deg) {   // `dist` along the line from its end (sprint) or start (circuit)
        const size_t pts = r.line.size() / 3;
        if (pts < 2) return false;
        const bool back = r.type != kRouteCircuit;
        for (size_t k = 1; k < pts; ++k) {
            const size_t ia = back ? pts - k : k - 1, ib = back ? pts - k - 1 : k;
            const float* a = &r.line[ia * 3];
            const float* b = &r.line[ib * 3];
            const float len = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
            if (len > 1e-3f && dist <= len) {
                const float t = dist / len;
                for (int j = 0; j < 3; ++j) out[j] = a[j] + (b[j] - a[j]) * t;
                // facing the way the race goes there
                *yaw_deg = back ? std::atan2(a[0] - b[0], a[2] - b[2]) * 180.f / 3.14159265f : std::atan2(b[0] - a[0], b[2] - a[2]) * 180.f / 3.14159265f;
                return true;
            }
            dist -= len;
        }
        return false;
    };
    for (int i = 0; i < kGridSlots; ++i) {
        const float on = 25.f + 6.f * static_cast<float>(i / 3), across = (static_cast<float>(i % 3) - 1.f) * 4.f;
        float p[3] = {fin.pos[0] + ffx * on + frx * across, fin.pos[1] + 0.5f, fin.pos[2] + ffz * on + frz * across};
        float yaw = fin.yaw + 180.f;
        if (float c[3], ly = 0; on_line(on, c, &ly)) {
            const float wy = ly * 3.14159265f / 180.f;
            p[0] = c[0] + std::cos(wy) * across, p[1] = c[1] + 0.5f, p[2] = c[2] - std::sin(wy) * across;
            yaw = ly;
        }
        std::snprintf(name, sizeof name, "end_position_%03d", i);
        locator(x, name, p, yaw);
    }
    return x + "\t</TrackLocators>\r\n";
}

// The map's media folder (the race's route files are read from the map the player's on): Storm Island's are its
// package's media\tracks\test03\trackroutes and media\openworld\test03\aitracks, the mainland's anthem.
const char* map_folder(bool island) { return island ? "test03" : "anthem"; }
bool on_island() { return worldmodels_track() == kTrackIsland; }
std::string route_path(const char* kind, int id, bool island) {
    char b[96];
    if (!std::strcmp(kind, "nt")) std::snprintf(b, sizeof b, "tracks/%s/trackroutes/Route%d.nt", map_folder(island), id);
    else std::snprintf(b, sizeof b, "OpenWorld/%s/AITracks/Route%d.owt", map_folder(island), id);
    return b;
}
std::string path(const char* kind) { return route_path(kind, g_route_id.load(), on_island()); }

} // namespace

// The override folder is only seen for files there when the game starts (tested: a route file written during play
// was never read: served as a stock route's, the race used the stock file; as a new one, no file at all, every car at
// the world's origin). So EventLab keeps a pool of route ids (9900-9903, no stock race's) whose files are always in
// the override folder: claimed at every start (gamerace_init, from fh2mod_init), so they're there when the game
// starts, and rewritten with the route chosen. They're never taken away (clear_file would make them unseen again).
constexpr int kPoolFirst = 9900, kPoolSize = 4;


void gamerace_use_route(int id) { g_route_next = id; }

// The pool's files, claimed so they're in the override folder at every start (the platform takes away a file no mod
// claims at start).
void gamerace_init() {
    for (int id = kPoolFirst; id < kPoolFirst + kPoolSize; ++id)
        for (bool island : {false, true}) {   // both maps' folders
            // a placeholder: it's rewritten before each race; what matters is that the file is there when the game starts
            auto keep = [](const std::string& media, const std::string& data) { g_api->set_file(g_mod, media.c_str(), data.data(), data.size()); };
            keep(route_path("nt", id, island), "\t<TrackLocators>\r\n\t</TrackLocators>\r\n");
            const float line[6] = {0, 0, 0, 0, 0, 2};
            const std::vector<uint8_t> o = make_owt(std::vector<float>(line, line + 6), false);
            keep(route_path("owt", id, island), std::string(o.begin(), o.end()));
        }
    const int ids[kPoolSize] = {kPoolFirst, kPoolFirst + 1, kPoolFirst + 2, kPoolFirst + 3};
    intro_init(ids, kPoolSize);
}   // testing: the id the next full race's files are served as

// Starting the race from EventLab, with no race of the game's needed: as Storm Island's heats start from free roam
// (island_ie.xml: ComponentMethodCall freeroam_to_race_switch TransitionDirectToRace 912). The free-roam entity's
// RaceToRaceComponent (vtable 0x2CBAFE0, ctor 0x64EF30, dtor 0x657AD0) has TransitionDirectToRace 0x671320(self, int
// eventRaceId): it makes a race start point on the spot ("race_to_race_activation", from its EntityTemplate, with
// career_race_options.EventRaceId = the id and its TargetFlow) and starts its flow (race_trigger_activation.
// activation_flow_race_to_race: prepare, load the cars, the race; no prompt, no race menu). The free-roam one is the
// instance whose TargetFlow (std::string at +0xE8) is "...activation_flow_race_to_race" (others: "...race_to_road_trip").
// The race under EventLab's route, its route id swapped as above: an ordinary mainland race with 11 Drivatars, a P2P
// one (AnthemEventRaces 1) for a sprint, a LapsRace of 3 laps (210) for a circuit. (201 was the Horizon Finale.)
// (The first try, driving the car into a stock race's start point and pressing X for the player, was dropped: the
// game's races come and go.)
constexpr int kSprintEvent = 1, kCircuitEvent = 210;
std::atomic<int> g_event_race{kSprintEvent};   // the one for the route armed
std::mutex g_r2r_mu;
std::vector<uint8_t*> g_r2r;   // the RaceToRaceComponents there are
using CtorFn = uint8_t* (*)(uint8_t*, void*, void*, void*);
using DtorFn = uint8_t* (*)(uint8_t*, int);
CtorFn o_r2r_ctor = nullptr;
DtorFn o_r2r_dtor = nullptr;
uint8_t* d_r2r_ctor(uint8_t* self, void* a, void* b, void* c) {
    uint8_t* r = o_r2r_ctor(self, a, b, c);
    std::scoped_lock lk{g_r2r_mu};
    g_r2r.push_back(self);
    return r;
}
uint8_t* d_r2r_dtor(uint8_t* self, int flags) {
    {
        std::scoped_lock lk{g_r2r_mu};
        g_r2r.erase(std::remove(g_r2r.begin(), g_r2r.end(), self), g_r2r.end());
    }
    return o_r2r_dtor(self, flags);
}
// the free-roam one, by its TargetFlow
uint8_t* free_roam_r2r() {
    std::scoped_lock lk{g_r2r_mu};
    for (uint8_t* c : g_r2r) {
        const size_t size = peek_or<size_t>(c, 0xF8, 0), cap = peek_or<size_t>(c, 0x100, 0);
        if (size == 0 || size > 120) continue;
        char flow[128] = {};
        const void* text = cap >= 16 ? peek_or<void*>(c, 0xE8, nullptr) : static_cast<const void*>(c + 0xE8);
        if (!text || !copy_safe(flow, text, size)) continue;
        if (std::strstr(flow, "activation_flow_race_to_race")) return c;
    }
    return nullptr;
}

std::atomic<int> g_go{0};      // 1: start the race once the game's driving
DWORD g_go_since = 0;

// The event page's TEST DRIVE: this race with no Drivatars, and whether the player got round (the gates crossed in
// order to the finish: a sprint's last gate, or a circuit's start line after every checkpoint). Extra Options writes
// EVENT OPTIONS' Drivatar Count into the game options as the player presses Start (tested: +0x248's low byte the
// Drivatars, +0x228 and +0x438's the cars, one more; packed 0x111111nn), and the race's grid is made from them after;
// so they're kept at none while the race is EventLab's (watch_thread).
void test_frame(const float player[3]) {
    if (!g_test.load() || !g_swapped.load() || g_test_done) return;
    Route r;
    {
        std::scoped_lock lk{g_layout_mu};
        r = g_route;
    }
    const int n = static_cast<int>(r.gates.size());
    if (n < 2) return;
    if (g_test_have) {
        const float dx = player[0] - g_test_last[0], dz = player[2] - g_test_last[2];
        const int gate = r.type == kRouteCircuit && g_test_next >= n ? 0 : g_test_next;
        if (dx * dx + dz * dz < 50 * 50 && route_crossed(r.gates[gate], g_test_last, player)) {
            if (r.type == kRouteCircuit ? g_test_next >= n : g_test_next >= n - 1) {
                g_test_done = true;
                logf("gamerace: test drive: the finish crossed");
            } else {
                ++g_test_next;
            }
        }
    }
    std::memcpy(g_test_last, player, sizeof g_test_last);
    g_test_have = true;
}

void gamerace_test_drive() {
    g_test      = true;
    g_test_done = false, g_test_next = 1, g_test_have = false;
    gamerace_request(true);
    gamerace_start_when_driving();
}

void gamerace_start_when_driving() {
    g_go       = 1;
    g_go_since = GetTickCount();
}

// ---- the solo race (HORIZON SOLO): Extra Options' standalone race, as its Show All Events makes them ------------
// The game's online route start point (template online_freeroam_route_activation: NetworkRouteActivationComponent
// "route_activation", vtable 0x2CECAF0; flow race_trigger_activation.online_freeroam_activation_flow), which Extra
// Options sends down its offline branch: EVENT OPTIONS (class, division, Drivatars, grid, weather, time), the car
// screen, the race with AI; the career race cleared, so no championship. The race-to-race switch makes one when its
// template (std::string at +0xB0) and flow (+0xE8) say so: they're swapped for the call and put back. The start point
// is filled in when it sets the options page's route (SetOnlineEventOptionsRouteIdSticky 0x817010, rcx the
// component): RouteId +0x618, LocationId +0x638, RouteLength +0x678, FreeForAll/Team/King/Infected event ids +0x698/
// +0x6B8/+0x6D8/+0x6F8, IsOnIsland +0x718 (byte), RaceMode +0x738, RibbonConfig +0x758, copied from one of the game's
// own mainland route start points (recorded as their RouteId is set, 0x7FFF10(?, component, id)); the race's route is
// then EventLab's, as above.
bool g_extra_options = false;   // the solo race can run: Extra Options' (g_use_eo) or EventLab's own offline race (offline.cpp)
bool g_use_eo        = false;   // Extra Options is there: its offline race (Show All Events borrowed while it's set up)
std::mutex g_donor_mu;
std::vector<uint8_t*> g_donors;   // the game's online route start points
std::atomic<bool> g_solo_pending{false};

using SetIntFn = void (*)(void*, uint8_t*, int);
SetIntFn o_set_route_id = nullptr;
void d_set_route_id(void* a, uint8_t* comp, int id) {
    o_set_route_id(a, comp, id);
    std::scoped_lock lk{g_donor_mu};
    if (std::find(g_donors.begin(), g_donors.end(), comp) == g_donors.end()) {
        if (g_donors.size() > 400) g_donors.erase(g_donors.begin());
        g_donors.push_back(comp);
    }
}

// When the start point is made (the game's entity creation 0x1904610(world, shared_ptr<Entity>* out, const std::string*
// template, nameId*, overrides*), our template only while EventLab's start is pending), right after it's made and
// before it's added and started: TransitionDirectToRace starts the first state machine of its type it finds
// (0x3D03F0(entity, shared_ptr* out)), which on this template is is_activation_available_flow (offline it just
// says "unavailable" and stops): that one is given the activation flow (std::string at +0xB0, set with the game's
// assign 0x22C300(str, text, length)). Its route_activation (found by id: 0x19048A0(&id, "route_activation"), then
// 0x3A7CD0(entity + 0x68, shared_ptr* out, &id, type 0x34C4F70)) is filled from a mainland one (fill_from_donor).
void fill_from_donor(uint8_t* comp);
const char kSoloFlow[]     = "race_trigger_activation.online_freeroam_activation_flow";
struct Shared {
    uint8_t* p;
    uint8_t* ctrl;
};
void release_shared(uint8_t* ctrl) {
    if (!ctrl) return;
    using Fn = void (*)(void*);
    if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 8)) == 0) {
        (*reinterpret_cast<Fn**>(ctrl))[0](ctrl);
        if (_InterlockedDecrement(reinterpret_cast<volatile long*>(ctrl + 0xC)) == 0) (*reinterpret_cast<Fn**>(ctrl))[1](ctrl);
    }
}
std::atomic<bool> g_solo_making{false};   // the start point being made is ours
using MakeEntityFn = uintptr_t (*)(void*, Shared*, const void*, void*, void*);
MakeEntityFn o_make_entity = nullptr;
void ready_start_point(uint8_t* e) {
    // the state machine that'll be started: the activation flow
    Shared gsm{};
    reinterpret_cast<void* (*)(uint8_t*, Shared*)>(g_base + 0x3D03F0)(e, &gsm);
    if (gsm.p) {
        reinterpret_cast<void* (*)(void*, const char*, size_t)>(g_base + 0x22C300)(gsm.p + 0xB0, kSoloFlow, sizeof kSoloFlow - 1);
        release_shared(gsm.ctrl);
    }
    // its route_activation, filled in
    Shared id{}, ra{};
    reinterpret_cast<void* (*)(Shared*, const char*)>(g_base + 0x19048A0)(&id, "route_activation");
    reinterpret_cast<void* (*)(uint8_t*, Shared*, Shared*, void*)>(g_base + 0x3A7CD0)(e + 0x68, &ra, &id, reinterpret_cast<void*>(g_base + 0x34C4F70));
    if (ra.p) fill_from_donor(ra.p);
    release_shared(ra.ctrl);
    release_shared(id.ctrl);
    logf("gamerace: the solo race's start point made: state machine %s, route start point %s", gsm.p ? "set" : "NOT found",
         ra.p ? "filled" : "NOT found");
}
// The start point is kept (a reference of EventLab's) until the race is over: TransitionDirectToRace holds it only
// for the call, and Extra Options goes on only while the start point that took the options is still there ("race
// preparation rejected; no matching offline setup" when it was gone: the race never loaded).
Shared g_kept{};   // the game thread's
void let_go_of_start_point() {
    Shared k = g_kept;
    g_kept   = {};
    if (k.ctrl) call_guarded([](void* c) { release_shared(static_cast<uint8_t*>(c)); }, k.ctrl);
}
uintptr_t d_make_entity(void* world, Shared* out, const void* templ, void* name_id, void* overrides) {
    const uintptr_t r = o_make_entity(world, out, templ, name_id, overrides);
    if (g_solo_making.load() && out && out->p) {
        g_solo_making = false;
        let_go_of_start_point();
        if (out->ctrl) {
            _InterlockedIncrement(reinterpret_cast<volatile long*>(out->ctrl + 8));
            g_kept = *out;
        }
        if (!call_guarded([](void* e) { ready_start_point(static_cast<uint8_t*>(e)); }, out->p)) logf("gamerace: readying the start point crashed");
    }
    return r;
}

// The missed-checkpoint reset (the game's "Hand of God"): EntityModel::CarCheckpointMissedHoGComponent's update
// (vf3, 0x47F280) asks 0x47AEE0(component) whether the car has missed a checkpoint; while it says so a timer (+0x168)
// runs down, and at 0 the car's put back (0x2A71A0(car)). 0x47BA20 asks it too. In a race on an EventLab route it
// says no: the race's progress there was found to lose the car (ramps, jumps, a route off the roads), and the car,
// going the right way, was put back again and again. The gates still count only when they're driven through.
using MissedFn = bool (*)(uint8_t* component);
MissedFn o_missed = nullptr;
bool d_missed(uint8_t* component) {
    if (g_armed.load()) return false;
    return o_missed(component);
}

// ---- Lap progress along EventLab's own line ------------------------------------------------------------------
// The game's race measures each car's way round (what counts its checkpoints and laps, and places the cars) along a
// road route: ForzaCar vf65 (0x28CB80, vtable 0x2C5CB80 slot 65), from Car::Update (0xF7B3A0), gives the car's place
// as a fraction of the lap on the road route of its RouteBindings (Car +0x4F70: a Navigation::Routing::Route, planned
// on the road map through the race's waypoints); the car's lap tracker (Car +0x4F40, updated by 0x13E4460) takes it,
// and has its checkpoints' fractions on that route ([+0, +8): floats 0, each checkpoint's, 1). (Cross-country races
// are no different: their routes are on the game's road map.) Where EventLab's line leaves the roads, or turns back on
// itself, the road route goes elsewhere: TESTAAA's laps were never counted. In a race on EventLab's route, every car's
// fraction is its place along EventLab's line, and the checkpoints' fractions theirs on it; the game's race does the
// rest (checkpoints, laps, finish, places) as ever.
struct LapLine {
    std::vector<float> p;     // x, y, z every 2 m: a circuit's from the start/finish round to it again
    std::vector<float> s;     // metres along to each point
    float len    = 0;
    bool circuit = false;
    std::vector<float> cps;   // the checkpoints' fractions in the race's order (the finish's, 1, not among them)
    Gate finish;              // a sprint's finish line (its last gate)
    bool has_finish = false;
};
std::mutex g_lap_mu;
LapLine g_lap;
std::map<uint8_t*, float> g_lap_at;   // each car's metres along, the last time
struct LapTravel {
    bool crossed = false;   // a sprint's finish line driven across (only then is its end, 100 %, reached)
    float at[3];
    float since = 0.f;   // metres it has really driven since its place was last taken (refused jumps add up here)
};
std::map<uint8_t*, LapTravel> g_lap_travel;
std::atomic<int> g_lap_told{0};

// The nearest place on the line to q (metres along it); with `from`, only within 60 m back and 200 m on from there
// (so a lap that comes back past itself is never taken for its other side); with `fwd` (the car's way), only where the
// line goes that way (TESTAAA's grid's back rows are 5 m from where the lap comes back the other way).
float lap_nearest(const LapLine& L, const float q[3], const float* from, const float* fwd, float* dist, float max_s = 1e30f) {
    float best_d = 1e30f, best_s = 0.f;
    const size_t n = L.p.size() / 3;
    for (size_t i = 0; i + 1 < n; ++i) {
        const float seg = L.s[i + 1] - L.s[i];
        if (seg < 1e-4f || L.s[i] > max_s) continue;
        if (from) {
            float ds = (L.s[i] + L.s[i + 1]) * 0.5f - *from;
            if (L.circuit) {
                if (ds > L.len * 0.5f) ds -= L.len;
                else if (ds < -L.len * 0.5f) ds += L.len;
            }
            if (ds < -60.f || ds > 40.f) continue;   // (40 m on: a spiral's level above is a loop further, never within it)
        }
        const float* a    = &L.p[i * 3];
        const float* b    = &L.p[i * 3 + 3];
        const float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, aq[3] = {q[0] - a[0], q[1] - a[1], q[2] - a[2]};
        if (fwd && ab[0] * fwd[0] + ab[2] * fwd[2] < 0.f) continue;
        float t = (aq[0] * ab[0] + aq[1] * ab[1] + aq[2] * ab[2]) / (ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]);
        t       = std::clamp(t, 0.f, 1.f);
        const float d[3] = {aq[0] - ab[0] * t, aq[1] - ab[1] * t, aq[2] - ab[2] * t};
        const float d2   = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        if (d2 < best_d) best_d = d2, best_s = L.s[i] + seg * t;
    }
    *dist = std::sqrt(best_d);
    return best_s;
}

// A lost car back on the line: the nearest place more than `from` and at most `upto` metres along (round past the
// start on a circuit) where the car is within 8 m of the line across the ground and 3 m of its height, and the line
// goes the car's way (within 45 degrees). Under 0 when there's none.
float lap_rejoin(const LapLine& L, const float q[3], const float fwd[3], float from, float upto, float* dist) {
    const float fl = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (fl < 1e-3f) return -1.f;
    float best_d = 64.f, best_s = -1.f;
    const size_t n = L.p.size() / 3;
    for (size_t i = 0; i + 1 < n; ++i) {
        float ds = L.s[i] - from;
        if (L.circuit && ds < 0.f) ds += L.len;
        if (ds <= 0.f || ds > upto - from) continue;
        const float* a    = &L.p[i * 3];
        const float* b    = &L.p[i * 3 + 3];
        const float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, aq[3] = {q[0] - a[0], q[1] - a[1], q[2] - a[2]};
        const float hl    = std::sqrt(ab[0] * ab[0] + ab[2] * ab[2]);
        if (hl < 1e-4f || (ab[0] * fwd[0] + ab[2] * fwd[2]) / (hl * fl) < 0.7f) continue;
        const float t    = std::clamp((aq[0] * ab[0] + aq[1] * ab[1] + aq[2] * ab[2]) / (ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2]), 0.f, 1.f);
        const float d[3] = {aq[0] - ab[0] * t, aq[1] - ab[1] * t, aq[2] - ab[2] * t};
        if (std::fabs(d[1]) > 3.f) continue;
        const float d2 = d[0] * d[0] + d[2] * d[2];
        if (d2 < best_d) best_d = d2, best_s = L.s[i] + (L.s[i + 1] - L.s[i]) * t;
    }
    *dist = std::sqrt(best_d);
    return best_s;
}

// The line's height at s metres along it
float lap_height(const LapLine& L, float s) {
    const size_t n = L.p.size() / 3;
    if (!n) return 0.f;
    const auto it = std::upper_bound(L.s.begin(), L.s.end(), s);
    const size_t i = it == L.s.begin() ? 0 : static_cast<size_t>(it - L.s.begin()) - 1;
    if (i + 1 >= n) return L.p[(n - 1) * 3 + 1];
    const float seg = L.s[i + 1] - L.s[i], t = seg > 1e-4f ? std::clamp((s - L.s[i]) / seg, 0.f, 1.f) : 0.f;
    return L.p[i * 3 + 1] + (L.p[i * 3 + 4] - L.p[i * 3 + 1]) * t;
}

void lap_line_set(const Route& r, const std::vector<float>& road) {
    LapLine L;
    L.circuit = r.type == kRouteCircuit;
    L.p       = resample(road);
    // a sprint's line goes on 150 m back behind its start line, before 0 (its places there are under 0): the grid is up to
    // 116 m behind the line (a car every 10 m), and a car with no place within 40 m kept the one it had where the race
    // loaded (the festival): the race was won as it started
    float lead = 0.f;
    if (!L.circuit && L.p.size() >= 6) {
        float dx = L.p[3] - L.p[0], dy = L.p[4] - L.p[1], dz = L.p[5] - L.p[2];
        const float l = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (l > 1e-3f) {
            dx /= l, dy /= l, dz /= l;
            std::vector<float> back;
            for (float d = 150.f; d > 0.5f; d -= kSpacing) back.insert(back.end(), {L.p[0] - dx * d, L.p[1] - dy * d, L.p[2] - dz * d});
            L.p.insert(L.p.begin(), back.begin(), back.end());
            lead = 1.f;   // (measured below: the start line's place)
        }
    }
    const size_t n = L.p.size() / 3;
    L.s.assign(n, 0.f);
    for (size_t i = 1; i < n; ++i) {
        const float* a = &L.p[(i - 1) * 3];
        const float* b = &L.p[i * 3];
        L.s[i] = L.s[i - 1] + std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
    }
    if (lead > 0.f) {   // the start line at 0
        const size_t first = n - resample(road).size() / 3;
        const float at0    = L.s[first];
        for (float& v : L.s) v -= at0;
    }
    L.len = n ? L.s[n - 1] : 0.f;
    if (!L.circuit && !r.gates.empty()) L.finish = r.gates.back(), L.has_finish = true;
    // the checkpoints' places (not the last, the finish), each on from the one before (on a lap that comes back past
    // a gate, its own side)
    std::string log;
    float at                        = 0.f;
    const std::vector<size_t> order = checkpoint_order(r, false);
    for (size_t k = 0; k + 1 < order.size(); ++k) {
        const Gate& g = r.gates[order[k]];
        float best = at, bd = 1e30f;
        for (size_t i = 0; i < n; ++i) {
            if (L.s[i] < at) continue;
            const float* q = &L.p[i * 3];
            // in 3D: a route that spirals up passes over a gate's spot again a level up (TESTAAA's checkpoints 1, 3 and
            // 5, 6 m apart in height); across the ground only, its first checkpoint went on the line two levels up,
            // half way round, and the race was won as it started
            const float dd = (q[0] - g.pos[0]) * (q[0] - g.pos[0]) + (q[1] - g.pos[1]) * (q[1] - g.pos[1]) + (q[2] - g.pos[2]) * (q[2] - g.pos[2]);
            if (dd < bd) bd = dd, best = L.s[i];
        }
        at = best;
        L.cps.push_back(L.len > 0 ? best / L.len : 0.f);
        char b[64];
        std::snprintf(b, sizeof b, " %.3f (%.0f m off)", L.cps.back(), std::sqrt(bd));
        log += b;
    }
    logf("gamerace: lap line %.0f m, %s; checkpoints at%s", L.len, L.circuit ? "a circuit" : "a sprint", log.empty() ? " none" : log.c_str());
    std::scoped_lock lk{g_lap_mu};
    g_lap = std::move(L);
    g_lap_at.clear();
    g_lap_travel.clear();
    g_lap_told = 0;
}

// Whether the car is one of the running race's (its participants: game+0x365A808, +0x70 .. +0x78; a participant's
// Car at +0x18).
uint8_t* race_participant(uint8_t* car) {
    uint8_t* list   = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + 0x365A808), 0, nullptr);
    uint8_t** first = peek_or<uint8_t**>(list, 0x70, nullptr);
    uint8_t** last  = peek_or<uint8_t**>(list, 0x78, nullptr);
    for (uint8_t** q = first; q && q < last && q - first < 64; ++q)
        if (uint8_t* part = peek_or<uint8_t*>(q, 0, nullptr); part && peek_or<uint8_t*>(part, 0x18, nullptr) == car) return part;
    return nullptr;
}

// (Trace=1) the player's car, looked up once a second: d_car_route traces its place
uint8_t* trace_player_car() {
    static uint8_t* car  = nullptr;
    static DWORD looked = 0;
    if (GetTickCount() - looked < 1000) return car;
    looked = GetTickCount();
    using LocalPlayerFn = void* (*)(void*, int);
    using PlayerCarFn   = void (*)(void*, uint8_t**);
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34ABA60), 0, nullptr);
    void* pl = pm ? reinterpret_cast<LocalPlayerFn>(g_base + 0x21E0C0)(pm, 0) : nullptr;
    uint8_t* c = nullptr;
    if (pl) reinterpret_cast<PlayerCarFn>(g_base + 0x2DA060)(pl, &c);
    if (c) {   // the getter's reference given back (as tracker_dump_call)
        void** vt     = peek_or<void**>(c, 0, nullptr);
        void* release = peek_or<void*>(vt, 0x18, nullptr);
        if (release && reinterpret_cast<uintptr_t>(release) >= g_base && reinterpret_cast<uintptr_t>(release) < g_base + kGameImageSize)
            reinterpret_cast<void (*)(uint8_t*)>(release)(c);
    }
    car = c;
    return car;
}

// The line's point and way (across the ground, length 1) at s metres along it
void lap_point(const LapLine& L, float s, float pos[3], float dir[3]) {
    const size_t n = L.p.size() / 3;
    const auto it  = std::upper_bound(L.s.begin(), L.s.end(), s);
    size_t i       = it == L.s.begin() ? 0 : static_cast<size_t>(it - L.s.begin()) - 1;
    if (i + 1 >= n) i = n - 2;
    const float seg = L.s[i + 1] - L.s[i], t = seg > 1e-4f ? std::clamp((s - L.s[i]) / seg, 0.f, 1.f) : 0.f;
    const float* a = &L.p[i * 3];
    const float* b = &L.p[i * 3 + 3];
    for (int k = 0; k < 3; ++k) pos[k] = a[k] + (b[k] - a[k]) * t;
    // its way over 10 m round there (one 2 m step can be a kink)
    const size_t j0 = i >= 2 ? i - 2 : 0, j1 = std::min(n - 1, i + 3);
    float dx = L.p[j1 * 3] - L.p[j0 * 3], dz = L.p[j1 * 3 + 2] - L.p[j0 * 3 + 2];
    const float l = std::sqrt(dx * dx + dz * dz);
    if (l > 1e-3f) dx /= l, dz /= l;
    else dx = 0.f, dz = 1.f;
    dir[0] = dx, dir[1] = 0.f, dir[2] = dz;
}

// On one of the grid's slots (where the game puts each car as the race starts or restarts): within 3 m of it
bool on_grid_slot(const float q[3]) {
    for (const auto& g : g_slots) {
        const float dx = q[0] - g[0], dz = q[2] - g[2];
        if ((g[0] != 0.f || g[2] != 0.f) && dx * dx + dz * dz < 9.f && std::fabs(q[1] - g[1]) < 4.f) return true;
    }
    return false;
}

// The game's reset of a car (rolled over, or off its route) finds the nearest road in the map's road graph, not the
// race's line: on RAK74's NICE GARDEN WALK, mostly off any road, it put the player outside the course, far from the
// next checkpoint, or facing back the way it came. A car the game put somewhere (10 m and more in one update) more
// than 10 m off the line at its place, or facing away from where the line goes, is put on the line at its place,
// facing along it, stopped (its dynamics' rows right +0x20, up +0x30, forward +0x40, position +0x10: as the `carput`
// research command checked in game). True if it was; q and fwd are then its new pose.
bool lap_reset_fix(const LapLine& L, uint8_t* dyn, float at, float q[3], float fwd[3]) {
    const float fl = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    float p[3], dir[3], off = 0.f;
    // the game's own place is fine on the line (within 10 m), facing along it, and no further on than the car's place:
    // a race restarted (the grid) or a reset back along the line
    const float s_any = lap_nearest(L, q, nullptr, fwd, &off);
    lap_point(L, s_any, p, dir);
    float ahead_by = s_any - at;
    if (L.circuit) {
        if (ahead_by > L.len * 0.5f) ahead_by -= L.len;
        else if (ahead_by < -L.len * 0.5f) ahead_by += L.len;
    }
    if (off <= 10.f && fl > 1e-3f && (fwd[0] * dir[0] + fwd[2] * dir[2]) / fl > 0.5f && ahead_by <= 25.f) return false;
    lap_point(L, at, p, dir);
    off = std::sqrt((q[0] - p[0]) * (q[0] - p[0]) + (q[2] - p[2]) * (q[2] - p[2]));
    const float facing = fl > 1e-3f ? (fwd[0] * dir[0] + fwd[2] * dir[2]) / fl : 1.f;
    const float right[4] = {dir[2], 0.f, -dir[0], 0.f}, up[4] = {0.f, 1.f, 0.f, 0.f}, ahead[4] = {dir[0], 0.f, dir[2], 0.f};
    const float pos[4]   = {p[0], p[1] + 0.5f, p[2], 1.f};
    if (!poke(dyn, 0x20, right) || !poke(dyn, 0x30, up) || !poke(dyn, 0x40, ahead) || !poke(dyn, 0x10, pos)) return false;
    uint8_t* iface = dyn + 0x3A0;
    void** dvt     = peek_or<void**>(iface, 0, nullptr);
    if (dvt && peek_or<uintptr_t>(dvt, 0x290, 0) == g_base + 0x12E3CF0) {   // SetVelocity: stopped
        alignas(16) float v[4] = {0, 0, 0, 0};
        reinterpret_cast<void (*)(void*, const float*)>(dvt[0x290 / 8])(iface, v);
    }
    static uint32_t told = 0;
    if (told++ < 50)
        logf("gamerace: a car the game reset to (%.0f, %.0f, %.0f), %.0f m off the race's line%s: put on it at %.0f m (%.0f, %.0f, %.0f)",
             q[0], q[1], q[2], off, facing > 0.5f ? "" : " facing away", at, p[0], p[1], p[2]);
    std::memcpy(q, pos, 3 * sizeof(float));
    std::memcpy(fwd, ahead, 3 * sizeof(float));
    return true;
}

using CarRouteFn = float (*)(uint8_t* car, void* trackable);
CarRouteFn o_car_route = nullptr;
float d_car_route(uint8_t* car, void* trackable) {
    const float game = o_car_route(car, trackable);
    if (!g_armed.load() || !g_swapped.load()) return game;
    uint8_t* part = race_participant(car);
    if (!part) return game;
    float q[3], fwd[3];
    uint8_t* body = peek_or<uint8_t*>(car, 0x4C08, nullptr);
    if (!body || !peek(body - 0x3A0, 0x10, &q) || !peek(body - 0x3A0, 0x40, &fwd)) return game;
    std::scoped_lock lk{g_lap_mu};
    const LapLine& L = g_lap;
    if (L.len < 10.f) return game;
    float dist = 0.f, s = 0.f;
    bool kept = false;   // its last place kept (too far off the line, or a jump refused)
    bool cut = false, rejoined = false;   // (for the trace) a loop cut; back on the line after being lost
    LapTravel& tr = g_lap_travel[car];
    if (g_lap_at.count(car) && L.has_finish && !tr.crossed && route_crossed(L.finish, tr.at, q)) tr.crossed = true;
    if (g_lap_at.count(car)) {
        const float step = std::sqrt((q[0] - tr.at[0]) * (q[0] - tr.at[0]) + (q[1] - tr.at[1]) * (q[1] - tr.at[1]) + (q[2] - tr.at[2]) * (q[2] - tr.at[2]));
        if (step < 10.f) tr.since += step;   // driven; more in one update is the game putting the car somewhere (the grid, a reset)
        else if (on_grid_slot(q)) {
            // the race restarted: the car's on its grid slot. Its place starts again, as at the race's start. (Taken for a
            // reset, it was put back on the line where it had been: restarted, cars started all round the lap, the
            // player too, a Drivatar well past the start line, the user's map showed.)
            g_lap_at.erase(car);
            tr = LapTravel{};
            static uint32_t told = 0;
            if (told++ < 30) tracef("gamerace: a car put on its grid slot at (%.1f, %.1f): the race restarted, its place taken again", q[0], q[2]);
        } else if (std::fabs(q[0]) + std::fabs(q[2]) < 1.f) {
            // the world's origin: where a restart puts every car for a moment before the grid (not a reset)
        } else if (car == trace_player_car() && lap_reset_fix(L, body - 0x3A0, g_lap_at[car], q, fwd)) {
            // the player's car only: a Drivatar put back on the line where it was landed on whatever was there (the
            // player's car, most often), and the two went through each other for the rest of the race
            tr.since = 0.f;
        }
    }
    std::memcpy(tr.at, q, sizeof tr.at);
    auto it = g_lap_at.find(car);
    const float was = it != g_lap_at.end() ? it->second : -1.f;
    if (it != g_lap_at.end()) {
        // near where it was (60 m back to 40 m on); put further off than 40 m (the game's reset put a car rolled off a
        // Hot Wheels track onto the road under it, 113 m away, and the nearest place on the whole line was by the finish:
        // the sprint was won before its first checkpoint), its place is kept: it never jumps ahead
        // going the car's way: at a hairpin the lap's way out and way back are a few metres apart, both near where it
        // was, and a car on the way back a few metres off the line was put on the way out, went backwards down it and
        // was never found again (RAK74's NICE GARDEN WALK: the player's place held at 11 % for good, no lap counted,
        // last in the standings); none going its way (spun round), the nearest either way
        s = lap_nearest(L, q, &it->second, fwd, &dist);
        if (dist > 1e10f) s = lap_nearest(L, q, &it->second, nullptr, &dist);
        // a better place further on, going its way, within what it has driven and 120 m: the same line drew a small
        // loop (75 m of line in 15 m of road) that the player drove straight through; the loop's far side was more
        // than 40 m on, so refused, and the place was never found again for the rest of the lap
        {
            float d3 = 0.f;
            const float s3 = lap_nearest(L, q, nullptr, fwd, &d3, it->second + tr.since + 120.f);
            if (d3 <= 40.f && d3 + 5.f < dist && s3 > s) s = s3, dist = d3, cut = true;
        }
        if (dist > 40.f) {
            // far from where it was (put on the grid from wherever it was as the race loaded: the festival 8 km away gave
            // it a place a quarter of the way round, kept, and the race was won 0.017 s in; or reset after a fall): its
            // place looked for again, anywhere back and at most 40 m on, so it never jumps ahead
            float d2 = 0.f;
            // (on by at most 120 m more than it has really driven since: a shortcut off the line comes back further on)
            const float reach = it->second + 120.f + tr.since;
            float s2 = lap_nearest(L, q, nullptr, fwd, &d2, reach);
            if (d2 > 1e10f) s2 = lap_nearest(L, q, nullptr, nullptr, &d2, reach);
            s    = d2 <= 40.f ? s2 : it->second;
            kept = d2 > 40.f;
            dist = d2;
        }
        // lost (its place kept or 8 m and more off) for 150 m of driving, and back on the line, going its way at its
        // height, at most 150 m further on than it has driven: its place there. Without this one missed place kept a
        // car lost for good, as above.
        if (dist > 8.f && tr.since > 150.f) {
            float d4        = 0.f;
            const float s4 = lap_rejoin(L, q, fwd, it->second, it->second + tr.since + 150.f, &d4);
            if (s4 >= 0.f) s = s4, dist = d4, kept = false, rejoined = true;
        }
        // never more than 25 m further on than the car has really driven since its place was last taken (at the line's height): on a route
        // spiralling up, the line a level up is a few metres over the car (TESTAAA was won from 95 %, below the top).
        // Such a jump is refused, and the log says so. (Measured against the frame alone, a car that cut a corner 39 m
        // off the line on Storm Island was refused at 18 % for the rest of the race: every later place was "a jump".)
        // Never on while it's well under the line there (8 m and more below it: on the ground under TESTAAA's ramps a car
        // crept round to 99 % a few metres at a time, the line 12 to 39 m over it). Over it (in the air off a jump) it does.
        if (s > it->second && q[1] < lap_height(L, s) - 8.f) {
            s    = it->second;
            kept = true;
        }
        // What it has driven counts only when it's at the line's height there (within 6 m): a corner cut beside the line
        // on Storm Island did, a car fallen off TESTAAA's ramps and driven to the finish along the ground below them
        // didn't (it had finished 7th that way: the ramps skipped).
        // At the line's height it may also be up to 100 m further on than that (a loop or corner cut, as above).
        const float allow = std::fabs(q[1] - lap_height(L, s)) < 6.f ? tr.since + 100.f : 0.f;
        if (!rejoined && s > it->second + 25.f + allow) {
            static uint32_t told = 0;
            if (told++ < 20)
                tracef("gamerace: a car's place on the line jumped %.0f m -> %.0f m (at (%.1f, %.1f, %.1f), %.1f m off it): kept at %.0f m",
                     it->second, s, q[0], q[1], q[2], dist, it->second);
            s    = it->second;
            kept = true;
        }
    } else {   // new: the nearest going the car's way
        s = lap_nearest(L, q, nullptr, fwd, &dist);
        if (dist > 1e10f) s = lap_nearest(L, q, nullptr, nullptr, &dist);
        // more than 40 m off (still where the race loaded: the festival, 5 km away, gave the player a place 11 % of the
        // way round): no place yet; it's at the start until the game puts it on the grid
        if (dist > 40.f) {
            tr.since = 0.f;
            return 0.f;
        }
    }
    if (trace_on() && car == trace_player_car()) {   // (Trace=1) the player's place, four times a second
        static DWORD told = 0;
        if (GetTickCount() - told >= 250) {
            told = GetTickCount();
            tracef("gamerace: lap: player at (%.1f, %.1f, %.1f) heading (%.2f, %.2f): place %.0f -> %.0f m, %.1f m off the line, %s, driven since %.0f m, line height there %.1f%s%s",
                   q[0], q[1], q[2], fwd[0], fwd[2], was, s, dist, kept ? "KEPT" : "taken", tr.since, lap_height(L, s), cut ? ", a cut" : "", rejoined ? ", back on the line" : "");
        }
    }
    if (!kept) tr.since = 0.f;   // its place taken: what it drives from here counts from here
    // a sprint's end only across its finish line: near the line's end anywhere else (beside it, or on the ground 100 m
    // under TESTAAA's finish at the top of its ramps) a car's place stops short of it
    if (L.has_finish && !tr.crossed && s > L.len - 2.f) s = L.len - 2.f;
    g_lap_at[car] = s;
    // the checkpoints' fractions in the car's lap tracker (as many as the race has, with 0 and 1 round them)
    if (uint8_t* t = peek_or<uint8_t*>(car, 0x4F40, nullptr)) {
        uint8_t* cb = peek_or<uint8_t*>(t, 0, nullptr);
        uint8_t* ce = peek_or<uint8_t*>(t, 8, nullptr);
        if (cb && ce && (ce - cb) / 4 == static_cast<std::ptrdiff_t>(L.cps.size()) + 2) {
            for (size_t k = 0; k < L.cps.size(); ++k) {
                const auto off = static_cast<std::ptrdiff_t>(4 * (k + 1));
                if (peek_or<float>(cb, off, -1.f) != L.cps[k]) poke<float>(cb, off, L.cps[k]);
            }
        } else if (cb && ce && g_lap_told.exchange(1) == 0) {
            logf("gamerace: a lap tracker has %lld checkpoints, not %zu: its own left", static_cast<long long>((ce - cb) / 4), L.cps.size() + 2);
        }
    }
    const float f = s / L.len;
    return L.circuit ? (f >= 1.f ? 0.f : f) : std::clamp(f, 0.f, 1.f);
}

using StickyFn = void (*)(uint8_t*);
StickyFn o_sticky = nullptr;
void fill_from_donor(uint8_t* comp) {
    uint8_t* donor = nullptr;
    const bool island = on_island();   // the map the player's on: a start point of its own
    {
        std::scoped_lock lk{g_donor_mu};
        for (auto it = g_donors.rbegin(); it != g_donors.rend(); ++it) {
            uint8_t* d = *it;
            if (d == comp || peek_or<uintptr_t>(d, 0, 0) != g_base + 0x2CECAF0) continue;
            if (peek_or<int>(d, 0x618, 0) <= 0 || peek_or<uint8_t>(d, 0x718, 9) != (island ? 1 : 0) || peek_or<int>(d, 0x698, 0) <= 0) continue;
            donor = d;
            break;
        }
    }
    if (!donor && island) {
        logf("gamerace: no Storm Island start point of the game's to copy; the solo race's start point left as it is");
        return;
    }
    if (!donor) {
        // none of the game's to copy: a real mainland route's, from the database (Tracks 560: Route 251, AnthemOnlineEvents
        // 98: a 3-lap LapsRace at RoadTripLocation 6, race mode 0, ribbon 0); an empty one crashed the options page
        // (game+0x2D8EA4 reading 0x68). The race's route is then EventLab's, as above.
        // its route id EventLab's own (the pool's): the options page finds its start point by it (with 251, the
        // game's own route 251 start point took the options, and Extra Options refused the race: "no matching
        // offline setup"); the rest a real route's
        poke<int>(comp, 0x618, g_route_id.load());
        poke<int>(comp, 0x638, 6);
        poke<int>(comp, 0x678, 5954);
        for (std::ptrdiff_t off : {0x698, 0x6B8}) poke<int>(comp, off, 98);
        poke<uint8_t>(comp, 0x718, 0);
        poke<int>(comp, 0x738, 0);
        poke<int>(comp, 0x758, 0);
        logf("gamerace: the solo race's start point filled in as route 251's (no start point of the game's to copy)");
        return;
    }
    for (std::ptrdiff_t off : {0x638, 0x678, 0x698, 0x6B8, 0x6D8, 0x6F8, 0x738, 0x758}) poke<int>(comp, off, peek_or<int>(donor, off, 0));
    poke<int>(comp, 0x618, g_route_id.load());   // its own route id (see below)
    poke<uint8_t>(comp, 0x718, island ? 1 : 0);
    logf("gamerace: the solo race's start point filled in from route %d's", peek_or<int>(donor, 0x618, 0));
}
void d_sticky(uint8_t* comp) {
    if (g_solo_pending.exchange(false)) call_guarded([](void* c) { fill_from_donor(static_cast<uint8_t*>(c)); }, comp);
    o_sticky(comp);
}

struct MsvcStr {
    const char* ptr;
    size_t pad;
    size_t size, cap;
};
static_assert(sizeof(MsvcStr) == 0x20);
const char kSoloTemplate[] = "online_freeroam_route_activation";

// The game's own online route start points (NetworkRouteActivationComponent, ctor 0x7FDEE0, dtor 0x7FF550), recorded as
// they're made. The solo race starts one of them (a real mainland route's: the options page and Extra Options both go
// by its route, and a start point made by EventLab, with a route id of its own or a borrowed one, either crashed the
// page or had Extra Options refuse the race), as pressing X at it would: its entity (0x1908000(component, &entity)),
// its activation_state_machine (0x19048A0(&id, name), 0x3CFE20(entity, &out, &id)) started (0x564320(state machine)).
// The race is then EventLab's route, by the route id swap above.
std::mutex g_routes_mu;
std::vector<uint8_t*> g_route_points;
using CompCtorFn = uint8_t* (*)(uint8_t*, void*, void*, void*);
using CompDtorFn = uint8_t* (*)(uint8_t*, int);
CompCtorFn o_rp_ctor = nullptr;
CompDtorFn o_rp_dtor = nullptr;
uint8_t* d_rp_ctor(uint8_t* self, void* a, void* b, void* c) {
    uint8_t* r = o_rp_ctor(self, a, b, c);
    std::scoped_lock lk{g_routes_mu};
    g_route_points.push_back(self);
    return r;
}
// Its update (vtable slot 4, 0x80F390: puts the marker's position at +0x780). Most start points are made at boot,
// before EventLab's hooks are in, so they're recorded here too, when they're first updated.
using CompUpdFn = void (*)(uint8_t*, void*, void*, void*);
CompUpdFn o_rp_update = nullptr;
void d_rp_update(uint8_t* self, void* a, void* b, void* c) {
    {
        std::scoped_lock lk{g_routes_mu};
        if (std::find(g_route_points.begin(), g_route_points.end(), self) == g_route_points.end()) g_route_points.push_back(self);
    }
    o_rp_update(self, a, b, c);
}
uint8_t* d_rp_dtor(uint8_t* self, int flags) {
    {
        std::scoped_lock lk{g_routes_mu};
        g_route_points.erase(std::remove(g_route_points.begin(), g_route_points.end(), self), g_route_points.end());
    }
    return o_rp_dtor(self, flags);
}
// a mainland route's (a race's: a free-for-all event, not on the island), route 251's if it's there
// The host: a mainland route's (a free-for-all race, not on the island) whose race is the route's kind: a lap race
// (RaceMode +0x738 0, LapsRace) for a circuit, a point to point one (31, P2P) for a sprint (a lap race's finish is
// its start line, so a sprint on one never finishes). Route 251 (D'Orcia Circuit) and 2261 if they're there.
// On Storm Island (its start points' IsOnIsland 1) the races are the island's own kinds (RaceModes): a sprint on a
// RallyRush (33, point to point), a circuit on a RallyX (32, laps); its other online races are cross-country ones
// (34, 35) or King / Infection (25, 26), not taken.
uint8_t* host_route_point(bool sprint) {
    std::scoped_lock lk{g_routes_mu};
    const uint8_t island = on_island() ? 1 : 0;   // the map the player's on: one of its own start points
    const int mode = island ? (sprint ? 33 : 32) : (sprint ? 31 : 0), prefer = island ? 0 : sprint ? 2261 : 251;
    uint8_t* any   = nullptr;
    for (uint8_t* c : g_route_points) {
        if (peek_or<uintptr_t>(c, 0, 0) != g_base + 0x2CECAF0) continue;
        const int route = peek_or<int>(c, 0x618, 0);
        if (route <= 0 || peek_or<uint8_t>(c, 0x718, 9) != island || peek_or<int>(c, 0x698, 0) <= 0) continue;
        if (peek_or<int>(c, 0x738, -1) != mode) continue;
        if (route == prefer) return c;
        if (!any) any = c;
    }
    return any;
}
void start_route_point(void* a) {
    uint8_t* comp = static_cast<uint8_t*>(a);
    Shared ent{}, id{}, gsm{};
    reinterpret_cast<void* (*)(uint8_t*, Shared*)>(g_base + 0x1908000)(comp, &ent);
    if (!ent.p) return;
    reinterpret_cast<void* (*)(Shared*, const char*)>(g_base + 0x19048A0)(&id, "activation_state_machine");
    reinterpret_cast<void* (*)(uint8_t*, Shared*, Shared*)>(g_base + 0x3CFE20)(ent.p, &gsm, &id);
    if (gsm.p) reinterpret_cast<void (*)(uint8_t*)>(g_base + 0x564320)(gsm.p);
    logf("gamerace: route %d's start point (race mode %d, event %d) %s", peek_or<int>(comp, 0x618, 0), peek_or<int>(comp, 0x738, -1),
         peek_or<int>(comp, 0x698, 0), gsm.p ? "started" : "has no activation state machine");
    release_shared(gsm.ctrl);
    release_shared(id.ctrl);
    release_shared(ent.ctrl);
}

// The race's name: the game's races show their track's (Tracks.ShortDisplayNameAllCaps, 0xB4E040(&out, track): the
// race's menu, the results...). While EventLab's race is armed, the host race's track's name is the route's title,
// made with MakeDisplayString 0x323310(&out, utf8, -1) (the PDB's name). The host's track: its free-for-all event's
// (AnthemOnlineEvents.TrackId), from the game's database ([[0x34ABA60] +0x40] vtable +0x48, as Extra Options asks it).
std::atomic<int> g_host_track{-1};
std::mutex g_title_mu;
std::string g_race_title;
std::string g_race_title_en;   // its English (the default title's), for a code page without its letters (game_text)
std::string g_race_creator;    // the race intro's "<GAMERTAG> PRESENTS": the event's creator, in capitals
std::string game_text(const std::string& utf8, const char* english);   // below
using TrackNameFn = void** (*)(void**, int);
TrackNameFn o_track_name = nullptr;
void** d_track_name(void** out, int track) {
    if (track > 0 && g_armed.load() && track == g_host_track.load()) {
        std::string t;
        {
            std::scoped_lock lk{g_title_mu};
            t = g_race_title;
        }
        if (!t.empty()) {
            t = game_text(t, g_race_title_en.c_str());   // in the code page MakeDisplayString reads (above)
            reinterpret_cast<void* (*)(void**, const char*, int)>(g_base + 0x323310)(out, t.c_str(), -1);
            return out;
        }
    }
    return o_track_name(out, track);
}

// The race intro's title panel (UI scene PreraceCutsceneTrackName2Panel, class PreRaceCutsceneTrackName: "<place>"
// over "HORIZON SOLO", then the race's kind over its name) has its place in Panel1Title (+0x410), filled by its vf145:
// for an online event (EventLab's solo race's host) by 0xE58F90(panel) (the town of the event in the game options;
// Castelletto for EventLab's host), for an AnthemEvent by 0xE59410(panel), elsewhere by the setter 0xE6E7A0(panel,
// display string). After either filler, while EventLab's race is armed, it's set again, through the setters, to
// the event's creator's gamertag over "PRESENTS" (Panel1Content1, +0x418, setter 0xE6E6C0; it was "HORIZON SOLO"),
// as FH5's EventLab races open.
// Text for the game's MakeDisplayString (0x323310), which reads it in the Windows code page, not UTF-8 (the
// platform's game-notes.md): `utf8` (a translation) in the code page; `english` instead when the code page hasn't
// one of its letters (Japanese on a Western Windows, say), so it never shows garbled.
std::string game_text(const std::string& utf8, const char* english) {
    if (utf8.empty()) return english ? english : "";
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 0) return english ? english : "";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, w.data(), n);
    BOOL lossy = FALSE;
    const int m = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, w.c_str(), -1, nullptr, 0, nullptr, &lossy);
    if (m <= 0 || lossy) return english ? english : utf8;
    std::string out(static_cast<size_t>(m), '\0');
    WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, w.c_str(), -1, out.data(), m, nullptr, &lossy);
    out.resize(static_cast<size_t>(m - 1));
    return out;
}

using PanelTextFn = void (*)(uint8_t* panel, uint8_t* text);
void panel_text(uint8_t* panel, uintptr_t setter, const char* utf8) {
    // the text as the game makes a place's: a string (MakeDisplayString 0x323310, as the track name's), made the
    // UI's text by 0xB27DD0(&text, &string) (which lets go of the string); the text's refcount at +0x10
    void* name = nullptr;
    reinterpret_cast<void* (*)(void**, const char*, int)>(g_base + 0x323310)(&name, utf8, -1);
    if (!name) return;
    uint8_t* text = nullptr;
    reinterpret_cast<void* (*)(uint8_t**, void**)>(g_base + 0xB27DD0)(&text, &name);
    if (!text) return;
    reinterpret_cast<PanelTextFn>(g_base + setter)(panel, text);   // the panel takes its own reference
    if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(text + 0x10)) == 0) reinterpret_cast<void (*)(uint8_t*)>(g_base + 0x257730)(text);
}
void eventlab_title(uint8_t* panel) {
    std::string creator;
    {
        std::scoped_lock lk{g_title_mu};
        creator = g_race_creator;
    }
    // the gamertag as it is ("EVENTLAB" where it's empty, or has a letter the PC's Windows code page lacks)
    panel_text(panel, 0xE6E7A0, game_text(creator.empty() ? "EVENTLAB" : creator, "EVENTLAB").c_str());
    // L10N(max=24): the race intro's title panel, under the event's creator's gamertag ("<GAMERTAG> PRESENTS"), in capitals. Shown in English where the PC's Windows code page lacks a letter of it
    panel_text(panel, 0xE6E6C0, game_text(FH2_TR(g_api, g_mod, "race.intro.presents", "PRESENTS"), "PRESENTS").c_str());
}
using PanelFillFn = void (*)(uint8_t* panel, void* a, void* b, void* c);
PanelFillFn o_fill_online = nullptr, o_fill_anthem = nullptr;
void d_fill_online(uint8_t* panel, void* a, void* b, void* c) {
    o_fill_online(panel, a, b, c);
    if (g_armed.load()) eventlab_title(panel);
}
void d_fill_anthem(uint8_t* panel, void* a, void* b, void* c) {
    o_fill_anthem(panel, a, b, c);
    if (g_armed.load()) eventlab_title(panel);
}

// No Rivals after EventLab's races: the post-race flow (stateflow post_race_flow.xml, common_flow) offers a rival
// ("NEW RIVAL ... Do you want to race your rival?", its show_rivals) only if RivalsModule's IsPlayerCarValidForRivals
// says yes, and goes on to the rest of the results if not. That method is 0x668750(module) (the module's methods are
// named in 0x64C8F0, each function given just before its name); it says no while EventLab's race is armed.
using RivalsCarFn = bool (*)(uint8_t*);
RivalsCarFn o_rivals_car = nullptr;
bool d_rivals_car(uint8_t* module) {
    if (!g_armed.load()) return o_rivals_car(module);
    static DWORD told = 0;
    if (GetTickCount() - told > 10000) told = GetTickCount(), tracef("gamerace: no rival after this race (EventLab's)");
    return false;
}

int db_int(const std::string& sql, const char* column) {
    uint8_t* manager = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + 0x34ABA60), 0, nullptr);
    uint8_t* db      = peek_or<uint8_t*>(manager, 0x40, nullptr);
    if (!db) return -1;
    MsvcStr q{sql.c_str(), 0, sql.size(), sql.size() < 16 ? 16 : sql.size()};
    void* rows = nullptr;
    reinterpret_cast<void* (*)(void*, void**, MsvcStr*)>((*reinterpret_cast<void***>(db))[9])(db, &rows, &q);
    if (!rows) return -1;
    void** vt = *reinterpret_cast<void***>(rows);
    int v     = -1;
    if (reinterpret_cast<int (*)(void*)>(vt[0x148 / 8])(rows) > 0) {
        const std::string col = column;
        MsvcStr c{col.c_str(), 0, col.size(), 16};
        v = reinterpret_cast<int (*)(void*, MsvcStr*)>(vt[0x110 / 8])(rows, &c);
    }
    reinterpret_cast<void (*)(void*)>(vt[3])(rows);
    return v;
}

// Extra Options' Show All Events, borrowed while EventLab's race is set up. Extra Options only sets up an offline
// race (its event options, grid, preparation: apply_setup / prepare_race) with it on; off, the game goes its online
// way and waits on the loading screen for good (tested). On, it also shows its races' blips on the map, which the
// player may not want: so EventLab switches it on in memory (never in FH2_ExtraOptions.dat) as its race starts, and
// back off as soon as the player is driving again (the race running, or backed out to free roam), before Extra
// Options' map update (free roam only) shows anything. Its settings: the writable copy in its DLL (winmm.dll in the
// Azimuth folder) of {magic 'FHD2' 0x32444846, version, int values[]}, Show All Events values[24] (+104); Extra
// Options reads it each time (video_setting_get).
constexpr uint32_t kEoMagic = 0x32444846;
constexpr size_t kEoShowAll = 8 + 24 * 4;
int* g_eo_show_all = nullptr;
bool g_eo_looked   = false;
bool g_eo_borrowed = false;   // EventLab switched it on; it goes back off

int* find_eo_show_all() {
    if (g_eo_looked) return g_eo_show_all;
    g_eo_looked = true;
    const std::wstring want = std::wstring(g_api->azimuth_dir) + L"\\winmm.dll";
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return nullptr;
    uint8_t* base = nullptr;
    MODULEENTRY32W me{};
    me.dwSize = sizeof me;
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
        if (_wcsicmp(me.szExePath, want.c_str()) == 0) base = me.modBaseAddr;
    CloseHandle(snap);
    if (!base) {
        logf("gamerace: Extra Options' DLL (winmm.dll) isn't loaded");
        return nullptr;
    }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections && !g_eo_show_all; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        uint8_t* at = base + sec->VirtualAddress;
        for (size_t o = 0; o + kEoShowAll + 4 <= sec->Misc.VirtualSize; o += 4) {
            if (peek_or<uint32_t>(at, o, 0) != kEoMagic) continue;
            const uint32_t version = peek_or<uint32_t>(at, o + 4, 0);
            const int v            = peek_or<int>(at, o + kEoShowAll, -1);
            if (version >= 8 && version < 256 && (v == 0 || v == 1)) {
                g_eo_show_all = reinterpret_cast<int*>(at + o + kEoShowAll);
                break;
            }
        }
    }
    logf("gamerace: Extra Options' Show All Events %s", g_eo_show_all ? (*g_eo_show_all ? "found (on)" : "found (off)") : "not found");
    return g_eo_show_all;
}
// On for EventLab's race; false if it can't be (the race would never load)
bool eo_events_on() {
    int* p = find_eo_show_all();
    if (!p) return false;
    if (peek_or<int>(p, 0, 1) == 0) {
        poke<int>(p, 0, 1);
        g_eo_borrowed = true;
        logf("gamerace: Extra Options' Show All Events on while the race is set up");
    }
    return true;
}
void eo_events_restore() {
    if (!g_eo_borrowed) return;
    g_eo_borrowed = false;
    if (g_eo_show_all) poke<int>(g_eo_show_all, 0, 0);
    logf("gamerace: Extra Options' Show All Events off again");
}

// The solo race, from its start to the player driving again: 1 started (still driving), 2 in its menus and loading.
int g_solo_phase = 0;
DWORD g_solo_at  = 0;
void let_go_of_start_point();
void solo_watch() {
    if (!g_solo_phase) return;
    const bool driving = editor_driving();
    if (g_solo_phase == 1) {
        if (!driving) g_solo_phase = 2;
        else if (GetTickCount() - g_solo_at > 15000) {   // its menus never came
            g_solo_phase = 0;
            eo_events_restore();
            logf("gamerace: the race's menus didn't come up");
        }
        return;
    }
    if (!driving) return;
    g_solo_phase = 0;
    eo_events_restore();
    if (!g_swapped.load()) {   // backed out (its options or car screen): no race
        offline_race_over();
        g_armed      = false;
        g_host_track = -1;
        let_go_of_start_point();
        world_race_over();
        logf("gamerace: the race was backed out of; races are the game's own again");
    }
}

struct StartCall {
    uint8_t* r2r;
    bool solo;
};
void start_call(void* a) {
    auto* c = static_cast<StartCall*>(a);
    if (c->solo) {
        uint8_t* host = host_route_point(g_event_race.load() == kSprintEvent);
        if (!host) {
            std::string seen;
            {
                std::scoped_lock lk{g_routes_mu};
                char b[128];
                for (size_t i = 0; i < g_route_points.size() && i < 40; ++i) {
                    uint8_t* q = g_route_points[i];
                    std::snprintf(b, sizeof b, " [vt %llX route %d ffa %d island %d mode %d]", static_cast<unsigned long long>(peek_or<uintptr_t>(q, 0, 0) - g_base),
                                  peek_or<int>(q, 0x618, 0), peek_or<int>(q, 0x698, 0), peek_or<uint8_t>(q, 0x718, 9), peek_or<int>(q, 0x738, -1));
                    seen += b;
                }
                int counts[2][3] = {};   // [island][kind: other, lap race, P2P]
                std::string isl;
                for (uint8_t* q : g_route_points) {
                    const int il = peek_or<uint8_t>(q, 0x718, 9) == 1 ? 1 : 0, mode = peek_or<int>(q, 0x738, -1);
                    ++counts[il][mode == 0 ? 1 : mode == 31 ? 2 : 0];
                    if (il && isl.size() < 600) {
                        std::snprintf(b, sizeof b, " [route %d ffa %d mode %d]", peek_or<int>(q, 0x618, 0), peek_or<int>(q, 0x698, 0), mode);
                        isl += b;
                    }
                }
                std::snprintf(b, sizeof b, "mainland %d lap / %d P2P / %d other, island %d / %d / %d; island:", counts[0][1], counts[0][2], counts[0][0],
                              counts[1][1], counts[1][2], counts[1][0]);
                seen = std::to_string(g_route_points.size()) + " recorded: " + b + isl + "; first:" + seen;
            }
            logf("gamerace: no route start point of the game's to start (%s); nothing started", seen.c_str());
        }
        else {
            const int ffa   = peek_or<int>(host, 0x698, 0);
            const int track = db_int("SELECT TrackId FROM AnthemOnlineEvents WHERE AnthemOnlineEventId=" + std::to_string(ffa), "TrackId");
            if (g_use_eo && !eo_events_on()) {
                logf("gamerace: Extra Options' Show All Events can't be switched on for the race; nothing started");
                return;
            }
            g_host_track    = track;
            logf("gamerace: the race's name is its track's (%d) while it's EventLab's", track);
            start_route_point(host);
            g_solo_phase = 1;
            g_solo_at    = GetTickCount();
        }
        return;
    }
    // Never a championship's race under EventLab's (the user, 2026-12-03: it'd count for that championship, and
    // ruin a career): only the solo race, which clears the career race.
    if (!c->solo) return;
    // the template and the flow, swapped for the call (long strings: a pointer, its size, a capacity of 16 or more)
    uint8_t saved_t[0x20], saved_f[0x20];
    std::memcpy(saved_t, c->r2r + 0xB0, 0x20);
    std::memcpy(saved_f, c->r2r + 0xE8, 0x20);
    const MsvcStr t{kSoloTemplate, 0, sizeof kSoloTemplate - 1, sizeof kSoloTemplate - 1};
    const MsvcStr f{kSoloFlow, 0, sizeof kSoloFlow - 1, sizeof kSoloFlow - 1};
    std::memcpy(c->r2r + 0xB0, &t, 0x20);
    std::memcpy(c->r2r + 0xE8, &f, 0x20);
    g_solo_pending = false;   // filled at its making now (the sticky route hook stays as a fallback)
    g_solo_making  = true;
    reinterpret_cast<void (*)(uint8_t*, int)>(g_base + 0x671320)(c->r2r, g_event_race.load());
    g_solo_making = false;
    std::memcpy(c->r2r + 0xB0, saved_t, 0x20);
    std::memcpy(c->r2r + 0xE8, saved_f, 0x20);
}

void go_frame() {
    solo_watch();
    if (g_go.load() != 1) return;
    if (GetTickCount() - g_go_since > 5 * 60 * 1000) {   // never got back on the road
        g_go = 0;
        return;
    }
    if (!editor_driving() || !g_armed.load()) return;
    g_go = 0;
    if (!g_extra_options) {
        logf("gamerace: no solo race here (neither Extra Options' nor EventLab's own offline race is ready); nothing started");
        return;
    }
    StartCall c{free_roam_r2r(), g_extra_options};
    if (!c.r2r) {
        logf("gamerace: free roam's race-to-race switch isn't there (not in offline free roam?); start a race from a championship");
        std::scoped_lock lk{g_r2r_mu};   // the ones there are, and their flows (to see why)
        tracef("gamerace: %zu race-to-race components made", g_r2r.size());
        for (uint8_t* rc : g_r2r) {
            const size_t size = peek_or<size_t>(rc, 0xF8, 0), cap = peek_or<size_t>(rc, 0x100, 0);
            char flow[128] = {};
            const void* text = cap >= 16 ? peek_or<void*>(rc, 0xE8, nullptr) : static_cast<const void*>(rc + 0xE8);
            if (size && size < 120 && text) copy_safe(flow, text, size);
            tracef("gamerace:   %p flow (%zu) \"%s\"", static_cast<void*>(rc), size, flow);
        }
        return;
    }
    if (!call_guarded(start_call, &c)) logf("gamerace: starting the race crashed");
    else if (c.solo) logf("gamerace: the solo race started (%s), on EventLab's route %d", g_use_eo ? "Extra Options' offline race" : "EventLab's own offline race", g_route_id.load());

}

void gamerace_request(bool on) {
    static bool started = false;
    if (!started) started = true, CreateThread(nullptr, 0, watch_thread, nullptr, 0, nullptr);
    g_want = on ? 1 : 2;
}

// The player's route tracker (Car +0x4F40), for "gamerace tracker": its checkpoint distances (the race's progress
// at each, in laps: [+0, +8), 4 bytes each), next index (+0x80), progress (+0x70 last, +0x78 now) and flags (+0x8E
// lap, +0x8F finished, +0x90 gate)
std::string g_tracker_dump;
void tracker_dump_call(void*) {
    using LocalPlayerFn = void* (*)(void*, int);
    using PlayerCarFn   = void (*)(void*, uint8_t**);
    g_tracker_dump = "no car";
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34ABA60), 0, nullptr);
    void* pl = pm ? reinterpret_cast<LocalPlayerFn>(g_base + 0x21E0C0)(pm, 0) : nullptr;
    uint8_t* car = nullptr;
    if (pl) reinterpret_cast<PlayerCarFn>(g_base + 0x2DA060)(pl, &car);
    if (!car) return;
    uint8_t* t = peek_or<uint8_t*>(car, 0x4F40, nullptr);
    char b[1200];
    int n = std::snprintf(b, sizeof b, "tracker %p:", static_cast<void*>(t));
    if (t) {
        uint8_t* cb = peek_or<uint8_t*>(t, 0, nullptr);
        uint8_t* ce = peek_or<uint8_t*>(t, 8, nullptr);
        n += std::snprintf(b + n, sizeof b - n, " %lld checkpoints [", cb && ce ? static_cast<long long>((ce - cb) / 4) : -1LL);
        for (uint8_t* c = cb; c && c < ce && c - cb < 4 * 60 && n < 1000; c += 4) n += std::snprintf(b + n, sizeof b - n, " %.3f", peek_or<float>(c, 0, -1));
        std::snprintf(b + n, sizeof b - n, " ] next %d progress %.3f %.3f flags %d %d %d", peek_or<int>(t, 0x80, -1), peek_or<double>(t, 0x70, 0),
                      peek_or<double>(t, 0x78, 0), peek_or<uint8_t>(t, 0x8E, 9), peek_or<uint8_t>(t, 0x8F, 9), peek_or<uint8_t>(t, 0x90, 9));
    }
    g_tracker_dump = b;
    void** vt     = peek_or<void**>(car, 0, nullptr);
    void* release = peek_or<void*>(vt, 0x18, nullptr);
    if (release) reinterpret_cast<void (*)(uint8_t*)>(release)(car);
}
std::string gamerace_tracker() { return call_guarded(tracker_dump_call, nullptr) ? g_tracker_dump : "faulted"; }

std::string gamerace_status() {
    uint8_t* o = options();
    char b[320];
    {
        uint8_t* holder = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + 0x34D6348), 0, nullptr);
        uint8_t* raw    = peek_or<uint8_t*>(holder, 0xB0, nullptr);
        std::snprintf(b, sizeof b, "holder %p, +0xB0 %p, its vtable game+0x%llX; ", static_cast<void*>(holder), static_cast<void*>(raw),
                      static_cast<unsigned long long>(peek_or<uintptr_t>(raw, 0, 0) - g_base));
    }
    std::string pre = b;
    std::snprintf(b, sizeof b, "options %p, route id %d, %s (free roam's %d)", static_cast<void*>(o), o ? peek_or<int>(o, 0x148, -1) : -1,
                  g_armed.load() ? "armed" : "not armed", g_free_roam_track.load());
    return pre + b;
}

void gamerace_world_frame(const float player[3]) {
    go_frame();
    static DWORD traced = 0;
    if (const DWORD until = g_trace_until.load(); until && static_cast<int32_t>(until - GetTickCount()) > 0 && GetTickCount() - traced > 2000) {
        traced = GetTickCount();
        tracef("gamerace: the player's car at (%.1f, %.1f, %.1f)", player[0], player[1], player[2]);
    }
    // The race's start puts the car on its grid slot, then, as the countdown comes, back behind it and drives it in,
    // on the map's own ground: under any of EventLab's objects there (tested: a start on a deck 5 m up, the car put
    // and driven in on the runway under it). Once it has stopped on its slot, well under it, it's put at the slot's
    // height (the start line's: where the route was driven), and falls the half metre onto what's there.
    {
        static float last[3] = {};
        static DWORD still_since = 0;
        static bool lifted = false;
        const DWORD now = GetTickCount();
        // (the start can come well after the route's taken: the race loads first; 20 s after it, not yet started)
        const DWORD until = g_trace_until.load();
        const bool starting = until && static_cast<int32_t>(until + 40000 - now) > 0;
        if (!starting) lifted = false, still_since = 0;
        else if (!lifted) {
            const float mv = std::fabs(player[0] - last[0]) + std::fabs(player[2] - last[2]);
            if (mv > 0.05f || !still_since) still_since = now;
            for (const auto& s : g_slots) {
                const float dx = player[0] - s[0], dz = player[2] - s[2];
                // on it (the drive-in ends exactly there; where it's put to start it is a few metres from others)
                if (now - still_since > 600 && dx * dx + dz * dz < 1.f && s[1] - player[1] > 1.5f) {
                    lifted = true;
                    const bool ok = world_car_lift(s[1]);
                    logf("gamerace: the car started %.1f m under its grid slot (on EventLab's objects): put on it%s", s[1] - player[1],
                         ok ? "" : " (couldn't be)");
                    break;
                }
            }
        }
        std::memcpy(last, player, sizeof last);
    }
    const int want = g_want.exchange(0);
    test_frame(player);
    if (want == 3) {   // the race is over
        let_go_of_start_point();
        g_host_track = -1;
        smoke_only(-2, -2);
        if (g_test.exchange(false)) {   // a test drive: passed if the finish was reached; the event page again
            if (g_test_done) {
                std::scoped_lock lk{g_layout_mu};
                g_route.tested = true;
                const std::string err = layout_save(g_layout_name);
                logf("gamerace: test drive passed%s", err.empty() ? "" : (": couldn't save it, " + err).c_str());
            } else {
                logf("gamerace: test drive not finished");
            }
            route_race_over();
        }
        world_race_over();   // a layout loaded for the race goes
        offline_race_over();
        g_armed = false;
        evoptions_lock(nullptr);
        g_free_roam_track = -1;
        return;
    }
    if (want == 2) {
        g_armed = false;
        evoptions_lock(nullptr);
        g_swapped = false;
        g_free_roam_track = -1;
        logf("gamerace: race 201's own route is back");
        return;
    }
    if (want != 1) return;
    g_route_id = g_route_next;
    g_route_next = g_route_next + 1 >= kPoolFirst + kPoolSize ? kPoolFirst : g_route_next + 1;
    Route r;
    std::string name;
    {
        std::scoped_lock lk{g_layout_mu};
        r    = g_route;
        name = g_layout_name;
    }
    if (r.type == kRouteNone || r.gates.size() < 2) {
        logf("gamerace: the loaded layout has no finished route");
        return;
    }
    {
        std::scoped_lock lk{g_title_mu};
        g_race_title = !r.title.empty() ? r.title
                       : r.type == kRouteCircuit
                           // L10N(max=24): a circuit race's name when its maker gave it none (the race's own menus and HUD), in capitals; EVENTLAB is the mod's name. Shown in English where the PC's Windows code page lacks a letter of it
                           ? FH2_TR(g_api, g_mod, "race.title.circuit", "EVENTLAB CIRCUIT")
                           // L10N(max=24): a sprint race's name when its maker gave it none (the race's own menus and HUD), in capitals; EVENTLAB is the mod's name. Shown in English where the PC's Windows code page lacks a letter of it
                           : FH2_TR(g_api, g_mod, "race.title.sprint", "EVENTLAB SPRINT");
        g_race_title_en = !r.title.empty() ? r.title : r.type == kRouteCircuit ? "EVENTLAB CIRCUIT" : "EVENTLAB SPRINT";
        g_race_creator  = text_upper(!r.creator.empty() ? r.creator : creator_name());
    }
    std::string log;
    std::vector<float> road;
    if (r.line.size() >= 30) {   // driven in route mode: exactly where it goes
        road = r.line;
        if (r.type == kRouteCircuit) road.insert(road.end(), {r.gates[0].pos[0], r.gates[0].pos[1], r.gates[0].pos[2]});
        log += "the line driven in route mode; ";
    } else if (!ai_plan_line(r, player, &road, &log)) {
        logf("gamerace: no road line:\n%s", log.c_str());
        return;
    }
    std::vector<float> pts = resample(road);
    // A circuit's line starts 150 m before its start/finish line, so the grid behind that line is at the lap's start,
    // not its end: in all the stock circuits the finish is 35 m or more along the line, with the grid before it. With
    // the line starting on the finish, the start's crossing counted as a lap and the laps after it went wrong. A short
    // circuit's starts a third of a lap before it (under 400 m it was left starting on the finish: always lap 1).
    if (r.type == kRouteCircuit && pts.size() / 3 > 30) {
        const size_t n    = pts.size() / 3 - 1;   // the last point is the first again
        const size_t lead = std::min(static_cast<size_t>(150.f / kSpacing), n / 3);
        std::vector<float> turned;
        turned.reserve(n * 3);
        for (size_t k = 0; k < n; ++k) {
            const size_t i = (n - lead + k) % n;
            turned.insert(turned.end(), pts.begin() + static_cast<std::ptrdiff_t>(i * 3), pts.begin() + static_cast<std::ptrdiff_t>(i * 3 + 3));
        }
        pts.swap(turned);
    }
    lap_line_set(r, road);
    // a sprint's AI line goes on 100 m past the finish, straight on the way it comes in: every stock sprint's goes on
    // past its finish (81 m to kilometres), and ending on it the Drivatars slowed to a stop at its end, before the line
    if (r.type == kRouteSprint && pts.size() / 3 >= 2) {
        const size_t n = pts.size() / 3;
        const float* a = &pts[(n - 2) * 3];
        const float* b = &pts[(n - 1) * 3];
        float dx = b[0] - a[0], dz = b[2] - a[2];
        const float l = std::hypot(dx, dz);
        if (l > 0.01f) {
            dx /= l, dz /= l;
            const float end[3] = {b[0], b[1], b[2]};
            for (float d = kSpacing; d <= 100.f; d += kSpacing) pts.insert(pts.end(), {end[0] + dx * d, end[1], end[2] + dz * d});
        }
    }
    const std::vector<uint8_t> owt = make_owt(pts, r.type == kRouteCircuit);
    const std::string nt           = make_nt(r);
    const bool a = g_api->set_file(g_mod, path("nt").c_str(), nt.data(), nt.size()) != 0;
    const bool b = g_api->set_file(g_mod, path("owt").c_str(), owt.data(), owt.size()) != 0;
    logf("gamerace: %s as route %d: %s%zu AI points (%.1f km), %zu gates; route file %s, AI track %s", name.c_str(), g_route_id.load(), log.c_str(),
         pts.size() / 3, static_cast<double>(pts.size() / 3) * kSpacing / 1000.0, r.gates.size(), a ? "written" : "NOT written",
         b ? "written" : "NOT written");
    g_event_race = r.type == kRouteCircuit ? kCircuitEvent : kSprintEvent;
    {   // the finish line (a circuit's start, a sprint's last gate): where the camera stays as the race ends (gamerace_finish_point)
        std::scoped_lock lk{g_finish_mu};
        const Gate& f = r.type == kRouteCircuit ? r.gates.front() : r.gates.back();
        std::memcpy(g_finish_pt, f.pos, sizeof g_finish_pt);
    }
    if (a && b) g_armed = true;
    // EVENT SETTINGS: the race's EVENT OPTIONS set to the event's and locked (evoptions.cpp); free ones left to the racer
    {
        // (a test drive has no Drivatars, whatever's set: its row says so)
        const int v[kEvOptCount] = {r.car_class, -1, g_test.load() ? 0 : r.race_drivatars, r.race_weather > 0 ? r.race_weather : -1,
                                    r.race_tod > 0 ? r.race_tod : -1};
        std::wstring division;
        if (r.car_division > 0)
            for (const EvDivision& d : evoptions_divisions())
                if (d.id == r.car_division) division = d.name;
        evoptions_lock(v, division);
    }
}

void gamerace_install() {
    {
        // the solo race: Extra Options' (its event options page, car screen and offline race setup) when it's there,
        // else EventLab's own (offline.cpp); [Race] Solo=0 hides it
        const std::wstring ini = std::wstring(g_api->azimuth_dir) + L"\\FH2_ExtraOptions.ini";
        g_use_eo        = offline_eo_present() && GetFileAttributesW(ini.c_str()) != INVALID_FILE_ATTRIBUTES;
        g_extra_options = (g_use_eo || offline_ready()) && ini_int("Race", "Solo", 1) != 0;
    }
    FH2Hook* rid = g_api->hook_function(g_mod, "online route start point's RouteId (EventLab's solo race)", reinterpret_cast<void*>(g_base + 0x7FFF10),
                                        reinterpret_cast<void*>(&d_set_route_id), reinterpret_cast<void**>(&o_set_route_id));
    FH2Hook* st = g_api->hook_function(g_mod, "online event options' route (EventLab's solo race)", reinterpret_cast<void*>(g_base + 0x817010),
                                       reinterpret_cast<void*>(&d_sticky), reinterpret_cast<void**>(&o_sticky));
    FH2Hook* rc = g_api->hook_function(g_mod, "online route start point made (EventLab's solo race)", reinterpret_cast<void*>(g_base + 0x7FDEE0),
                                       reinterpret_cast<void*>(&d_rp_ctor), reinterpret_cast<void**>(&o_rp_ctor));
    FH2Hook* rd = g_api->hook_function(g_mod, "online route start point gone (EventLab's solo race)", reinterpret_cast<void*>(g_base + 0x7FF550),
                                       reinterpret_cast<void*>(&d_rp_dtor), reinterpret_cast<void**>(&o_rp_dtor));
    FH2Hook* ru = g_api->hook_function(g_mod, "online route start point's update (EventLab's solo race)", reinterpret_cast<void*>(g_base + 0x80F390),
                                       reinterpret_cast<void*>(&d_rp_update), reinterpret_cast<void**>(&o_rp_update));
    if (!rc || !rd || !ru || !g_api->enable_hooks(g_mod, rc) || !g_api->enable_hooks(g_mod, rd) || !g_api->enable_hooks(g_mod, ru))
        g_extra_options = false;
    FH2Hook* ms = g_api->hook_function(g_mod, "a missed checkpoint (none in EventLab's races)", reinterpret_cast<void*>(g_base + 0x47AEE0),
                                       reinterpret_cast<void*>(&d_missed), reinterpret_cast<void**>(&o_missed));
    if (!ms || !g_api->enable_hooks(g_mod, ms)) logf("gamerace: the missed checkpoint check can't be hooked; EventLab's races put the car back as the game's do");
    void** route_slot = reinterpret_cast<void**>(g_base + 0x2C5CB80 + 65 * 8);   // ForzaCar's vtable, slot 65
    if (*route_slot != reinterpret_cast<void*>(g_base + 0x28CB80)) {
        logf("gamerace: a car's place on its route isn't the game's (%p): EventLab's races go by the roads", *route_slot);
    } else if (FH2Hook* cr = g_api->hook_pointer(g_mod, "ForzaCar: its place round the race's route (EventLab's: along its own line)",
                                                 route_slot, reinterpret_cast<void*>(d_car_route), reinterpret_cast<void**>(&o_car_route));
               !cr || !g_api->enable_hooks(g_mod, cr)) {
        logf("gamerace: a car's place on its route can't be hooked; EventLab's races go by the roads");
    }
    FH2Hook* mk = g_api->hook_function(g_mod, "an entity made (EventLab's solo race start point)", reinterpret_cast<void*>(g_base + 0x1904610),
                                       reinterpret_cast<void*>(&d_make_entity), reinterpret_cast<void**>(&o_make_entity));
    if (!mk || !g_api->enable_hooks(g_mod, mk)) logf("gamerace: entity making can't be hooked; the solo race's start point won't start");
    if (!rid || !st || !g_api->enable_hooks(g_mod, rid) || !g_api->enable_hooks(g_mod, st)) {
        g_extra_options = false;
        logf("gamerace: the online route start points can't be used; full races are championship-style");
    }
    logf("gamerace: full races %s", !g_extra_options ? "off (the solo race isn't ready)"
                                    : g_use_eo      ? "on (solo, Extra Options' offline race)"
                                                    : "on (solo, EventLab's own offline race)");
    FH2Hook* c = g_api->hook_function(g_mod, "RaceToRaceComponent made (EventLab's full race)", reinterpret_cast<void*>(g_base + 0x64EF30),
                                      reinterpret_cast<void*>(&d_r2r_ctor), reinterpret_cast<void**>(&o_r2r_ctor));
    FH2Hook* d = g_api->hook_function(g_mod, "RaceToRaceComponent gone (EventLab's full race)", reinterpret_cast<void*>(g_base + 0x657AD0),
                                      reinterpret_cast<void*>(&d_r2r_dtor), reinterpret_cast<void**>(&o_r2r_dtor));
    if (!c || !d || !g_api->enable_hooks(g_mod, c) || !g_api->enable_hooks(g_mod, d))
        logf("gamerace: the race-to-race switch can't be found; full races need a race from a championship");
    FH2Hook* tn = g_api->hook_function(g_mod, "a track's name in capitals (EventLab's race's name)", reinterpret_cast<void*>(g_base + 0xB4E040),
                                       reinterpret_cast<void*>(&d_track_name), reinterpret_cast<void**>(&o_track_name));
    if (!tn || !g_api->enable_hooks(g_mod, tn)) logf("gamerace: the track name lookup isn't as expected; the race keeps its own name");
    FH2Hook* rvc = g_api->hook_function(g_mod, "RivalsModule's IsPlayerCarValidForRivals (EventLab: no rival after its races)",
                                       reinterpret_cast<void*>(g_base + 0x668750), reinterpret_cast<void*>(&d_rivals_car), reinterpret_cast<void**>(&o_rivals_car));
    if (!rvc || !g_api->enable_hooks(g_mod, rvc)) logf("gamerace: the Rivals check can't be hooked; EventLab's races offer a rival after");
    FH2Hook* po = g_api->hook_function(g_mod, "the race intro's place, an online event's (EventLab's: EVENTLAB)", reinterpret_cast<void*>(g_base + 0xE58F90),
                                       reinterpret_cast<void*>(&d_fill_online), reinterpret_cast<void**>(&o_fill_online));
    FH2Hook* pa = g_api->hook_function(g_mod, "the race intro's place, an event's (EventLab's: EVENTLAB)", reinterpret_cast<void*>(g_base + 0xE59410),
                                       reinterpret_cast<void*>(&d_fill_anthem), reinterpret_cast<void**>(&o_fill_anthem));
    if (!po || !pa || !g_api->enable_hooks(g_mod, po) || !g_api->enable_hooks(g_mod, pa))
        logf("gamerace: the race intro's title isn't as expected; it names the host race's town");
    FH2Hook* h = g_api->hook_function(g_mod, "the game options' route id (EventLab's full race)", reinterpret_cast<void*>(g_base + 0x17D8B70),
                                      reinterpret_cast<void*>(&d_get_route), reinterpret_cast<void**>(&o_get_route));
    if (!h || !g_api->enable_hooks(g_mod, h)) logf("gamerace: the route id's getter isn't as expected; a full race may start on the race's own route");
    FH2Hook* ai = g_api->hook_function(g_mod, "the game options' Drivatar count (EventLab's races)", reinterpret_cast<void*>(g_base + 0x17D8A50),
                                       reinterpret_cast<void*>(&d_ai_count), reinterpret_cast<void**>(&o_ai_count));
    FH2Hook* cc = g_api->hook_function(g_mod, "the game options' car count (EventLab's races)", reinterpret_cast<void*>(g_base + 0x17D8A70),
                                       reinterpret_cast<void*>(&d_car_count), reinterpret_cast<void**>(&o_car_count));
    if (!ai || !cc || !g_api->enable_hooks(g_mod, ai) || !g_api->enable_hooks(g_mod, cc)) logf("gamerace: the Drivatar count's getters aren't as expected; test drives have Drivatars");
}

bool gamerace_available() { return g_extra_options; }
bool gamerace_armed() { return g_armed.load(); }
bool gamerace_finish_point(float out[3]) {
    if (!g_armed.load()) return false;
    std::scoped_lock lk{g_finish_mu};
    std::memcpy(out, g_finish_pt, sizeof g_finish_pt);
    return true;
}

} // namespace el
