// A layout: the props a player has placed, as saved to and loaded from files.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace el {

struct Prop {
    // saved
    std::string name;     // the game's name for it: "GEN_OBJ_TrafficCone_Medium" (numbers differ per map)
    float pos[3] = {};    // where its centre stands, world metres (y up)
    float rot[3] = {};    // yaw, pitch, roll in degrees
    bool solid   = false; // a car can't knock it over (made very heavy, see world.cpp); else it's knocked over
    // in the world, while it's spawned (the world update's own; not saved)
    uint8_t* obj = nullptr;
    int slot     = -1;
    uint32_t id  = 0;
    float now[3] = {};      // where it was last seen
    float rest[3] = {};     // where it settled after it was made (it drops onto the ground, overlapping props push)
    bool rested = false;
    int spawns  = 0;
    uint32_t spawned_at = 0;
    uint32_t failed_at = 0; // tick of the last failed spawn, so a prop that can't be made isn't retried every frame
};

// A line across the road the route goes through: where its middle is, which way it faces (yaw, degrees, as a
// prop's), and half its width.
struct Gate {
    float pos[3] = {};
    float yaw    = 0;
    float half   = 7;
};
enum { kRouteNone, kRouteSprint, kRouteCircuit };
// A layout's route: gates[0] is the start line, then the checkpoints, then (a sprint) the finish line. A circuit
// finishes where it starts.
struct Route {
    int type     = kRouteNone;
    std::vector<Gate> gates;
    float length = 0;   // metres, as driven while it was made
    int laps     = 3;   // a circuit's
    float best   = 0;   // seconds, the best time driven (0: none yet)
    std::string title;  // the race's name, in capitals (the game's race shows it; "" until it's named)
    std::vector<float> line;   // where it was driven: x, y, z every 2 m from the start line (the game's race's AI track)
    // the event (FH5's EVENTLAB page)
    std::string description;
    int tod     = 0;           // time of day (env.hpp: 0 as it is)
    int weather = 0;           // weather (env.hpp: 0 as it is)
    int drivatars = 5;         // Drivatars racing it (0 to 11)
    bool tested = false;       // its test drive was finished (PUBLISH needs it)
    bool published = false;    // published: shared in fh2-mods\EventLab\published
    // EVENT SETTINGS: what the race's EVENT OPTIONS is locked at (evoptions.cpp); the defaults leave a row to the player
    int car_class      = -1;   // -1 free, 0-5 D C B A S1 S2
    int car_division   = 0;    // 0 free, else the game's division (CarBuckets.Id)
    int race_drivatars = -1;   // -1 free, 0-11
    int race_weather   = 0;    // 0 free, 1-4 Clear Wet Rain Storm
    int race_tod       = 0;    // 0 free, 1-4 Sunrise Midday Sunset Midnight
    std::string creator;       // who made it: the file's "creator" (its top level, read with the route; saving writes creator_name())
};

// The layout being edited. Guarded by g_layout_mu: the world update, commands and hotkeys all touch it.
extern std::mutex g_layout_mu;
extern std::vector<Prop> g_layout;
extern std::string g_layout_name; // the file it came from / goes to, without folder or extension
extern Route g_route;              // the layout's route (or one being made)
extern std::vector<Prop> g_gate_props; // the flags that mark the route's gates (not saved: made from g_route)

// fh2-mods\EventLab\layouts\<name>.json. The caller holds g_layout_mu. Both return "" or the reason they failed.
std::string layout_save(const std::string& name);
std::string layout_load(const std::string& name, std::vector<Prop>* out, Route* route = nullptr);
float route_untangle(Route& r);   // its line's knots (a spin or a turn-round while recording) cut out; the metres cut
std::string layout_load_in(const std::string& dir, const std::string& name, std::vector<Prop>* out, Route* route);   // from another folder (community.cpp's)
// A saved layout's event name (its route's title) changed in its file, the rest as it was (and in the loaded one, if
// it's that one). Takes g_layout_mu itself. "" or why it failed.
std::string layout_set_title(const std::string& name, const std::string& title);
std::string layouts_dir();
// the map it was made on (542 for files without one), 0 unreadable; with `title`, its route's title too ("" none)
int layout_track(const std::string& name, const std::string& dir = "", std::string* title = nullptr);
std::string eventlab_folder(const char* sub);   // fh2-mods\EventLab\<sub>, made if it isn't there
std::vector<std::string> layout_files();

// Prefabs: groups of props saved to share, in fh2-mods\EventLab\prefabs\<name>.json, the same format as a layout
// with positions relative to the group's middle (at ground level) and the "format" "EventLab prefab".
std::string prefab_save(const std::string& name, const std::vector<Prop>& props);
std::string prefab_load(const std::string& name, std::vector<Prop>* out);
std::string prefabs_dir();
std::vector<std::string> prefab_files();

// 3x3 rotation, rows right, up, forward, from yaw/pitch/roll in degrees (yaw about up, then pitch, then roll).
void rot_matrix(const float ypr[3], float rows[3][3]);

} // namespace el
