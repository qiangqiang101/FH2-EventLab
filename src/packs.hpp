// Add-on pieces from Extra Options mod packs (the Hot Wheels track pieces): see packs.cpp.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace el {

// A track piece's end, in the piece's own space (tools/hw_convert/ends.py): the middle of the road surface where it
// stops, the way the track carries on there (out of the piece, its slope included) and the road's up there (its lean).
struct PackEnd {
    float point[3] = {}, out[3] = {}, up[3] = {};
};

struct PackPiece {
    int slot = -1;          // the map's model number the piece is loaded as (one no placement or zone uses)
    std::string name, tab;  // the library's name and tab
    std::string shape;      // its collision shape (EventLab's shape json), full path
    std::string picture;    // its library picture (png), full path, or ""
    std::string pack;       // the pack's folder name
    std::vector<PackEnd> ends;   // where it joins other track pieces (snapping), none for a strut or a bolt
    // where supports go under it (tools/hw_convert/ends.py spine): along the middle of its road, every 4 m, in its own
    // space: x, z, the road's height, its underside's height
    std::vector<std::array<float, 4>> spine;
    bool support = false;        // a support (a strut): snaps under track pieces' roads, its top to their underside
};

// A texture of the map's the pack gives a picture of its own (its pieces' materials name it): a slot of the track's
// texture table no model but those the pieces have taken over lists, its picture added as an entry of a package the
// pack copies (tools/hw_convert/geochunk.py), one part, one size, uncompressed. Loaded with the pieces (worldmodels.cpp).
struct PackTexture {
    uint32_t hash = 0;
    int slot = -1, package = -1, width = 0, height = 0;
};

const std::vector<PackPiece>& packs_pieces();   // the enabled packs' pieces, read once
const PackPiece* packs_piece(int slot);         // the piece loaded as that model, or null
const std::vector<int>& packs_texture_models(); // the map's models whose textures the pieces' materials use
const std::vector<PackTexture>& packs_textures();
void packs_install_files();   // from fh2mod_init: the track files the packs replace (set_file), or the game's own again

} // namespace el
