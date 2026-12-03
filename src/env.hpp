// The Blueprint Builder's Time of Day and Weather previews (MORE OPTIONS), and putting them back (see env.cpp).
#pragma once

namespace el {

constexpr int kTodChoices     = 8;   // 0: as it is; then the times below
constexpr int kWeatherChoices = 5;   // 0: as it is; Clear, Cloudy, Threatening, Storm
const char* env_tod_name(int i);
const char* env_weather_name(int i);
void env_preview(int tod, int weather);   // any thread; done at the next world update
void env_restore();                       // the time and weather as they were (any thread)
void env_world_frame();                   // the world update (the game's thread)
void env_dump();                          // testing: the weather manager's state to the log

} // namespace el
