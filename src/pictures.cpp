// Pictures of layouts and prefabs, in the hub (MY EVENTS, PREFABS, FIND PREFABS), as FH5's EventLab has them.
//
// Taking one: a part of the game's window, captured from the screen (GDI) as the editor saves a layout or a prefab,
// or route mode saves a route: the top middle of the view (x 15%..85%, y 0..62%), which the editor's panels and the
// game's HUD (map, speedometer) leave clear, scaled to 512 x 256. Kept as <name>.swatchbin beside the layout's or
// prefab's .json (shared with it), in the game's own texture format.
//
// The format: a UI texture is a .swatchbin: a Grub bundle ("burG" 1.0.1) with one texture block, 0x53 bytes of
// header, then the pixels. The header (from the game's own ControllerIcons\Bumper_Silhouette.swatchbin, 32 x 32): the
// file's size at 0x0C, the data's size at 0x20 and 0x24, width and height (u16) at 0x40 / 0x42 and again at 0x46 /
// 0x48, the format at 0x4F (0xAD: 32 bits a pixel, R G B A) with 0x48 at 0x52. The pixels are as the Xbox One's GPU
// keeps them (1D thin): 8 x 8 tiles row by row, each tile's 64 pixels in Z order (x's and y's bits interleaved, x's
// lowest; ANNA Drone Mode reads the controller icons so). Tested at 512 x 256: shown exactly.
//
// Showing one: the game reads a loose texture from an override folder, ui\textures\Anthem\<path>.swatchbin, which
// XAML names /ForzaUI;component/Textures/Anthem/<path>.png (the platform takes only the game's texture folders, and a
// loose file there before the page's XAML is set). As the route files, the files have to be there when the game
// starts: kSlots slot files (Anthem\EventLab\sNN) are written as EventLab starts, with the pictures there are (the
// rest grey), and a picture taken later goes into its own slot, or a spare one. The game reads a slot again each
// time a page shows it (tested: rewritten while the game ran, it showed the new picture).
#include "pictures.hpp"

#include "eventlab.hpp"
#include "layout.hpp"
#include "community.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace el {
namespace {

constexpr int kW = 512, kH = 256;
constexpr int kSlots = 32;

const uint8_t kHeader[0x53] = {
    0x62, 0x75, 0x72, 0x47, 0x01, 0x00, 0x01, 0x00, 0x53, 0x00, 0x00, 0x00, 0x53, 0x10, 0x00, 0x00, 0x42, 0x43, 0x58, 0x54, 0x02,
    0x00, 0x01, 0x00, 0x28, 0x00, 0x00, 0x00, 0x53, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x48, 0x43,
    0x58, 0x54, 0x30, 0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x20, 0x00, 0x20, 0x00, 0x01, 0x00, 0x20, 0x00, 0x20, 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0xAD, 0x01, 0x00, 0x48};

void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) { std::memcpy(&v[at], &x, 4); }
void put16(std::vector<uint8_t>& v, size_t at, uint16_t x) { std::memcpy(&v[at], &x, 2); }

// ---- the slots ----------------------------------------------------------------------------------------------
std::mutex g_mu;
std::string g_slot_of[kSlots];   // "layouts/<name>" or "prefabs/<name>", "" a spare

std::string slot_file(int i) {
    char b[80];
    std::snprintf(b, sizeof b, "media\\ui\\textures\\Anthem\\EventLab\\s%02d.swatchbin", i);
    return b;
}
std::string slot_xaml(int i) {
    char b[80];
    std::snprintf(b, sizeof b, "/ForzaUI;component/Textures/Anthem/EventLab/s%02d.png", i);
    return b;
}
std::string picture_path(const std::string& kind, const std::string& name) { return eventlab_folder(kind.c_str()) + "\\" + name + ".swatchbin"; }
// The COMMUNITY view's pictures (community.cpp): kCommunityItems slots of their own, Anthem\EventLab\cNN, written grey
// as EventLab starts and each time a page of the server's list comes (the game reads a slot again as the page shows it)
// The page keeps a texture it has read for as long as it's up, so a picture that comes while it is goes into a file
// it hasn't read: kCommunitySets sets of slots, a list's pictures in the next set (cS_NN), its tiles shown them by
// path (page texts); cnone (small, grey) until one comes.
constexpr int kCommunitySets = 3;
std::string community_slot_file(int set, int i) {
    char b[96];
    std::snprintf(b, sizeof b, "media\\ui\\textures\\Anthem\\EventLab\\c%d_%02d.swatchbin", set, i);
    return b;
}

bool read_file(const std::string& path, std::vector<uint8_t>* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    uint8_t buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out->insert(out->end(), buf, buf + n);
    std::fclose(f);
    return out->size() == sizeof kHeader + static_cast<size_t>(kW) * kH * 4 && !std::memcmp(out->data(), "burG", 4);
}

std::vector<uint8_t> grey() {
    std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4, 96);
    return swatchbin_rgba(kW, kH, rgba.data());
}

// ---- taking one ----------------------------------------------------------------------------------------------
HWND game_window() {
    struct Find {
        HWND best = nullptr;
        LONG area = 0;
    } f;
    EnumWindows(
        [](HWND w, LPARAM p) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            RECT r;
            if (pid != GetCurrentProcessId() || !IsWindowVisible(w) || !GetClientRect(w, &r)) return TRUE;
            auto* f        = reinterpret_cast<Find*>(p);
            const LONG area = (r.right - r.left) * (r.bottom - r.top);
            if (area > f->area) f->area = area, f->best = w;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&f));
    return f.best;
}

// The view's top middle (or its whole middle 2:1: the editor's photo, its bar hidden), scaled to kW x kH, R G B A.
bool capture(std::vector<uint8_t>* rgba, bool whole) {
    HWND w = game_window();
    RECT cr;
    if (!w || !GetClientRect(w, &cr)) return false;
    POINT o{0, 0};
    ClientToScreen(w, &o);
    const int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
    if (cw < 320 || ch < 180) return false;
    const int sx = whole ? o.x : o.x + cw * 15 / 100, sw = whole ? cw : cw * 70 / 100;
    const int sh = whole ? std::min(ch, sw / 2) : std::min(ch * 62 / 100, sw / 2), sy = whole ? o.y + (ch - sh) / 2 : o.y;
    HDC screen = GetDC(nullptr);
    HDC mem    = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth       = sw;
    bi.bmiHeader.biHeight      = -sh;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits                 = nullptr;
    HBITMAP bmp                = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok                    = false;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mem, bmp);
        ok          = BitBlt(mem, 0, 0, sw, sh, screen, sx, sy, SRCCOPY | CAPTUREBLT) != 0;
        SelectObject(mem, old);
    }
    if (ok) {   // an average of the screen's pixels under each of ours (a 2:1 part of the strip, its middle)
        const uint8_t* src = static_cast<const uint8_t*>(bits);
        const int uw = std::min(sw, sh * 2), ux = (sw - uw) / 2, uh = uw / 2;
        rgba->assign(static_cast<size_t>(kW) * kH * 4, 255);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                const int x0 = ux + x * uw / kW, x1 = std::max(x0 + 1, ux + (x + 1) * uw / kW);
                const int y0 = y * uh / kH, y1 = std::max(y0 + 1, (y + 1) * uh / kH);
                unsigned sum[3] = {0, 0, 0}, n = 0;
                for (int yy = y0; yy < y1 && yy < sh; ++yy)
                    for (int xx = x0; xx < x1 && xx < sw; ++xx) {
                        const uint8_t* p = src + (static_cast<size_t>(yy) * sw + xx) * 4;   // B G R x
                        sum[0] += p[2], sum[1] += p[1], sum[2] += p[0], ++n;
                    }
                uint8_t* d = &(*rgba)[(static_cast<size_t>(y) * kW + x) * 4];
                if (n) d[0] = static_cast<uint8_t>(sum[0] / n), d[1] = static_cast<uint8_t>(sum[1] / n), d[2] = static_cast<uint8_t>(sum[2] / n);
            }
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return ok;
}

// Puts a picture in the slot for key (its own, else a spare, else the first), and returns the slot.
int show(const std::string& key, const std::vector<uint8_t>& file) {
    int slot = -1;
    {
        std::scoped_lock lk{g_mu};
        for (int i = 0; i < kSlots && slot < 0; ++i)
            if (g_slot_of[i] == key) slot = i;
        for (int i = 0; i < kSlots && slot < 0; ++i)
            if (g_slot_of[i].empty()) slot = i;
        if (slot < 0) slot = 0;
        g_slot_of[slot] = key;
    }
    g_api->set_file(g_mod, slot_file(slot).c_str(), file.data(), file.size());
    return slot;
}

void make_sheet();   // the prefabs' sheet (below)
struct Take {
    std::string kind, name;
    DWORD delay;
    bool whole;
};
DWORD WINAPI take_thread(LPVOID a) {
    Take* t = static_cast<Take*>(a);
    Sleep(t->delay);
    std::vector<uint8_t> rgba;
    if (!capture(&rgba, t->whole)) {
        logf("pictures: couldn't capture the screen for %s/%s", t->kind.c_str(), t->name.c_str());
    } else {
        const std::vector<uint8_t> file = swatchbin_rgba(kW, kH, rgba.data());
        const std::string path          = picture_path(t->kind, t->name);
        FILE* f                         = std::fopen(path.c_str(), "wb");
        const bool saved                = f && std::fwrite(file.data(), 1, file.size(), f) == file.size();
        if (f) std::fclose(f);
        const int slot = show(t->kind + "/" + t->name, file);
        logf("pictures: %s/%s's picture %s (slot %d)", t->kind.c_str(), t->name.c_str(), saved ? "taken" : "taken, NOT saved", slot);
        if (saved && t->kind == "prefabs") make_sheet();
    }
    delete t;
    return 0;
}

} // namespace

std::vector<uint8_t> swatchbin_rgba(int w, int h, const uint8_t* rgba) {
    const uint32_t data = static_cast<uint32_t>(w * h * 4);
    std::vector<uint8_t> out(sizeof kHeader + data);
    std::memcpy(out.data(), kHeader, sizeof kHeader);
    put32(out, 0x0C, static_cast<uint32_t>(out.size()));
    put32(out, 0x20, data);
    put32(out, 0x24, data);
    put16(out, 0x40, static_cast<uint16_t>(w));
    put16(out, 0x42, static_cast<uint16_t>(h));
    put16(out, 0x46, static_cast<uint16_t>(w));
    put16(out, 0x48, static_cast<uint16_t>(h));
    uint8_t* px       = out.data() + sizeof kHeader;
    const int tiles_x = w / 8;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int tile = (y / 8) * tiles_x + x / 8;
            const int lx = x & 7, ly = y & 7;
            const int z  = (lx & 1) | (ly & 1) << 1 | (lx & 2) << 1 | (ly & 2) << 2 | (lx & 4) << 2 | (ly & 4) << 3;
            std::memcpy(px + (static_cast<size_t>(tile) * 64 + z) * 4, rgba + (static_cast<size_t>(y) * w + x) * 4, 4);
        }
    return out;
}

// ---- The prefabs' sheet, for the Blueprint Builder library's MY PREFABS tiles ----------------------------------
// The library's tiles draw a cell of a 1920 x 1824 sheet of 192 x 152 pictures (art.cpp: the props'); the canvas has no
// bindings left for another kind of picture, so the prefabs' photos are put on a sheet of their own the same way: each
// 512 x 256 photo's middle (its tile's shape) scaled down into a cell. Made as EventLab starts and again when a
// prefab's photo is taken (the game reads it again when the tile shows it).
namespace {
std::mutex g_sheet_mu;
std::map<std::string, std::pair<int, int>> g_sheet_cell;   // prefab file name (lower case) -> (col, row)
constexpr int kSheetCols = 10, kSheetRows = 12, kCw = 192, kCh = 152;

bool unswatch(const std::vector<uint8_t>& f, std::vector<uint8_t>* rgba) {   // a kW x kH picture back to R G B A rows
    if (f.size() < sizeof kHeader + static_cast<size_t>(kW) * kH * 4) return false;
    rgba->assign(static_cast<size_t>(kW) * kH * 4, 0);
    const uint8_t* px = f.data() + sizeof kHeader;
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const int tile = (y / 8) * (kW / 8) + x / 8, lx = x & 7, ly = y & 7;
            const int z    = (lx & 1) | (ly & 1) << 1 | (lx & 2) << 1 | (ly & 2) << 2 | (lx & 4) << 2 | (ly & 4) << 3;
            std::memcpy(&(*rgba)[(static_cast<size_t>(y) * kW + x) * 4], px + (static_cast<size_t>(tile) * 64 + z) * 4, 4);
        }
    return true;
}

void make_sheet() {
    const std::string dir = eventlab_folder("prefabs");
    std::vector<std::string> names;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*.swatchbin").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::string n = fd.cFileName;
            names.push_back(n.substr(0, n.size() - std::strlen(".swatchbin")));
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::sort(names.begin(), names.end());
    std::vector<uint8_t> sheet(static_cast<size_t>(kCw) * kSheetCols * kCh * kSheetRows * 4, 0);
    std::map<std::string, std::pair<int, int>> cells;
    const int sw = kCw * kSheetCols;
    // the photo's middle, as wide as a tile's shape is to its height
    const float crop_w = static_cast<float>(kH) * kCw / kCh, x0 = (kW - crop_w) / 2;
    std::vector<uint8_t> file, rgba;
    for (const std::string& n : names) {
        if (cells.size() >= static_cast<size_t>(kSheetCols * kSheetRows)) break;
        if (!read_file(dir + "\\" + n + ".swatchbin", &file) || !unswatch(file, &rgba)) continue;
        const int k = static_cast<int>(cells.size()), col = k % kSheetCols, row = k / kSheetCols;
        for (int y = 0; y < kCh; ++y)
            for (int x = 0; x < kCw; ++x) {   // each cell pixel: the average of the photo's pixels under it
                const int ax = static_cast<int>(x0 + crop_w * x / kCw), bx = std::max(ax + 1, static_cast<int>(x0 + crop_w * (x + 1) / kCw));
                const int ay = kH * y / kCh, by = std::max(ay + 1, kH * (y + 1) / kCh);
                int sum[4] = {}, cnt = 0;
                for (int yy = ay; yy < by && yy < kH; ++yy)
                    for (int xx = ax; xx < bx && xx < kW; ++xx, ++cnt)
                        for (int c = 0; c < 4; ++c) sum[c] += rgba[(static_cast<size_t>(yy) * kW + xx) * 4 + c];
                uint8_t* d = &sheet[(static_cast<size_t>(row * kCh + y) * sw + col * kCw + x) * 4];
                for (int c = 0; c < 4; ++c) d[c] = static_cast<uint8_t>(cnt ? sum[c] / cnt : 0);
                d[3] = 255;
            }
        std::string key = n;
        for (char& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        cells[key] = {col, row};
    }
    const std::vector<uint8_t> out = swatchbin_rgba(sw, kCh * kSheetRows, sheet.data());
    const bool ok = g_api->set_file(g_mod, "media\\ui\\textures\\Anthem\\EventLab\\prefabs_sheet.swatchbin", out.data(), out.size()) != 0;
    std::scoped_lock lk{g_sheet_mu};
    g_sheet_cell = ok ? std::move(cells) : std::map<std::string, std::pair<int, int>>{};
    logf("pictures: the prefabs' sheet: %zu pictures%s", g_sheet_cell.size(), ok ? "" : " (NOT written)");
}
} // namespace

bool pictures_prefab_cell(const std::string& name, std::string* sheet, int* col, int* row) {
    std::string key = name;
    for (char& ch : key) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    std::scoped_lock lk{g_sheet_mu};
    auto it = g_sheet_cell.find(key);
    if (it == g_sheet_cell.end()) return false;
    *sheet = "/ForzaUI;component/Textures/Anthem/EventLab/prefabs_sheet.png";
    *col = it->second.first, *row = it->second.second;
    return true;
}

void pictures_init() {
    pictures_community_init();
    // the pictures there are, newest first, into the slots; the rest grey (spares)
    struct Have {
        std::string key, path;
        FILETIME at;
    };
    std::vector<Have> have;
    for (const char* kind : {"layouts", "prefabs"}) {
        const std::string dir = eventlab_folder(kind);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA((dir + "\\*.swatchbin").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            std::string n = fd.cFileName;
            n.resize(n.size() - std::strlen(".swatchbin"));
            have.push_back({std::string(kind) + "/" + n, dir + "\\" + fd.cFileName, fd.ftLastWriteTime});
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::sort(have.begin(), have.end(), [](const Have& a, const Have& b) { return CompareFileTime(&a.at, &b.at) > 0; });
    const std::vector<uint8_t> spare = grey();
    int used = 0;
    std::vector<uint8_t> file;
    for (int i = 0; i < kSlots; ++i) {
        bool mine = false;
        while (!mine && used < static_cast<int>(have.size()) && i < kSlots - 4) {   // 4 spares at least
            const Have& h = have[used++];
            if (read_file(h.path, &file)) {
                g_api->set_file(g_mod, slot_file(i).c_str(), file.data(), file.size());
                g_slot_of[i] = h.key;
                mine         = true;
            }
        }
        if (!mine) g_api->set_file(g_mod, slot_file(i).c_str(), spare.data(), spare.size());
    }
    // the community lists' slots (community.cpp): every one there at start, as the override folder is only seen then
    for (int i = 0; i < kCommunityItems; ++i)
        for (int set = 0; set < kCommunitySets; ++set) g_api->set_file(g_mod, community_slot_file(set, i).c_str(), spare.data(), spare.size());
    int n = 0;
    for (const std::string& s : g_slot_of) n += !s.empty();
    tracef("pictures: %d of %zu pictures shown (%d slots)", n, have.size(), kSlots);
    make_sheet();
}

// A picture made elsewhere: kW x kH, R G B A; saved and shown as a taken one is.
void pictures_put(const char* kind, const std::string& name, const uint8_t* rgba) {
    const std::vector<uint8_t> file = swatchbin_rgba(kW, kH, rgba);
    const std::string path          = picture_path(kind, name);
    FILE* f                         = std::fopen(path.c_str(), "wb");
    const bool saved                = f && std::fwrite(file.data(), 1, file.size(), f) == file.size();
    if (f) std::fclose(f);
    const int slot = show(std::string(kind) + "/" + name, file);
    logf("pictures: %s/%s's picture from photo mode %s (slot %d)", kind, name.c_str(), saved ? "saved" : "NOT saved", slot);
    if (saved && std::string(kind) == "prefabs") make_sheet();
}

void pictures_take(const char* kind, const std::string& name, unsigned long delay_ms, bool whole) {
    if (name.empty() || name == "untitled") return;
    CreateThread(nullptr, 0, take_thread, new Take{kind, name, delay_ms, whole}, 0, nullptr);
}

void pictures_rename(const char* kind, const std::string& from, const std::string& to) {
    const std::string a = std::string(kind) + "/" + from, b = std::string(kind) + "/" + to;
    std::scoped_lock lk{g_mu};
    for (std::string& s : g_slot_of)
        if (s == a) s = b;
    if (std::string(kind) == "prefabs") make_sheet();   // (its file's renamed already)
}

std::string pictures_for(const char* kind, const std::string& name) {
    const std::string key = std::string(kind) + "/" + name;
    std::scoped_lock lk{g_mu};
    for (int i = 0; i < kSlots; ++i)
        if (g_slot_of[i] == key) return slot_xaml(i);
    return "";
}

bool swatchbin_to_rgba(const std::vector<uint8_t>& file, std::vector<uint8_t>* rgba) { return file.size() >= 4 && !std::memcmp(file.data(), "burG", 4) && unswatch(file, rgba); }

void pictures_community_init() {
    std::vector<uint8_t> rgba(64 * 64 * 4, 96);
    const std::vector<uint8_t> file = swatchbin_rgba(64, 64, rgba.data());
    g_api->set_file(g_mod, "media\\ui\\textures\\Anthem\\EventLab\\cnone.swatchbin", file.data(), file.size());
}
void pictures_community_put(int set, int i, const uint8_t* rgba) {
    if (i < 0 || i >= kCommunityItems) return;
    const std::vector<uint8_t> file = rgba ? swatchbin_rgba(kW, kH, rgba) : grey();
    g_api->set_file(g_mod, community_slot_file(set % kCommunitySets, i).c_str(), file.data(), file.size());
}
std::string pictures_community_xaml(int set, int i) {
    if (set < 0 || i < 0) return "/ForzaUI;component/Textures/Anthem/EventLab/cnone.png";
    char b[96];
    std::snprintf(b, sizeof b, "/ForzaUI;component/Textures/Anthem/EventLab/c%d_%02d.png", set % kCommunitySets, i);
    return b;
}

} // namespace el
