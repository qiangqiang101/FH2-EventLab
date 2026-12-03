// Diagnostics: where the game was when it froze or faulted, for the log.
//
// - The freeze watch: the world update beats every frame. If it stops for 3 s while armed, the game's thread is
//   stuck: it's suspended for a moment, and where it is (and the game code on its stack) goes to the log, three
//   times a second apart. Pausing stops the beat too, so it's only armed for a while after EventLab changes the world.
// - The fault watch: an access violation in the game's code while armed is logged with the same detail. Another mod
//   (FH2 Mod Platform for .NET) can end the process before the platform's crash report is written, so this is
//   sometimes the only record. It only looks; the fault goes on to whoever handles it.
#include "diag.hpp"

#include "eventlab.hpp"
#include "game.hpp"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

namespace el {
namespace {

std::atomic<DWORD> g_beat{0}, g_game_thread{0}, g_armed_until{0};
std::atomic<int> g_faults_logged{0};
void (*g_fault_extra)() = nullptr;
bool (*g_in_menu)()      = nullptr;   // a menu in front: the world update stops then, and that isn't a freeze

void describe(uintptr_t a, char* out, size_t n) {
    if (a >= g_base && a < g_base + kGameImageSize) {
        std::snprintf(out, n, "game+0x%llX", static_cast<unsigned long long>(a - g_base));
        return;
    }
    HMODULE m = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(a), &m) &&
        m) {
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* s = std::strrchr(path, '\\');
        std::snprintf(out, n, "%s+0x%llX", s ? s + 1 : path, static_cast<unsigned long long>(a - reinterpret_cast<uintptr_t>(m)));
        return;
    }
    std::snprintf(out, n, "%p", reinterpret_cast<void*>(a));
}

// Up to n entries of a stack from rsp, 8 at a time, stopping at the stack's top (one big read fails there).
size_t read_stack(uintptr_t* out, size_t n, uintptr_t rsp) {
    size_t got = 0;
    while (got < n && copy_safe(out + got, reinterpret_cast<void*>(rsp + got * 8), 64)) got += 8;
    return got;
}

// "<what> game+0x... < game+0x... < ...": where code is, and the code addresses on its stack (return addresses,
// mostly; a few may be stale), newest first.
void log_where(const char* what, uintptr_t rip, const uintptr_t* stack, size_t n) {
    std::string line;
    char buf[96];
    describe(rip, buf, sizeof buf);
    line = buf;
    int shown = 0;
    for (size_t i = 0; i < n && shown < 24; ++i) {
        const uintptr_t v = stack[i];
        if (v < 0x10000) continue;
        HMODULE m = nullptr;
        const bool in_game = v >= g_base && v < g_base + kGameImageSize;
        if (!in_game && !(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                             reinterpret_cast<LPCSTR>(v), &m) && m))
            continue;
        describe(v, buf, sizeof buf);
        line += " < ";
        line += buf;
        ++shown;
    }
    logf("%s %s", what, line.c_str());
}

void sample_stuck_thread(DWORD tid, int n) {
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (!th) return;
    if (SuspendThread(th) == static_cast<DWORD>(-1)) {
        CloseHandle(th);
        return;
    }
    CONTEXT c{};
    c.ContextFlags = CONTEXT_FULL;
    const bool ok  = GetThreadContext(th, &c) != 0;
    uintptr_t stack[512] = {};
    const size_t got = ok ? read_stack(stack, 512, c.Rsp) : 0;
    ResumeThread(th); // before anything that could wait on a lock the game's thread holds
    CloseHandle(th);
    if (!ok) return;
    char what[64];
    std::snprintf(what, sizeof what, "FROZEN (sample %d): the game's thread is at", n);
    log_where(what, c.Rip, stack, got);
}

DWORD WINAPI freeze_watch(LPVOID) {
    int samples = 0;
    for (;;) {
        Sleep(500);
        const DWORD now = GetTickCount(), beat = g_beat.load(), tid = g_game_thread.load();
        if (!tid || static_cast<int32_t>(g_armed_until.load() - now) < 0) {
            samples = 0;
            continue;
        }
        if (now - beat < 3000 || (g_in_menu && g_in_menu())) {
            if (samples) logf("the game's thread is running again");
            samples = 0;
            continue;
        }
        if (samples < 3 && (samples == 0 || now - beat >= 3000u + 1000u * samples)) sample_stuck_thread(tid, ++samples);
    }
}

LONG CALLBACK fault_watch(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD* r = e->ExceptionRecord;
    const uintptr_t at        = reinterpret_cast<uintptr_t>(r->ExceptionAddress);
    if (r->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || at < g_base || at >= g_base + kGameImageSize) return EXCEPTION_CONTINUE_SEARCH;
    // game+0x13B39A0 writes to fresh pages and faults now and then as the game expects (it carries on): not ours
    if (at == g_base + 0x13B39A0) return EXCEPTION_CONTINUE_SEARCH;
    if (static_cast<int32_t>(g_armed_until.load() - GetTickCount()) < 0 || g_faults_logged.fetch_add(1) >= 5)
        return EXCEPTION_CONTINUE_SEARCH;
    const CONTEXT* c = e->ContextRecord;
    char what[200];
    std::snprintf(what, sizeof what, "FAULT in game code (%s 0x%llX; rax %llX rbx %llX rcx %llX rdx %llX rdi %llX rsi %llX) at",
                  r->ExceptionInformation[0] == 1 ? "writing" : r->ExceptionInformation[0] == 8 ? "running" : "reading",
                  static_cast<unsigned long long>(r->ExceptionInformation[1]), static_cast<unsigned long long>(c->Rax),
                  static_cast<unsigned long long>(c->Rbx), static_cast<unsigned long long>(c->Rcx), static_cast<unsigned long long>(c->Rdx),
                  static_cast<unsigned long long>(c->Rdi), static_cast<unsigned long long>(c->Rsi));
    uintptr_t stack[512] = {};
    const size_t got = read_stack(stack, 512, c->Rsp);
    log_where(what, at, stack, got);
    if (g_fault_extra) g_fault_extra();
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

void diag_install(void (*on_fault)(), bool (*in_menu)()) {
    g_fault_extra = on_fault;
    g_in_menu     = in_menu;
    if (HANDLE t = CreateThread(nullptr, 0, freeze_watch, nullptr, 0, nullptr)) CloseHandle(t);
    AddVectoredExceptionHandler(1, fault_watch);
}

void diag_beat() {
    g_beat.store(GetTickCount(), std::memory_order_relaxed);
    g_game_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
}

void diag_arm(uint32_t ms) {
    const DWORD until = GetTickCount() + ms;
    if (static_cast<int32_t>(until - g_armed_until.load()) > 0) g_armed_until = until;
    g_faults_logged = 0;
}

uint32_t diag_ms_since_beat() {
    const DWORD b = g_beat.load();
    return b ? GetTickCount() - b : 0xFFFFFFFFu;
}

} // namespace el
