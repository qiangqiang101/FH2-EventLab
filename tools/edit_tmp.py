def edit(p, pairs):
    s = open(p, encoding='utf-8').read()
    for o, n in pairs:
        assert o in s, (p, o[:80])
        s = s.replace(o, n, 1)
    open(p, 'w', encoding='utf-8').write(s)


edit('src/gamerace.cpp', [
    ('''#include "layout.hpp"
''', '''#include "layout.hpp"
#include "route.hpp"
#include "smoke.hpp"
'''),
    ('''void gamerace_start_when_driving() {''', '''// The event page's TEST DRIVE: this race with no Drivatars, and whether the player got round (the gates crossed in
// order to the finish: a sprint's last gate, or a circuit's start line after every checkpoint). Extra Options writes
// EVENT OPTIONS' Drivatar Count into the game options as the player presses Start (tested: +0x248's low byte the
// Drivatars, +0x228 and +0x438's the cars, one more; packed 0x111111nn), and the race's grid is made from them after;
// so they're set again as the race takes EventLab's route.
std::atomic<bool> g_test{false};
bool g_test_done     = false;   // the game's thread
int g_test_next      = 1;       // the gate to cross next
bool g_test_have     = false;
float g_test_last[3] = {};
void set_low_byte(uint8_t* o, std::ptrdiff_t off, uint8_t v) {
    const uint32_t was = peek_or<uint32_t>(o, off, 0);
    if ((was & 0xFFFFFF00u) == 0x11111100u) poke<uint32_t>(o, off, (was & 0xFFFFFF00u) | v);
}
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

void gamerace_start_when_driving() {'''),
    ('''        if (now != g_free_roam_track.load() && now != g_route_id.load() && now >= 0) {
            g_swapped = true;''', '''        if (now != g_free_roam_track.load() && now != g_route_id.load() && now >= 0) {
            if (g_test.load()) {
                set_low_byte(o, 0x248, 0), set_low_byte(o, 0x228, 1), set_low_byte(o, 0x438, 1);
                logf("gamerace: test drive: no Drivatars");
            }
            smoke_only(-1, -1);   // the game's race has its own checkpoint flares
            g_swapped = true;'''),
    ('''    if (want == 3) {   // the race is over
        let_go_of_start_point();
        g_host_track = -1;
        world_race_over();   // a layout loaded for the race goes''', '''    test_frame(player);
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
        world_race_over();   // a layout loaded for the race goes'''),
])
edit('src/gamerace.hpp', [
    ('''void gamerace_start_when_driving();''', '''void gamerace_start_when_driving();
void gamerace_test_drive();                       // the event page's TEST DRIVE: the race alone (no Drivatars), then the page'''),
])
edit('src/route.cpp', [
    ('''        case 5: {
            const int laps = g_r.type == kRouteCircuit ? g_r.laps : 0;
            save_now("test drive");
            stop("test drive", true);
            g_testing = true;   // the event page again once it's over (race.cpp)
            world_unload_after_race(false);
            race_start_when_driving(laps);
            return;
        }''', '''        case 5: {   // the game's own race on the route, alone; the event page again after it (gamerace.cpp)
            if (!gamerace_available())
                return ui::dialog_open("TEST DRIVE", "The test drive is the game's own race, which needs Extra Options with its Show All Events on.", {"OK"},
                                       [](int) {}, false);
            save_now("test drive");
            stop("test drive", true);
            g_testing = true;
            world_unload_after_race(false);
            gamerace_test_drive();
            return;
        }'''),
    ('''#include "race.hpp"''', '''#include "gamerace.hpp"
#include "race.hpp"'''),
])
print('ok')
