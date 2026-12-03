// Racing a saved route (MY EVENTS): a time trial with a rolling start. See race.cpp.
#pragma once

#include <string>

namespace el {

void race_start_when_driving(int laps = 0); // the loaded layout's route, once driving again; a circuit's laps (0: its own)
bool race_is_on();
void race_stop();               // ends it (any thread)
void race_world_frame();        // each world update, on the game's thread (world.cpp)
std::string race_clock(double seconds); // 01:23.456

} // namespace el
