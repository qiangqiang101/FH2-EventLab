// World models as props (see worldmodels.cpp): copies of the world's placed models, named "model:<track>:<number>".
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace el {

bool worldmodels_install();                                 // hooks; after wait_for_code
int worldmodels_polys(const float* box, int max, uint8_t** tris, uint8_t** verts, int n, void* caller); // after GetPolys (any thread)
void worldmodels_world_frame();                             // each world update (the game's thread)
void worldmodels_pick_at(const float at[3]);                // copy the world object there (done in the world update)
bool worldmodels_take_pick(std::string* name, std::string* note); // its outcome, once: the copy's name ("" none) and a note
std::vector<std::string> worldmodels_names();               // the copied models this map has
int worldmodels_model_of(const std::string& name);          // a copy's model number on this map, or -1
float worldmodels_radius(const std::string& name);          // a copy's size across (half), for snapping; 0 if not one
bool worldmodels_loaded(const std::string& name);           // its model's loaded (it's drawn) here and now
std::string worldmodels_command(const std::string& args);  // fh2mod EventLab wm [pick [x y z]]

} // namespace el
