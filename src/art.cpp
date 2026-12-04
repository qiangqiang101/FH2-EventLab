// EventLab's own tile pictures: the EVENTLAB tile on the pause menu's COMMUNITY tab and the hub's MY EVENTS tile.
// They're PNGs carried in EventLab.dll (art.rc; made square by tools/make_art.py, so a square tile shows them as they
// are), decoded with Windows' own image decoder (WIC) as EventLab starts, written as the game's UI textures
// (swatchbin_rgba, pictures.cpp) into its override folder, ui\textures\Anthem\EventLab\<name>.swatchbin, which XAML
// names /ForzaUI;component/Textures/Anthem/EventLab/<name>.png. As the picture slots, before any page is read.
#include "art.hpp"

#include "eventlab.hpp"
#include "layout.hpp"
#include "pictures.hpp"

#include <windows.h>
#include <wincodec.h>

#include <cstdio>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace el {
namespace {

struct Art {
    int id;
    const char* name;
};
const Art kArt[] = {{kArtTileEventLab, "tile_eventlab"}, {kArtTileMyEvents, "tile_myevents"}};
bool g_have[sizeof kArt / sizeof kArt[0]] = {};

HMODULE this_module() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&this_module), &m);
    return m;
}

// A PNG resource as R G B A, w x h; false (and why in the log) if it can't be read.
// A PNG (or any image WIC reads) as R G B A, w x h; its size has to be a multiple of 8.
bool decode_bytes(const BYTE* data, DWORD size, std::vector<uint8_t>* rgba, UINT* w, UINT* h) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);   // S_FALSE / RPC_E_CHANGED_MODE: COM's there already
    IWICImagingFactory* f   = nullptr;
    IWICStream* s           = nullptr;
    IWICBitmapDecoder* d    = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* c  = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromMemory(const_cast<BYTE*>(data), size)) &&
              SUCCEEDED(f->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) &&
              SUCCEEDED(f->CreateFormatConverter(&c)) &&
              SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(c->GetSize(w, h)) && *w % 8 == 0 && *h % 8 == 0;
    if (ok) {
        rgba->resize(static_cast<size_t>(*w) * *h * 4);
        ok = SUCCEEDED(c->CopyPixels(nullptr, *w * 4, static_cast<UINT>(rgba->size()), rgba->data()));
    }
    for (IUnknown* u : {static_cast<IUnknown*>(c), static_cast<IUnknown*>(fr), static_cast<IUnknown*>(d), static_cast<IUnknown*>(s),
                        static_cast<IUnknown*>(f)})
        if (u) u->Release();
    if (co == S_OK || co == S_FALSE) CoUninitialize();
    return ok;
}
bool decode(int id, std::vector<uint8_t>* rgba, UINT* w, UINT* h) {
    HMODULE m = this_module();
    HRSRC r   = m ? FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */) : nullptr;
    HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    const auto* data = g ? static_cast<const BYTE*>(LockResource(g)) : nullptr;
    const DWORD size = r ? SizeofResource(m, r) : 0;
    if (!data || !size) {
        logf("art: picture %d isn't in EventLab.dll", id);
        return false;
    }
    const bool ok = decode_bytes(data, size, rgba, w, h);
    if (!ok) logf("art: picture %d couldn't be decoded (its size must be a multiple of 8)", id);
    return ok;
}

// ---- the props' pictures --------------------------------------------------------------------------------------
// fh2-mods\EventLab\props\<prop>.png (tools/prop_pictures: each prop rendered from the game's own model and
// textures, read with ForzaTech Studio's libraries), written as textures under ui\textures\Anthem\EventLab\props,
// which the Blueprint Builder library's tiles show (art_prop_picture). On a thread of its own as EventLab starts;
// the library asks for a picture only once it's open, long after.
std::mutex g_props_mu;
std::set<std::string> g_props;   // lower-case names with a picture written
DWORD WINAPI props_thread(LPVOID) {
    const std::string dir = eventlab_folder("props");
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dir + "\\*.png").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        logf("art: no prop pictures (%s\\*.png)", dir.c_str());
        return 0;
    }
    int n = 0, bad = 0;
    do {
        std::string name = fd.cFileName;
        name.resize(name.size() - 4);
        std::vector<uint8_t> png;
        if (FILE* f = std::fopen((dir + "\\" + fd.cFileName).c_str(), "rb")) {
            std::fseek(f, 0, SEEK_END);
            png.resize(static_cast<size_t>(std::ftell(f)));
            std::fseek(f, 0, SEEK_SET);
            png.resize(std::fread(png.data(), 1, png.size(), f));
            std::fclose(f);
        }
        std::vector<uint8_t> rgba;
        UINT w = 0, ht = 0;
        if (png.empty() || !decode_bytes(png.data(), static_cast<DWORD>(png.size()), &rgba, &w, &ht)) {
            ++bad;
            continue;
        }
        const std::vector<uint8_t> file = swatchbin_rgba(static_cast<int>(w), static_cast<int>(ht), rgba.data());
        if (!g_api->set_file(g_mod, ("media\\ui\\textures\\Anthem\\EventLab\\props\\" + name + ".swatchbin").c_str(), file.data(), file.size())) {
            ++bad;
            continue;
        }
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::scoped_lock lk{g_props_mu};
        g_props.insert(name);
        ++n;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    logf("art: %d prop pictures%s", n, bad ? (", " + std::to_string(bad) + " couldn't be read or written").c_str() : "");
    return 0;
}

} // namespace

void art_props_init() { CreateThread(nullptr, 0, props_thread, nullptr, 0, nullptr); }
std::string art_prop_picture(const std::string& prop_name) {
    std::string prop = prop_name;   // a world model's ("model:542:7073") is model_542_7073
    for (char& c : prop)
        if (c == ':') c = '_';
    std::string key = prop;
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::scoped_lock lk{g_props_mu};
    if (!g_props.count(key)) return "";
    return "/ForzaUI;component/Textures/Anthem/EventLab/props/" + prop + ".png";
}

void art_init() {
    for (size_t i = 0; i < sizeof kArt / sizeof kArt[0]; ++i) {
        std::vector<uint8_t> rgba;
        UINT w = 0, h = 0;
        if (!decode(kArt[i].id, &rgba, &w, &h)) continue;
        const std::vector<uint8_t> file = swatchbin_rgba(static_cast<int>(w), static_cast<int>(h), rgba.data());
        const std::string path          = std::string("media\\ui\\textures\\Anthem\\EventLab\\") + kArt[i].name + ".swatchbin";
        g_have[i] = g_api->set_file(g_mod, path.c_str(), file.data(), file.size()) != 0;
        logf("art: %s, %u x %u%s", kArt[i].name, w, h, g_have[i] ? "" : ": the platform didn't take the file");
    }
}

std::string art_path(int id, const char* fallback) {
    for (size_t i = 0; i < sizeof kArt / sizeof kArt[0]; ++i)
        if (kArt[i].id == id && g_have[i]) return std::string("/ForzaUI;component/Textures/Anthem/EventLab/") + kArt[i].name + ".png";
    return fallback;
}

} // namespace el
