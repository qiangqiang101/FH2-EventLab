// Game memory access and the game's addresses EventLab uses (24 Nov 2015 build, RVAs from the game's base).
#pragma once

#include <cstddef>
#include <cstdint>

namespace el {

extern uintptr_t g_base;

// Every read and write of game memory goes through these. With llvm-mingw, __try only catches a fault raised in a
// function it calls, never in its own body, so the copy is a separate noinline function (see game.cpp).
bool copy_safe(void* dst, const void* src, std::size_t n);

template <class T> bool peek(const void* base, std::ptrdiff_t off, T* out) {
    return base && copy_safe(out, static_cast<const char*>(base) + off, sizeof(T));
}
template <class T> T peek_or(const void* base, std::ptrdiff_t off, T fallback) {
    T v{};
    return peek(base, off, &v) ? v : fallback;
}
template <class T> bool poke(void* base, std::ptrdiff_t off, const T& v) {
    return base && copy_safe(static_cast<char*>(base) + off, &v, sizeof(T));
}

// Runs fn(arg) and returns false if it faulted (a game call that hit freed memory, say).
bool call_guarded(void (*fn)(void*), void* arg);

constexpr uintptr_t kGameImageSize = 0x3A18000; // the exe as mapped

namespace rva {
// CWorldCollObjMan (the world's collidable objects; WreckingBall)
constexpr uintptr_t kWorldUpdate   = 0x0384C00; // void(mgr, float, float): each frame, on the game's thread
constexpr uintptr_t kSpawnObject   = 0x0369690; // int(mgr, u8 flag, u32 id, int slot, vec4* pos, float rot[12], int, key*)
constexpr uintptr_t kRecycleSlot   = 0x037A7D0; // int(mgr)
constexpr uintptr_t kBindModel     = 0x0377340; // void(mgr, int slot, obj, int model, const float m[16])
constexpr uintptr_t kAddPhysics    = 0x0369E80; // void(mgr, obj)
constexpr uintptr_t kDefLookup     = 0x12CC010; // def*(table, u32 id)
constexpr uintptr_t kDefModel      = 0x12CD300; // int(table, u32 id)
constexpr uintptr_t kNameHash      = 0x126E020; // u32(const char*, bool caseless, u32 seed=0x1505)
constexpr uintptr_t kDefVtable     = 0x2EB5BD8; // CCollObjPhysicsDefinition
constexpr uintptr_t kDefaultKeyB   = 0x2C6881C; // the int at +0xCC of a placed object's default key
constexpr uintptr_t kMakeDynamic   = 0x0368C60; // void(mgr, obj): a standing object that's been hit starts moving
constexpr uintptr_t kMovingBody    = 0x0377120; // void(obj, int slot, pres** (consumes a reference), def*, int model)
constexpr uintptr_t kPlayerManager = 0x34ABA60; // global
constexpr uintptr_t kLocalPlayer   = 0x021E0C0; // Player*(playerManager, 0)
constexpr uintptr_t kPlayerCar     = 0x02DA060; // void(player, Car** out): a reference, given back via the car's vtable +0x18
} // namespace rva

namespace off {
// CWorldCollObjMan
constexpr std::ptrdiff_t kMgrPresentation = 0x10;
constexpr std::ptrdiff_t kMgrSlots        = 0x290; // std::vector<CWorldCollObj*>
constexpr std::ptrdiff_t kMgrDefTable     = 0x4C8;
constexpr std::ptrdiff_t kMgrPlayerPos    = 0x4F0; // float3, the player's car
constexpr std::ptrdiff_t kMgrFreeSlots    = 0x508; // set head; node+0x1C is a free slot
// CWorldCollObj
constexpr std::ptrdiff_t kObjBody     = 0x08;
constexpr std::ptrdiff_t kObjMgr      = 0x40;
constexpr std::ptrdiff_t kObjPos      = 0xA0;
constexpr std::ptrdiff_t kObjBrokeX   = 0xB0;
constexpr std::ptrdiff_t kObjBrokeZ   = 0xB4;
constexpr std::ptrdiff_t kObjKey      = 0xC8; // 16 bytes
constexpr std::ptrdiff_t kObjFade     = 0x120; // u16 half float
constexpr std::ptrdiff_t kObjDefId    = 0x124;
constexpr std::ptrdiff_t kObjSlot     = 0x128;
constexpr std::ptrdiff_t kObjState    = 0x148; // 0 standing, 5 loose
// CCollObjPhysicsDefinition
constexpr std::ptrdiff_t kDefPieces   = 0x94;
constexpr std::ptrdiff_t kDefRadius   = 0x98;
constexpr std::ptrdiff_t kDefMass     = 0x9C;
constexpr std::ptrdiff_t kDefModel    = 0xA8;
constexpr std::ptrdiff_t kDefBreak    = 0xB0;
constexpr std::ptrdiff_t kDefNameHash = 0xC4;
} // namespace off

} // namespace el
