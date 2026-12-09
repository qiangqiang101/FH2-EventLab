// Time of day and weather, previewed in the Blueprint Builder as FH5's MORE OPTIONS does, and put back after.
//
// Time of day (the game's own SetTimeOfDay state, 0x92F040): the clock is *(LocalPlayer(PlayerManager, 0) + 0x480)
// (0x2E1F90); its time, in seconds of the day, at +0x10; TOD::SetTime 0x197AEC0(tod, seconds, 1) sets it, and the
// byte at +0x24 stops it (the StopTimeOfDay state, 0x93C9C0, unless +0x27).
// Weather (the SetWeatherControl state, 0x92F750): the manager is *(LocalPlayer(PlayerManager, 1) + 0x488)
// (0x6AE290, 0x2E2E90); 0x1981E00(manager, const std::string* name) finds a preset of media\weather\Presets.xml by
// name; Weather::SetControl 0x1981860(manager, const Control*) forces it, and 0x1981C80(manager) lets the weather go
// its own way again. Control (0x3C bytes): +0 has a preset, +4 the preset; +0x32 and +0x38 set, +0x34 1.0.
// Everything here runs on the game's thread (the world update), guarded.
#include "env.hpp"

#include "eventlab.hpp"
#include "game.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace el {
namespace {

constexpr uintptr_t kTodOf = 0x2E1F90, kSetTime = 0x197AEC0, kWeatherOf = 0x2E2E90, kPresetIndex = 0x1981E00, kSetControl = 0x1981860,
                    kFreeWeather = 0x1981C80;

const struct {
    const char* name;
    float hours;
} kTimes[kTodChoices] = {{"Unchanged", -1}, {"Sunrise", 6.5f}, {"Morning", 9}, {"Midday", 12}, {"Early Afternoon", 14},
                         {"Late Afternoon", 16.5f}, {"Sunset", 19.5f}, {"Night", 23}};
const struct {
    const char* name;
    const char* preset;
} kWeathers[kWeatherChoices] = {{"Unchanged", nullptr}, {"Clear", "Clear"}, {"Cloudy", "CloudyA"}, {"Threatening", "ThreateningStormACloudyA"},
                                {"Storm", "StormBCloudyA"}};

std::atomic<int> g_want_tod{0}, g_want_weather{0};
std::atomic<bool> g_want{false}, g_want_restore{false};
// what was there before the first preview (the game thread's)
bool g_saved_tod = false, g_weather_forced = false;
float g_tod_was  = 0;
uint8_t g_stop_was = 0;
int g_tod_now = 0, g_weather_now = 0;

uint8_t* player(int which) {
    void* pm = peek_or<void*>(reinterpret_cast<void*>(g_base + rva::kPlayerManager), 0, nullptr);
    return pm ? reinterpret_cast<uint8_t* (*)(void*, int)>(g_base + rva::kLocalPlayer)(pm, which) : nullptr;
}
uint8_t* tod() {
    uint8_t* p = player(0);
    return p ? reinterpret_cast<uint8_t* (*)(void*)>(g_base + kTodOf)(p) : nullptr;
}
uint8_t* weather() {
    uint8_t* p = player(1);
    return p ? reinterpret_cast<uint8_t* (*)(void*)>(g_base + kWeatherOf)(p) : nullptr;
}

// An MSVC std::string pointing at `s` (the game copies it).
struct MsvcString {
    union {
        char buf[16];
        const char* ptr;
    };
    size_t size, cap;
};
MsvcString msvc_string(const char* s) {
    MsvcString m{};
    m.size = std::strlen(s);
    if (m.size < 16) std::memcpy(m.buf, s, m.size + 1), m.cap = 15;
    else m.ptr = s, m.cap = m.size;
    return m;
}

void set_tod(int i) {
    uint8_t* t = tod();
    if (!t) return;
    if (!g_saved_tod) {
        g_tod_was   = peek_or<float>(t, 0x10, 0);
        g_stop_was  = peek_or<uint8_t>(t, 0x24, 0);
        g_saved_tod = true;
        tracef("env: the time was %.0f s (%s)", g_tod_was, g_stop_was ? "stopped" : "running");
    }
    const float secs = i > 0 ? kTimes[i].hours * 3600.f : g_tod_was;
    reinterpret_cast<void (*)(void*, float, int)>(g_base + kSetTime)(t, secs, 1);
    if (!peek_or<uint8_t>(t, 0x27, 0)) poke<uint8_t>(t, 0x24, i > 0 ? 1 : g_stop_was);
    tracef("env: time of day %s (%.0f s)", kTimes[i].name, secs);
}

// A preset forced (its index in Presets.xml's order).
void force(uint8_t* w, int preset) {
    alignas(8) uint8_t ctl[0x40] = {};
    ctl[0] = 1;
    std::memcpy(ctl + 4, &preset, 4);
    ctl[0x32]       = 1;
    const float one = 1.0f;
    std::memcpy(ctl + 0x34, &one, 4);
    ctl[0x38] = 1;
    reinterpret_cast<void (*)(void*, const void*)>(g_base + kSetControl)(w, ctl);
}

// The weather before the first preview: the manager's current preset (+0xC4, found by forcing presets and comparing
// its state). Put back by forcing it, then the game's own again a while later (letting go at once would leave the
// previewed weather to clear by itself, which takes minutes).
int g_preset_was = -1;
DWORD g_free_at  = 0;
void set_weather(int i) {
    uint8_t* w = weather();
    if (!w) return;
    if (i <= 0) {
        if (!g_weather_forced) return;
        if (g_preset_was >= 0) force(w, g_preset_was), g_free_at = GetTickCount() + 10000;
        else reinterpret_cast<void (*)(void*)>(g_base + kFreeWeather)(w);
        g_weather_forced = false;
        tracef("env: the weather back to preset %d", g_preset_was);
        g_preset_was = -1;
        return;
    }
    if (!g_weather_forced && !g_free_at) g_preset_was = peek_or<int32_t>(w, 0xC4, -1);
    g_free_at = 0;
    MsvcString name  = msvc_string(kWeathers[i].preset);
    const int preset = reinterpret_cast<int (*)(void*, const MsvcString*)>(g_base + kPresetIndex)(w, &name);
    force(w, preset);
    g_weather_forced = true;
    tracef("env: weather %s (preset %d; it was %d)", kWeathers[i].name, preset, g_preset_was);
}
void free_later() {
    if (!g_free_at || static_cast<int32_t>(GetTickCount() - g_free_at) < 0) return;
    g_free_at = 0;
    if (uint8_t* w = weather()) reinterpret_cast<void (*)(void*)>(g_base + kFreeWeather)(w);
    tracef("env: the weather goes its own way again");
}

void apply(void*) {
    free_later();
    if (g_want_restore.exchange(false)) {
        if (g_saved_tod) {
            if (uint8_t* t = tod()) {
                reinterpret_cast<void (*)(void*, float, int)>(g_base + kSetTime)(t, g_tod_was, 1);
                if (!peek_or<uint8_t>(t, 0x27, 0)) poke<uint8_t>(t, 0x24, g_stop_was);
            }
            g_saved_tod = false;
        }
        if (g_weather_forced) set_weather(0);
        g_tod_now = g_weather_now = 0;
        tracef("env: the time and weather are as they were");
        return;
    }
    if (!g_want.exchange(false)) return;
    const int t = g_want_tod.load(), w = g_want_weather.load();
    if (t != g_tod_now) set_tod(t), g_tod_now = t;
    if (w != g_weather_now) set_weather(w), g_weather_now = w;
}

} // namespace

// The names the player sees (the Blueprint Builder's MORE OPTIONS), in the game's language and in capitals (kTimes'
// and kWeathers' names are the log's).
const char* env_tod_name(int i) {
    switch (i) {
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals: the game's own time, not changed
        case 0: return FH2_TR(g_api, g_mod, "misc.tod.unchanged", "UNCHANGED");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 1: return FH2_TR(g_api, g_mod, "misc.tod.sunrise", "SUNRISE");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 2: return FH2_TR(g_api, g_mod, "misc.tod.morning", "MORNING");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 3: return FH2_TR(g_api, g_mod, "misc.tod.midday", "MIDDAY");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 4: return FH2_TR(g_api, g_mod, "misc.tod.early_afternoon", "EARLY AFTERNOON");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 5: return FH2_TR(g_api, g_mod, "misc.tod.late_afternoon", "LATE AFTERNOON");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 6: return FH2_TR(g_api, g_mod, "misc.tod.sunset", "SUNSET");
        // L10N(max=16): the Blueprint Builder's Time of Day option, in capitals
        case 7: return FH2_TR(g_api, g_mod, "misc.tod.night", "NIGHT");
    }
    return "";
}
const char* env_weather_name(int i) {
    switch (i) {
        // L10N(max=16): the Blueprint Builder's Weather option, in capitals: the game's own weather, not changed
        case 0: return FH2_TR(g_api, g_mod, "misc.weather.unchanged", "UNCHANGED");
        // L10N(max=16): the Blueprint Builder's Weather option, in capitals
        case 1: return FH2_TR(g_api, g_mod, "misc.weather.clear", "CLEAR");
        // L10N(max=16): the Blueprint Builder's Weather option, in capitals
        case 2: return FH2_TR(g_api, g_mod, "misc.weather.cloudy", "CLOUDY");
        // L10N(max=16): the Blueprint Builder's Weather option, in capitals: dark clouds, a storm coming
        case 3: return FH2_TR(g_api, g_mod, "misc.weather.threatening", "THREATENING");
        // L10N(max=16): the Blueprint Builder's Weather option, in capitals
        case 4: return FH2_TR(g_api, g_mod, "misc.weather.storm", "STORM");
    }
    return "";
}

void env_preview(int t, int w) {
    g_want_tod     = t;
    g_want_weather = w;
    g_want         = true;
}
void env_restore() {
    g_want         = false;
    g_want_restore = true;
}

// Testing: the weather manager's first 0x200 bytes, as ints, to the log (fh2mod EventLab weather).
std::atomic<bool> g_want_dump{false};
void env_dump() { g_want_dump = true; }
void dump(void*) {
    uint8_t* w = weather();
    if (!w) return logf("env: no weather manager");
    std::string line;
    for (int off = 0; off < 0x200; off += 4) {
        char b[32];
        std::snprintf(b, sizeof b, "%03X:%d ", off, peek_or<int32_t>(w, off, 0));
        line += b;
        if (off % 0x40 == 0x3C) logf("env: %s", line.c_str()), line.clear();
    }
}

void env_world_frame() {
    if (g_want_dump.exchange(false)) call_guarded(dump, nullptr);
    static bool failed = false;
    if (!failed && (g_want.load() || g_want_restore.load() || g_free_at) && !call_guarded(apply, nullptr)) {
        failed = true;
        logf("env: setting the time or weather crashed; the previews are off until the game restarts");
    }
}

} // namespace el
