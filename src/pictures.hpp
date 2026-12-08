// Pictures of layouts and prefabs, in the hub (see pictures.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace el {

std::vector<uint8_t> swatchbin_rgba(int w, int h, const uint8_t* rgba); // a UI texture file: w, h multiples of 8; rgba row by row
void pictures_init();                                                    // from fh2mod_init: the slots, with the pictures there are
void pictures_take(const char* kind, const std::string& name, unsigned long delay_ms = 0, bool whole = false); // "layouts" / "prefabs": the view, now (a thread)
void pictures_put(const char* kind, const std::string& name, const uint8_t* rgba); // 512 x 256 R G B A
constexpr int kPictureW = 512, kPictureH = 256;
void pictures_rename(const char* kind, const std::string& from, const std::string& to); // its file was renamed
std::string pictures_for(const char* kind, const std::string& name);
bool swatchbin_to_rgba(const std::vector<uint8_t>& file, std::vector<uint8_t>* rgba); // a kPictureW x kPictureH picture's file back to R G B A
void pictures_community_init();                                   // the grey "none" (from pictures_init)
void pictures_community_put(int set, int i, const uint8_t* rgba);   // the community tabs' picture i of a set (512 x 256 R G B A; null: grey)
std::string pictures_community_xaml(int set, int i);               // its XAML path (set or i < 0: the grey none)
bool pictures_prefab_cell(const std::string& name, std::string* sheet, int* col, int* row); // its photo on the prefabs' sheet (library tiles)     // its picture's XAML path, or "" for none

} // namespace el
