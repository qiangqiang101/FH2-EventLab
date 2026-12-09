#pragma once
// Keyboard and mouse on EventLab's own screens, from FH2 Mouse & Keyboard (include/eventlab_input.h): EventLab
// publishes the interface, says what its screen wants, and adds the mod's input to the pad's.
#include <cstdint>

#include "../include/eventlab_input.h"

namespace el {

// What a screen wants (EVENTLAB_WANTS_*), each frame it's up, and 0 when it goes: the editor's and route mode's
// apart (both run, on two threads), the mod given both together. A screen's lapses on its own a while after it last
// said it (a safety net, should one stop without saying so).
enum class KbmFrom { Editor, Route };
void kbm_wants(KbmFrom from, uint32_t flags);

// Once a frame, by the screen that's up: asks the mod for its input. Its wheel comes as presses of `wheel_up` /
// `wheel_down` (pad bits, one a notch, a frame apart). Then kbm_add gives the frame's buttons, triggers and stick to
// every reading of the pad that frame, and kbm_look the look (once).
// `pointer`: the screen takes the mouse itself (kbm_pointer: hover, click); else the left button is A.
void kbm_poll(uint16_t wheel_up, uint16_t wheel_down, bool pointer = false);
// Adds the polled input to a pad's reading (sticks in XInput's units, only when further than the pad's own).
void kbm_add(uint16_t* buttons, uint8_t* lt, uint8_t* rt, int16_t* lx, int16_t* ly);
// The polled look (radians, + right / up), then 0 till the next poll.
void kbm_look(float* yaw, float* pitch);

// The mouse this frame (after kbm_poll, on a screen that takes it): the cursor in the canvas's 1920 x 1080, whether it
// moved since the last poll (a row comes under it: chosen), and the left button newly down.
struct KbmPointer {
    bool shown = false;
    float x = 0, y = 0;
    bool moved = false, click = false;
};
KbmPointer kbm_pointer();
// Buttons (pad bits) pressed for one frame from the next poll, a frame let go after (a click's A, a tab's LB / RB).
void kbm_press(uint16_t bits);

// Publishes the interface (from fh2mod_init).
void kbm_install();

} // namespace el
