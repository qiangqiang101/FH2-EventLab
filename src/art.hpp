// EventLab's own tile pictures (see art.cpp).
#pragma once

#include <string>

#define EL_ART_TILE_EVENTLAB 101   // the pause menu's EVENTLAB tile (art.rc)
#define EL_ART_TILE_MYEVENTS 102   // the hub's MY EVENTS tile

#ifdef __cplusplus
namespace el {
constexpr int kArtTileEventLab = EL_ART_TILE_EVENTLAB;
constexpr int kArtTileMyEvents = EL_ART_TILE_MYEVENTS;
void art_init();                                     // from fh2mod_init, before the pages are written
std::string art_path(int id, const char* fallback); // the picture's XAML path, or fallback if it couldn't be written
void art_props_init();                               // from fh2mod_init: the props' pictures packed into atlases (a thread)
constexpr int kCellW = 192, kCellH = 152, kAtlasCols = 10, kAtlasRows = 12;
constexpr int kAtlasW = kCellW * kAtlasCols, kAtlasH = kCellH * kAtlasRows;   // 1920 x 1824 (both multiples of 32, as the game's textures are)
bool art_prop_cell(const std::string& prop, std::string* atlas, int* col, int* row); // its atlas's XAML path and cell (any thread)
} // namespace el
#endif
