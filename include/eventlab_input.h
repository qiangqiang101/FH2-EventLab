/*
 * eventlab_input.h -- EventLab's input interface, for a keyboard and mouse mod (FH2 Mouse & Keyboard).
 *
 * EventLab's own screens (the Blueprint Builder, the route creator, the event page, their menus) read the
 * controller with XInput, so a mod's keys pressing the game's pad buttons don't reach them. This interface lets
 * such a mod give them its keys and the mouse instead:
 *
 *   const EventLabInputApi* el = (const EventLabInputApi*)api->get_interface(EVENTLAB_INPUT_INTERFACE, 1);
 *   if (el && el->size >= sizeof(EventLabInputApi)) el->set_input(my_input);
 *
 * Each frame one of EventLab's screens is up, EventLab calls `my_input` once (on its camera or world thread) and adds
 * what it gives to the pad's. `wants` says, any time, what's up now: while it has EVENTLAB_WANTS_KEYS the mod's keys
 * and clicks should be EventLab's and not the game's, while it has EVENTLAB_WANTS_DRIVE the game keeps the driving keys
 * and only X, Y, View and Menu are EventLab's (the Pause key giving Menu: the game's pause menu isn't wanted then), and
 * while it has EVENTLAB_WANTS_TYPING the keys are typing a name and should do nothing at all.
 * EventLab's own menus (a dialog's rows, MORE OPTIONS, the event page, the library's tabs and tiles) take the mouse
 * themselves: the cursor's place (cursor_x, cursor_y) and the buttons (mouse). Given those, the left button isn't A in
 * `buttons`: EventLab works out what's under the cursor (a row: chosen, a click: taken; a tab: switched to; nothing:
 * nothing), and makes it A itself where nothing on its screen is the mouse's (the Blueprint Builder's free camera).
 * Look up the interface after wait_for_mods. Members are only ever added at the end (size grows).
 */
#ifndef EVENTLAB_INPUT_H
#define EVENTLAB_INPUT_H

#include <stdint.h>

#define EVENTLAB_INPUT_INTERFACE "EventLab.Input"

/* wants() */
#define EVENTLAB_WANTS_KEYS  0x1u /* one of EventLab's screens or menus: the keys and clicks are its own */
#define EVENTLAB_WANTS_LOOK  0x2u /* and the mouse looks round (held in the middle of the window, its moves given) */
#define EVENTLAB_WANTS_DRIVE 0x4u /* the route creator: the car drives; X, Y, View and Menu (the Pause key too) are EventLab's */
#define EVENTLAB_WANTS_TYPING 0x8u /* EventLab's text box (Azimuth's keyboard) is up: the keys type into it, so none should
                                      do anything else, in the game or EventLab (alone: no other flag with it) */

typedef struct EventLabInput {
    uint32_t size;      /* sizeof(EventLabInput) as EventLab has it: fill only what fits */
    uint32_t buttons;   /* XInput's button bits held: A 0x1000, B 0x2000, X 0x4000, Y 0x8000, LB 0x100, RB 0x200, Menu 0x10,
                           View 0x20, L3 0x40, R3 0x80, d-pad up 0x1, down 0x2, left 0x4, right 0x8 */
    float lt, rt;       /* the triggers, 0..1 */
    float lx, ly;       /* the left stick, -1..1: + right, + forward */
    float yaw, pitch;   /* how far to look round since the last call, radians: + right, + up */
    float wheel;        /* the wheel's notches since the last call: + away from you */
    /* (EventLab 2026-12: check size before filling these) */
    float cursor_x, cursor_y; /* the cursor in the game window's client area, 0..1 across and down; -1 while it isn't
                                 shown (the mouse looking round, or none) */
    uint32_t mouse;     /* the mouse's buttons held: 1 left, 2 right, 4 back, 8 forward. Filled: the left one isn't A
                           in `buttons` (EventLab clicks what's under the cursor); the others stay as they are there */
} EventLabInput;

typedef struct EventLabInputApi {
    uint32_t size;
    uint32_t (*wants)(void);                         /* EVENTLAB_WANTS_*, 0 while none of EventLab's screens is up */
    void (*set_input)(void (*fn)(EventLabInput* in)); /* the mod's input, asked once a frame; NULL to stop */
} EventLabInputApi;

#endif /* EVENTLAB_INPUT_H */
