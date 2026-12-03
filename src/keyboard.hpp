// Typing text in a menu: the Xbox's own keyboard (Azimuth's box), as the game opens it (see keyboard.cpp).
#pragma once

#include <string>

namespace el {

// done(user, typed, text): typed false for Cancel; on a thread of EventLab's, not the game's.
using KeyboardDoneFn = void (*)(void* user, bool typed, const char* text);
bool keyboard_open(const std::string& title, const std::string& description, const std::string& text, KeyboardDoneFn done, void* user = nullptr);
bool keyboard_is_open();

} // namespace el
