// EVENT OPTIONS: the event's creator's settings on the game's options page, locked (see evoptions.cpp).
#pragma once

#include <string>
#include <vector>

namespace el {

enum EvOpt { kEvOptClass, kEvOptDivision, kEvOptDrivatars, kEvOptWeather, kEvOptTod, kEvOptCount };

void evoptions_install();                              // hooks; after wait_for_code
// The rows' values to set and lock, as the page's indices (-1: the player's to choose; the division's is taken from
// `division`, its name, "" to leave it); nullptr: none locked. Taken the next time the page is built.
void evoptions_lock(const int values[kEvOptCount], const std::wstring& division = {});
struct EvDivision {
    int id;              // CarBuckets.Id
    std::wstring name;   // in the game's language
};
const std::vector<EvDivision>& evoptions_divisions();   // the game's thread; read once
void evoptions_frame();                                // the game's thread, each frame: locked rows shown as they are
std::string evoptions_dump();                          // (Trace=1) the page's rows

}  // namespace el
