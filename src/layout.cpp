#include "layout.hpp"
#include "travel.hpp"
#include "worldmodels.hpp"

#include "eventlab.hpp"

#include <windows.h>

#include <algorithm>
#include <mutex>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace el {

std::mutex g_layout_mu;
std::vector<Prop> g_layout;
std::string g_layout_name = "untitled";
Route g_route;
std::vector<Prop> g_gate_props;

namespace {

bool valid_name(const std::string& n) {
    if (n.empty() || n.size() > 64) return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' ')) return false;
    return true;
}

std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) < 0x20) continue;
        o += c;
    }
    return o;
}

// A small reader for the one shape of file EventLab writes (and people edit by hand): an object with "props", an
// array of objects with "name" (string), "pos" and "rot" (arrays of numbers). Unknown keys are skipped.
struct Reader {
    const char* p;
    const char* end;
    std::string err;

    void ws() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    }
    bool eat(char c) {
        ws();
        if (p < end && *p == c) {
            ++p;
            return true;
        }
        return false;
    }
    bool fail(const char* what) {
        if (err.empty()) err = what;
        return false;
    }
    bool string(std::string* out) {
        ws();
        if (p >= end || *p != '"') return fail("expected a string");
        ++p;
        std::string s;
        while (p < end && *p != '"') {
            if (*p == '\\' && p + 1 < end) ++p;
            s += *p++;
        }
        if (p >= end) return fail("a string doesn't end");
        ++p;
        if (out) *out = s;
        return true;
    }
    bool number(float* out) {
        ws();
        char* e     = nullptr;
        const float v = std::strtof(p, &e);
        if (e == p) return fail("expected a number");
        p = e;
        if (out) *out = v;
        return true;
    }
    bool numbers(float* out, int n) {
        if (!eat('[')) return fail("expected [");
        for (int i = 0; i < n; ++i) {
            if (i && !eat(',')) return fail("expected ,");
            if (!number(out + i)) return false;
        }
        return eat(']') || fail("expected ]");
    }
    bool skip() { // any value
        ws();
        if (p >= end) return fail("unexpected end");
        if (*p == '"') return string(nullptr);
        if (*p == '{' || *p == '[') {
            const char close = *p == '{' ? '}' : ']';
            const bool obj   = *p == '{';
            ++p;
            if (eat(close)) return true;
            do {
                if (obj && (!string(nullptr) || !eat(':'))) return fail("expected a key");
                if (!skip()) return false;
            } while (eat(','));
            return eat(close) || fail("expected the end of a list");
        }
        while (p < end && *p != ',' && *p != '}' && *p != ']') ++p; // number, true, false, null
        return true;
    }
    bool prop(Prop* pr) {
        if (!eat('{')) return fail("expected a prop {");
        if (eat('}')) return true;
        do {
            std::string key;
            if (!string(&key) || !eat(':')) return fail("expected a key");
            if (key == "name") {
                if (!string(&pr->name)) return false;
            } else if (key == "pos") {
                if (!numbers(pr->pos, 3)) return false;
            } else if (key == "rot") {
                if (!numbers(pr->rot, 3)) return false;
            } else if (key == "solid") {
                ws();
                pr->solid = end - p >= 4 && std::strncmp(p, "true", 4) == 0;
                if (!skip()) return false;
            } else if (!skip()) {
                return false;
            }
        } while (eat(','));
        return eat('}') || fail("expected } after a prop");
    }
    bool gate(Gate* g) {
        if (!eat('{')) return fail("expected a gate {");
        if (eat('}')) return true;
        do {
            std::string key;
            if (!string(&key) || !eat(':')) return fail("expected a key");
            if (key == "pos") {
                if (!numbers(g->pos, 3)) return false;
            } else if (key == "yaw") {
                if (!number(&g->yaw)) return false;
            } else if (key == "half") {
                if (!number(&g->half)) return false;
            } else if (!skip()) {
                return false;
            }
        } while (eat(','));
        return eat('}') || fail("expected } after a gate");
    }
    bool route(Route* r) {
        if (!eat('{')) return fail("expected the route {");
        if (eat('}')) return true;
        do {
            std::string key;
            if (!string(&key) || !eat(':')) return fail("expected a key");
            if (key == "type") {
                std::string t;
                if (!string(&t)) return false;
                r->type = t == "circuit" ? kRouteCircuit : t == "sprint" ? kRouteSprint : kRouteNone;
            } else if (key == "length") {
                if (!number(&r->length)) return false;
            } else if (key == "laps") {
                float v = 0;
                if (!number(&v)) return false;
                r->laps = static_cast<int>(v);
            } else if (key == "best") {
                if (!number(&r->best)) return false;
            } else if (key == "title") {
                if (!string(&r->title)) return false;
            } else if (key == "description") {
                if (!string(&r->description)) return false;
            } else if (key == "car_class" || key == "car_division" || key == "race_drivatars" || key == "race_weather" || key == "race_tod") {
                float v = 0;
                if (!number(&v)) return false;
                const int i = static_cast<int>(v);
                if (key == "car_class") r->car_class = std::clamp(i, -1, 5);
                else if (key == "car_division") r->car_division = std::max(0, i);
                else if (key == "race_drivatars") r->race_drivatars = std::clamp(i, -1, 11);
                else if (key == "race_weather") r->race_weather = std::clamp(i, 0, 4);
                else r->race_tod = std::clamp(i, 0, 4);
            } else if (key == "tod" || key == "weather" || key == "drivatars" || key == "tested" || key == "published") {
                float v = 0;
                if (!number(&v)) return false;
                const int i = static_cast<int>(v);
                if (key == "tod") r->tod = i;
                else if (key == "weather") r->weather = i;
                else if (key == "drivatars") r->drivatars = i;
                else if (key == "tested") r->tested = i != 0;
                else r->published = i != 0;
            } else if (key == "line") {   // a flat list of numbers: x, y, z, x, y, z, ...
                if (!eat('[')) return fail("expected [ after line");
                if (eat(']')) continue;
                do {
                    float v = 0;
                    if (!number(&v)) return false;
                    r->line.push_back(v);
                } while (eat(','));
                if (!eat(']')) return fail("expected ] after the line");
                r->line.resize(r->line.size() / 3 * 3);
            } else if (key == "gates") {
                if (!eat('[')) return fail("expected [ after gates");
                if (eat(']')) continue;
                do {
                    Gate g;
                    if (!gate(&g)) return false;
                    r->gates.push_back(g);
                } while (eat(','));
                if (!eat(']')) return fail("expected ] after the gates");
            } else if (!skip()) {
                return false;
            }
        } while (eat(','));
        return eat('}') || fail("expected } after the route");
    }
    bool layout(std::vector<Prop>* out, Route* rt) {
        if (!eat('{')) return fail("expected {");
        if (eat('}')) return true;
        do {
            std::string key;
            if (!string(&key) || !eat(':')) return fail("expected a key");
            if (key == "route" && rt) {
                if (!route(rt)) return false;
            } else if (key == "creator" && rt) {
                if (!string(&rt->creator)) return false;
            } else if (key == "props") {
                if (!eat('[')) return fail("expected [ after props");
                if (eat(']')) continue;
                do {
                    Prop pr;
                    if (!prop(&pr)) return false;
                    if (!pr.name.empty()) out->push_back(pr);
                } while (eat(','));
                if (!eat(']')) return fail("expected ] after the props");
            } else if (!skip()) {
                return false;
            }
        } while (eat(','));
        return eat('}') || fail("expected } at the end");
    }
};

} // namespace

namespace {
std::string eventlab_dir(const char* sub) {
    char buf[MAX_PATH * 3] = {};
    WideCharToMultiByte(CP_UTF8, 0, g_api->azimuth_dir, -1, buf, sizeof buf, nullptr, nullptr);
    std::string d = std::string(buf) + "\\fh2-mods\\EventLab";
    CreateDirectoryA(d.c_str(), nullptr);
    d += "\\";
    d += sub;
    CreateDirectoryA(d.c_str(), nullptr);
    return d;
}

std::vector<std::string> json_files(const std::string& dir) {
    std::vector<std::string> out;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        std::string n = fd.cFileName;
        out.push_back(n.substr(0, n.size() - 5));
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return out;
}

// The one file format, for layouts and prefabs: "format" says which.
std::string save_props(const std::string& dir, const char* format, const std::string& name, const std::vector<Prop>& props,
                       const Route* route = nullptr) {
    // L10N(max=90): why an event or prefab couldn't be saved or loaded: its name has other characters (after "Couldn't load <name>:")
    if (!valid_name(name)) return FH2_TR(g_api, g_mod, "misc.layout.bad_name", "a name is letters, digits, spaces, - and _ (up to 64)");
    const std::string path = dir + "\\" + name + ".json", tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return "can't write " + tmp;
    // a shared one's share code (SHARE writes it first in the file) kept through saves: SHARE can then offer to update
    // the shared one rather than share it again
    std::string code;
    if (FILE* old = std::fopen(path.c_str(), "rb")) {
        char head[512] = {};
        const size_t n = std::fread(head, 1, sizeof head - 1, old);
        std::fclose(old);
        head[n] = 0;
        if (const char* k = std::strstr(head, "\"share_code\"")) {
            const char* q = std::strchr(k + 12, '"');
            for (q = q ? q + 1 : nullptr; q && *q >= '0' && *q <= '9' && code.size() < 12; ++q) code += *q;
        }
    }
    std::fprintf(f, "{\n");
    if (!code.empty()) std::fprintf(f, "  \"share_code\": \"%s\",\n", code.c_str());
    std::fprintf(f, "  \"format\": \"%s\",\n  \"version\": 1,\n  \"name\": \"%s\",\n  \"creator\": \"%s\",\n", format, json_escape(name).c_str(),
                 json_escape(creator_name()).c_str());
    // the map it's made on (the game's track id; files from before have none: the mainland's)
    // (an event saved again keeps its own: its file's, read before it's written over; a new one is this map's)
    int track = 0;
    if (FILE* old = std::fopen(path.c_str(), "rb")) {
        std::fclose(old);
        track = layout_track(name, dir);
    }
    if (track <= 0) track = worldmodels_track();
    if (track > 0) std::fprintf(f, "  \"track\": %d,\n", track);
    // a route; or an event with none yet (objects placed, the route not drawn): its name and description, type "none"
    if (route && (route->type != kRouteNone || !route->title.empty() || !route->description.empty())) {
        std::fprintf(f, "  \"route\": {\"type\": \"%s\", \"title\": \"%s\", \"description\": \"%s\", \"length\": %.1f, \"laps\": %d, \"best\": %.3f, "
                        "\"tod\": %d, \"weather\": %d, \"drivatars\": %d, \"tested\": %d, \"published\": %d, ",
                     route->type == kRouteCircuit ? "circuit" : route->type == kRouteSprint ? "sprint" : "none", json_escape(route->title).c_str(), json_escape(route->description).c_str(),
                     route->length, route->laps, route->best, route->tod, route->weather, route->drivatars, route->tested ? 1 : 0,
                     route->published ? 1 : 0);
        // EVENT SETTINGS (only those set: an older EventLab skips keys it doesn't know)
        if (route->car_class >= 0) std::fprintf(f, "\"car_class\": %d, ", route->car_class);
        if (route->car_division > 0) std::fprintf(f, "\"car_division\": %d, ", route->car_division);
        if (route->race_drivatars >= 0) std::fprintf(f, "\"race_drivatars\": %d, ", route->race_drivatars);
        if (route->race_weather > 0) std::fprintf(f, "\"race_weather\": %d, ", route->race_weather);
        if (route->race_tod > 0) std::fprintf(f, "\"race_tod\": %d, ", route->race_tod);
        std::fprintf(f, "\"gates\": [");
        for (size_t i = 0; i < route->gates.size(); ++i) {
            const Gate& g = route->gates[i];
            std::fprintf(f, "%s\n    {\"pos\": [%.3f, %.3f, %.3f], \"yaw\": %.2f, \"half\": %.2f}", i ? "," : "", g.pos[0], g.pos[1], g.pos[2], g.yaw,
                         g.half);
        }
        std::fprintf(f, "\n  ]");
        if (route->line.size() >= 6) {   // the driven line, a point to a line of the file
            std::fprintf(f, ",\n  \"line\": [");
            for (size_t i = 0; i + 2 < route->line.size(); i += 3)
                std::fprintf(f, "%s\n    %.2f, %.2f, %.2f", i ? "," : "", route->line[i], route->line[i + 1], route->line[i + 2]);
            std::fprintf(f, "\n  ]");
        }
        std::fprintf(f, "},\n");
    }
    std::fprintf(f, "  \"props\": [");
    for (size_t i = 0; i < props.size(); ++i) {
        const Prop& p = props[i];
        std::fprintf(f, "%s\n    {\"name\": \"%s\", \"pos\": [%.3f, %.3f, %.3f], \"rot\": [%.2f, %.2f, %.2f]%s}", i ? "," : "",
                     json_escape(p.name).c_str(), p.pos[0], p.pos[1], p.pos[2], p.rot[0], p.rot[1], p.rot[2],
                     p.solid ? ", \"solid\": true" : "");
    }
    std::fprintf(f, "\n  ]\n}\n");
    const bool ok = std::fflush(f) == 0;
    std::fclose(f);
    if (!ok || !MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp.c_str());
        return "can't write " + path;
    }
    return "";
}

std::string load_props(const std::string& dir, const char* what, const std::string& name, std::vector<Prop>* out, Route* route = nullptr) {
    // L10N(max=90): why an event or prefab couldn't be saved or loaded: its name has other characters (after "Couldn't load <name>:")
    if (!valid_name(name)) return FH2_TR(g_api, g_mod, "misc.layout.bad_name", "a name is letters, digits, spaces, - and _ (up to 64)");
    const std::string path = dir + "\\" + name + ".json";
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return fh2_fill(std::strcmp(what, "prefab") == 0
                            // L10N(max=90): why a prefab couldn't be loaded (after "Couldn't load <name>:"): its file isn't there; {name} is the prefab's name
                            ? FH2_TR(g_api, g_mod, "misc.layout.no_prefab", "no prefab called {name}")
                            // L10N(max=90): why an event couldn't be loaded (after "Couldn't load <name>:"): its file isn't there; {name} is the event's file name
                            : FH2_TR(g_api, g_mod, "misc.layout.no_layout", "no layout called {name}"),
                        {{"name", name}});
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (16u << 20)) text.append(buf, n);
    std::fclose(f);
    Reader r{text.data(), text.data() + text.size(), {}};
    out->clear();
    if (route) *route = Route{};
    if (!r.layout(out, route)) {
        char where[64];
        std::snprintf(where, sizeof where, " (at character %zu)", static_cast<size_t>(r.p - text.data()));
        return name + ".json: " + r.err + where;
    }
    return "";
}
} // namespace

std::string eventlab_folder(const char* sub) { return eventlab_dir(sub); }
std::string layouts_dir() { return eventlab_dir("layouts"); }
// The map a layout was made on, from its file ("track"; files from before EventLab recorded it are the mainland's), without
// loading it; 0 when it can't be read
int layout_track(const std::string& name, const std::string& dir, std::string* title) {
    if (!valid_name(name)) return 0;
    FILE* f = std::fopen(((dir.empty() ? layouts_dir() : dir) + "\\" + name + ".json").c_str(), "rb");
    if (!f) return 0;
    char head[4096] = {};   // "track" is written near the top, before the props
    const size_t n = std::fread(head, 1, sizeof head - 1, f);
    std::fclose(f);
    head[n]       = 0;
    if (const char* q = title ? std::strstr(head, "\"title\": \"") : nullptr) {   // its route's title (JSON: \" and \\ escaped)
        title->clear();
        for (q += 10; *q && *q != '"'; ++q) {
            if (*q == '\\' && q[1]) ++q;
            title->push_back(*q);
        }
    }
    const char* t = std::strstr(head, "\"track\":");
    return t ? std::atoi(t + 8) : kTrackMainland;
}
std::vector<std::string> layout_files() { return json_files(layouts_dir()); }
std::string layout_save(const std::string& name) { return save_props(layouts_dir(), "EventLab layout", name, g_layout, &g_route); }
// A route's line untangled: where it crosses itself, or comes back within 3 m of itself (across the ground, at the
// same height within 4 m), 25 to 250 m of line later, the stretch between is cut out. Recording a route, a car that
// spins, reverses or turns round and drives the same bit again leaves a knot: RAK74's NICE GARDEN WALK went up past
// its first checkpoint's corner, back down 30 m and up again, and the race's Drivatars, following the line, piled
// into each other there. A real hairpin's two sides are never within 3 m. A stretch with a checkpoint out in it (more
// than 15 m from the cut) is kept: an out-and-back to a gate is the route. Returns the metres cut.
float route_untangle(Route& r) {
    const size_t n = r.line.size() / 3;
    if (n < 16) return 0.f;
    auto P = [&](size_t k) { return &r.line[k * 3]; };
    std::vector<float> S(n, 0.f);
    for (size_t k = 1; k < n; ++k) {
        const float* a = P(k - 1);
        const float* b = P(k);
        S[k] = S[k - 1] + std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
    }
    const float total = S[n - 1];
    std::vector<size_t> gate_at;   // each gate's nearest point on the line
    for (const Gate& g : r.gates) {
        size_t best = 0;
        float bd    = 1e30f;
        for (size_t k = 0; k < n; ++k) {
            const float* q = P(k);
            const float d  = (q[0] - g.pos[0]) * (q[0] - g.pos[0]) + (q[1] - g.pos[1]) * (q[1] - g.pos[1]) + (q[2] - g.pos[2]) * (q[2] - g.pos[2]);
            if (d < bd) bd = d, best = k;
        }
        gate_at.push_back(best);
    }
    auto side = [](const float* p, const float* q, const float* t) { return (q[0] - p[0]) * (t[2] - p[2]) - (q[2] - p[2]) * (t[0] - p[0]); };
    auto crosses = [&](const float* a, const float* b, const float* c, const float* d) {
        return side(a, b, c) * side(a, b, d) < 0.f && side(c, d, a) * side(c, d, b) < 0.f;
    };
    auto off_cut = [](const float* g, const float* a, const float* b) {   // a gate's distance from the cut a-b, across the ground
        const float abx = b[0] - a[0], abz = b[2] - a[2], agx = g[0] - a[0], agz = g[2] - a[2], l = abx * abx + abz * abz;
        const float t = l > 1e-6f ? std::clamp((agx * abx + agz * abz) / l, 0.f, 1.f) : 0.f;
        return std::hypot(agx - abx * t, agz - abz * t);
    };
    std::vector<float> out;
    out.reserve(r.line.size());
    float cut = 0.f;
    for (size_t i = 0; i < n;) {
        out.insert(out.end(), P(i), P(i) + 3);
        size_t next = 0;
        for (size_t j = i + 2; j < n && S[j] - S[i] <= 250.f; ++j) {
            const float run = S[j] - S[i];
            if (run < 25.f || run >= total * 0.5f || std::fabs(P(i)[1] - P(j)[1]) >= 4.f) continue;
            size_t to = 0;
            if (std::hypot(P(i)[0] - P(j)[0], P(i)[2] - P(j)[2]) < 3.f) to = j;
            else if (j + 1 < n && crosses(P(i), P(i + 1), P(j), P(j + 1))) to = j + 1;
            if (!to) continue;
            bool keep = false;
            for (size_t g = 0; g < r.gates.size() && !keep; ++g)
                keep = gate_at[g] > i && gate_at[g] < to && off_cut(r.gates[g].pos, P(i), P(to)) > 15.f;
            if (!keep) next = to;
        }
        if (next) {
            cut += S[next] - S[i];
            i = next;
        } else {
            ++i;
        }
    }
    if (cut > 0.f) r.line = std::move(out);
    return cut;
}

namespace {
std::string load_untangled(const std::string& dir, const std::string& name, std::vector<Prop>* out, Route* route) {
    std::string err = load_props(dir, "layout", name, out, route);
    if (err.empty() && route)
        if (const float cut = route_untangle(*route); cut > 0.f) {
            static std::mutex mu;   // (said once a layout: the hub reads them all each time it lists them)
            static std::set<std::string> told;
            std::scoped_lock lk{mu};
            if (told.insert(dir + "\\" + name).second) logf("layout %s: %.0f m of knots cut from its route's line", name.c_str(), cut);
        }
    return err;
}
} // namespace
std::string layout_load_in(const std::string& dir, const std::string& name, std::vector<Prop>* out, Route* route) {
    return load_untangled(dir, name, out, route);
}
std::string layout_load(const std::string& name, std::vector<Prop>* out, Route* route) {
    return load_untangled(layouts_dir(), name, out, route);
}

std::string layout_set_title(const std::string& name, const std::string& title) {
    std::scoped_lock lk{g_layout_mu};
    std::vector<Prop> props;
    Route r;
    std::string err = load_props(layouts_dir(), "layout", name, &props, &r);
    if (!err.empty()) return err;
    if (r.type == kRouteNone) return "it has no route";
    r.title = title;
    err     = save_props(layouts_dir(), "EventLab layout", name, props, &r);
    if (err.empty() && g_layout_name == name) g_route.title = title;
    return err;
}

std::string prefabs_dir() { return eventlab_dir("prefabs"); }
std::vector<std::string> prefab_files() { return json_files(prefabs_dir()); }
std::string prefab_save(const std::string& name, const std::vector<Prop>& props) {
    return save_props(prefabs_dir(), "EventLab prefab", name, props);
}
std::string prefab_load(const std::string& name, std::vector<Prop>* out) { return load_props(prefabs_dir(), "prefab", name, out); }

void rot_matrix(const float ypr[3], float m[3][3]) {
    const float d = 3.14159265f / 180.f;
    const float cy = std::cos(ypr[0] * d), sy = std::sin(ypr[0] * d);
    const float cp = std::cos(ypr[1] * d), sp = std::sin(ypr[1] * d);
    const float cr = std::cos(ypr[2] * d), sr = std::sin(ypr[2] * d);
    // forward from yaw and pitch: yaw 0 faces +z, 90 faces +x
    float f[3] = {sy * cp, sp, cy * cp};
    // right and up before roll
    float r0[3] = {cy, 0, -sy};
    float u0[3] = {f[1] * r0[2] - f[2] * r0[1], f[2] * r0[0] - f[0] * r0[2], f[0] * r0[1] - f[1] * r0[0]};
    // roll about forward
    for (int k = 0; k < 3; ++k) {
        m[0][k] = r0[k] * cr + u0[k] * sr;
        m[1][k] = u0[k] * cr - r0[k] * sr;
        m[2][k] = f[k];
    }
}

} // namespace el
