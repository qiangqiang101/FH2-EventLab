// The race's opening shot at EventLab's start. A race's loading scene is a cinematic: the game plays
// Cinematics\Global\RouteSpecific\<route>\PreRace_Intro_Complete.xml if the route has one, else the global
// Global\PreRace_Intro_Complete.xml. That one's opening shot (IntroCam_01 with its target, and the title panel:
// "<place> HORIZON SOLO", 0.5 to 5.5 s) is at a fixed place on the map, by Castelletto; the shots after it are by the
// grid (route:start_location_NNN). So EventLab's races opened by Castelletto and then jumped to their own start. The
// route-specific file for each of EventLab's route ids is the global one with that shot moved by the grid, in
// start_location_000's space (as FH2_TopGearDLC's Power Lap does for its route): the camera ahead of the front row,
// looking back at it, the title panel in front of the camera; the shot's map-place animations left out.
// The global file is read from the game's own media\Cinematics.zip when the mod starts (nothing of the game's is
// shipped). The inflater is the FH2 Mod Platform's (src/strings.cpp, MIT licence, (c) 2026 Trinculo54).
#include "intro.hpp"

#include "eventlab.hpp"

#include <windows.h>

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace el {
namespace {

// ---- raw DEFLATE (RFC 1951), from the FH2 Mod Platform ----------------------------------------------------------
struct Inflater {
    const unsigned char* in = nullptr;
    std::size_t len = 0, pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    std::vector<unsigned char> out;
    bool bad = false;

    int bits(int need) {
        uint32_t v = bitbuf;
        while (bitcnt < need) {
            if (pos >= len) {
                bad = true;
                return 0;
            }
            v |= static_cast<uint32_t>(in[pos++]) << bitcnt;
            bitcnt += 8;
        }
        bitbuf = v >> need;
        bitcnt -= need;
        return static_cast<int>(v & ((1u << need) - 1));
    }

    struct Huffman {
        short count[16]{};
        short symbol[288]{};
    };

    static bool build(Huffman& h, const short* lengths, int n) {
        std::memset(h.count, 0, sizeof(h.count));
        for (int s = 0; s < n; ++s) h.count[lengths[s]]++;
        if (h.count[0] == n) return true;
        int left = 1;
        for (int l = 1; l < 16; ++l) {
            left <<= 1;
            left -= h.count[l];
            if (left < 0) return false;
        }
        short offs[16]{};
        for (int l = 1; l < 15; ++l) offs[l + 1] = offs[l] + h.count[l];
        for (int s = 0; s < n; ++s)
            if (lengths[s]) h.symbol[offs[lengths[s]]++] = static_cast<short>(s);
        return true;
    }

    int decode(const Huffman& h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= bits(1);
            if (bad) return -1;
            const int count = h.count[l];
            if (code - count < first) return h.symbol[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        bad = true;
        return -1;
    }

    bool codes(const Huffman& lit, const Huffman& dist) {
        static const short lbase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const short lext[29]  = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const short dbase[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,    25,
                                        33,   49,   65,   97,   129,  193,   257,   385,   513,   769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static const short dext[30]  = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            int sym = decode(lit);
            if (sym < 0) return false;
            if (sym < 256) {
                out.push_back(static_cast<unsigned char>(sym));
            } else if (sym == 256) {
                return true;
            } else {
                sym -= 257;
                if (sym >= 29) return false;
                const int n  = lbase[sym] + bits(lext[sym]);
                const int ds = decode(dist);
                if (ds < 0 || ds >= 30) return false;
                const std::size_t d = static_cast<std::size_t>(dbase[ds] + bits(dext[ds]));
                if (bad || d > out.size()) return false;
                for (int i = 0; i < n; ++i) out.push_back(out[out.size() - d]);
            }
        }
    }

    bool fixed() {
        static Huffman lit, dist;
        static bool built = false;
        if (!built) {
            short l[288];
            int s = 0;
            for (; s < 144; ++s) l[s] = 8;
            for (; s < 256; ++s) l[s] = 9;
            for (; s < 280; ++s) l[s] = 7;
            for (; s < 288; ++s) l[s] = 8;
            build(lit, l, 288);
            for (s = 0; s < 30; ++s) l[s] = 5;
            build(dist, l, 30);
            built = true;
        }
        return codes(lit, dist);
    }

    bool dynamic() {
        static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int nlen = bits(5) + 257, ndist = bits(5) + 1, ncode = bits(4) + 4;
        if (bad || nlen > 286 || ndist > 30) return false;
        short lengths[320]{};
        for (int i = 0; i < ncode; ++i) lengths[order[i]] = static_cast<short>(bits(3));
        Huffman lencode, lit, dist;
        if (bad || !build(lencode, lengths, 19)) return false;
        int i = 0;
        while (i < nlen + ndist) {
            const int sym = decode(lencode);
            if (sym < 0) return false;
            if (sym < 16) {
                lengths[i++] = static_cast<short>(sym);
            } else {
                short v = 0;
                int rep;
                if (sym == 16) {
                    if (i == 0) return false;
                    v   = lengths[i - 1];
                    rep = 3 + bits(2);
                } else if (sym == 17) {
                    rep = 3 + bits(3);
                } else {
                    rep = 11 + bits(7);
                }
                if (bad || i + rep > nlen + ndist) return false;
                while (rep--) lengths[i++] = v;
            }
        }
        if (lengths[256] == 0) return false;
        if (!build(lit, lengths, nlen) || !build(dist, lengths + nlen, ndist)) return false;
        return codes(lit, dist);
    }

    bool run() {
        for (;;) {
            const int last = bits(1), type = bits(2);
            if (bad) return false;
            bool ok;
            if (type == 0) {
                bitbuf = 0;
                bitcnt = 0;
                if (pos + 4 > len) return false;
                const unsigned n = in[pos] | (in[pos + 1] << 8);
                pos += 4;
                if (pos + n > len) return false;
                out.insert(out.end(), in + pos, in + pos + n);
                pos += n;
                ok = true;
            } else if (type == 1) {
                ok = fixed();
            } else if (type == 2) {
                ok = dynamic();
            } else {
                return false;
            }
            if (!ok) return false;
            if (last) return true;
        }
    }
};

uint16_t u16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t u32(const unsigned char* p) { return u16(p) | (static_cast<uint32_t>(u16(p + 2)) << 16); }

bool read_at(HANDLE f, uint64_t at, void* out, DWORD n) {
    LARGE_INTEGER li;
    li.QuadPart = static_cast<LONGLONG>(at);
    DWORD got   = 0;
    return SetFilePointerEx(f, li, nullptr, FILE_BEGIN) && ReadFile(f, out, n, &got, nullptr) && got == n;
}

// One file from a zip (stored or deflated), or "" (its name with '/' or '\\', any case).
std::string zip_read(const std::wstring& zip, const std::string& name) {
    HANDLE f = CreateFileW(zip.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    std::string out;
    LARGE_INTEGER size{};
    GetFileSizeEx(f, &size);
    const uint64_t total = static_cast<uint64_t>(size.QuadPart);
    const DWORD tail_n   = static_cast<DWORD>(total < 22 + 65535 ? total : 22 + 65535);
    std::vector<unsigned char> tail(tail_n);
    auto same = [&](const unsigned char* p, size_t n) {
        if (n != name.size()) return false;
        for (size_t i = 0; i < n; ++i) {
            char a = static_cast<char>(p[i]), b = name[i];
            if (a == '\\') a = '/';
            if (b == '\\') b = '/';
            if (std::tolower(static_cast<unsigned char>(a)) != std::tolower(static_cast<unsigned char>(b))) return false;
        }
        return true;
    };
    if (tail_n >= 22 && read_at(f, total - tail_n, tail.data(), tail_n)) {
        size_t eocd = SIZE_MAX;
        for (size_t i = tail_n - 22 + 1; i-- > 0;)
            if (u32(&tail[i]) == 0x06054b50) {
                eocd = i;
                break;
            }
        if (eocd != SIZE_MAX) {
            const uint32_t cd_size = u32(&tail[eocd + 12]), cd_at = u32(&tail[eocd + 16]);
            std::vector<unsigned char> cd(cd_size);
            if (cd_size && read_at(f, cd_at, cd.data(), cd_size)) {
                for (size_t at = 0; at + 46 <= cd.size() && u32(&cd[at]) == 0x02014b50;) {
                    const uint16_t method = u16(&cd[at + 10]), nlen = u16(&cd[at + 28]), xlen = u16(&cd[at + 30]), clen = u16(&cd[at + 32]);
                    const uint32_t csize = u32(&cd[at + 20]), usize = u32(&cd[at + 24]), local = u32(&cd[at + 42]);
                    if (at + 46 + nlen > cd.size()) break;
                    if (same(&cd[at + 46], nlen)) {
                        unsigned char lh[30];
                        if (!read_at(f, local, lh, 30) || u32(lh) != 0x04034b50) break;
                        std::vector<unsigned char> data(csize);
                        if (csize && !read_at(f, uint64_t{local} + 30 + u16(lh + 26) + u16(lh + 28), data.data(), csize)) break;
                        if (method == 0) {
                            out.assign(data.begin(), data.end());
                        } else if (method == 8) {
                            Inflater inf;
                            inf.in  = data.data();
                            inf.len = data.size();
                            if (inf.run() && inf.out.size() == usize) out.assign(inf.out.begin(), inf.out.end());
                        }
                        break;
                    }
                    at += 46 + nlen + xlen + clen;
                }
            }
        }
    }
    CloseHandle(f);
    return out;
}

// The element with name="<name>": [begin, end) of "<... />", or false.
bool element(const std::string& x, const std::string& name, size_t* b, size_t* e) {
    const size_t at = x.find("name=\"" + name + "\"");
    if (at == std::string::npos) return false;
    *b = x.rfind('<', at);
    *e = x.find("/>", at);
    return *b != std::string::npos && *e != std::string::npos;
}
// Sets an attribute of that element (added if it hasn't one).
bool set_attr(std::string& x, const std::string& name, const std::string& attr, const std::string& value) {
    size_t b, e;
    if (!element(x, name, &b, &e)) return false;
    const std::string key = " " + attr + "=\"";
    const size_t at       = x.find(key, b);
    if (at != std::string::npos && at < e) {
        const size_t v = at + key.size(), q = x.find('"', v);
        x.replace(v, q - v, value);
    } else {
        x.insert(e, attr + "=\"" + value + "\" ");
    }
    return true;
}
// Takes a timeline track (<Track path="..."> ... </Track>, with its lines) out.
void drop_track(std::string& x, const std::string& path) {
    const size_t at = x.find("<Track path=\"" + path + "\"");
    if (at == std::string::npos) return;
    const size_t end = x.find("</Track>", at);
    if (end == std::string::npos) return;
    size_t b = x.rfind('\n', at);
    b        = b == std::string::npos ? at : b + 1;
    size_t e = end + 8;
    while (e < x.size() && (x[e] == '\r' || x[e] == '\n')) ++e;
    x.erase(b, e - b);
}
std::string num(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

std::string make_intro(std::string x) {
    // in start_location_000's space (x right, y up, z on along the track; the front row's first slot): the camera
    // 24 m ahead of the front row and to its right, low, looking back at it
    const float cam[3] = {3.5f, 1.1f, 24.f}, target[3] = {-1.2f, 1.0f, 0.f};
    const float d[3]     = {target[0] - cam[0], target[1] - cam[1], target[2] - cam[2]};
    const float dist     = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float panel[3] = {cam[0] + d[0] * 4.f / dist, cam[1] + d[1] * 4.f / dist, cam[2] + d[2] * 4.f / dist};
    const char* space    = "route:start_location_000";
    bool ok              = true;
    auto place = [&](const char* name, const float p[3]) {
        ok = set_attr(x, name, "space", space) && ok;
        ok = set_attr(x, name, "PosX", num(p[0])) && ok;
        ok = set_attr(x, name, "PosY", num(p[1])) && ok;
        ok = set_attr(x, name, "PosZ", num(p[2])) && ok;
    };
    place("IntroCam_01", cam);
    place("IntroCam_01_Target", target);
    place("PreRace_UIPanel", panel);
    ok = set_attr(x, "IntroCam_01", "Roll", "0") && ok;
    ok = set_attr(x, "IntroCam_01", "FocalDistance", num(dist)) && ok;
    ok = set_attr(x, "IntroCam_01", "Aperture", "8") && ok;
    ok = set_attr(x, "PreRace_UIPanel", "Yaw", num(std::atan2(d[0], d[2]))) && ok;
    ok = set_attr(x, "PreRace_UIPanel", "Pitch", num(std::atan2(-d[1], std::hypot(d[0], d[2])))) && ok;
    if (!ok) return {};
    // no streaming zones asked for (the stock scene's, route 10000's, are the map place's)
    if (const size_t s = x.find("SpecificRouteID=\""); s != std::string::npos) x.erase(s + 17, x.find('"', s + 17) - (s + 17));
    // the shot's moves at the map place out; a slow slide sideways instead, the panel with the camera
    for (const char* t : {"SceneRoot.IntroCam_01.PosX", "SceneRoot.IntroCam_01.PosY", "SceneRoot.IntroCam_01.PosZ",
                          "SceneRoot.IntroCam_01.FocalDistance", "SceneRoot.IntroCam_01_Target.PosX", "SceneRoot.IntroCam_01_Target.PosY",
                          "SceneRoot.IntroCam_01_Target.PosZ"})
        drop_track(x, t);
    const size_t tl = x.find("</Timeline>");
    if (tl == std::string::npos) return {};
    const std::string nl = x.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string add;
    const std::pair<const char*, float> slides[] = {{"IntroCam_01", cam[0]}, {"PreRace_UIPanel", panel[0]}};
    for (const auto& [name, px] : slides)
        add += "    <Track path=\"SceneRoot." + std::string(name) + ".PosX\">" + nl + "      <Key time=\"0.5\" value=\"" + num(px) + "\" />" + nl +
               "      <Key time=\"5.5\" value=\"" + num(px - 2.f) + "\" />" + nl + "    </Track>" + nl;
    const size_t line = x.rfind('\n', tl);
    x.insert(line == std::string::npos ? tl : line + 1, add);
    return x;
}

} // namespace

std::string media_zip_file(const char* zip, const char* name) {
    const wchar_t* game = g_api->game_dir;
    if (!game || !*game) return {};
    std::wstring path = std::wstring(game) + L"\\media\\";
    for (const char* c = zip; *c; ++c) path += static_cast<wchar_t>(*c);
    return zip_read(path, name);
}

void intro_init(const int* routes, int count) {
    const wchar_t* game = g_api->game_dir;
    if (!game || !*game) return logf("intro: the game's folder isn't known; EventLab's races open with the game's own shot");
    const std::string stock = zip_read(std::wstring(game) + L"\\media\\Cinematics.zip", "Global/PreRace_Intro_Complete.xml");
    if (stock.empty()) return logf("intro: the game's race intro couldn't be read; EventLab's races open with the game's own shot");
    const std::string mine = make_intro(stock);
    if (mine.empty()) return logf("intro: the game's race intro isn't as expected; EventLab's races open with the game's own shot");
    int written = 0;
    for (int i = 0; i < count; ++i) {
        char path[96];
        std::snprintf(path, sizeof path, "Cinematics/Global/RouteSpecific/%d/PreRace_Intro_Complete.xml", routes[i]);
        written += g_api->set_file(g_mod, path, mine.data(), mine.size()) != 0;
    }
    logf("intro: the race intro at the start line for EventLab's %d route ids (%d written)", count, written);
}

} // namespace el
