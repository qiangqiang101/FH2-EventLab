// EventLab's own tile pictures: the EVENTLAB tile on the pause menu's COMMUNITY tab and the hub's MY EVENTS tile.
// They're PNGs carried in EventLab.dll (art.rc; made square by tools/make_art.py, so a square tile shows them as they
// are), decoded with Windows' own image decoder (WIC) as EventLab starts, written as the game's UI textures
// (swatchbin_rgba, pictures.cpp) into its override folder, ui\textures\Anthem\EventLab\<name>.swatchbin, which XAML
// names /ForzaUI;component/Textures/Anthem/EventLab/<name>.png. As the picture slots, before any page is read.
#include "art.hpp"

#include "eventlab.hpp"
#include "layout.hpp"
#include "categories.hpp"
#include "pictures.hpp"
#include "packs.hpp"

#include <windows.h>
#include <wincodec.h>

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <map>
#include <mutex>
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
// fh2-mods\EventLab\props\<prop>.png (tools/prop_pictures: each prop rendered from the game's own model and textures,
// read with ForzaTech Studio's libraries), 192 x 152, packed into atlases of 10 x 12 (1920 x 1824) in the library's
// tab order, so a tab's tiles mostly share one: ui\textures\Anthem\EventLab\props\atlasN.swatchbin, a handful of files
// rather than one per picture. A tile shows its cell (canvas.cpp: the atlas in a clipped window, moved by its cell).
// On a thread of its own, after the platform's start: written alongside it, the game once built its HUD page without
// the platform's layer. The library reads the atlases only when it's opened, long after.
struct Cell {
    int atlas, col, row;
};
std::mutex g_props_mu;
std::map<std::string, Cell> g_props;   // lower-case names with a picture
std::vector<bool> g_atlas_ok;
bool read_png(const std::string& path, std::vector<uint8_t>* rgba, UINT* w, UINT* h) {
    std::vector<uint8_t> png;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        png.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        png.resize(std::fread(png.data(), 1, png.size(), f));
        std::fclose(f);
    }
    return !png.empty() && decode_bytes(png.data(), static_cast<DWORD>(png.size()), rgba, w, h);
}
DWORD WINAPI props_thread(LPVOID) {
    if (!g_api->wait_for_code(0xFFFFFFFFu)) return 0;
    Sleep(5000);
    const std::string dir = eventlab_folder("props");
    std::vector<std::pair<std::string, std::string>> files;   // (name as saved, file name)
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dir + "\\*.png").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) {
        logf("art: no prop pictures (%s\\*.png)", dir.c_str());
        return 0;
    }
    do {
        std::string name = fd.cFileName;
        name.resize(name.size() - 4);
        if (name.rfind("model_", 0) == 0) {   // model_542_7073: model:542:7073
            for (char& c : name)
                if (c == '_') c = ':';
        }
        files.push_back({name, fd.cFileName});
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    // the add-on pieces' pictures, in their packs (packs.cpp): a full path
    for (const PackPiece& p : packs_pieces())
        if (!p.picture.empty()) files.push_back({"model:542:" + std::to_string(p.slot), p.picture});
    // the library's order: by tab, then name
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        const int ta = library_tab_index(a.first), tb = library_tab_index(b.first);
        return ta != tb ? ta < tb : a.first < b.first;
    });
    const size_t per = static_cast<size_t>(kAtlasCols) * kAtlasRows;
    int bad = 0, written = 0;
    for (size_t a = 0; a * per < files.size(); ++a) {
        std::vector<uint8_t> atlas(static_cast<size_t>(kStoreW) * kStoreH * 4, 0);
        std::vector<std::pair<std::string, Cell>> cells;
        for (size_t k = 0; k < per && a * per + k < files.size(); ++k) {
            const auto& [name, file] = files[a * per + k];
            std::vector<uint8_t> rgba;
            UINT w = 0, ht = 0;
            if (!read_png(file.find(':') != std::string::npos ? file : dir + "\\" + file, &rgba, &w, &ht) || w != static_cast<UINT>(kCellW) || ht != static_cast<UINT>(kCellH)) {
                ++bad;
                continue;
            }
            const int col = static_cast<int>(k) % kAtlasCols, row = static_cast<int>(k) / kAtlasCols;
            // the picture made the stored cell's size (bilinear)
            for (int y = 0; y < kStoreCellH; ++y)
                for (int x = 0; x < kStoreCellW; ++x) {
                    const float sx = (x + 0.5f) * kCellW / kStoreCellW - 0.5f, sy = (y + 0.5f) * kCellH / kStoreCellH - 0.5f;
                    const int x0 = std::clamp(static_cast<int>(sx), 0, kCellW - 1), y0 = std::clamp(static_cast<int>(sy), 0, kCellH - 1);
                    const int x1 = std::min(x0 + 1, kCellW - 1), y1 = std::min(y0 + 1, kCellH - 1);
                    const float fx = std::clamp(sx - x0, 0.f, 1.f), fy = std::clamp(sy - y0, 0.f, 1.f);
                    uint8_t* out = &atlas[(static_cast<size_t>(row * kStoreCellH + y) * kStoreW + col * kStoreCellW + x) * 4];
                    for (int c = 0; c < 4; ++c) {
                        auto at = [&](int px, int py) { return static_cast<float>(rgba[(static_cast<size_t>(py) * kCellW + px) * 4 + c]); };
                        const float v = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
                        out[c] = static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 255.f)));
                    }
                }
            cells.push_back({name, Cell{static_cast<int>(a), col, row}});
        }
        const std::vector<uint8_t> sw = swatchbin_rgba(kStoreW, kStoreH, atlas.data());
        const bool ok = g_api->set_file(g_mod, ("media\\ui\\textures\\Anthem\\EventLab\\props\\atlas" + std::to_string(a) + ".swatchbin").c_str(), sw.data(),
                                        sw.size()) != 0;
        std::scoped_lock lk{g_props_mu};
        if (g_atlas_ok.size() <= a) g_atlas_ok.resize(a + 1);
        g_atlas_ok[a] = ok;
        if (!ok) continue;
        ++written;
        for (auto& [name, c] : cells) {
            std::string key = name;
            for (char& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            g_props[key] = c;
        }
    }
    logf("art: %zu prop pictures in %d atlases%s", g_props.size(), written,
         bad ? (", " + std::to_string(bad) + " pictures couldn't be read").c_str() : "");
    if (FILE* f = std::fopen((dir + "\\atlases.txt").c_str(), "wb")) std::fprintf(f, "%d\n", written), std::fclose(f);
    return 0;
}

// The game only sees an override file that's there as it starts (a route file first written during play was never
// read): on a first run the atlases, written by the thread above well after the start, never showed (a tester's library
// had no pictures until the next start). So any atlas not written by an earlier session (props\atlases.txt: how many
// were) gets a small placeholder now, before the game starts; the thread writes the real one over it, as the race's
// route files are.
void atlas_placeholders() {
    const std::string dir = eventlab_folder("props");
    size_t pictures = packs_pieces().size();
    WIN32_FIND_DATAA fd{};
    if (HANDLE h = FindFirstFileA((dir + "\\*.png").c_str(), &fd); h != INVALID_HANDLE_VALUE) {
        do ++pictures;
        while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    const size_t per = static_cast<size_t>(kAtlasCols) * kAtlasRows, needed = (pictures + per - 1) / per;
    size_t had = 0;
    if (FILE* f = std::fopen((dir + "\\atlases.txt").c_str(), "rb")) {
        if (int n = 0; std::fscanf(f, "%d", &n) == 1 && n > 0) had = static_cast<size_t>(n);
        std::fclose(f);
    }
    if (had >= needed) return;
    const std::vector<uint8_t> blank(8 * 8 * 4, 0);
    const std::vector<uint8_t> sw = swatchbin_rgba(8, 8, blank.data());
    for (size_t a = had; a < needed; ++a)
        g_api->set_file(g_mod, ("media\\ui\\textures\\Anthem\\EventLab\\props\\atlas" + std::to_string(a) + ".swatchbin").c_str(), sw.data(), sw.size());
    logf("art: %zu prop picture atlases first made this session: placeholders for them until they're written", needed - had);
}

} // namespace

void art_props_init() {
    atlas_placeholders();
    CreateThread(nullptr, 0, props_thread, nullptr, 0, nullptr);
}
bool art_prop_cell(const std::string& prop, std::string* atlas, int* col, int* row) {
    std::string key = prop;
    for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::scoped_lock lk{g_props_mu};
    auto it = g_props.find(key);
    if (it == g_props.end()) return false;
    *atlas = "/ForzaUI;component/Textures/Anthem/EventLab/props/atlas" + std::to_string(it->second.atlas) + ".png";
    *col = it->second.col, *row = it->second.row;
    return true;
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
