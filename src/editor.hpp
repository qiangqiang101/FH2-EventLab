// The EventLab editor: a free camera, a cursor on the ground, placing, selecting, moving, turning and deleting
// props. See editor.cpp.
#pragma once

#include <cstdint>

#include "fh2mod_hud.h"

#include <string>

namespace el {

void editor_init_hud();     // from fh2mod_init (the HUD layer has to be added there)
bool editor_install();      // hooks; after wait_for_code
void editor_toggle();       // F9 / LB+RB+D-pad up (any thread)
void editor_press(uint32_t xinput_bits, unsigned long ms); // the pad's buttons pressed for the game, for ms (XInput's bits; any thread)
void editor_start_when_driving();
void editor_open_map();     // the game's map, as its map button opens it (any thread; it opens once the game's driving)
bool editor_fast_travel(const float at[3]); // the game's fast travel over its loading screen to the road nearest at; false: not possible // the hub's CREATE ROUTE: on, as soon as the game's driving again (any thread)
void editor_world_frame();  // each world update, on the game's thread (world.cpp)
void editor_set_range(double metres); // (testing) how far from the car the camera may fly
bool editor_is_on();        // flying (or about to)
bool editor_camera(float out[3]); // the editor's camera, while it flies (any thread); false when it isn't
bool editor_hud_on_screen(); // the free-roam HUD page is on screen (no loading screen, menu or event in front)
bool editor_screens_ok();   // EventLab's screens can be seen: the HUD layer is in this session (the platform leaves it out
                            // for a session after one that crashed as the HUD page was written)
int editor_world_polys(const float box[8], int max, unsigned char** tris, unsigned char** verts); // the game's own triangles in a box
void editor_hold_input(bool on); // the car takes no driving input while on (menus and the pause still work; any thread)
bool editor_driving();      // the game takes driving input now (no menu in front), as the input update last saw
const FH2HudInterface* editor_hud(); // EventLab's HUD layer (the editor's and route mode's), or null
void editor_select_item(const std::string& item); // the prop (or "prefab:<name>") the editor starts holding next (any thread)
void editor_camto(const float pos[3], float yaw_deg, float pitch_deg);   // (testing) the free camera there, looking so
std::string editor_held_info();   // (testing) the held track piece and its nearest free end, or ""
std::string editor_snaptest(const std::string& name, const float at[3], const float rot[3]);   // (testing)
std::string editor_aimtest(const std::string& name, const float o[3], const float d[3], const float rot[3]);   // (testing)
std::string editor_raytest(float x, float z, float top);
std::string editor_wallscan(float x, float z, float r);   // (testing) collision surfaces around (x, z)   // (testing) the cursor's ray straight down there
void editor_take_photo(const std::string& layout);
// The camera pulled back behind the car, looking at `at` (yaw: the car's heading, radians), wider: route.cpp's
// checkpoint. No HUD, no buttons. Any thread; at may be null to keep the point.
void editor_view(bool on, const float at[3], float yaw, float span = 0); // span: metres either side of `at` to keep in view
bool editor_view_only();     // the editor's on only for that
bool editor_surface_at(float x, float z, float y, uint32_t* surface, float* ground); // the world update's thread // the editor's PHOTO for a layout's picture, then off (any thread)

} // namespace el
