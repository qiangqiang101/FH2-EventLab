// Making a route by driving it (the hub's CREATE ROUTE), as in the later games' EventLab. See route.cpp.
#pragma once

#include <cstdint>

namespace el {

void route_init();               // from fh2mod_init: the pad layers (route mode's and the editor's)
void route_start_when_driving();
void route_event_when_driving();
void route_race_over();           // a race ended (race.cpp): a test drive's event page comes back  // MY EVENTS' Edit Event: the loaded layout's event page once driving (any thread)
void route_rename_when_driving(); // MY EVENTS' Rename race: name the loaded layout's race once driving (any thread)
bool route_is_naming();           // the race is being named (the car takes no driving input) // CREATE ROUTE: starts once the game's driving again (any thread)
bool route_is_on();
bool route_on_event_page();      // the event page is up (the Blueprint Builder opened from its EDIT BLUEPRINT goes back to it)
void route_pad_probe();          // testing: log the platform's reading of the controller for 3 s
void route_world_frame();
void route_probe_surfaces();     // testing: the ground's surfaces across the road, to the log        // each world update, on the game's thread (world.cpp)
void route_input_tick(bool driving, bool editor_has_input); // each input update: the pad layers open or closed

struct Gate;
uint32_t route_take_presses();   // FH2_PAD_ bits (d-pad, View, LB) newly pressed, the pad's and the hotkeys' (world update)
bool route_crossed(const Gate& g, const float a[3], const float b[3]); // forward across g, within its width

} // namespace el
