// World models as props (see worldmodels.cpp): copies of the world's placed models, named "model:<track>:<number>".
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace el {

bool worldmodels_install();                                 // hooks; after wait_for_code
int worldmodels_filter_walls(int n, uint8_t** tris, uint8_t** verts);   // the invisible walls taken out (Hot Wheels pieces out)
int worldmodels_polys(const float* box, int max, uint8_t** tris, uint8_t** verts, int n, void* caller, int qflags = 0); // after GetPolys (any thread)
void worldmodels_install_files();   // from fh2mod_init: Storm Island's missing models, as loose files (see worldmodels.cpp)
void worldmodels_world_frame();                             // each world update (the game's thread)
void worldmodels_pick_at(const float at[3]);                // copy the world object there (done in the world update)
bool worldmodels_take_pick(std::string* name, std::string* note); // its outcome, once: the copy's name ("" none) and a note
int worldmodels_track();   // the map the player's on (the game's track id: 542 the mainland, 549 Storm Island), 0 before one's loaded
std::vector<std::string> worldmodels_names();               // the copied models this map has
int worldmodels_model_of(const std::string& name);
std::vector<std::pair<std::string, std::string>> worldmodels_catalog(); // the library's world models: name, tab (this map's)
std::string worldmodels_display(const std::string& name);
std::string worldmodels_tab(const std::string& name);                  // a catalog model's library tab, or ""              // a catalog model's name, or ""          // a copy's model number on this map, or -1
float worldmodels_radius(const std::string& name);          // a copy's size across (half), for snapping; 0 if not one
float worldmodels_reach(const std::string& name);    // how far a copy reaches from where it's placed (its box's farthest corner)
bool worldmodels_ready(const std::string& name);
bool worldmodels_model_ready(int model, const float around[3], bool pin = true); // any model's loaded (kept so); asks for it if not
bool worldmodels_extent(const std::string& name, float half[3], float centre[3]); // its box in its own space (x right, z ahead)            // a copy can be made now (its model's loaded); asks for it if not
bool worldmodels_loaded(const std::string& name);
bool worldmodels_model_in(int model);   // that model's loaded now (its textures with it)           // its model's loaded (it's drawn) here and now
std::string worldmodels_command(const std::string& args);  // fh2mod EventLab wm [pick [x y z]]

} // namespace el
