// The game's own menu sounds for EventLab's menus over the driving view (the object menu, Blueprint Builder's
// screens). The platform's play_ui_sound has eleven, with no scroll or tab-change sound; these are played the way it
// plays them (sounds.cpp), from EventLab's camera-update code, which runs on the game's UI thread (the thread the
// platform's page callbacks play theirs on: the sound player has no lock).
#pragma once

namespace el {

enum class Sound { Scroll, Tab, Select, Back, Open, Move, PopUpOpen };

// Plays it: at once on the game's UI thread (the camera update's: the editor's frame), else at its next camera
// update (route mode's menus run from the world update). Does nothing if the game's sound code isn't as expected.
void play_sound(Sound s);
// Each camera update, from the editor's frame (on or off): marks the UI thread, plays what's waiting.
void sounds_frame();

} // namespace el
