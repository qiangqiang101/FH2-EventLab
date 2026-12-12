// EventLab: Forza Horizon 5/6-style EventLab for Forza Horizon 2 (PC, Azimuth), on the FH2 Mod Platform.
// The plan, and what's known about the game, is in docs/design.md.
#include "kbm.hpp"
#include "eventlab.hpp"
#include "eventlab_l10n.inc"   // l10n/*.po (po2inc.py): eventlab_translations
#include "eventlab_objects_l10n.inc"   // l10n/objects/*.po (po2inc.py): eventlab_object_translations
#include "packs.hpp"
#include "game.hpp"
#include "drivatars.hpp"
#include "editor.hpp"
#include "env.hpp"
#include "hub.hpp"
#include "ai.hpp"
#include "art.hpp"
#include "evoptions.hpp"
#include "gamerace.hpp"
#include "offline.hpp"
#include "route.hpp"
#include "smoke.hpp"
#include "layout.hpp"
#include "world.hpp"
#include "worldmodels.hpp"
#include "pictures.hpp"
#include "keyboard.hpp"
#include "community.hpp"
#include "travel.hpp"

#include <windows.h>
#include <shlwapi.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace el {

const FH2ModApi* g_api = nullptr;
FH2Mod* g_mod          = nullptr;

namespace {
std::string g_ini; // fh2-mods\EventLab.ini
bool g_trace = false;

void vlog(const char* fmt, va_list ap) {
    char line[1024];
    std::vsnprintf(line, sizeof line, fmt, ap);
    g_api->log(g_mod, line);
}

// fh2-mods\EventLab.ini, next to this DLL; written with the defaults when it's missing.
void find_ini() {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&find_ini), &self);
    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    std::string p = path;
    p             = p.substr(0, p.find_last_of("\\/") + 1) + "EventLab.ini";
    g_ini         = p;
    if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    if (FILE* f = std::fopen(p.c_str(), "wb")) {
        std::fputs("; EventLab settings\r\n"
                   "[EventLab]\r\n"
                   "; 1 = write extra detail to fh2-mods\\platform.log, for reporting problems; also turns on the testing commands\r\n"
                   "Trace=0\r\n"
                   "\r\n"
                   "\r\n"
                   "; ---- placing props ahead of the car (fh2mod EventLab place; undo takes the last one away) ----\r\n"
                   "[Place]\r\n"
                   "; the game's name for the prop \"place\" puts down (the list: fh2mod EventLab catalog)\r\n"
                   "Prop=GEN_OBJ_TrafficCone_Medium\r\n"
                   "; metres ahead of the car\r\n"
                   "Ahead=8\r\n",
                   f);
        std::fclose(f);
    }
}

void undo_key(void*, const char*) {
    std::vector<Prop> gone;
    std::scoped_lock lk{g_layout_mu};
    if (g_layout.empty()) return;
    gone.push_back(g_layout.back());
    g_layout.pop_back();
    world_retire(std::move(gone));
}

DWORD WINAPI game_thread(LPVOID) {
    void* base = g_api->wait_for_code(0xFFFFFFFFu);
    if (!base) return 0;
    g_base = reinterpret_cast<uintptr_t>(base);
    logf("the game is at %p", base);
    if (world_install()) editor_install();
    drivatars_install();
    ai_install();
    offline_install();   // EventLab's own offline race (before gamerace: whether there's a solo race)
    gamerace_install();
    evoptions_install();
    worldmodels_install();
    return 0;
}

// ---- commands (fh2mod EventLab <command> ...), for testing and for tools --------------------------------------
std::string trim(const char* s) {
    std::string t = s ? s : "";
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    return t;
}

void reply_text(char* reply, size_t size, const std::string& s) { std::snprintf(reply, size, "%s", s.c_str()); }

void cmd_place(void*, const char*, const char* args, char* reply, size_t size) {
    std::string name = trim(args);
    if (name.empty()) name = ini_string("Place", "Prop", "GEN_OBJ_TrafficCone_Medium");
    world_place(name);
    reply_text(reply, size, "placing " + name + " ahead of the car");
}
void cmd_undo(void*, const char*, const char*, char* reply, size_t size) {
    size_t left;
    {
        std::scoped_lock lk{g_layout_mu};
        left = g_layout.size();
    }
    if (!left) return reply_text(reply, size, "error: the layout is empty");
    undo_key(nullptr, nullptr);
    reply_text(reply, size, "took the last prop away; " + std::to_string(left - 1) + " left");
}
void cmd_clear(void*, const char*, const char*, char* reply, size_t size) {
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        g_layout_name = "untitled";
    }
    const size_t n = gone.size();
    world_retire(std::move(gone));
    reply_text(reply, size, "cleared " + std::to_string(n) + " props");
}
void cmd_save(void*, const char*, const char* args, char* reply, size_t size) {
    std::string name = trim(args);
    std::scoped_lock lk{g_layout_mu};
    if (name.empty()) name = g_layout_name;
    const std::string err = layout_save(name);
    if (!err.empty()) return reply_text(reply, size, "error: " + err);
    g_layout_name = name;
    reply_text(reply, size, "saved " + std::to_string(g_layout.size()) + " props to " + layouts_dir() + "\\" + name + ".json");
}
void cmd_load(void*, const char*, const char* args, char* reply, size_t size) {
    const std::string name = trim(args);
    const std::string err  = world_load_layout(name);
    reply_text(reply, size, err.empty() ? "loaded " + name : "error: " + err);
}
void cmd_list(void*, const char*, const char*, char* reply, size_t size) {
    std::string out;
    std::scoped_lock lk{g_layout_mu};
    out = "layout '" + g_layout_name + "': " + std::to_string(g_layout.size()) + " props\n";
    char line[200];
    for (size_t i = 0; i < g_layout.size() && out.size() < size - 200; ++i) {
        const Prop& p = g_layout[i];
        const float dx = p.now[0] - p.pos[0], dy = p.now[1] - p.pos[1], dz = p.now[2] - p.pos[2];
        char state[64] = "  (not in the world)";
        if (p.obj) std::snprintf(state, sizeof state, "  %.1f m from its spot, %d spawns", std::sqrt(dx * dx + dy * dy + dz * dz), p.spawns);
        std::snprintf(line, sizeof line, "%3zu %-40s (%.1f, %.1f, %.1f) yaw %.0f%s\n", i, p.name.c_str(), p.pos[0], p.pos[1], p.pos[2], p.rot[0],
                      state);
        out += line;
    }
    reply_text(reply, size, out);
}
void cmd_layouts(void*, const char*, const char*, char* reply, size_t size) {
    std::string out = "in " + layouts_dir() + ":\n";
    for (const std::string& n : layout_files()) out += "  " + n + "\n";
    reply_text(reply, size, out);
}
void cmd_catalog(void*, const char*, const char* args, char* reply, size_t size) {
    const std::string filter = trim(args);
    const auto cat = world_catalog();
    if (cat.empty()) return reply_text(reply, size, "error: the catalog is made once the world is running");
    std::string out;
    int shown = 0;
    char line[160];
    for (const CatalogItem& c : cat) {
        if (!filter.empty() && StrStrIA(c.name.c_str(), filter.c_str()) == nullptr) continue;
        if (out.size() > size - 200) {
            out += "...\n";
            break;
        }
        std::snprintf(line, sizeof line, "%-48s radius %.2f m, mass %g, model %d%s\n", c.name.c_str(), c.radius, c.mass, c.model,
                      worldmodels_model_in(c.model) ? ", loaded" : "");
        out += line;
        ++shown;
    }
    reply_text(reply, size, std::to_string(shown) + " of " + std::to_string(cat.size()) + " props\n" + out);
}
} // namespace

void logf(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vlog(fmt, ap);
    va_end(ap);
}

bool trace_on() { return g_trace; }

void tracef(const char* fmt, ...) {
    if (!g_trace) return;
    va_list ap;
    va_start(ap, fmt);
    vlog(fmt, ap);
    va_end(ap);
}

std::string text_upper(const std::string& utf8) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return utf8;
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), w.data(), n);
    CharUpperBuffW(w.data(), static_cast<DWORD>(n));
    const int m = WideCharToMultiByte(CP_UTF8, 0, w.data(), n, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(m), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), n, out.data(), m, nullptr, nullptr);
    return out;
}

std::string text_cut(const std::string& utf8, size_t chars) {
    size_t count = 0, at3 = 0;   // letters, and where the one `chars - 3` letters in starts
    for (size_t i = 0; i < utf8.size(); ++i) {
        if ((static_cast<unsigned char>(utf8[i]) & 0xC0) == 0x80) continue;   // inside a letter
        if (count == (chars > 3 ? chars - 3 : 0)) at3 = i;
        if (++count > chars) return utf8.substr(0, at3) + "...";
    }
    return utf8;
}

// Who makes what EventLab saves ("creator" in its files, which PREFABS' search finds): [EventLab] Creator, else the
// player's name as Azimuth signs them in (datazimuth.ini, UTF-16, [launcher] player_name: what the game shows).
std::string creator_name() {
    std::string c = ini_string("EventLab", "Creator", "");
    if (!c.empty()) return c;
    wchar_t w[128] = {};
    GetPrivateProfileStringW(L"launcher", L"player_name", L"", w, 128, (std::wstring(g_api->azimuth_dir) + L"\\data\\azimuth.ini").c_str());
    char u[384] = {};
    WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, nullptr, nullptr);
    return u;
}

std::string ini_string(const char* section, const char* key, const char* fallback) {
    char buf[512] = {};
    GetPrivateProfileStringA(section, key, fallback, buf, sizeof buf, g_ini.c_str());
    return buf;
}
int ini_int(const char* section, const char* key, int fallback) {
    return static_cast<int>(GetPrivateProfileIntA(section, key, fallback, g_ini.c_str()));
}
float ini_float(const char* section, const char* key, float fallback) {
    const std::string s = ini_string(section, key, "");
    if (s.empty()) return fallback;
    char* end   = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    return end != s.c_str() ? v : fallback;
}

} // namespace el

using namespace el;

FH2MOD_EXPORT int fh2mod_init(const FH2ModApi* api) {
    if (api->api_version < 11) return 1;
    g_api = api;

    FH2ModInfo info{};
    info.size             = sizeof info;
    info.name             = "EventLab";
    info.version          = EVENTLAB_VERSION;
    info.github_repo      = "qiangqiang101/FH2-EventLab";
    info.platform_version = FH2MOD_PLATFORM_VERSION;
    info.check_updates    = 1;
    info.description      = FH2_TR_DESCRIPTION("Build your own events: place props, design race routes and race them against Drivatars.");
    g_mod                 = api->register_mod(&info);
    if (!g_mod) return 1;
    // the translations (l10n/*.po, built in by fh2-mod-platform/tools/l10n/po2inc.py): straight after register_mod
    FH2_ADD_TRANSLATIONS(api, g_mod, eventlab_translations);
    FH2_ADD_TRANSLATIONS(api, g_mod, eventlab_object_translations);   // the library's object names (categories.cpp)

    find_ini();
    g_trace = ini_int("EventLab", "Trace", 0) != 0;
    logf("EventLab " EVENTLAB_VERSION " loaded%s", g_trace ? " (Trace is on)" : "");

    // Pause > COMMUNITY: the FORZA HUB tile becomes EVENTLAB (PauseMenu.str IDS_TileTitle_ForzaHub). The PORSCHE
    // tab's copy (Panama.str IDS_PauseMenu_TileTitle_PanamaForzaHub) stays FORZA HUB: the platform leaves that tile
    // alone. Strings are read once at startup, so this has to be done here in fh2mod_init.
    api->set_string(g_mod, "PauseMenu.str", 0x0B2D, L"EVENTLAB");
    // Its picture stays FORZA HUB's (Data_Bound/CU2/ForzaHub): the tile's title is dark, for that light picture, and
    // the game's square photo tiles (StartRaceEvent, tried) leave it unreadable.

    gamerace_init();   // the full race's route files, there when the game starts
    offline_install_files();   // EventLab's own offline race's flow files (without Extra Options; before the game reads them)
    smoke_init();      // the blue start/finish flare (particle files, there when the game starts)
    pictures_init();   // the hub's pictures of layouts and prefabs: their files, there when the game starts
    travel_init();     // the entity groups for the game's trips between the maps (travel.cpp)
    worldmodels_install_files();   // Storm Island's missing models, as loose files
    packs_install_files();   // the add-on packs' track files (the Hot Wheels textures' package), there when the track loads
    art_init();        // EventLab's own tile pictures (EVENTLAB, MY EVENTS): there before the pages are written
    art_props_init();  // the props' pictures for the Blueprint Builder's library (a thread)
    hub_register();
    // MODS > EventLab: the events galleries' empty cells (GridCarMenu's "Empty tile placeholders"); the hub reads it
    // each time it opens ([Hub] Placeholders)
    {
        FH2Setting e{};
        e.size  = sizeof e;
        e.key   = "Placeholders";
        // L10N(row-label): the switch for the frosted tiles in the empty places of EVENTLAB > EVENTS' grid of events
        e.label = FH2_TR(api, g_mod, "setting.Placeholders.label", "Empty tile placeholders");
        // L10N(max=200): the description of the Empty tile placeholders switch
        e.description = FH2_TR(api, g_mod, "setting.Placeholders.description",
                               "EVENTLAB's grid of events shows a frosted tile in its empty places. Turning it on can cost some frame rate.");
        e.value     = ini_int("Hub", "Placeholders", 0) != 0 ? 1 : 0;
        e.on_change = +[](void*, const char*, int value) { WritePrivateProfileStringA("Hub", "Placeholders", value ? "1" : "0", g_ini.c_str()); };
        api->add_setting(g_mod, &e);
    }
    kbm_install();     // keyboard and mouse on EventLab's screens, given by FH2 Mouse & Keyboard (kbm.cpp)
    editor_init_hud();
    route_init();

    // Commands (fh2mod EventLab <command>): for tools; the testing ones with Trace=1.
    api->add_command(g_mod, "place", "place [name]: a prop ahead of the car (default: [Place] Prop in EventLab.ini)", cmd_place, nullptr);
    api->add_command(g_mod, "undo", "undo: takes the last placed prop away", cmd_undo, nullptr);
    api->add_command(g_mod, "clear", "clear: takes every prop away", cmd_clear, nullptr);
    api->add_command(g_mod, "save", "save [name]: saves the layout to fh2-mods\\EventLab\\layouts\\<name>.json", cmd_save, nullptr);
    api->add_command(g_mod, "load", "load <name>: replaces the layout with a saved one", cmd_load, nullptr);
    api->add_command(g_mod, "list", "list: the layout's props", cmd_list, nullptr);
    api->add_command(g_mod, "layouts", "layouts: the saved layouts", cmd_layouts, nullptr);
    api->add_command(g_mod, "catalog", "catalog [filter]: the props this map has", cmd_catalog, nullptr);
    api->add_command(g_mod, "status", "status: whether the world is running, where the player is, the layout",
                     [](void*, const char*, const char*, char* reply, size_t size) { reply_text(reply, size, world_status()); }, nullptr);
    api->add_command(g_mod, "editor", "editor: the Blueprint Builder on or off (testing: it has no shortcut; it opens from an event)",
                     [](void*, const char*, const char*, char* reply, size_t size) {
                         editor_toggle();
                         reply_text(reply, size, "editor toggled");
                     }, nullptr);
    api->add_command(g_mod, "select", "select <prop or prefab:name>: what the editor puts down next time it's opened",
                     [](void*, const char*, const char* args, char* reply, size_t size) {
                         editor_select_item(trim(args));
                         reply_text(reply, size, "the editor starts on " + trim(args));
                     }, nullptr);
    api->add_command(g_mod, "prefabs", "prefabs: the saved prefabs",
                     [](void*, const char*, const char*, char* reply, size_t size) {
                         std::string out;
                         for (const std::string& n : prefab_files()) out += n + "\n";
                         reply_text(reply, size, out.empty() ? "none" : out);
                     }, nullptr);
    api->add_command(g_mod, "route", "route: CREATE ROUTE (route mode starts while driving)",
                     [](void*, const char*, const char*, char* reply, size_t size) {
                         route_start_when_driving();
                         reply_text(reply, size, "route mode starts while driving");
                     }, nullptr);
    api->add_command(g_mod, "rename", "rename: name the loaded layout's race (the keyboard; starts while driving)",
                     [](void*, const char*, const char*, char* reply, size_t size) {
                         route_rename_when_driving();
                         reply_text(reply, size, "naming starts while driving");
                     }, nullptr);
    api->add_command(g_mod, "event", "event: the loaded layout's event page (as MY EVENTS' Edit Event; opens while driving)",
                     [](void*, const char*, const char*, char* reply, size_t size) {
                         route_event_when_driving();
                         reply_text(reply, size, "the event page opens while driving");
                     }, nullptr);
    // Testing and research: only with [EventLab] Trace=1 (they poke the game, fill the log or go round EventLab's menus).
    if (g_trace) {
        api->add_command(g_mod, "standin", "standin <metres>: the world model copies' stand-in radius (testing)",
                         [](void*, const char*, const char* args, char* reply, size_t size) { reply_text(reply, size, world_standin_radius(static_cast<float>(std::atof(args ? args : "0")))); }, nullptr);
        api->add_command(g_mod, "camrange", "camrange <metres>: testing: how far from the car the Blueprint Builder camera may fly",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             const double m = std::atof(args ? args : "");
                             if (m < 50) return reply_text(reply, size, "camrange <metres> (50 or more)");
                             editor_set_range(m);
                             reply_text(reply, size, "the camera may fly " + std::to_string(static_cast<int>(m)) + " m from the car");
                         }, nullptr);
        api->add_command(g_mod, "bumprec", "bumprec <seconds>: testing: the car's pose every frame to the log",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             world_bumprec(std::max(1, std::atoi(args)));
                             reply_text(reply, size, "recording");
                         }, nullptr);
        api->add_command(g_mod, "trail", "trail: the car body's positions over the last 20 s (testing falls through objects)",
                         [](void*, const char*, const char*, char* reply, size_t size) { reply_text(reply, size, world_trail()); }, nullptr);
        api->add_command(g_mod, "smoketest", "smoketest <effect>: testing: a particle effect 12 m ahead of the car for 20 s",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             smoke_test(trim(args));
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "snaptest", "snaptest <name> x y z yaw pitch roll: testing: where a held piece there would snap",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             char n[64] = {};
                             float a[3], r[3];
                             if (std::sscanf(args, "%63s %f %f %f %f %f %f", n, &a[0], &a[1], &a[2], &r[0], &r[1], &r[2]) < 7) return reply_text(reply, size, "snaptest <name> x y z yaw pitch roll");
                             reply_text(reply, size, editor_snaptest(n, a, r));
                         }, nullptr);
        api->add_command(g_mod, "share", "share event|prefab <file name>: testing: SHARE, as the event page or PREFABS does it (community.cpp)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             const std::string a = trim(args);
                             const size_t sp     = a.find(' ');
                             if (sp == std::string::npos) return reply_text(reply, size, "share event|prefab <file name>");
                             community_share(a.substr(0, sp), trim(a.substr(sp + 1).c_str()));
                             reply_text(reply, size, "sharing (platform.log says how it went)");
                         }, nullptr);
        api->add_command(g_mod, "travel", "travel island|mainland: testing: the game's own trip to that map (travel.cpp)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             const std::string a = trim(args);
                             if (a != "island" && a != "mainland") return reply_text(reply, size, "travel island|mainland");
                             travel_to(a == "island" ? kTrackIsland : kTrackMainland);
                             reply_text(reply, size, "the trip starts at free roam's next update, within 30 s (platform.log)");
                         }, nullptr);
        api->add_command(g_mod, "camto", "camto x y z yaw pitch: testing: the editor's free camera there, looking so (degrees)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             float a[3], yaw = 0, pitch = 0;
                             if (std::sscanf(args, "%f %f %f %f %f", &a[0], &a[1], &a[2], &yaw, &pitch) < 5) return reply_text(reply, size, "camto x y z yaw pitch");
                             editor_camto(a, yaw, pitch);
                             reply_text(reply, size, "camera moved");
                         }, nullptr);
        api->add_command(g_mod, "put", "put <name> x y z yaw pitch roll: testing: a prop placed there, turned so",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             char n[64] = {};
                             float a[3], r[3];
                             if (std::sscanf(args, "%63s %f %f %f %f %f %f", n, &a[0], &a[1], &a[2], &r[0], &r[1], &r[2]) < 7) return reply_text(reply, size, "put <name> x y z yaw pitch roll");
                             reply_text(reply, size, world_place_rot(n, a, r, true) >= 0 ? "placed" : "not placed");
                         }, nullptr);
        api->add_command(g_mod, "aimtest", "aimtest <name> ox oy oz tx ty tz yaw pitch roll: testing: a held piece aimed from o towards t",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             char n[64] = {};
                             float o[3], t[3], r[3];
                             if (std::sscanf(args, "%63s %f %f %f %f %f %f %f %f %f", n, &o[0], &o[1], &o[2], &t[0], &t[1], &t[2], &r[0], &r[1], &r[2]) < 10)
                                 return reply_text(reply, size, "aimtest <name> ox oy oz tx ty tz yaw pitch roll");
                             const float d[3] = {t[0] - o[0], t[1] - o[1], t[2] - o[2]};
                             reply_text(reply, size, editor_aimtest(n, o, d, r));
                         }, nullptr);
        api->add_command(g_mod, "raytest", "raytest <x> <z> [top]: testing: the Blueprint Builder's aim ray straight down there",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             float x = 0, z = 0, top = 160;
                             if (std::sscanf(args, "%f %f %f", &x, &z, &top) < 2) return reply_text(reply, size, "raytest <x> <z> [top]");
                             const std::string r = editor_raytest(x, z, top);
                             logf("%s", r.c_str());
                             reply_text(reply, size, r);
                         }, nullptr);
        api->add_command(g_mod, "wallscan", "wallscan <x> <z> [r]: testing: the world's collision surfaces around there",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             float x = 0, z = 0, r = 100;
                             if (std::sscanf(args, "%f %f %f", &x, &z, &r) < 2) return reply_text(reply, size, "wallscan <x> <z> [r]");
                             reply_text(reply, size, editor_wallscan(x, z, r));
                         }, nullptr);
        api->add_command(g_mod, "surfaces", "surfaces: testing: the ground's surfaces across the road at the car, to the log",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             route_probe_surfaces();
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "weather", "weather [0-4]: testing: the weather manager to the log; with a number, that weather (0: its own)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             const std::string a = trim(args);
                             if (!a.empty()) env_preview(0, std::atoi(a.c_str()));
                             env_dump();
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "ai", "ai: testing: the AI drivers seen, and where they are (platform.log)",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             ai_request_status();
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "gamerace", "gamerace [off]: experiment: the loaded layout's route written as stock race 201's (its start at 5920 -5942)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             if (trim(args) == "status") return reply_text(reply, size, gamerace_status());
                             if (trim(args) == "tracker") return reply_text(reply, size, gamerace_tracker());
                             if (int id = 0; std::sscanf(args, "id %d", &id) == 1) {
                                 gamerace_use_route(id);
                                 return reply_text(reply, size, "the next full race is served as route " + std::to_string(id));
                             }
                             if (trim(args) == "go") {   // testing: start it, as MY EVENTS does after arming
                                 gamerace_start_when_driving();
                                 return reply_text(reply, size, "the race starts once driving");
                             }
                             const bool off = trim(args) == "off";
                             gamerace_request(!off);
                             reply_text(reply, size, off ? "race 201's own route back" : "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "pic", "pic <layouts|prefabs> <name>: a picture of the view for that layout or prefab (as saving takes one)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             char kind[16] = {}, name[128] = {};
                             if (std::sscanf(args, "%15s %127s", kind, name) < 2 || (std::strcmp(kind, "layouts") && std::strcmp(kind, "prefabs")))
                                 return reply_text(reply, size, "pic <layouts|prefabs> <name>");
                             pictures_take(kind, name);
                             reply_text(reply, size, "taking it (see platform.log)");
                         }, nullptr);
        api->add_command(g_mod, "photo", "photo <layout>: testing: the Blueprint Builder's PHOTO camera for that layout's picture",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             if (!args || !*args) return reply_text(reply, size, "photo <layout>");
                             editor_take_photo(args);
                             reply_text(reply, size, "PHOTO for " + std::string(args));
                         }, nullptr);
        api->add_command(g_mod, "kb", "kb: research: the Xbox keyboard (Azimuth's box); what's typed goes to platform.log",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             const bool ok = keyboard_open("PREFAB NAME", "Enter text to search for in prefab names.", "", nullptr);
                             reply_text(reply, size, ok ? "the keyboard's open" : "the keyboard's open already");
                         }, nullptr);
        api->add_command(g_mod, "wm", "wm scan | near [metres]: research: the world's placed models",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             const std::string out = worldmodels_command(trim(args));
                             logf("wm: %s", out.c_str());
                             reply_text(reply, size, out);
                         }, nullptr);
        api->add_command(g_mod, "goto", "goto <x> <z> [y]: the car to the road nearest there (the game's fast travel)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             float at[3] = {0, 0, 0};
                             if (std::sscanf(args, "%f %f %f", &at[0], &at[2], &at[1]) < 2) return reply_text(reply, size, "goto <x> <z>");
                             world_teleport(at);
                             reply_text(reply, size, "on the way");
                         }, nullptr);
        api->add_command(g_mod, "carput", "carput [x y z heading]: research: the car's dynamics to the log; with a place, the car put there",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             float a[4] = {};
                             const bool put = std::sscanf(args, "%f %f %f %f", &a[0], &a[1], &a[2], &a[3]) == 4;
                             world_carput(put ? 2 : 1, a);
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "evopts", "evopts: research: the EVENT OPTIONS page's rows (platform.log)",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             const std::string d = evoptions_dump();
                             logf("evopts:\n%s", d.c_str());
                             reply_text(reply, size, d);
                         }, nullptr);
        api->add_command(g_mod, "evlock", "evlock <class> <division> <drivatars> <weather> <time> | off: testing: EVENT OPTIONS' rows locked (indices; -1 free)",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             int v[kEvOptCount];
                             if (std::sscanf(args, "%d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5) {
                                 evoptions_lock(nullptr);
                                 return reply_text(reply, size, "unlocked");
                             }
                             evoptions_lock(v);
                             reply_text(reply, size, "locked the next time EVENT OPTIONS opens");
                         }, nullptr);
        api->add_command(g_mod, "padprobe", "padprobe: logs the controller's buttons as the platform reads them, for 3 s",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             route_pad_probe();
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "checkmodels", "checkmodels [skip] [count]: testing: loads library objects' models in turn, to the log",
                         [](void*, const char*, const char* args, char* reply, size_t size) {
                             int skip = 0, count = 0;
                             std::sscanf(args ? args : "", "%d %d", &skip, &count);
                             world_check_models(skip, count);
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
        api->add_command(g_mod, "survey", "survey: logs how the world's object slots are used",
                         [](void*, const char*, const char*, char* reply, size_t size) {
                             world_survey();
                             reply_text(reply, size, "see platform.log");
                         }, nullptr);
    }

    if (HANDLE t = CreateThread(nullptr, 0, game_thread, nullptr, 0, nullptr)) CloseHandle(t);
    return 0;
}
