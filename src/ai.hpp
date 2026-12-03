// Drivatars on an EventLab route (see ai.cpp).
#pragma once

#include "layout.hpp"

#include <string>
#include <vector>

namespace el {

void ai_install();                            // hooks; after wait_for_code
void ai_world_frame(const float player[3]);   // each world update (testing requests)

// A race (race.cpp, all on the game's thread): the `count` Drivatars within 250 m of the player get the route
// (its gates after the start line, `laps` times for a circuit), at racing speeds. Returns how many joined.
int ai_race_start(const Route& r, int laps, const float player[3], int count);
int ai_race_gather(const Route& r, const float player[3], int count);   // before it: to the start line, to wait
void ai_race_tick();                                         // how far each has got
int ai_race_position(int player_passed, const float player[3]); // the player's place (1 = first); 0 with no Drivatars
int ai_race_field();                                         // cars still in the race, the player's too
int ai_race_finished();                                      // Drivatars over the finish line
void ai_race_stop();                                         // back to free roam

// The road line through a route's gates (x, y, z of the game's road nodes, the start line first), as the game's own
// planning finds it, using a Drivatar near the player for a moment. Game thread.
bool ai_plan_line(const Route& r, const float player[3], std::vector<float>* xyz, std::string* log);
std::string ai_status(const float player[3]);   // the AI drivers seen, where they are
void ai_request(int count, int profile);        // testing (fh2mod EventLab ai): the loaded route, next world update
void ai_request_status();                       // testing: ai_status into the log, next world update
void ai_request_gather();                       // testing: ai_race_gather on the loaded route, next world update

} // namespace el
