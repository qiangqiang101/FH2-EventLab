// The race intro's opening shot at EventLab's start line (see intro.cpp).
#pragma once

#include <string>

namespace el {

void intro_init(const int* routes, int count);                   // from gamerace_init: the route-specific intro for those route ids
std::string media_zip_file(const char* zip, const char* name);   // a file from the game's media\<zip> ("" if not there)

} // namespace el
