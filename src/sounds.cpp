#include "sounds.hpp"

#include "eventlab.hpp"
#include "game.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace el {
namespace {

// As fh2-mod-platform's ui_sounds.cpp / settings.cpp (play_sound_at): an MSVC std::string of the sound's FMOD name,
// made with the game's assign, handed by value to the AudioManagerDeferred's vtable +0x08, which takes and frees it.
constexpr uintptr_t kPlayer    = 0x365A298;   // the AudioManagerDeferred (pointer)
constexpr uintptr_t kPlayerVt  = 0x2E6AE88;   // its vtable
constexpr uintptr_t kPlay      = 0xF71C50;    // its vtable +0x08
constexpr uintptr_t kAssign    = 0x22C300;    // std::string::assign(this, const char*, size_t)
const uint8_t kPlayBytes[]     = {0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x60};
const uint8_t kAssignBytes[]   = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x49, 0x8B, 0xF8};

// The names are the game's (in its exe), the menus' own: the pause menu's scroll, tab change, select and sub-menu
// open, and the pop-up menus' back (what the platform's BACK plays).
const char* name_of(Sound s) {
    switch (s) {
        case Sound::Scroll: return "/Master/UI/PauseMenu/HZ2_SFX_UI_PauseMenu_Scroll_01";
        case Sound::Tab: return "/Master/UI/PauseMenu/HZ2_SFX_UI_PauseMenu_ChangeTab_01";
        case Sound::Select: return "/Master/UI/PauseMenu/HZ2_SFX_UI_PauseMenu_Select_01";
        case Sound::Back: return "/Master/UI/PopUpMenu/HZ2_SFX_HUD_PopUpMenu_Back_01";
        case Sound::Open: return "/Master/UI/PauseMenu/HZ2_SFX_UI_PauseMenu_SubMenuOpen_01";
        case Sound::Move: return "/Master/UI/PopUpMenu/HZ2_SFX_HUD_PopUpMenu_Move_01";   // the game's pop-up menus' row move
        case Sound::PopUpOpen: return "/Master/UI/PopUpMenu/HZ2_SFX_HUD_PopUpMenu_Open_01";
    }
    return nullptr;
}

struct GameString {   // MSVC std::string
    char buf[16];
    uint64_t size, cap;
};

int g_code = 0;   // 0 not checked, 1 as expected, -1 not (or a sound faulted): no sounds this session

bool code_ok() {
    if (g_code) return g_code > 0;
    if (!g_base) return false;
    uint8_t got[sizeof kAssignBytes] = {};
    uintptr_t slot                   = 0;
    const bool ok = copy_safe(got, reinterpret_cast<const void*>(g_base + kPlay), sizeof kPlayBytes) && !std::memcmp(got, kPlayBytes, sizeof kPlayBytes) &&
                    copy_safe(got, reinterpret_cast<const void*>(g_base + kAssign), sizeof kAssignBytes) && !std::memcmp(got, kAssignBytes, sizeof kAssignBytes) &&
                    peek(reinterpret_cast<const void*>(g_base + kPlayerVt), 8, &slot) && slot == g_base + kPlay;
    g_code = ok ? 1 : -1;
    logf("sounds: the game's sound player %s", ok ? "is as expected" : "isn't as expected; EventLab's menus play no sounds this session");
    return ok;
}

const char* g_name = nullptr;
void play_now(void*) {
    void* player = *reinterpret_cast<void**>(g_base + kPlayer);
    if (!player || *reinterpret_cast<uintptr_t*>(player) != g_base + kPlayerVt) return;
    GameString str{};
    str.cap = 15;
    reinterpret_cast<void (*)(GameString*, const char*, std::size_t)>(g_base + kAssign)(&str, g_name, std::strlen(g_name));
    void** vt = *reinterpret_cast<void***>(player);
    reinterpret_cast<void (*)(void*, GameString*)>(vt[1])(player, &str);
}

std::atomic<DWORD> g_ui_thread{0};
std::atomic<uint32_t> g_waiting{0};   // sounds asked for from another thread: bit = Sound

void play_here(Sound s) {
    if (!code_ok()) return;
    g_name = name_of(s);
    if (!g_name) return;
    if (!call_guarded(&play_now, nullptr)) {
        g_code = -1;
        logf("sounds: a sound faulted in the game's code; EventLab's menus play no more sounds this session");
    }
}

} // namespace

void play_sound(Sound s) {
    if (GetCurrentThreadId() == g_ui_thread.load()) play_here(s);
    else g_waiting.fetch_or(1u << static_cast<int>(s));
}

void sounds_frame() {
    g_ui_thread = GetCurrentThreadId();
    const uint32_t w = g_waiting.exchange(0);
    for (int i = 0; i < 32; ++i)
        if (w & (1u << i)) play_here(static_cast<Sound>(i));
}

} // namespace el
