#include "game.hpp"

#include <windows.h>

namespace el {

uintptr_t g_base = 0;

namespace {
__declspec(noinline) void copy_raw(void* dst, const void* src, std::size_t n) {
    auto d = static_cast<volatile unsigned char*>(dst);
    auto s = static_cast<const volatile unsigned char*>(src);
    for (std::size_t i = 0; i < n; ++i) d[i] = s[i];
}
} // namespace

__declspec(noinline) bool copy_safe(void* dst, const void* src, std::size_t n) {
    if (reinterpret_cast<uintptr_t>(src) < 0x10000 || reinterpret_cast<uintptr_t>(dst) < 0x10000) return false;
    __try {
        copy_raw(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) bool call_guarded(void (*fn)(void*), void* arg) {
    __try {
        fn(arg);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace el
