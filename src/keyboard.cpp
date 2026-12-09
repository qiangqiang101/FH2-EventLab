// Typing text in a menu: the Xbox's own keyboard, as the game asks for it ("Enter text" rows: a design's name, the
// livery search's creator), which Azimuth shows as its own box (a title, a line under it, the text, Enter Done / Esc
// Cancel).
//
// The game: Windows.Xbox.UI.SystemUI's statics (IID {1A0DD80E-3F9D-4CFA-8E50-0E2EBD1AA72F}, from the factory helper
// 0xEDA14C(class name, IID*, out)), vtable +0x58: ShowVirtualKeyboardAsync(defaultText, title, description, inputScope
// 0) -> IAsyncOperation<HSTRING> (its wrapper 0xED23A0, VirtualKeyboardPopup vf145). It polls the operation each frame
// (vf153 0xEC7670): IAsyncInfo {00000036-0000-0000-C000-000000000046} get_Status (+0x38): 0 started, 1 completed
// (GetResults, the operation's +0x40, gives the text), 2 cancelled, 3 error. The HSTRINGs are made and read with the
// game's own combase imports (its import table), so they go where the game's do under Azimuth.
#include "keyboard.hpp"

#include "eventlab.hpp"
#include "game.hpp"

#include <windows.h>

#include <atomic>
#include <string>

namespace el {
namespace {

using HSTR = void*;
using CreateStringFn = HRESULT(WINAPI*)(const wchar_t*, UINT32, HSTR*);
using DeleteStringFn = HRESULT(WINAPI*)(HSTR);
using RawBufferFn    = const wchar_t*(WINAPI*)(HSTR, UINT32*);
using FactoryFn      = HRESULT (*)(const wchar_t*, const GUID*, void**);

constexpr uintptr_t kImpCreateString = 0x1DD0EB8, kImpDeleteString = 0x1DD0EC0, kImpRawBuffer = 0x1DD0ED8;
constexpr uintptr_t kFactoryHelper   = 0xEDA14C;
const GUID kSystemUIStatics = {0x1A0DD80E, 0x3F9D, 0x4CFA, {0x8E, 0x50, 0x0E, 0x2E, 0xBD, 0x1A, 0xA7, 0x2F}};
const GUID kAsyncInfo       = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

std::atomic<bool> g_open{false};

template <class F> F imp(uintptr_t at) { return reinterpret_cast<F>(peek_or<void*>(reinterpret_cast<void*>(g_base + at), 0, nullptr)); }

std::wstring wide(const std::string& s) {
    std::wstring w(s.size() + 1, L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()));
    w.resize(n > 0 ? n - 1 : 0);
    return w;
}
std::string narrow(const wchar_t* w, UINT32 n) {
    std::string s(static_cast<size_t>(n) * 4 + 1, '\0');
    const int k = WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(n), s.data(), static_cast<int>(s.size()), nullptr, nullptr);
    s.resize(k > 0 ? k : 0);
    return s;
}

struct Ask {
    std::string title, description, text;
    KeyboardDoneFn done;
    void* user;
};

// call a COM method by vtable slot
template <class R, class... A> R vcall(void* obj, int slot, A... a) {
    return reinterpret_cast<R (*)(void*, A...)>((*reinterpret_cast<void***>(obj))[slot])(obj, a...);
}

struct Run {
    Ask* a;
    bool ok = false, typed = false;
    std::string result;
};
void run(void* p) {
    Run& r              = *static_cast<Run*>(p);
    auto create         = imp<CreateStringFn>(kImpCreateString);
    auto del            = imp<DeleteStringFn>(kImpDeleteString);
    auto raw            = imp<RawBufferFn>(kImpRawBuffer);
    if (!create || !del || !raw) return logf("keyboard: the game's string functions aren't there");
    void* factory = nullptr;
    const HRESULT fh = reinterpret_cast<FactoryFn>(g_base + kFactoryHelper)(L"Windows.Xbox.UI.SystemUI", &kSystemUIStatics, &factory);
    if (fh < 0 || !factory) return logf("keyboard: no SystemUI (0x%08lX)", static_cast<unsigned long>(fh));
    const std::wstring t = wide(r.a->title), d = wide(r.a->description), v = wide(r.a->text);
    HSTR ht = nullptr, hd = nullptr, hv = nullptr;
    create(v.c_str(), static_cast<UINT32>(v.size()), &hv);
    create(t.c_str(), static_cast<UINT32>(t.size()), &ht);
    create(d.c_str(), static_cast<UINT32>(d.size()), &hd);
    void* op         = nullptr;
    const HRESULT hr = vcall<HRESULT>(factory, 11, hv, ht, hd, static_cast<UINT32>(0), &op);
    vcall<ULONG>(factory, 2);   // Release
    del(hv), del(ht), del(hd);
    if (hr < 0 || !op) return logf("keyboard: ShowVirtualKeyboardAsync failed (0x%08lX)", static_cast<unsigned long>(hr));
    void* info = nullptr;
    vcall<HRESULT>(op, 0, &kAsyncInfo, &info);
    int status = 3;
    for (int i = 0; info && i < 20 * 60 * 30; ++i) {   // half an hour at most
        status = 0;
        if (vcall<HRESULT>(info, 7, &status) < 0) status = 3;   // get_Status
        if (status != 0) break;
        Sleep(50);
    }
    if (status == 1) {
        HSTR out = nullptr;
        if (vcall<HRESULT>(op, 8, &out) >= 0) {   // GetResults
            UINT32 n             = 0;
            const wchar_t* chars = out ? raw(out, &n) : nullptr;
            r.result             = chars ? narrow(chars, n) : std::string();
            if (out) del(out);
            r.ok = true;
        }
    }
    if (info) vcall<ULONG>(info, 2);
    vcall<ULONG>(op, 2);
    tracef("keyboard: %s", r.ok ? ("typed \"" + r.result + "\"").c_str() : status == 2 ? "cancelled" : "no text (error)");
}

DWORD WINAPI ask_thread(LPVOID p) {
    Ask* a = static_cast<Ask*>(p);
    Run r{a};
    if (!call_guarded(run, &r)) logf("keyboard: it faulted");
    g_open = false;
    if (a->done) a->done(a->user, r.ok, r.result.c_str());
    delete a;
    return 0;
}

} // namespace

bool keyboard_open(const std::string& title, const std::string& description, const std::string& text, KeyboardDoneFn done, void* user) {
    if (g_open.exchange(true)) return false;
    CreateThread(nullptr, 0, ask_thread, new Ask{title, description, text, done, user}, 0, nullptr);
    return true;
}

bool keyboard_is_open() { return g_open.load(); }

} // namespace el
