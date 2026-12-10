// The world side of props (see world.cpp).
#pragma once

#include "layout.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace el {

struct CatalogItem {
    std::string name;
    int def      = -1;  // this map's number for it
    int model    = -1;
    float radius = 0, mass = 0;
};

struct PropPose {
    std::string name;
    float pos[3] = {};
    float yaw    = 0;
    float rot[3] = {};   // yaw, pitch, roll (degrees)
    bool solid   = false;
};
struct GhostPart {       // one prop of what the editor holds
    std::string name;
    float pos[3] = {};
    float rot[3] = {};
};

bool world_install();                       // hooks; after wait_for_code
void world_place(const std::string& name);  // put one ahead of the car (any thread; done in the next frame)
void world_retire(std::vector<Prop>&& gone); // props taken out of the layout: their objects fade out (any thread)
std::string world_load_layout(const std::string& name, const std::string& dir = ""); // ("": layouts) // replaces the layout; "" or why not (any thread)
void world_survey();
void check_frame(uint8_t* mgr);  // (the world update) the check's step
void world_check_models(int skip = 0, int count = 0);   // testing: every library object's model loaded in turn; platform.log says which didn't
void world_unload_after_race(bool on);           // the loaded layout goes when the race is over (MY EVENTS' race choices)
void world_race_over();
void world_unload_all();                         // the layout's props and the route's flags and smoke go (any thread)                          // a race is over: the layout goes, if it was loaded for it (any thread)
void world_set_route(const Route& r);            // the route, and the flags at its gates (any thread)
bool world_car_pose(float pos[3], float fwd[3]); // the player's car: where, which way (the game's thread only)
void world_teleport(const float at[3]);
void world_carput(int what, const float a[4]);   // (Trace=1, research) 1: the car's dynamics to the log; 2: put at x y z facing heading
// The player's car put at height y where it is, stopped (the world update's thread). False if it couldn't be.
bool world_car_lift(float y);
bool world_car_push(float speed);                // the player's car given that speed ahead, m/s (the game's thread)          // the player's car to the road nearest `at` (the game's fast travel; any thread)
// The editor's (any thread): a prop at a point; moving and turning props (by index in the layout), deleting them;
// where they all are.
bool world_place_at(const std::string& name, const float pos[3], float yaw, bool solid = false);
int world_place_rot(const std::string& name, const float pos[3], const float rot[3], bool solid); // its index, or -1
size_t world_prop_count();
void world_move(const std::vector<int>& which, const float delta[3], float dyaw);
void world_turn(const std::vector<int>& which, float dyaw); // about their middle, as a group
void world_bumprec(int seconds);   // (testing) the car's pose every frame to the log for that long
std::vector<Prop> world_snapshot();          // the layout's props as saved (the editor's undo)
void world_restore(std::vector<Prop> props); // puts a snapshot back
void world_delete(std::vector<int> which);
std::vector<PropPose> world_poses();
// The editor's ghost: `name` shown see-through at pos, turned yaw degrees, without physics; "" takes it away.
void world_ghost(const std::string& name, const float pos[3], float yaw);
void world_ghosts(std::vector<GhostPart> parts);   // several at once (a held group); none takes them away
void world_set_solid(const std::vector<int>& which, bool solid); // solid (a car can't knock them over) or not
std::vector<int> world_duplicate(const std::vector<int>& which, const float offset[3]); // the copies' indices
float world_prop_radius(const std::string& name);
std::vector<Prop> world_props(const std::vector<int>& which); // copies of those props (name, place, turn)
std::vector<CatalogItem> world_catalog();   // this map's props (empty until the world has run)
std::string world_status();
std::string world_trail();
std::string world_standin_radius(float r);   // (testing)   // (testing) the car body's last 20 s
uint32_t world_since_jump();                   // ms since the player last jumped (fast travel, a race's start), or since the start
void world_player(float out[3]);             // where the player was at the last world update (any thread)
unsigned char* world_mgr();                  // CWorldCollObjMan, once the world has run (any thread)

} // namespace el
