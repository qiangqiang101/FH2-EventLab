// The game's own race on an EventLab route (experiment; see gamerace.cpp).
#pragma once

#include <string>

namespace el {

void gamerace_init();                             // from fh2mod_init: the pool of route files claimed
void gamerace_install();                          // hooks; after wait_for_code
bool gamerace_available();
bool gamerace_armed();                           // a race on an EventLab route is being set up or run                        // the full (solo) race can be offered
bool gamerace_finish_point(float out[3]);         // while a race is armed: its finish line (the camera stays there as it ends)
void gamerace_request(bool on);
void gamerace_start_when_driving();
void gamerace_test_drive();                       // the event page's TEST DRIVE: the race alone (no Drivatars), then the page               // then the race started for the player, once back on the road
void gamerace_use_route(int id);                  // testing: the route id the next one is served as                   // write the loaded layout's route as stock race 201's (or take it away); any thread
void gamerace_world_frame(const float player[3]); // each world update
std::string gamerace_status();
std::string gamerace_tracker();                   // the player's route tracker: its checkpoints, progress and flags

} // namespace el
