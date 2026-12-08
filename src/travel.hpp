// Travel between the maps with the game's own trip (see travel.cpp).
#pragma once

namespace el {

constexpr int kTrackMainland = 542, kTrackIsland = 549;   // the game's track ids (Tracks: Anthem, Test03)

void travel_init();          // from fh2mod_init: EventLab's entity groups for the trips, into the override layer
// The game's trip to that map (any thread): it starts at free roam's next update (within 30 s). `then`, if given, is
// called (on a thread of its own) once the player's driving on that map, its loading screen gone (within 3 minutes).
void travel_to(int track, void (*then)() = nullptr);

} // namespace el
