// The Blueprint Builder library's categories (FH5's tabs) for this map's props, world objects and prefabs.
#pragma once

#include <string>
#include <vector>

namespace el {

struct Category {
    std::string name;                 // the tab: "RAMPS & PLATFORMS"
    std::vector<std::string> items;   // the editor's item names: props, "model:...", "prefab:<file>"
};

// The categories with something in them, in FH5's order (then WORLD OBJECTS: the game's objects copied with Y).
std::vector<Category> library_categories(const std::vector<std::string>& props, const std::vector<std::string>& models,
                                         const std::vector<std::pair<std::string, std::string>>& catalog,
                                         const std::vector<std::string>& prefabs);
// Whether a prop placed from the library is knockable (Gameplay, Roads & Racing and Natural, as in FH5 where those
// smash), or solid (the rest).
bool library_knockable(const std::string& prop);
// Prefabs for the map the player's on: those whose every piece this map has (its props, by name, not left out of its
// library; world models of this map's), so a mainland prefab isn't offered on Storm Island and the other way round.
// All of them before the world has run (the map's props aren't known yet).
std::vector<std::string> library_prefabs_here(const std::vector<std::string>& prefabs);
// A prop's name for people, in the game's language: "Traffic Cone (Medium)" (l10n/objects).
std::string library_name(const std::string& item);
// Its English name as made from the model's ("Traffic Cone Medium"): what it's looked up by, and what snapping goes
// by ("" for a prefab or a world model with no name).
std::string library_key(const std::string& item);
int library_tab_index(const std::string& item); // the library tab it's in (its order), for grouping pictures

} // namespace el
