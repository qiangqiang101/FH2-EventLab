// The route's gates marked with the game's own checkpoint smoke (red flares, as its races have).
#pragma once

#include <string>

namespace el {

void smoke_init();                         // from fh2mod_init: the blue start/finish flare added to the game's particles
void smoke_route_changed();                // the route's gates changed (any thread)
void smoke_frame(const float player[3]);   // each world update, on the game's thread
bool smoke_works();                        // false once making smoke has failed (the flags stand in)
void smoke_only(int a, int b);             // a race: only gates a and b smoke (-1: none); (-2, -2): all near; (-3, -3): the start/finish only
void smoke_test(const std::string& effect);    // (testing) that effect beside the car for 20 s
void smoke_preview(const float left[3], const float right[3]); // the gate being placed: flares there (null: none; any thread)

} // namespace el
