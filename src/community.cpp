// Sharing events and prefabs on the CommunityGarage community server (docs/community.md): the server's EventLab
// requests, made on threads of EventLab's (WinHTTP), never the game's.
//
// The server and the player's key are the CommunityGarage mod's: <azimuth>\communitygarage\server.ini ([server] host,
// port, scheme) and communitygarage\account.ini ([account] key; older versions kept it in server.ini). Sent as every
// CommunityGarage request sends them (X-CT-Key, X-CT-Name), so the server's accounts, limits and bans apply.
// Pictures go up as JPEG (the event's or prefab's 512 x 256 photo, from its .swatchbin: a fifth of a PNG's size) and
// come down as JPEG or PNG (shared before JPEG), made the game's texture again (pictures.cpp); each one shown is kept in
// community\pictures\<id>.img, so FAVORITES and HISTORY show them with the server away.
#include "community.hpp"

#include "eventlab.hpp"
#include "layout.hpp"
#include "pictures.hpp"

#include <windows.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <fstream>
#include <sstream>

namespace el {
namespace {

// ---- the server ----------------------------------------------------------------------------------------------
struct Server {
    std::wstring host;
    INTERNET_PORT port = 443;
    bool https         = true;
    bool insecure      = false;   // insecure_tls=1: a certificate that doesn't check out is taken (a test server's own)
    std::string prefix;           // path_prefix: the server under a path ("/cg")
    std::string key;
};

std::string azimuth_dir() {   // fh2-mods' folder's parent
    std::string d = eventlab_folder("");   // fh2-mods\EventLab\  (a trailing separator or not)
    while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
    for (int up = 0; up < 2 && !d.empty(); ++up) d = d.substr(0, d.find_last_of("\\/"));   // ...\EventLab -> fh2-mods -> azimuth
    return d;
}

std::string ini(const std::string& path, const char* section, const char* key) {
    char b[512] = {};
    GetPrivateProfileStringA(section, key, "", b, sizeof b, path.c_str());
    std::string s = b;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

// The server: CommunityGarage's (its server.ini) when the mod's there, else EventLab.ini's [Community] (the community
// server's own address by default). The key is CommunityGarage's only: without the mod there's none, and the server
// answers its reads (the lists, pictures, events' files) without one; sharing, reporting and removing need it.
bool server(Server* out) {
    const std::string dir = azimuth_dir() + "\\communitygarage\\";
    std::string host = ini(dir + "server.ini", "server", "host");
    std::string port, scheme;
    if (!host.empty()) {
        port   = ini(dir + "server.ini", "server", "port");
        scheme = ini(dir + "server.ini", "server", "scheme");
    } else {
        host   = ini_string("Community", "Host", "forza.imnotmental.com");
        port   = ini_string("Community", "Port", "443");
        scheme = ini_string("Community", "Scheme", "https");
    }
    if (host.empty()) return false;
    out->host.assign(host.begin(), host.end());
    out->https               = scheme.empty() || _stricmp(scheme.c_str(), "https") == 0;
    out->port                = static_cast<INTERNET_PORT>(port.empty() ? (out->https ? 443 : 80) : std::atoi(port.c_str()));
    out->insecure            = ini(dir + "server.ini", "server", "insecure_tls") == "1";
    out->prefix              = GetFileAttributesA((dir + "server.ini").c_str()) != INVALID_FILE_ATTRIBUTES ? ini(dir + "server.ini", "server", "path_prefix")
                                                                                                           : ini_string("Community", "PathPrefix", "");
    while (!out->prefix.empty() && out->prefix.back() == '/') out->prefix.pop_back();
    if (!out->prefix.empty() && out->prefix[0] != '/') out->prefix.insert(out->prefix.begin(), '/');
    out->key                 = ini(dir + "account.ini", "account", "key");
    if (out->key.empty()) out->key = ini(dir + "server.ini", "account", "key");
    return true;   // (a key or not: community_can_share says)
}

struct Answer {
    int status = 0;   // 0: no answer (no connection)
    std::string body;
};

// What's taken from the server is checked here too, whatever the server checked (a server that's been tampered with,
// or something posing as it, can't hand the game more than EventLab itself would make): answers at most kMaxAnswer,
// a picture's PNG at most kMaxPicture, an event or prefab within the editor's own limits (checked_file).
constexpr size_t kMaxAnswer = 4u << 20, kMaxPicture = 1u << 20;
// One request; `body` sent as is (JSON) when it isn't empty.
Answer request(const Server& sv, const wchar_t* verb, const std::string& path, const std::string& body = "") {
    Answer a;
    HINTERNET s = WinHttpOpen(L"EventLab", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return a;
    WinHttpSetTimeouts(s, 10000, 10000, 20000, 30000);
    HINTERNET c = WinHttpConnect(s, sv.host.c_str(), sv.port, 0);
    const std::string full = sv.prefix + path;
    const std::wstring wpath(full.begin(), full.end());
    HINTERNET r = c ? WinHttpOpenRequest(c, verb, wpath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         sv.https ? WINHTTP_FLAG_SECURE : 0)
                    : nullptr;
    if (r && sv.https && sv.insecure) {
        DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                      SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        WinHttpSetOption(r, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof flags);
    }
    if (r) {
        std::string h = sv.key.empty() ? std::string() : "X-CT-Key: " + sv.key + "\r\n";   // no key: the reads only
        const std::string name = creator_name();
        if (!name.empty() && std::all_of(name.begin(), name.end(), [](char ch) { return ch >= 0x20 && ch < 0x7F; })) h += "X-CT-Name: " + name + "\r\n";
        if (!body.empty()) h += "Content-Type: application/json\r\n";
        const std::wstring wh(h.begin(), h.end());
        if (WinHttpSendRequest(r, wh.c_str(), static_cast<DWORD>(-1L), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                               static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
            WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, len = sizeof code;
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
            a.status = static_cast<int>(code);
            for (DWORD n = 0; WinHttpQueryDataAvailable(r, &n) && n > 0;) {
                std::string chunk(n, '\0');
                DWORD got = 0;
                if (!WinHttpReadData(r, chunk.data(), n, &got) || got == 0) break;
                a.body.append(chunk.data(), got);
                if (a.body.size() > kMaxAnswer) {   // more than anything of ours: not taken at all
                    a.status = 0;
                    a.body.clear();
                    break;
                }
            }
        }
        WinHttpCloseHandle(r);
    }
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return a;
}

// ---- JSON (the server's answers) ----------------------------------------------------------------------------
struct Json {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    double num = 0;
    bool b     = false;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json* get(const char* k) const {
        for (const auto& [key, v] : obj)
            if (key == k) return &v;
        return nullptr;
    }
    std::string s(const char* k) const { const Json* v = get(k); return v && v->type == Str ? v->str : std::string(); }
    double n(const char* k) const { const Json* v = get(k); return v && v->type == Num ? v->num : 0; }
    bool t(const char* k) const { const Json* v = get(k); return v && v->type == Bool && v->b; }
};

struct Parser {
    const std::string& s;
    size_t i = 0;
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i; }
    bool lit(const char* w) {
        const size_t n = std::strlen(w);
        if (s.compare(i, n, w) != 0) return false;
        i += n;
        return true;
    }
    bool string(std::string* out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') {
                *out += c;
                continue;
            }
            if (i >= s.size()) return false;
            c = s[i++];
            switch (c) {
                case 'n': *out += '\n'; break;
                case 't': *out += '\t'; break;
                case 'r': *out += '\r'; break;
                case 'b': *out += '\b'; break;
                case 'f': *out += '\f'; break;
                case 'u': {
                    if (i + 4 > s.size()) return false;
                    unsigned cp = std::strtoul(s.substr(i, 4).c_str(), nullptr, 16);
                    i += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {   // a pair
                        const unsigned lo = std::strtoul(s.substr(i + 2, 4).c_str(), nullptr, 16);
                        i += 6;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (cp < 0x80) *out += static_cast<char>(cp);
                    else if (cp < 0x800) *out += static_cast<char>(0xC0 | cp >> 6), *out += static_cast<char>(0x80 | (cp & 0x3F));
                    else if (cp < 0x10000)
                        *out += static_cast<char>(0xE0 | cp >> 12), *out += static_cast<char>(0x80 | (cp >> 6 & 0x3F)), *out += static_cast<char>(0x80 | (cp & 0x3F));
                    else
                        *out += static_cast<char>(0xF0 | cp >> 18), *out += static_cast<char>(0x80 | (cp >> 12 & 0x3F)),
                            *out += static_cast<char>(0x80 | (cp >> 6 & 0x3F)), *out += static_cast<char>(0x80 | (cp & 0x3F));
                    break;
                }
                default: *out += c;
            }
        }
        if (i >= s.size()) return false;
        ++i;
        return true;
    }
    bool value(Json* v, int depth = 0) {
        if (depth > 32) return false;
        ws();
        if (i >= s.size()) return false;
        const char c = s[i];
        if (c == '{') {
            v->type = Json::Obj;
            ++i, ws();
            if (i < s.size() && s[i] == '}') return ++i, true;
            for (;;) {
                ws();
                std::string k;
                if (!string(&k)) return false;
                ws();
                if (i >= s.size() || s[i++] != ':') return false;
                Json e;
                if (!value(&e, depth + 1)) return false;
                v->obj.emplace_back(std::move(k), std::move(e));
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                return i < s.size() && s[i++] == '}';
            }
        }
        if (c == '[') {
            v->type = Json::Arr;
            ++i, ws();
            if (i < s.size() && s[i] == ']') return ++i, true;
            for (;;) {
                Json e;
                if (!value(&e, depth + 1)) return false;
                v->arr.push_back(std::move(e));
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                return i < s.size() && s[i++] == ']';
            }
        }
        if (c == '"') return v->type = Json::Str, string(&v->str);
        if (lit("true")) return v->type = Json::Bool, v->b = true, true;
        if (lit("false")) return v->type = Json::Bool, true;
        if (lit("null")) return true;
        char* end    = nullptr;
        v->num  = std::strtod(s.c_str() + i, &end);
        if (end == s.c_str() + i) return false;
        v->type = Json::Num;
        i       = static_cast<size_t>(end - s.c_str());
        return true;
    }
};
bool parse(const std::string& text, Json* out) {
    Parser p{text};
    return p.value(out);
}

// An event's or prefab's file from the server, within what EventLab's own editor makes: its format, at most 400 objects
// (the editor's budget) with names of the catalog's kind ([A-Za-z0-9_:. -]) and finite numbers, a route of at most 100
// gates and 60000 line numbers. Anything else isn't written or loaded.
// A shared file's share code, kept in the file itself: "share_code": "482913057" first in it (MY PREFABS' search reads
// it; EventLab's readers skip keys they don't know). It isn't sent with the file when it's shared.
std::string code_digits(const std::string& s) {
    std::string d;
    for (const char c : s)
        if (c >= '0' && c <= '9') d += c;
    return d;
}
std::string without_share_code(std::string data) {
    const size_t k = data.find("\"share_code\"");
    if (k == std::string::npos) return data;
    const size_t q1 = data.find('"', k + 12), q2 = q1 == std::string::npos ? q1 : data.find('"', q1 + 1);
    if (q2 == std::string::npos) return data;
    size_t end = q2 + 1;
    while (end < data.size() && data[end] && std::strchr(" \r\n\t", data[end])) ++end;
    if (end < data.size() && data[end] == ',') ++end;
    data.erase(k, end - k);
    return data;
}
bool read_all(const std::string& path, std::string* out);
void keep_share_code(const std::string& path, const std::string& code) {
    const std::string d = code_digits(code);
    std::string data;
    if (d.empty() || !read_all(path, &data)) return;
    data            = without_share_code(data);
    const size_t at = data.find('{');
    if (at == std::string::npos) return;
    data.insert(at + 1, "\"share_code\":\"" + d + "\",");
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(data.data(), 1, data.size(), f);
        std::fclose(f);
    }
}

bool checked_file(const Json& j, const char* format) {
    if (j.type != Json::Obj || j.s("format") != format) return false;
    auto finite = [](const Json& v) { return v.type == Json::Num && std::isfinite(v.num) && std::fabs(v.num) < 1e6; };
    auto three = [&](const Json* v) { return v && v->type == Json::Arr && v->arr.size() == 3 && finite(v->arr[0]) && finite(v->arr[1]) && finite(v->arr[2]); };
    const Json* props = j.get("props");
    if (!props || props->type != Json::Arr || props->arr.size() > 400) return false;
    for (const Json& p : props->arr) {
        const std::string n = p.s("name");
        if (n.empty() || n.size() > 80 || !three(p.get("pos")) || !three(p.get("rot"))) return false;
        for (const char c : n)
            if (!std::isalnum(static_cast<unsigned char>(c)) && !std::strchr("_:. -", c)) return false;
    }
    if (const Json* r = j.get("route")) {
        if (r->type != Json::Obj) return false;
        const Json* gates = r->get("gates");
        const Json* line  = r->get("line");
        if (gates && (gates->type != Json::Arr || gates->arr.size() > 100)) return false;
        if (gates)
            for (const Json& g : gates->arr)
                if (!three(g.get("pos"))) return false;
        if (line && (line->type != Json::Arr || line->arr.size() > 60000 || line->arr.size() % 3)) return false;
        if (line)
            for (const Json& v : line->arr)
                if (!finite(v)) return false;
    }
    return true;
}

std::string quote(const std::string& s) {   // a JSON string
    std::string o = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if (static_cast<unsigned char>(c) < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", static_cast<unsigned char>(c));
            o += b;
        } else o += c;
    }
    return o + '"';
}

std::string base64(const std::vector<uint8_t>& d) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    o.reserve((d.size() + 2) / 3 * 4);
    for (size_t i = 0; i < d.size(); i += 3) {
        const uint32_t v = d[i] << 16 | (i + 1 < d.size() ? d[i + 1] << 8 : 0) | (i + 2 < d.size() ? d[i + 2] : 0);
        o += t[v >> 18 & 63], o += t[v >> 12 & 63];
        o += i + 1 < d.size() ? t[v >> 6 & 63] : '=';
        o += i + 2 < d.size() ? t[v & 63] : '=';
    }
    return o;
}

// ---- pictures: PNG <-> 512 x 256 R G B A (WIC) ---------------------------------------------------------------
struct Com {
    bool ok;
    Com() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~Com() { if (ok) CoUninitialize(); }
};

template <class T> void release(T*& p) { if (p) p->Release(), p = nullptr; }

bool jpeg_encode(const uint8_t* rgba, int w, int h, std::vector<uint8_t>* out) {
    IWICImagingFactory* f = nullptr;
    IStream* st           = nullptr;
    IWICBitmapEncoder* e  = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &st)) && SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &e)) &&
              SUCCEEDED(e->Initialize(st, WICBitmapEncoderNoCache));
    IPropertyBag2* bag = nullptr;
    ok = ok && SUCCEEDED(e->CreateNewFrame(&fr, &bag));
    if (ok && bag) {   // quality 0.85 (a photo of a route or a prefab: no difference to see, a fifth of the PNG)
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v;
        VariantInit(&v);
        v.vt     = VT_R4;
        v.fltVal = 0.85f;
        bag->Write(1, &opt, &v);
    }
    ok = ok && SUCCEEDED(fr->Initialize(bag)) &&
              SUCCEEDED(fr->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)));
    // the JPEG encoder takes B G R (a photo: no alpha)
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    ok = ok && SUCCEEDED(fr->SetPixelFormat(&fmt)) && fmt == GUID_WICPixelFormat24bppBGR;
    std::vector<uint8_t> bgr(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0, k = 0; k < bgr.size(); i += 4, k += 3) bgr[k] = rgba[i + 2], bgr[k + 1] = rgba[i + 1], bgr[k + 2] = rgba[i];
    ok = ok && SUCCEEDED(fr->WritePixels(static_cast<UINT>(h), static_cast<UINT>(w * 3), static_cast<UINT>(bgr.size()), bgr.data())) &&
         SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit());
    if (ok) {
        HGLOBAL g = nullptr;
        ok = SUCCEEDED(GetHGlobalFromStream(st, &g));
        STATSTG stat{};
        ok = ok && SUCCEEDED(st->Stat(&stat, STATFLAG_NONAME));
        if (ok) {
            const auto* p = static_cast<const uint8_t*>(GlobalLock(g));
            out->assign(p, p + stat.cbSize.QuadPart);
            GlobalUnlock(g);
        }
    }
    if (bag) bag->Release();
    release(fr), release(e), release(st), release(f);
    return ok;
}

bool image_decode(const std::string& png, std::vector<uint8_t>* rgba) {   // scaled to 512 x 256
    IWICImagingFactory* f      = nullptr;
    IWICStream* st             = nullptr;
    IWICBitmapDecoder* d       = nullptr;
    IWICBitmapFrameDecode* fr  = nullptr;
    IWICBitmapScaler* sc       = nullptr;
    IWICFormatConverter* conv  = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) && SUCCEEDED(f->CreateStream(&st)) &&
              SUCCEEDED(st->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(png.data())), static_cast<DWORD>(png.size()))) &&
              SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) &&
              SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, kPictureW, kPictureH, WICBitmapInterpolationModeFant)) &&
              SUCCEEDED(f->CreateFormatConverter(&conv)) &&
              SUCCEEDED(conv->Initialize(sc, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    if (ok) {
        rgba->assign(static_cast<size_t>(kPictureW) * kPictureH * 4, 0);
        ok = SUCCEEDED(conv->CopyPixels(nullptr, kPictureW * 4, static_cast<UINT>(rgba->size()), rgba->data()));
    }
    release(conv), release(sc), release(fr), release(d), release(st), release(f);
    return ok;
}

bool read_all(const std::string& path, std::string* out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char b[65536];
    for (size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) out->append(b, n);
    std::fclose(f);
    return true;
}

// ---- state -----------------------------------------------------------------------------------------------------
std::mutex g_mu;
CommunityList g_list;
std::atomic<uint32_t> g_list_ask{0};   // the newest list asked for: older answers are dropped
std::atomic<int> g_busy{0};
std::string g_note;
std::atomic<void (*)()> g_changed{nullptr};
std::atomic<bool> g_relist{false};   // something of the player's taken off the server: the list's out of date
void changed() {
    if (auto fn = g_changed.load()) fn();
}

void note(const std::string& s) {
    logf("community: %s", s.c_str());
    {
        std::scoped_lock lk{g_mu};
        g_note = s;
    }
    changed();
}

std::string no_answer(const Answer& a) {   // the player's reason for a failed request
    if (a.status == 0)
        // L10N(max=90): a note when the community server didn't answer
        return FH2_TR(g_api, g_mod, "community.note.noanswer", "The community server didn't answer. Try again later.");
    if (a.status == 429)
        // L10N(max=90): a note when the player has shared as much as the server allows today
        return FH2_TR(g_api, g_mod, "community.note.limit", "You've shared as much as you can today. Try again tomorrow.");
    if (a.status == 401 || a.status == 403)
        // L10N(max=90): a note when the community server refused the player's account
        return FH2_TR(g_api, g_mod, "community.note.refused", "The community server refused your account.");
    Json j;
    if (parse(a.body, &j) && !j.s("error").empty())
        // L10N(max=120): a note when the community server refused something; {reason} is the server's reason (English)
        return fh2_fill(FH2_TR(g_api, g_mod, "community.note.error", "The community server refused it: {reason}"), {{"reason", j.s("error")}});
    // L10N(max=90): a note when the community server answered with an error; {code} is its number
    return fh2_fill(FH2_TR(g_api, g_mod, "community.note.http", "The community server had a problem ({code})."), {{"code", std::to_string(a.status)}});
}

std::string info_line(const Json& it) {
    const Json* in = it.get("info");
    if (!in) return "";
    if (it.s("kind") == "event") {
        const std::string type = in->s("type") == "circuit"
                                     // L10N(max=12): an event's type on its tile in COMMUNITY (capitals)
                                     ? FH2_TR(g_api, g_mod, "community.info.circuit", "CIRCUIT")
                                     // L10N(max=12): an event's type on its tile in COMMUNITY (capitals)
                                     : FH2_TR(g_api, g_mod, "community.info.sprint", "SPRINT");
        // L10N(max=40): an event's details on its tile in COMMUNITY; {type} is CIRCUIT or SPRINT, {km} its length, {n} its objects
        return fh2_fill(FH2_TR(g_api, g_mod, "community.info.event", "{type}, {km} KM, {n} OBJECTS"),
                        {{"type", type}, {"km", fh2_number(g_api, in->n("length") / 1000.0, 1)}, {"n", std::to_string(static_cast<int>(in->n("props")))}});
    }
    // L10N(max=40): a prefab's details on its tile in COMMUNITY; {n} is how many objects it has
    return fh2_fill(FH2_TR(g_api, g_mod, "community.info.prefab", "{n} OBJECTS"), {{"n", std::to_string(static_cast<int>(in->n("props")))}});
}

// A file name not taken yet in `kind`'s folder: the title, made a file name, then " 2", " 3"...
std::string free_name(const char* kind, const std::string& title, int id) {
    std::string base;
    for (const char c : title) base += (std::strchr("\\/:*?\"<>|", c) || static_cast<unsigned char>(c) < 0x20) ? ' ' : c;
    while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
    while (!base.empty() && base.front() == ' ') base.erase(0, 1);
    if (base.empty()) base = "community-" + std::to_string(id);
    if (base.size() > 60) base.resize(60);
    const std::string dir = eventlab_folder(kind) + "\\";
    std::string name = base;
    for (int k = 2; GetFileAttributesA((dir + name + ".json").c_str()) != INVALID_FILE_ATTRIBUTES && k < 1000; ++k) name = base + " " + std::to_string(k);
    return name;
}

void run(void (*fn)(void*), void* arg) {   // on a thread of its own; counted while it runs
    ++g_busy;
    std::thread([fn, arg] {
        Com com;
        fn(arg);
        --g_busy;
    }).detach();
}

std::string picture_cache(int id) {
    const std::string dir = eventlab_folder("community") + "\\pictures";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\" + std::to_string(id) + ".img";
}
// The list's pictures, one by one into their slots (while it's still the list asked for)
void fetch_pictures(const Server& sv, uint32_t ask) {
    for (int i = 0;; ++i) {
        int id = 0;
        {
            std::scoped_lock lk{g_mu};
            if (g_list_ask.load() != ask || i >= static_cast<int>(g_list.items.size())) return;
            id = g_list.items[static_cast<size_t>(i)].id;
        }
        const Answer pic = request(sv, L"GET", "/eventlab/picture/" + std::to_string(id) + ".png");
        std::vector<uint8_t> rgba;
        bool ok = pic.status == 200 && pic.body.size() <= kMaxPicture && image_decode(pic.body, &rgba);
        const std::string cache = picture_cache(id);
        if (ok) {   // kept for when the server's away
            if (FILE* f = std::fopen(cache.c_str(), "wb")) std::fwrite(pic.body.data(), 1, pic.body.size(), f), std::fclose(f);
        } else if (std::string kept; read_all(cache, &kept) && kept.size() <= kMaxPicture) {
            ok = image_decode(kept, &rgba);
        }
        tracef("community: picture %d: %d, %zu bytes%s", id, pic.status, pic.body.size(), ok ? "" : " (not shown)");
        {
            std::scoped_lock lk{g_mu};
            if (g_list_ask.load() != ask) return;
            pictures_community_put(static_cast<int>(ask % 3), i, ok ? rgba.data() : nullptr);
            g_list.items[static_cast<size_t>(i)].picture = ok;
            g_list.items[static_cast<size_t>(i)].tried   = true;
            ++g_list.serial;
        }
        changed();
    }
}

// FAVORITES and HISTORY: community events kept on this PC, newest first: fh2-mods\EventLab\community\favorites.json,
// history.json, an array of {id, title, creator, info, description, track, code}. (The tab-separated .txt files of
// before are read once and written again as JSON.)
std::mutex g_local_mu;
std::string local_path(const char* which, const char* ext = ".json") { return eventlab_folder("community") + "\\" + which + ext; }
std::string clean(const std::string& s) {
    std::string o = s;
    for (char& c : o)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return o;
}
void local_write(const char* which, const std::vector<CommunityItem>& items);
std::vector<CommunityItem> local_read_txt(const char* which) {   // the old tab-separated lines
    std::vector<CommunityItem> out;
    std::string text;
    if (!read_all(local_path(which, ".txt"), &text)) return out;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::vector<std::string> f;
        for (size_t b = at; b <= nl;) {
            size_t t = text.find('\t', b);
            if (t == std::string::npos || t > nl) t = nl;
            f.push_back(clean(text.substr(b, t - b)));
            b = t + 1;
        }
        at = nl + 1;
        if (f.size() < 5 || std::atoi(f[0].c_str()) <= 0) continue;
        CommunityItem it;
        it.id = std::atoi(f[0].c_str()), it.kind = "event", it.title = f[1], it.creator = f[2], it.info = f[3], it.description = f[4];
        if (f.size() > 5 && std::atoi(f[5].c_str()) > 0) it.track = std::atoi(f[5].c_str());
        if (f.size() > 6) it.code = f[6];
        while (!it.code.empty() && it.code.back() == ' ') it.code.pop_back();
        while (!it.description.empty() && it.description.back() == ' ') it.description.pop_back();
        out.push_back(std::move(it));
    }
    return out;
}
std::vector<CommunityItem> local_read(const char* which) {
    std::vector<CommunityItem> out;
    std::string text;
    Json j;
    if (!read_all(local_path(which), &text)) {
        out = local_read_txt(which);
        if (!out.empty()) {
            local_write(which, out);
            MoveFileExA(local_path(which, ".txt").c_str(), local_path(which, ".txt.old").c_str(), MOVEFILE_REPLACE_EXISTING);
        }
        return out;
    }
    if (!parse(text, &j) || j.type != Json::Arr) return out;
    for (const Json& e : j.arr) {
        CommunityItem it;
        it.id = static_cast<int>(e.n("id"));
        if (it.id <= 0) continue;
        it.kind = "event", it.title = e.s("title"), it.creator = e.s("creator"), it.info = e.s("info"), it.description = e.s("description");
        it.code = e.s("code");
        if (e.n("track") > 0) it.track = static_cast<int>(e.n("track"));
        it.popularity = static_cast<int>(e.n("popularity"));
        out.push_back(std::move(it));
    }
    return out;
}
void local_write(const char* which, const std::vector<CommunityItem>& items) {
    std::string text = "[\n";
    for (size_t i = 0; i < items.size(); ++i) {
        const CommunityItem& it = items[i];
        text += "  {\"id\": " + std::to_string(it.id) + ", \"title\": " + quote(it.title) + ", \"creator\": " + quote(it.creator) + ", \"info\": " +
                quote(it.info) + ", \"description\": " + quote(it.description) + ", \"track\": " + std::to_string(it.track) + ", \"code\": " + quote(it.code) + ", \"popularity\": " + std::to_string(it.popularity) +
                "}" + (i + 1 < items.size() ? ",\n" : "\n");
    }
    text += "]\n";
    const std::string path = local_path(which), part = path + ".part";
    if (FILE* f = std::fopen(part.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
        MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

} // namespace

std::vector<CommunityItem> community_favorites() {
    std::scoped_lock lk{g_local_mu};
    return local_read("favorites");
}
bool community_is_favorite(int id) {
    std::scoped_lock lk{g_local_mu};
    for (const CommunityItem& it : local_read("favorites"))
        if (it.id == id) return true;
    return false;
}
bool community_toggle_favorite(const CommunityItem& it) {
    std::scoped_lock lk{g_local_mu};
    std::vector<CommunityItem> fav = local_read("favorites");
    const auto was = std::find_if(fav.begin(), fav.end(), [&](const CommunityItem& f) { return f.id == it.id; });
    const bool now = was == fav.end();
    if (now) fav.insert(fav.begin(), it);
    else fav.erase(was);
    local_write("favorites", fav);
    // counted on the server too (its POPULARITY: how many players have it in their FAVORITES), with an account
    struct Fav {
        int id;
        bool on;
    };
    run(
        [](void* p) {
            std::unique_ptr<Fav> f(static_cast<Fav*>(p));
            Server sv;
            if (!server(&sv) || sv.key.empty()) return;
            const Answer ans = request(sv, L"POST", "/eventlab/favorite/" + std::to_string(f->id), f->on ? "{\"on\":true}" : "{\"on\":false}");
            tracef("community: favourite %d %s: %d %s", f->id, f->on ? "on" : "off", ans.status, ans.body.substr(0, 80).c_str());
        },
        new Fav{it.id, now});
    return now;
}
std::vector<CommunityItem> community_history() {
    std::scoped_lock lk{g_local_mu};
    return local_read("history");
}
void community_history_add(const CommunityItem& it) {
    std::scoped_lock lk{g_local_mu};
    std::vector<CommunityItem> h = local_read("history");
    h.erase(std::remove_if(h.begin(), h.end(), [&](const CommunityItem& x) { return x.id == it.id; }), h.end());
    h.insert(h.begin(), it);
    if (h.size() > static_cast<size_t>(kCommunityItems)) h.resize(kCommunityItems);
    local_write("history", h);
}
void community_show(const std::vector<CommunityItem>& items) {
    const uint32_t ask = ++g_list_ask;
    {
        std::scoped_lock lk{g_mu};
        g_list.loading = false;
        g_list.error.clear();
        g_list.items.assign(items.begin(), items.begin() + static_cast<std::ptrdiff_t>(std::min(items.size(), static_cast<size_t>(kCommunityItems))));
        for (CommunityItem& it : g_list.items) it.picture = false;
        g_list.more = false;
        ++g_list.serial;
    }
    changed();
    run(
        [](void* p) {
            const uint32_t ask = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
            Server sv;
            if (server(&sv)) fetch_pictures(sv, ask);
        },
        reinterpret_cast<void*>(static_cast<uintptr_t>(ask)));
}

std::string community_location(int track) {
    switch (track) {
        // L10N(max=24): an event's map, in capitals: the game's main map (France and Italy)
        case 542: return FH2_TR(g_api, g_mod, "community.map.mainland", "MAINLAND");
        // L10N(max=24): an event's map, in capitals: the Storm Island expansion
        case 549: return FH2_TR(g_api, g_mod, "community.map.stormisland", "STORM ISLAND");
        default: break;
    }
    // L10N(max=24): an event's map when it's one EventLab doesn't know by name (an add-on's); {id} is its number
    return fh2_fill(FH2_TR(g_api, g_mod, "community.map.other", "MAP {id}"), {{"id", std::to_string(track)}});
}

std::string community_can_share() {
    Server sv;
    if (server(&sv) && !sv.key.empty()) return "";
    // L10N(max=200): when a player without the CommunityGarage mod tries to share, report or remove; CommunityGarage is a mod's name
    return FH2_TR(g_api, g_mod, "community.needcg",
                  "Sharing, reporting and removing need the CommunityGarage mod (its account). Without it you can still find and race shared events.");
}

std::string community_unavailable() {
    Server sv;
    if (server(&sv)) return "";
    // L10N(max=160): shown in COMMUNITY (and on SHARE) when the CommunityGarage mod's server isn't set up; CommunityGarage is a mod's name
    return FH2_TR(g_api, g_mod, "community.unavailable", "Sharing needs the CommunityGarage mod, with its community server set up.");
}

std::string url_encode(const std::string& in) {
    std::string q;
    for (const unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') q += static_cast<char>(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            q += b;
        }
    }
    return q;
}
std::string g_find;   // the search menu's fields, encoded, for community_list (the UI thread's)
void community_find(const std::string& kind, const std::string& name, const std::string& creator, const std::string& code, const std::string& sort) {
    g_find = (name.empty() ? "" : "&name=" + url_encode(name)) + (creator.empty() ? "" : "&creator=" + url_encode(creator)) +
             (code.empty() ? "" : "&code=" + url_encode(code)) + (sort == "popularity" || sort == "downloads" ? "&sort=" + sort : std::string());
    community_list(kind, "", false);
    g_find.clear();
}
void community_list(const std::string& kind, const std::string& query, bool mine, const std::string& by) {
    const uint32_t ask = ++g_list_ask;
    {
        std::scoped_lock lk{g_mu};
        g_list.loading = true;
        g_list.error.clear();
        g_list.items.clear();   // (the last list's tiles go as the new one's asked for)
        g_list.more = false;
        ++g_list.serial;
    }
    changed();
    struct Args {
        uint32_t ask;
        std::string path;
    };
    std::string q;
    for (const unsigned char c : query) {   // the search, URL-encoded
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') q += static_cast<char>(c);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", c);
            q += b;
        }
    }
    auto* args = new Args{ask, "/eventlab/list?kind=" + kind + "&q=" + q + "&page=0" + (mine ? "&mine=1" : "") +
                           (by == "name" || by == "creator" || by == "code" ? "&by=" + by : std::string()) + g_find};
    run(
        [](void* p) {
            std::unique_ptr<Args> a(static_cast<Args*>(p));
            Server sv;
            CommunityList got;
            Json j;
            const Answer ans = server(&sv) ? request(sv, L"GET", a->path) : Answer{};
            if (ans.status != 200 || !parse(ans.body, &j) || !j.get("items")) got.error = ans.status == 200 ? "?" : no_answer(ans);
            else {
                for (const Json& it : j.get("items")->arr) {
                    if (got.items.size() >= static_cast<size_t>(kCommunityItems)) break;
                    CommunityItem c;
                    c.id          = static_cast<int>(it.n("id"));
                    c.kind        = it.s("kind");
                    c.title       = it.s("title");
                    c.description = it.s("description");
                    c.creator     = it.s("creator");
                    c.date        = it.s("date");
                    c.downloads   = static_cast<int>(it.n("downloads"));
                    c.popularity  = static_cast<int>(it.n("popularity"));
                    c.code        = it.s("code");
                    c.mine        = it.t("mine");
                    c.hidden      = it.t("hidden");
                    c.info        = info_line(it);
                    if (const Json* in = it.get("info"); in && in->n("track") > 0) c.track = static_cast<int>(in->n("track"));
                    got.items.push_back(std::move(c));
                }
                got.more = j.t("more");
            }
            if (g_list_ask.load() != a->ask) return;   // asked again since
            {
                std::scoped_lock lk{g_mu};
                const uint32_t serial = g_list.serial + 1;
                g_list         = std::move(got);
                g_list.serial  = serial;
                g_list.loading = false;
            }
            changed();
            fetch_pictures(sv, a->ask);
        },
        args);
}

CommunityList community_list_now() {
    std::scoped_lock lk{g_mu};
    return g_list;
}

std::string community_own_share_code(const std::string& kind, const std::string& name) {
    std::string data;
    if (!read_all(eventlab_folder(kind == "event" ? "layouts" : "prefabs") + "\\" + name + ".json", &data)) return "";
    Json j;
    if (!parse(data, &j) || j.s("creator") != creator_name()) return "";
    const std::string d = code_digits(j.s("share_code"));
    return d.size() == 9 ? d : "";
}

void community_share(const std::string& kind, const std::string& name, bool update) {
    struct Args {
        std::string kind, name;
        bool update;
    };
    run(
        [](void* p) {
            std::unique_ptr<Args> a(static_cast<Args*>(p));
            const char* folder = a->kind == "event" ? "layouts" : "prefabs";
            const std::string base = eventlab_folder(folder) + "\\" + a->name;
            std::string data, pic, had;
            Json j;
            if (read_all(base + ".json", &data)) {
                if (Json old; parse(data, &old)) had = code_digits(old.s("share_code"));
                data = without_share_code(data);   // (its own, from an earlier share or download)
            }
            if (data.empty() || !parse(data, &j))
                // L10N(max=90): a note when SHARE couldn't read the event's or prefab's own file
                return note(FH2_TR(g_api, g_mod, "community.note.nofile", "Its file couldn't be read."));
            std::vector<uint8_t> rgba, png;
            if (!read_all(base + ".swatchbin", &pic) || !swatchbin_to_rgba(std::vector<uint8_t>(pic.begin(), pic.end()), &rgba) ||
                !jpeg_encode(rgba.data(), kPictureW, kPictureH, &png))
                // L10N(max=90): a note when SHARE found no picture to send (events and prefabs get one as they're saved)
                return note(FH2_TR(g_api, g_mod, "community.note.nopicture", "It has no picture yet: save it again to take one."));
            std::string title = a->name, description;
            if (const Json* r = j.get("route")) {
                if (!r->s("title").empty()) title = r->s("title");
                description = r->s("description");
            }
            if (title.size() > 40) title.resize(40);
            const std::string body = "{\"kind\":" + quote(a->kind) + ",\"title\":" + quote(title) + ",\"description\":" + quote(description) +
                                     ",\"data\":" + data + ",\"picture\":" + quote(base64(png)) + "}";
            Server sv;
            if (!server(&sv) || sv.key.empty()) return note(community_can_share());
            // UPDATE: the player's own share with the file's share code (found among theirs), replaced
            int update_id = 0;
            if (a->update && had.size() == 9) {
                const Answer mine = request(sv, L"GET", "/eventlab/list?kind=" + a->kind + "&mine=1&page=0&code=" + had);
                Json got;
                if (mine.status == 200 && parse(mine.body, &got))
                    if (const Json* items = got.get("items"); items && items->type == Json::Arr)
                        for (const Json& it : items->arr)
                            if (code_digits(it.s("code")) == had) update_id = static_cast<int>(it.n("id"));
                if (!update_id) logf("community: %s %s: none of the player's shares has code %s: shared as new", a->kind.c_str(), a->name.c_str(), had.c_str());
            }
            const Answer ans = update_id ? request(sv, L"POST", "/eventlab/update/" + std::to_string(update_id), body) : request(sv, L"POST", "/eventlab/share", body);
            logf("community: %s %s %s: %d %s", update_id ? "updated" : "shared", a->kind.c_str(), a->name.c_str(), ans.status, ans.body.substr(0, 200).c_str());
            if (ans.status != 200) return note(no_answer(ans));
            Json got;
            const std::string code = parse(ans.body, &got) ? community_code_text(got.s("code")) : std::string();
            keep_share_code(base + ".json", got.s("code"));
            if (update_id)
                // L10N(max=120): a note when the player's shared event or prefab was replaced by its new version; {name} is its title, {code} its share code (9 digits: 482 913 057)
                return note(fh2_fill(FH2_TR(g_api, g_mod, "community.note.updated", "{name} is updated in COMMUNITY. Its share code is still {code}."),
                                     {{"name", title}, {"code", code}}));
            if (code.empty())
                // L10N(max=90): a note when an event or prefab was shared; {name} is its title
                return note(fh2_fill(FH2_TR(g_api, g_mod, "community.note.shared", "{name} is shared: it's in COMMUNITY for everyone."), {{"name", title}}));
            // L10N(max=120): a note when an event or prefab was shared; {name} is its title, {code} its share code (9 digits: 482 913 057)
            note(fh2_fill(FH2_TR(g_api, g_mod, "community.note.sharedcode", "{name} is shared. Its share code is {code}: anyone can find it by searching for that."),
                          {{"name", title}, {"code", code}}));
        },
        new Args{kind, name, update});
}

// What was downloaded before (community\downloads.txt: "<id> <kind> <name>" a line), so the same one isn't saved twice
std::mutex g_downloads_mu;
std::string downloaded_as(int id, const std::string& kind) {
    std::scoped_lock lk{g_downloads_mu};
    std::ifstream in(community_folder() + "\\downloads.txt");
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        int n = 0;
        std::string k, name;
        if (ls >> n >> k && n == id && k == kind && std::getline(ls >> std::ws, name)) return name;
    }
    return "";
}
void note_download(int id, const std::string& kind, const std::string& name) {
    std::scoped_lock lk{g_downloads_mu};
    std::ofstream(community_folder() + "\\downloads.txt", std::ios::app) << id << ' ' << kind << ' ' << name << '\n';
}

void community_download(const CommunityItem& it) {
    run(
        [](void* p) {
            std::unique_ptr<CommunityItem> it(static_cast<CommunityItem*>(p));
            Server sv;
            if (!server(&sv)) return note(community_unavailable());
            const Answer ans = request(sv, L"GET", "/eventlab/item/" + std::to_string(it->id));
            Json j;
            const bool event = it->kind == "event";
            const char* in   = event ? "layouts" : "prefabs";
            // the same one already here: downloaded before and still there, or the player's own (shared from here)
            std::string have = downloaded_as(it->id, it->kind);
            if (have.empty() && it->mine) have = it->title;
            if (!have.empty() && GetFileAttributesA((eventlab_folder(in) + "\\" + have + ".json").c_str()) != INVALID_FILE_ATTRIBUTES) {
                logf("community: %s %d is here already as %s", it->kind.c_str(), it->id, have.c_str());
                return note(event
                                // L10N(max=90): a note when the player downloads an event they have already; {name} is its name in MY EVENTS
                                ? fh2_fill(FH2_TR(g_api, g_mod, "community.note.have.event", "{name} is in MY EVENTS already."), {{"name", have}})
                                // L10N(max=90): a note when the player downloads a prefab they have already; {name} is its name in MY PREFABS
                                : fh2_fill(FH2_TR(g_api, g_mod, "community.note.have.prefab", "{name} is in MY PREFABS already."), {{"name", have}}));
            }
            if (ans.status != 200 || !parse(ans.body, &j) || !checked_file(j, event ? "EventLab layout" : "EventLab prefab")) {
                logf("community: %s %d refused: %s", it->kind.c_str(), it->id, ans.status == 200 ? "not a file EventLab would make" : "no answer");
                return note(ans.status == 200 ? std::string(FH2_TR(g_api, g_mod, "community.note.badfile", "It isn't a file EventLab can use, so it wasn't saved.")) : no_answer(ans));   // L10N(max=90): a downloaded event or prefab failed EventLab's own checks
            }
            const char* folder     = event ? "layouts" : "prefabs";
            const std::string name = free_name(folder, it->title, it->id);
            const std::string path = eventlab_folder(folder) + "\\" + name + ".json";
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fwrite(ans.body.data(), 1, ans.body.size(), f);
                std::fclose(f);
            } else
                // L10N(max=90): a note when a downloaded event or prefab couldn't be saved
                return note(FH2_TR(g_api, g_mod, "community.note.nosave", "It couldn't be saved."));
            const Answer pic = request(sv, L"GET", "/eventlab/picture/" + std::to_string(it->id) + ".png");
            std::vector<uint8_t> rgba;
            if (pic.status == 200 && pic.body.size() <= kMaxPicture && image_decode(pic.body, &rgba)) pictures_put(folder, name, rgba.data());
            keep_share_code(path, it->code);
            note_download(it->id, it->kind, name);
            logf("community: downloaded %s %d as %s", it->kind.c_str(), it->id, name.c_str());
            note(event
                     // L10N(max=90): a note when an event was downloaded; {name} is its name in MY EVENTS
                     ? fh2_fill(FH2_TR(g_api, g_mod, "community.note.downloaded.event", "{name} is in MY EVENTS now."), {{"name", name}})
                     // L10N(max=90): a note when a prefab was downloaded; {name} is its name in PREFABS
                     // (the page is written as it opens: MY PREFABS shows it the next time PREFABS opens)
                     : fh2_fill(FH2_TR(g_api, g_mod, "community.note.downloaded.prefab2", "{name} is in MY PREFABS now (it shows there the next time you open PREFABS)."), {{"name", name}}));
        },
        new CommunityItem(it));
}

std::string community_folder() { return eventlab_folder("community"); }
bool community_fetched(int id) { return GetFileAttributesA((community_folder() + "\\" + std::to_string(id) + ".json").c_str()) != INVALID_FILE_ATTRIBUTES; }

void community_fetch(const CommunityItem& it) {
    if (community_fetched(it.id)) return;
    run(
        [](void* p) {
            std::unique_ptr<CommunityItem> it(static_cast<CommunityItem*>(p));
            Server sv;
            if (!server(&sv)) return note(community_unavailable());
            const Answer ans = request(sv, L"GET", "/eventlab/item/" + std::to_string(it->id));
            Json j;
            if (ans.status != 200 || !parse(ans.body, &j) || !checked_file(j, "EventLab layout")) {
                logf("community: event %d refused: %s", it->id, ans.status == 200 ? "not a file EventLab would make" : "no answer");
                return note(ans.status == 200 ? std::string(FH2_TR(g_api, g_mod, "community.note.badfile", "It isn't a file EventLab can use, so it wasn't saved.")) : no_answer(ans));
            }
            const std::string path = community_folder() + "\\" + std::to_string(it->id) + ".json", part = path + ".part";
            if (FILE* f = std::fopen(part.c_str(), "wb")) {   // written whole, then named: never read half written
                std::fwrite(ans.body.data(), 1, ans.body.size(), f);
                std::fclose(f);
                MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
            }
            logf("community: event %d (%s) fetched to race", it->id, it->title.c_str());
        },
        new CommunityItem(it));
}

void community_report(int id) {
    run(
        [](void* p) {
            const int id = static_cast<int>(reinterpret_cast<intptr_t>(p));
            Server sv;
            if (!server(&sv) || sv.key.empty()) return note(community_can_share());
            const Answer ans = request(sv, L"POST", "/eventlab/report/" + std::to_string(id), "{}");
            if (ans.status != 200) return note(no_answer(ans));
            // L10N(max=90): a note after the player reported something in COMMUNITY
            note(FH2_TR(g_api, g_mod, "community.note.reported", "Reported. Thank you: the moderators will look at it."));
        },
        reinterpret_cast<void*>(static_cast<intptr_t>(id)));
}

void community_remove(int id) {
    run(
        [](void* p) {
            const int id = static_cast<int>(reinterpret_cast<intptr_t>(p));
            Server sv;
            if (!server(&sv) || sv.key.empty()) return note(community_can_share());
            const Answer ans = request(sv, L"POST", "/eventlab/remove/" + std::to_string(id), "{}");
            if (ans.status != 200) return note(no_answer(ans));
            g_relist = true;   // the list without it (the page's listener loads it again)
            // L10N(max=90): a note after the player removed one of their own shared events or prefabs from the server
            note(FH2_TR(g_api, g_mod, "community.note.removed", "Removed from COMMUNITY."));
        },
        reinterpret_cast<void*>(static_cast<intptr_t>(id)));
}

bool community_busy() { return g_busy.load() > 0; }

std::string community_take_note() {
    std::scoped_lock lk{g_mu};
    std::string n;
    n.swap(g_note);
    return n;
}

std::string community_picture_xaml(int i) {   // the i-th item's picture's path, in the list's set (its pictures: fetch_pictures)
    std::scoped_lock lk{g_mu};
    const bool have = i >= 0 && static_cast<size_t>(i) < g_list.items.size() && g_list.items[static_cast<size_t>(i)].picture;
    return pictures_community_xaml(have ? static_cast<int>(g_list_ask.load() % 3) : -1, i);
}
void community_on_change(void (*fn)()) { g_changed = fn; }
std::string community_code_text(const std::string& code) {
    if (code.size() != 9 || code.find_first_not_of("0123456789") != std::string::npos) return "";
    return code.substr(0, 3) + " " + code.substr(3, 3) + " " + code.substr(6);
}
bool community_take_relist() { return g_relist.exchange(false); }

} // namespace el
