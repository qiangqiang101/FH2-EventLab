// Add-on pieces from Extra Options mod packs: the Hot Wheels track pieces (FH3's, made by tools/hw_convert).
//
// A pack is an Extra Options package, azimuth-windows\mods\Forza Horizon 2\<pack>\, enabled by its line in that folder's
// loadorder.txt. Extra Options serves its media\ as the game's Media\, so a piece's model is the loose file
//   media\tracks\anthem\patch_bin\Anthemout.NNNNN.modelbin
// which FH2 reads for model NNNNN when that model's resource has +0x10 set (worldmodels.cpp, direct_load). NNNNN is a
// "slot": one of the map's models no placement and no zone uses (fh2mod EventLab wm unused), so nothing in the world
// changes. EventLab's part of the pack is eventlab\pieces.tsv, a line a piece:
//   slot <tab> name <tab> library tab (HOT WHEELS) [<tab> ends]
// ends (a track piece's, for snapping): ';' between ends, each 9 numbers split by ',': its point, out and up (PackEnd)
// [<tab> spine (';' between points, each x,z,road,underside: PackPiece::spine) [<tab> role: "support" for a strut]]
// beside eventlab\<slot>.json (the piece's collision shape) and eventlab\<slot>.png (its library picture, 192 x 152).
// eventlab\texture_models.txt (optional): the map's models, a number a line, whose textures the pieces' materials use
// (a track texture is loaded with a model that lists it): kept loaded while a piece is, or a piece drew black.
// eventlab\textures.txt (optional): textures of the map's the pack gives pictures of its own, a line each: hash (hex),
// slot, package, width, height (PackTexture). Only models the pieces have taken over list them, so nothing else in
// the world changes; the pieces' materials name them by those hashes, and they're loaded with the pieces.
#include "packs.hpp"

#include "eventlab.hpp"
#include "layout.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

namespace el {
namespace {

std::once_flag g_once;
std::vector<PackPiece> g_pieces;
std::vector<int> g_texture_models;
std::vector<PackTexture> g_textures;

std::string read_text(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}
std::vector<std::string> lines_of(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\r') continue;
        if (c == '\n') out.push_back(cur), cur.clear();
        else cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
bool exists(const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Track files a pack replaces (eventlab\track_files\: the package its textures are added to, with its ChunkMap;
// tools/hw_convert/geochunk.py). The game opens a track package only from its own folders: from an Extra Options
// pack's media it wasn't read (tested), so EventLab puts them in with set_file (packs_install_files), the first
// enabled pack's.
const char* const kTrackFiles[] = {"GeoChunk5.minizip", "ChunkMap5.dat"};
std::map<std::string, std::string> g_track_files;   // file name -> the pack's copy

void load() {
    std::string base = eventlab_folder("");   // ...\fh2-mods\EventLab\  ->  the folder azimuth.exe is in
    for (int i = 0; i < 3 && !base.empty(); ++i) {
        if (base.back() == '\\') base.pop_back();
        if (i < 2) base.resize(base.find_last_of('\\') == std::string::npos ? 0 : base.find_last_of('\\'));
    }
    const std::string mods = base + "\\mods\\Forza Horizon 2";
    const std::vector<std::string> order = lines_of(read_text(mods + "\\loadorder.txt"));
    for (std::string pack : order) {
        while (!pack.empty() && (pack.back() == ' ' || pack.back() == '\t')) pack.pop_back();
        if (pack.empty() || pack[0] == '#' || pack[0] == ';') continue;   // a comment, or turned off
        const std::string dir = mods + "\\" + pack + "\\eventlab";
        for (const char* f : kTrackFiles)
            if (g_track_files.find(f) == g_track_files.end() && exists(dir + "\\track_files\\" + f)) g_track_files[f] = dir + "\\track_files\\" + f;
        const std::string list = read_text(dir + "\\pieces.tsv");
        if (list.empty()) continue;
        int n = 0;
        for (const std::string& line : lines_of(list)) {
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> f;
            std::string cur;
            for (char c : line)
                if (c == '\t') f.push_back(cur), cur.clear();
                else cur += c;
            f.push_back(cur);
            if (f.size() < 2) continue;
            PackPiece p;
            p.slot = std::atoi(f[0].c_str());
            p.name = f[1];
            p.tab  = f.size() > 2 && !f[2].empty() ? f[2] : "HOT WHEELS";
            p.pack = pack;
            p.shape = dir + "\\" + std::to_string(p.slot) + ".json";
            const std::string pic = dir + "\\" + std::to_string(p.slot) + ".png";
            p.picture = exists(pic) ? pic : "";
            // a field of groups split by ';', each `n` numbers split by ','
            auto groups = [](const std::string& field, size_t n, auto&& take) {
                for (size_t at = 0; at < field.size();) {
                    size_t stop = field.find(';', at);
                    if (stop == std::string::npos) stop = field.size();
                    const std::string one = field.substr(at, stop - at);
                    float v[9] = {};
                    size_t got = 0;
                    for (const char* c = one.c_str(); got < n && *c;) {
                        char* end = nullptr;
                        v[got] = std::strtof(c, &end);
                        if (end == c) break;
                        ++got, c = *end == ',' ? end + 1 : end;
                    }
                    if (got == n) take(v);
                    at = stop + 1;
                }
            };
            if (f.size() > 3)
                groups(f[3], 9, [&](const float* v) {
                    PackEnd e;
                    for (int k = 0; k < 3; ++k) e.point[k] = v[k], e.out[k] = v[3 + k], e.up[k] = v[6 + k];
                    p.ends.push_back(e);
                });
            if (f.size() > 4) groups(f[4], 4, [&](const float* v) { p.spine.push_back({v[0], v[1], v[2], v[3]}); });
            p.support = f.size() > 5 && f[5] == "support";
            if (p.slot <= 0 || std::any_of(g_pieces.begin(), g_pieces.end(), [&](const PackPiece& q) { return q.slot == p.slot; })) {
                logf("packs: %s: piece \"%s\" has slot %d, taken or not a model: left out", pack.c_str(), p.name.c_str(), p.slot);
                continue;
            }
            g_pieces.push_back(p);
            ++n;
        }
        for (const std::string& line : lines_of(read_text(dir + "\\textures.txt"))) {
            PackTexture t;
            unsigned h = 0;
            if (line.empty() || line[0] == '#' ||
                std::sscanf(line.c_str(), "%x %d %d %d %d", &h, &t.slot, &t.package, &t.width, &t.height) != 5 || !h)
                continue;
            t.hash = h;
            if (std::none_of(g_textures.begin(), g_textures.end(), [&](const PackTexture& o) { return o.hash == t.hash; })) g_textures.push_back(t);
        }
        for (const std::string& line : lines_of(read_text(dir + "\\texture_models.txt")))
            if (const int m = std::atoi(line.c_str()); m > 0 && std::find(g_texture_models.begin(), g_texture_models.end(), m) == g_texture_models.end())
                g_texture_models.push_back(m);
        logf("packs: %s: %d pieces", pack.c_str(), n);
    }
}

} // namespace

const std::vector<PackPiece>& packs_pieces() {
    std::call_once(g_once, load);
    return g_pieces;
}

const std::vector<PackTexture>& packs_textures() {
    packs_pieces();
    return g_textures;
}

const std::vector<int>& packs_texture_models() {
    packs_pieces();
    return g_texture_models;
}

void packs_install_files() {
    packs_pieces();
    for (const char* f : kTrackFiles) {
        const std::string media = std::string("media\\tracks\\anthem\\") + f;
        const auto it = g_track_files.find(f);
        if (it == g_track_files.end()) {   // no pack has it (any more): the game's own
            g_api->clear_file(g_mod, media.c_str());
            continue;
        }
        std::string data;
        if (FILE* fp = std::fopen(it->second.c_str(), "rb")) {
            char buf[65536];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, fp)) > 0;) data.append(buf, n);
            std::fclose(fp);
        }
        const bool ok = !data.empty() && g_api->set_file(g_mod, media.c_str(), data.data(), data.size());
        tracef("packs: %s %s (%zu bytes, from %s)", media.c_str(), ok ? "put in" : "NOT put in", data.size(), it->second.c_str());
    }
}

const PackPiece* packs_piece(int slot) {
    for (const PackPiece& p : packs_pieces())
        if (p.slot == slot) return &p;
    return nullptr;
}

} // namespace el
