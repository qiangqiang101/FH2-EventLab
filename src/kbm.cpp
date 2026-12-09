// Keyboard and mouse on EventLab's own screens (include/eventlab_input.h). EventLab reads the controller with XInput
// (editor.cpp, route.cpp), which a keyboard mod's keys don't reach: FH2 Mouse & Keyboard gives them here instead, as
// it gives ANNA Drone Mode its keys. EventLab reads no keys itself (route.cpp: the user's choice), so without that mod
// its screens stay the pad's.
#include "kbm.hpp"

#include "eventlab.hpp"
#include "keyboard.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace el {
namespace {

constexpr DWORD kWantsMs = 1000;   // a screen's wants lapse this long after it last said them (it says 0 as it goes)

std::atomic<uint32_t> g_wants[2]{};
std::atomic<DWORD> g_wants_at[2]{};
std::atomic<void (*)(EventLabInput*)> g_fn{nullptr};

std::mutex g_mu;                  // the frame's poll (the editor's camera thread, or route mode's world thread)
EventLabInput g_in{};             // the last poll's
float g_yaw = 0, g_pitch = 0;     // its look, till taken
float g_wheel = 0;                // notches still to be pressed
bool g_pulsed = false;            // the last poll pressed one (a frame between, so each is a press)
uint16_t g_wheel_bits = 0;
KbmPointer g_ptr;                 // the mouse, this poll's
float g_last_x = -1, g_last_y = -1;
uint32_t g_mouse_was = 0;
uint16_t g_press_next = 0, g_press_bits = 0;   // kbm_press: asked for, and pressed this frame
bool g_press_gap = false;
DWORD g_press_at = 0;   // when it was asked for (one left from a screen gone isn't pressed on the next)

uint32_t wants() {
    if (keyboard_is_open()) return EVENTLAB_WANTS_TYPING;   // a name's being typed (keyboard.cpp): every key's the box's
    uint32_t w = 0;
    for (int i = 0; i < 2; ++i)
        // (signed: the time's made odd so it's never 0, which can put it a millisecond ahead)
        if (const DWORD at = g_wants_at[i].load(); at && static_cast<int32_t>(GetTickCount() - at) < static_cast<int32_t>(kWantsMs))
            w |= g_wants[i].load();
    // the Blueprint Builder over route mode's drive: the builder's keys, not the drive's
    return (w & EVENTLAB_WANTS_KEYS) ? w & ~EVENTLAB_WANTS_DRIVE : w;
}

void set_input(void (*fn)(EventLabInput*)) {
    g_fn = fn;
    logf("keyboard and mouse: %s", fn ? "FH2 Mouse & Keyboard gives EventLab's screens its keys and the mouse"
                                       : "FH2 Mouse & Keyboard stopped giving EventLab's screens its keys");
}

const EventLabInputApi kApi = {sizeof(EventLabInputApi), wants, set_input};

int16_t to_stick(float v) { return static_cast<int16_t>(std::clamp(v, -1.f, 1.f) * 32767.f); }
uint8_t to_trigger(float v) { return static_cast<uint8_t>(std::clamp(v, 0.f, 1.f) * 255.f); }

} // namespace

void kbm_wants(KbmFrom from, uint32_t flags) {
    const int i = from == KbmFrom::Editor ? 0 : 1;
    g_wants[i]    = flags;
    g_wants_at[i] = GetTickCount() | 1;
}

void kbm_poll(uint16_t wheel_up, uint16_t wheel_down, bool pointer) {
    EventLabInput in{};
    in.size     = sizeof in;
    in.cursor_x = in.cursor_y = -1;   // (a mod from before these: no cursor, its left button A)
    if (auto fn = g_fn.load(); fn && wants()) fn(&in);
    for (float* v : {&in.lt, &in.rt, &in.lx, &in.ly, &in.yaw, &in.pitch, &in.wheel, &in.cursor_x, &in.cursor_y})
        if (!std::isfinite(*v)) *v = 0;
    std::scoped_lock lk{g_mu};
    // the mouse: on a screen of its own (pointer) the cursor and the click are the screen's; elsewhere the left button
    // is A, as it was
    KbmPointer ptr;
    ptr.shown = in.cursor_x >= 0 && in.cursor_y >= 0 && in.cursor_x <= 1 && in.cursor_y <= 1;
    if (ptr.shown) {
        ptr.x     = in.cursor_x * 1920.f, ptr.y = in.cursor_y * 1080.f;
        ptr.moved = g_last_x >= 0 && std::fabs(ptr.x - g_last_x) + std::fabs(ptr.y - g_last_y) > 1.5f;
        g_last_x = ptr.x, g_last_y = ptr.y;
    } else {
        g_last_x = g_last_y = -1;
    }
    ptr.click   = (in.mouse & 1u) && !(g_mouse_was & 1u) && ptr.shown && pointer;
    g_mouse_was = in.mouse;
    if (!pointer && (in.mouse & 1u)) in.buttons |= 0x1000;
    g_ptr = ptr;
    // kbm_press's: a frame down, then a frame let go
    if (g_press_gap) {
        g_press_bits = 0, g_press_gap = false;
    } else if (g_press_next && GetTickCount() - g_press_at > 300) {
        g_press_next = 0;
    } else if (g_press_next) {
        g_press_bits = g_press_next, g_press_next = 0, g_press_gap = true;
    }
    g_in = in;
    g_yaw += in.yaw, g_pitch += in.pitch;
    // the wheel: a press a notch, with a frame let go between (the screens act on presses); a turn the other way
    // drops what's left of the last one
    if ((in.wheel > 0 && g_wheel < 0) || (in.wheel < 0 && g_wheel > 0)) g_wheel = 0;
    g_wheel = std::clamp(g_wheel + in.wheel, -8.f, 8.f);
    g_wheel_bits = 0;
    if (g_pulsed) {
        g_pulsed = false;
    } else if (g_wheel >= 1) {
        g_wheel -= 1, g_wheel_bits = wheel_up, g_pulsed = true;
    } else if (g_wheel <= -1) {
        g_wheel += 1, g_wheel_bits = wheel_down, g_pulsed = true;
    }
}

void kbm_add(uint16_t* buttons, uint8_t* lt, uint8_t* rt, int16_t* lx, int16_t* ly) {
    std::scoped_lock lk{g_mu};
    if (buttons) *buttons = static_cast<uint16_t>(*buttons | (g_in.buttons & 0xFFFF) | g_wheel_bits | g_press_bits);
    if (lt) *lt = std::max(*lt, to_trigger(g_in.lt));
    if (rt) *rt = std::max(*rt, to_trigger(g_in.rt));
    const int16_t x = to_stick(g_in.lx), y = to_stick(g_in.ly);
    if (lx && std::abs(x) > std::abs(*lx)) *lx = x;
    if (ly && std::abs(y) > std::abs(*ly)) *ly = y;
}

void kbm_look(float* yaw, float* pitch) {
    std::scoped_lock lk{g_mu};
    *yaw = g_yaw, *pitch = g_pitch;
    g_yaw = g_pitch = 0;
}

KbmPointer kbm_pointer() {
    std::scoped_lock lk{g_mu};
    return g_ptr;
}

void kbm_press(uint16_t bits) {
    std::scoped_lock lk{g_mu};
    g_press_next |= bits;
    g_press_at = GetTickCount();
}

void kbm_install() { g_api->publish_interface(g_mod, EVENTLAB_INPUT_INTERFACE, 1, &kApi); }

} // namespace el
