// The game's AI drivers: a route's road line planned by one (see ai.cpp).
#pragma once

#include "layout.hpp"

#include <string>
#include <vector>

namespace el {

void ai_install();                            // hooks; after wait_for_code
void ai_world_frame(const float player[3]);   // each world update (testing requests)

// The road line through a route's gates (x, y, z of the game's road nodes, the start line first), as the game's own
// planning finds it, using a Drivatar near the player for a moment. Game thread.
bool ai_plan_line(const Route& r, const float player[3], std::vector<float>* xyz, std::string* log);
std::string ai_status(const float player[3]);   // the AI drivers seen, where they are
void ai_request_status();                       // testing: ai_status into the log, next world update

} // namespace el
