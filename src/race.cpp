// Racing a saved route: a time trial with a rolling start. Drive across the start line and the clock starts; the
// gates in order (only the next two smoke); a circuit is laps of them back to the start line. The best time is kept
// in the layout's file. The HUD is the platform's HUD layer (bar and tip card), as route mode's.
#include "race.hpp"

#include "ai.hpp"
#include "editor.hpp"
#include "env.hpp"
#include "eventlab.hpp"
#include "game.hpp"
#include "layout.hpp"
#include "route.hpp"
#include "smoke.hpp"
#include "world.hpp"

#include <fh2mod_hud.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace el {
namespace {

enum { kOff, kArmed, kRunning, kDone };

std::atomic<bool> g_want{false};    // start once the game's driving (any thread)
std::atomic<int> g_want_laps{0};    // a circuit's laps (0: the route's)
std::atomic<bool> g_on{false};

// the world update's own
int g_state = kOff;
Route g_r;
int g_next   = 0;    // the gate to cross next
int g_lap    = 1;
int g_laps   = 1;
double g_time = 0;   // seconds, while driving
double g_last_split = 0;
double g_lap_start  = 0;   // when this lap began
double g_best_lap   = 0;   // this race's fastest lap (circuits)
int g_passed = 0;          // gates crossed since the start line (all laps): how far along the player is, as the Drivatars'
bool g_gathered = false;   // the Drivatars near the player sent to the start line (once each time it's armed)
LARGE_INTEGER g_tick{}, g_freq{};
float g_last[3] = {};
bool g_have_last = false;
DWORD g_off_at   = 0;
std::string g_note;
DWORD g_note_until = 0;
bool g_shown = false;
std::string g_hud_key;
DWORD g_hud_at = 0, g_lease_at = 0;

void note(const std::string& s, DWORD ms = 3000) {
    g_note       = s;
    g_note_until = GetTickCount() + ms;
}

std::string clock(double t) {
    if (t < 0) t = 0;
    const int m = static_cast<int>(t / 60);
    char b[32];
    std::snprintf(b, sizeof b, "%02d:%06.3f", m, t - m * 60);
    return b;
}

int gate_count() { return static_cast<int>(g_r.gates.size()); }
bool circuit() { return g_r.type == kRouteCircuit; }

// the gate after gate i, on this route (-1: none, the finish)
int after(int i) {
    const int n = gate_count();
    if (i + 1 < n) return i + 1;
    return circuit() ? 0 : -1;
}

void show_smoke() {
    if (g_state == kArmed) smoke_only(0, after(0));
    else if (g_state == kRunning) {
        const int b = after(g_next);
        // the start line closes the last lap: no smoke beyond it
        smoke_only(g_next, (circuit() && g_next == 0 && g_lap >= g_laps) ? -1 : b);
    } else smoke_only(-1, -1);
}

void hud_off() {
    const FH2HudInterface* hud = editor_hud();
    if (hud && g_shown) hud->show_hud_layer(g_mod, 0);
    g_shown = false;
    g_hud_key.clear();
}

std::string ordinal(int n) {
    const char* suffix = (n % 100 >= 11 && n % 100 <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    return std::to_string(n) + suffix;
}

void stop(const char* why) {
    ai_race_stop();
    g_state = kOff;
    g_on    = false;
    smoke_only(-2, -2);
    hud_off();
    env_restore();   // the event's time of day and weather go
    logf("race: %s", why);
    world_race_over();   // a layout loaded for the race goes
    route_race_over();   // a test drive: its event page again
}

void arm() {
    ai_race_stop();
    g_passed   = 0;
    g_gathered = false;
    g_state = kArmed;
    g_next = 0, g_lap = 1, g_time = 0, g_last_split = 0;
    show_smoke();
}

std::string where_start(const float pos[3], const float fwd[3]) {
    const Gate& g = g_r.gates[0];
    const float dx = g.pos[0] - pos[0], dz = g.pos[2] - pos[2], d = std::sqrt(dx * dx + dz * dz);
    if (d < 15) return "Drive across the start line to start the clock";
    const float fl = std::sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    const float ahead = fl > 0 ? (dx * fwd[0] + dz * fwd[2]) / (fl * d) : 1;
    const float right = fl > 0 ? (dx * fwd[2] - dz * fwd[0]) / (fl * d) : 0;
    const char* dir = ahead > 0.7f ? "ahead" : ahead < -0.7f ? "behind you" : right > 0 ? "to the right" : "to the left";
    char b[96];
    std::snprintf(b, sizeof b, "Start line %.0f m %s: follow the red smoke", d, dir);
    return b;
}

void hud_frame(const float pos[3], const float fwd[3]) {
    const FH2HudInterface* hud = editor_hud();
    if (!hud) return;
    const DWORD now = GetTickCount();
    if (!g_shown) {
        hud->show_hud_layer(g_mod, FH2_HUD_PART_BAR | FH2_HUD_PART_TIP);
        g_shown = true;
        g_hud_key.clear();
    }
    if (now - g_lease_at > 500) hud->hud_status(g_mod), g_lease_at = now;
    const int cps = circuit() ? gate_count() - 1 : gate_count() - 2;   // checkpoints between start and finish
    int done = 0;
    if (g_state == kRunning) done = g_next == 0 ? cps : g_next - 1;
    if (g_state == kDone) done = cps;
    char line2[160];
    int n = 0;
    if (g_state != kArmed && ai_race_field() > 1)   // racing Drivatars: the player's place
        n += std::snprintf(line2, sizeof line2, "POS %d/%d    ", ai_race_position(g_passed, pos), ai_race_field());
    n += std::snprintf(line2 + n, sizeof line2 - n, "Checkpoint %d/%d", done < 0 ? 0 : done, cps < 0 ? 0 : cps);
    if (circuit()) n += std::snprintf(line2 + n, sizeof line2 - n, "    Lap %d/%d", g_lap > g_laps ? g_laps : g_lap, g_laps);
    if (g_r.best > 0) std::snprintf(line2 + n, sizeof line2 - n, circuit() ? "    Best lap %s" : "    Best %s", clock(g_r.best).c_str());
    std::string tip;
    if (!g_note.empty() && now < g_note_until) tip = g_note;
    else if (g_state == kArmed) tip = where_start(pos, fwd);
    else if (g_state == kRunning) {
        if (circuit() && g_next == 0) tip = g_lap >= g_laps ? "Next: the finish line" : "Next: the start line, lap " + std::to_string(g_lap + 1);
        else if (!circuit() && g_next == gate_count() - 1) tip = "Next: the finish line";
        else tip = "Next: checkpoint " + std::to_string(g_next);
    }
    const std::string time = clock(g_time);
    const std::string key = time.substr(0, time.size() - 2) + "|" + line2 + "|" + tip;   // a hundredth of a second is enough
    if (key == g_hud_key || now - g_hud_at < 50) return;
    g_hud_key = key;
    g_hud_at  = now;
    FH2HudState s{};
    s.size              = sizeof s;
    s.line1             = circuit() ? "EVENTLAB CIRCUIT" : "EVENTLAB SPRINT";
    s.line1_after       = time.c_str();
    s.line1_after_style = FH2_HUD_TEXT_ACCENT;
    s.line2             = line2;
    s.prompts[0].glyph = FH2_GLYPH_DPAD_LEFT, s.prompts[0].label = "Quit", s.prompts[0].key = "Del";
    s.prompts[1].glyph = FH2_GLYPH_DPAD_DOWN, s.prompts[1].label = "Restart", s.prompts[1].key = "Backspace";
    s.prompt_count = 2;
    s.tip_before   = tip.c_str();
    hud->set_hud_state(g_mod, &s);
}

// The best kept in the layout's file: a sprint's time, or a circuit's fastest lap (so it doesn't depend on the laps).
void finish() {
    g_state = kDone;
    const double t = circuit() ? g_best_lap : g_time;
    const bool best = t > 0 && (g_r.best <= 0 || t < g_r.best);
    std::string name;
    {   // the best kept, and the event's test drive passed (FH5: PUBLISH needs it)
        if (best) g_r.best = static_cast<float>(t);
        std::scoped_lock lk{g_layout_mu};
        const bool was_tested = g_route.tested;
        if (best) g_route.best = g_r.best;
        g_route.tested = true;
        name = g_layout_name;
        if ((best || !was_tested) && !name.empty() && name != "untitled") {
            const std::string err = layout_save(name);
            if (!err.empty()) logf("race: couldn't keep the best time: %s", err.c_str());
        }
    }
    const int field = ai_race_field();
    const std::string place = field > 1 ? ordinal(ai_race_position(g_passed, g_last)) + " of " + std::to_string(field) + "    " : "";
    logf("race: finished %s", place.c_str());
    if (circuit())
        note(place + "Finished: " + clock(g_time) + "    " + (best ? "New best lap! " : "Best lap ") + clock(g_best_lap), 8000);
    else
        note(place + (best ? "New best time! " : "Finished: ") + clock(t), 8000);
    logf("race: finished %s in %.3f s (%s %.3f s)%s", name.c_str(), g_time, circuit() ? "best lap" : "time", t, best ? " (best)" : "");
    g_off_at = GetTickCount() + 8000;
    show_smoke();
}

void cross(const float pos[3]) {
    if (!route_crossed(g_r.gates[g_next], g_last, pos)) return;
    if (g_state == kArmed) {   // the clock starts
        g_state = kRunning;
        g_time = 0, g_last_split = 0, g_lap_start = 0, g_best_lap = 0;
        g_next = after(0);
        g_passed = 0;
        const int rivals = ai_race_start(g_r, g_laps, pos, ini_int("Race", "Drivatars", 5));
        note(rivals ? "Go! " + std::to_string(rivals) + " Drivatars are racing you" : std::string("Go!"), 2500);
        logf("race: started, %d Drivatars", rivals);
        show_smoke();
        return;
    }
    const double split = g_time - g_last_split;
    g_last_split       = g_time;
    ++g_passed;
    if (circuit() && g_next == 0) {   // a lap
        const double lap = g_time - g_lap_start;
        g_lap_start = g_time;
        if (g_best_lap <= 0 || lap < g_best_lap) g_best_lap = lap;
        if (g_lap >= g_laps) return finish();
        ++g_lap;
        note("Lap " + std::to_string(g_lap) + " of " + std::to_string(g_laps) + "    last lap " + clock(lap), 3000);
        g_next = after(0);
    } else if (!circuit() && g_next == gate_count() - 1) {
        return finish();
    } else {
        note("Checkpoint " + std::to_string(g_next) + "    +" + clock(split), 2000);
        g_next = after(g_next);
    }
    show_smoke();
}

void frame(void*) {
    if (g_want.exchange(false)) {
        std::scoped_lock lk{g_layout_mu};
        g_r = g_route;
        if (g_r.type == kRouteNone || g_r.gates.size() < 2) {
            logf("race: this layout has no finished route");
        } else {
            const int want = g_want_laps.load();
            g_laps = circuit() ? (want > 0 ? want : g_r.laps > 0 ? g_r.laps : 3) : 1;
            g_have_last = false;
            g_off_at    = 0;
            g_note.clear();
            route_take_presses();   // what was pressed before isn't for the race
            arm();
            env_preview(g_r.tod, g_r.weather);   // the event's time of day and weather (EVENT SETTINGS)
            g_on = true;
            logf("race: armed, %s, %zu gates, %d laps", circuit() ? "circuit" : "sprint", g_r.gates.size(), g_laps);
        }
    }
    if (g_state == kOff) return;
    const DWORD now = GetTickCount();
    if (g_off_at && static_cast<int32_t>(now - g_off_at) >= 0) return stop("over");
    if (editor_is_on() || route_is_on()) {   // they have the screen
        g_shown = false;
        g_have_last = false;
        return;
    }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (!g_freq.QuadPart) QueryPerformanceFrequency(&g_freq);
    double dt = g_tick.QuadPart ? double(t.QuadPart - g_tick.QuadPart) / double(g_freq.QuadPart) : 0;
    g_tick = t;
    if (dt > 0.25 || !editor_driving()) dt = 0;   // paused, or a menu
    if (g_state == kRunning) g_time += dt;


    float pos[3], fwd[3];
    if (!world_car_pose(pos, fwd)) return;
    if (g_have_last && g_state != kDone) {
        const float dx = pos[0] - g_last[0], dy = pos[1] - g_last[1], dz = pos[2] - g_last[2];
        if (dx * dx + dy * dy + dz * dz < 50 * 50) cross(pos);   // a rewind or a teleport isn't driving
    }
    std::memcpy(g_last, pos, sizeof pos);
    g_have_last = true;
    // armed: the Drivatars near the player drive to the start line and wait there; the clock's start gives them the race
    if (g_state == kArmed && !g_gathered) {
        g_gathered = true;
        const int n = g_r.drivatars > 0 ? ai_race_gather(g_r, pos, std::min(g_r.drivatars, ini_int("Race", "Drivatars", 5))) : 0;
        if (n) note(std::to_string(n) + " Drivatars are heading to the start line", 3000);
    }

    const uint32_t pressed = route_take_presses();
    if (pressed & FH2_PAD_DPAD_LEFT) return stop("quit");
    if ((pressed & FH2_PAD_DPAD_DOWN) && g_state != kOff) {
        arm();
        g_off_at = 0;
        note("Restarted: drive back across the start line", 3000);
    }
    hud_frame(pos, fwd);
}

} // namespace

std::string race_clock(double seconds) { return clock(seconds); }
void race_start_when_driving(int laps) {
    g_want_laps = laps;
    g_want      = true;
}
bool race_is_on() { return g_on.load(); }
void race_stop() {
    if (g_on.load()) g_off_at = GetTickCount();
}

void race_world_frame() {
    static bool failed = false;
    if (!failed && !call_guarded(frame, nullptr)) {
        failed = true;
        g_on   = false;
        smoke_only(-2, -2);
        logf("race: crashed; races are off until the game restarts");
    }
}

} // namespace el
