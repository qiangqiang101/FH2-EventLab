// Add-on pieces from Extra Options mod packs (the Hot Wheels track pieces): see packs.cpp.
#pragma once

#include <string>
#include <vector>

namespace el {

struct PackPiece {
    int slot = -1;          // the map's model number the piece is loaded as (one no placement or zone uses)
    std::string name, tab;  // the library's name and tab
    std::string shape;      // its collision shape (EventLab's shape json), full path
    std::string picture;    // its library picture (png), full path, or ""
    std::string pack;       // the pack's folder name
};

const std::vector<PackPiece>& packs_pieces();   // the enabled packs' pieces, read once
const PackPiece* packs_piece(int slot);         // the piece loaded as that model, or null
const std::vector<int>& packs_texture_models(); // the map's models whose textures the pieces' materials use

} // namespace el
