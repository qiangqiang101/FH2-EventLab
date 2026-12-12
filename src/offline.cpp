// EventLab's own solo race, offline, without Extra Options: Extra Options' offline events (fh2/offline_events.c,
// offline_event_setup.c, offline_event_division.c, offline_events_flow.h, offline_events_fallbacks.h; the user's and
// Arthur's code, ported with their leave), cut down to EventLab's race. With Extra Options installed none of this is
// used: EventLab's race goes through Extra Options' (gamerace.cpp borrows its Show All Events).
//
// EventLab starts the game's online route start point itself (gamerace.cpp), whose flow
// (race_trigger_activation.online_freeroam_activation_flow) only knows online play. So:
//  - The race flow files (stateflow.zip), edited as Extra Options edits them when the game reads them, written with
//    set_file at fh2mod_init (before the game reads them):
//      race_trigger_activation.xml: offline, online_freeroam_activation_flow goes to _el_offline_activation (the
//      career race cleared, EVENT OPTIONS, the car check or car screen, activate_offline_race); the availability
//      check says Available offline.
//      race_flow.xml, post_race_flow.xml: six career.switch_on_career_* nodes only for a career event (else the race
//      would look for a championship that isn't there, and never get back to free roam).
//  - The game's code at a few calls, only while EventLab's race is armed and the game is offline:
//      0x8161C1 (EVENT OPTIONS' Continue, 0x815F30: 0x615B90 only sends the options to an online session): the grid
//        set from the page's rows, the options kept, then 0x615AE0 (which takes them offline).
//      0x7D7EC8 (0x7C8510 in 0x7D7EA0): the event being prepared (its id at event+0xB0).
//      0x7D7EE8 (0x615B90 in 0x7D7EA0, activate_offline_race): the kept options put back, the AI cars chosen
//        (class, division, PI near the player's), the event made the career's current race (no championship: refused
//        when there is one), the grid built (0x97F0D0), then 0x615AE0.
//      0x97F5C2 (0x994040 in the grid build): each AI car from the chosen ones, its target PI.
//      0xD8200D (0xD78E50 in EVENT OPTIONS' build 0xD81EF0): the game's rows, then Car Division, Drivatar Count,
//        Grid Order, Stock Cars Only and (street races) Traffic; Teams and Collisions taken out.
//      0x89ABE4 (0x3A6810, is the car eligible): the car's class and division.
//      0xCCA8D3, 0xCCA7FE (the car screens' list, `call [rax+0x80]`: an instruction hook, its WHERE text in r8): only
//        cars of the class and division.
//      0x626BF1 (0x62BF20, saving career results): skipped for the race.
//      0x626748, 0xE35620 (0x3AC4A0, has the race rewards): yes for the race.
//      0x2D0DB5 (0xFC8700) and HUDRaceFinishCountdownComponent's update (vtable 0x2CDCDB0 slot 3, 0x783850): no
//        finish countdown after the winner (the game's single-bucket rule).
//      0xE5B6C2, 0xE3EDD1 (0xA2C920, single race presentation), 0xE5BE37 (0xCF8D80, the pre-race menu: its title),
//        0xE58739 (0xE58CD0, the XP list), 0xE591C6 (0x123A570, the solo label): the race shown as one.
#include "offline.hpp"

#include "evoptions.hpp"
#include "eventlab.hpp"
#include "game.hpp"
#include "gamerace.hpp"
#include "intro.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <vector>
#include <windows.h>

namespace el {
namespace {

std::atomic<bool> g_files{false};   // the flow files are EventLab's
std::atomic<bool> g_ready{false};   // and the hooks are in

template <class F> F at(uintptr_t rva) { return reinterpret_cast<F>(g_base + rva); }

// ---- Extra Options there? -----------------------------------------------------------------------------------------
// Its DLL is winmm.dll beside azimuth.exe, exporting Fh2TweaksStatus (as the platform tells it).
bool eo_dll() {
    const std::wstring dll = std::wstring(g_api->azimuth_dir) + L"\\winmm.dll";
    HANDLE f = CreateFileW(dll.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::string data;
    LARGE_INTEGER size{};
    if (GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart < 256ll * 1024 * 1024) {
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        if (!ReadFile(f, data.data(), static_cast<DWORD>(data.size()), &got, nullptr)) got = 0;
        data.resize(got);
    }
    CloseHandle(f);
    return data.find("Fh2TweaksStatus") != std::string::npos;
}

// ---- the race flow files ----------------------------------------------------------------------------------------
// Extra Options' offline_events_flow.h, its states renamed _el_
const char kDispatch[] =
    "<state id=\"online_freeroam_activation_flow\">\n"
    "  <node state=\"network.is_in_network_session\">\n"
    "    <exit id=\"in_network_session\" target=\"_online\"/>\n"
    "    <exit id=\"not_in_network_session\" target=\"_offline\"/>\n"
    "  </node>\n"
    "  <node id=\"_online\" state=\"_el_online_activation\"><exit target=\".exit\"/></node>\n"
    "  <node id=\"_offline\" state=\"_el_offline_activation\"><exit target=\".exit\"/></node>\n"
    "</state>\n"
    "<state id=\"_el_online_activation\">\n";
const char kFlow[] =
    "<state id=\"_el_offline_options\">\n"
    "  <entry target=\".\"/>\n"
    "  <exit id=\"continue\"/><exit id=\"cancel\"/>\n"
    "  <behavior id=\"UIPageOnlineEventOptions\">\n"
    "    <transition id=\"continue\" target=\".continue\"/>\n"
    "    <transition id=\"back\" target=\".cancel\"/>\n"
    "  </behavior>\n"
    "  <behavior id=\"OnParentTransition\"><transition id=\"ParentTransition\" target=\".cancel\"/></behavior>\n"
    "</state>\n"
    "<state id=\"_el_offline_setup\">\n"
    "  <exit id=\"continue\"/><exit id=\"cancel\"/>\n"
    "  <behavior id=\"ComponentMethodCallWrapper\" component_id=\"route_activation\" enter_method=\"SetOnlineEventOptionsRouteIdSticky\" exit_method=\"ClearOnlineEventOptionsRouteIdSticky\"/>\n"
    "  <node state=\"wait_for_cutscenes\"/>\n"
    "  <node state=\"play_race_activation_cutscene_looping\"/>\n"
    "  <node state=\"_el_offline_options\">\n"
    "    <exit id=\"continue\" target=\".continue\"/><exit id=\"cancel\" target=\".cancel\"/>\n"
    "  </node>\n"
    "</state>\n"
    "<state id=\"_el_offline_activation\">\n"
    "  <behavior id=\"GameControlWrapper\"/>\n"
    "  <node state=\"career.clear_current_career_race\"/>\n"
    "  <node state=\"global.set_race_connectivity_offline\"/>\n"
    "  <node state=\"load_cutscenes\"/>\n"
    "  <node state=\"global.stop_car_gradual\"/>\n"
    "  <node state=\"in_game_ui.enter_keep_ai\" stop_car=\"true\"/>\n"
    "  <node state=\"set_radio_mode_race_activation\"/>\n"
    "  <node state=\"_el_offline_setup\">\n"
    "    <exit id=\"continue\" target=\"_eligible\"/><exit id=\"cancel\" target=\"_cancel\"/>\n"
    "  </node>\n"
    "  <node id=\"_eligible\" state=\"is_car_eligible\"><exit id=\"yes\" target=\"_prepare\"/><exit id=\"no\" target=\"_car_screen\"/></node>\n"
    "  <node id=\"_prepare\" state=\"free_roam_start.cache_location_info\"/>\n"
    "  <node state=\"activate_offline_race\" load_ai_cars=\"true\"/>\n"
    "  <node state=\"global.set_ready\"/>\n"
    "  <node state=\"global.enable_mixer_snapshot\" snapshot=\"BASE_Loading\"/>\n"
    "  <node state=\"global.switch_render_mode_race\"><exit target=\".exit\"/></node>\n"
    "  <node id=\"_cancel\" state=\"prepare_for_free_roam\"/>\n"
    "  <node state=\"global.set_radio_mode_free_roam\"><exit target=\".exit\"/></node>\n"
    "  <node id=\"_car_screen\" state=\"prepare_for_car_screen\"/>\n"
    "  <node id=\"_choose_car\" state=\"ui_screens.race_sign_up_change_car\">\n"
    "    <exit id=\"change_car\" target=\"_reload\"/><exit id=\"back\" target=\"_cancel\"/>\n"
    "    <exit id=\"buy_car\" target=\"_buy_car\"/><exit id=\"selected_current_car\" target=\"_prepare\"/>\n"
    "  </node>\n"
    "  <node id=\"_reload\" state=\"wrap_reload_player_car\"/>\n"
    "  <node state=\"global.resolve_cutscene\" cutscene_component_id=\"car_loading_cutscene\"><exit target=\"_prepare\"/></node>\n"
    "  <node id=\"_buy_car\" state=\"race_sign_up_buy_car\"><exit id=\"continue\" target=\"_reload\"/><exit id=\"back\" target=\"_choose_car\"/></node>\n"
    "</state>\n";

size_t find_unique(const std::string& s, const std::string& what, size_t from = 0, size_t to = std::string::npos) {
    const size_t a = s.find(what, from);
    if (a == std::string::npos || (to != std::string::npos && a + what.size() > to)) return std::string::npos;
    const size_t b = s.find(what, a + 1);
    if (b != std::string::npos && (to == std::string::npos || b + what.size() <= to)) return std::string::npos;
    return a;
}

std::string edit_activation(const std::string& src) {
    const std::string entry = "<state id=\"online_freeroam_activation_flow\">";
    const std::string unavailable = "<exit id=\"not_in_network_session\" target=\".Unavailable\" />";
    const std::string available = "<exit id=\"not_in_network_session\" target=\".Available\" />";
    const size_t e = find_unique(src, entry), g = find_unique(src, unavailable), end = find_unique(src, "</stategroup>");
    if (e == std::string::npos || g == std::string::npos || end == std::string::npos || !(e < g && g < end) || src.find("_el_offline_activation") != std::string::npos)
        return {};
    return src.substr(0, e) + kDispatch + src.substr(e + entry.size(), g - e - entry.size()) + available +
           src.substr(g + unavailable.size(), end - g - unavailable.size()) + kFlow + src.substr(end);
}

// Extra Options' offline_events_fallbacks.h: in each state, its node only for a career event (else on to `target`)
struct Guard {
    bool post;   // post_race_flow.xml (else race_flow.xml)
    const char *state, *node, *replacement;
};
const Guard kGuards[] = {
    {false, "<state id=\"set_rich_presence\">", "<node id=\"switch_on_career_race_mode\" state=\"career.switch_on_career_race_mode\">",
     "<node id=\"switch_on_career_race_mode\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career_switch_on_career_race_mode\"/><exit id=\"no\" target=\"set_rich_presence\"/></node>\n    <node id=\"_el_career_switch_on_career_race_mode\" state=\"career.switch_on_career_race_mode\">"},
    {false, "<state id=\"change_player_car_if_required\">", "<node id=\"_switch_on_career_race_mode\" state=\"career.switch_on_career_race_mode\">",
     "<node id=\"_switch_on_career_race_mode\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career__switch_on_career_race_mode\"/><exit id=\"no\" target=\".exit\"/></node>\n    <node id=\"_el_career__switch_on_career_race_mode\" state=\"career.switch_on_career_race_mode\">"},
    {false, "<state id=\"post_race\">", "<node id=\"switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">",
     "<node id=\"switch_on_career_event_type\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career_switch_on_career_event_type\"/><exit id=\"no\" target=\".continue\"/></node>\n    <node id=\"_el_career_switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">"},
    {false, "<state id=\"event_finished_flow\">", "<node id=\"_switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">",
     "<node id=\"_switch_on_career_event_type\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career__switch_on_career_event_type\"/><exit id=\"no\" target=\"exit_and_continue\"/></node>\n    <node id=\"_el_career__switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">"},
    {true, "<state id=\"start_flow_offline\">", "<node id=\"_switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">",
     "<node id=\"_switch_on_career_event_type\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career__switch_on_career_event_type\"/><exit id=\"no\" target=\"_flow_common\"/></node>\n    <node id=\"_el_career__switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">"},
    {true, "<state id=\"wait_for_skippable_section\">", "<node id=\"_switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">",
     "<node id=\"_switch_on_career_event_type\" state=\"career.is_career_event\"><exit id=\"yes\" target=\"_el_career__switch_on_career_event_type\"/><exit id=\"no\" target=\"_wait_until_skip_available\"/></node>\n    <node id=\"_el_career__switch_on_career_event_type\" state=\"career.switch_on_career_event_type\">"},
};
std::string edit_guards(std::string s, bool post) {
    if (s.find("_el_career_") != std::string::npos) return {};
    for (const Guard& g : kGuards) {
        if (g.post != post) continue;
        const size_t st = find_unique(s, g.state);
        if (st == std::string::npos) return {};
        const size_t en = s.find("</state>", st);
        if (en == std::string::npos) return {};
        const size_t n = find_unique(s, g.node, st, en);
        if (n == std::string::npos) return {};
        s.replace(n, std::strlen(g.node), g.replacement);
    }
    return s;
}

const char* const kFlowFiles[] = {"stateflow/race_trigger_activation.xml", "stateflow/race_flow.xml", "stateflow/post_race_flow.xml"};

// ---- the game's helpers -------------------------------------------------------------------------------------------
struct GameString {   // MSVC std::string, borrowing `text` (a capacity of 16 or more: the pointer form)
    const char* p;
    uintptr_t unused;
    size_t size, cap;
};
GameString borrowed(const char* text) {
    const size_t n = std::strlen(text);
    return {text, 0, n, n < 16 ? 16 : n};
}
using Action = void (*)(void*);
void release_object(void* o) {
    if (o) (*reinterpret_cast<Action**>(o))[3](o);
}
void release_ui(void* o) {
    if (o && InterlockedDecrement(reinterpret_cast<volatile LONG*>(static_cast<uint8_t*>(o) + 0x10)) == 0) at<Action>(0x257730)(o);
}
void* query(const std::string& sql) {
    void* mgr = peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34ABA60), 0, nullptr);
    void* db  = mgr ? peek_or<void*>(mgr, 0x40, nullptr) : nullptr;
    if (!db) return nullptr;
    void* rows       = nullptr;
    GameString q     = borrowed(sql.c_str());
    using Q          = void* (*)(void*, void**, const GameString*);
    (*reinterpret_cast<Q**>(db))[9](db, &rows, &q);
    return rows;
}
int row_count(void* rows) { return (*reinterpret_cast<int (***)(void*)>(rows))[0x148 / 8](rows); }
int row_int(void* rows, const char* col) {
    GameString c = borrowed(col);
    return (*reinterpret_cast<int (***)(void*, const GameString*)>(rows))[0x110 / 8](rows, &c);
}
void row_next(void* rows) { (*reinterpret_cast<void (***)(void*, unsigned char)>(rows))[0x160 / 8](rows, 1); }
bool career_race_set(void* info) { return at<unsigned char (*)(void*)>(0x3AC4A0)(info) != 0; }
void* career() { return peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34B6640), 0, nullptr); }
bool in_network_session() {
    void* m = peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34D6348), 0, nullptr);
    return !m || at<unsigned char (*)(void*, unsigned char)>(0xA2C920)(m, 1) != 0;
}
// EventLab's race is the one being set up or run (and the game's offline)
bool enabled() { return g_ready.load() && gamerace_armed() && !in_network_session(); }

// ---- EVENT OPTIONS: EventLab's rows (Extra Options' division and setup rows) ---------------------------------------
std::wstring wide(const char* s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}
void* label(const std::wstring& text) {
    void* r = nullptr;
    at<void* (*)(void*, const wchar_t*)>(0x13FE8E0)(&r, text.c_str());
    return r;
}
void* localized(unsigned key) {   // GameOptions2's text
    void *ref = nullptr, *r = nullptr;
    at<void* (*)(void*, const char*, unsigned)>(0x123A570)(&ref, "GameOptions2", key);
    if (ref) {
        at<void* (*)(void*, void*)>(0x140AF10)(&r, &ref);
        release_object(ref);
    }
    return r;
}
void* choices() {
    void* type  = at<void* (*)(void*)>(0x1476110)(nullptr);
    void* items = at<void* (*)(size_t, void*)>(0x14424E0)(0x58, type);
    if (!items) return nullptr;
    at<Action>(0xAEFD60)(items);
    static const uintptr_t vt[]  = {0x2DB73F8, 0x2DB7470, 0x2DB74D0, 0x2DB74E8, 0x2DB7508};
    static const unsigned off[] = {0, 0x30, 0x38, 0x40, 0x48};
    for (int i = 0; i < 5; ++i) *reinterpret_cast<uintptr_t*>(static_cast<uint8_t*>(items) + off[i]) = g_base + vt[i];
    return items;
}
void append(void* items, int index, void* text) {
    if (!text) return;
    at<void (*)(void*, int, void*)>(0xB52170)(items, index, text);
    release_ui(text);
}
// A row's change callback: nothing (its value is read as the options are taken). A function of EventLab's, so
// evoptions.cpp tells these rows from the game's.
void row_changed(void*, int) {}
enum { kRowDivision, kRowDrivatars, kRowGrid, kRowStock, kRowTraffic, kRows };
void* g_row[kRows] = {};
std::vector<int> g_division_ids;
bool g_street = false;
void add_row(void* options, int which, unsigned position, const std::wstring& title, void* values, int selected) {
    void* text = label(title);
    if (values && text) {
        uintptr_t cb[4] = {g_base + 0x2E105C0, reinterpret_cast<uintptr_t>(&row_changed), 0, 0};
        cb[3]           = reinterpret_cast<uintptr_t>(cb);
        at<void* (*)(void*, void*, int, void*, void*)>(0xD709F0)(&g_row[which], &text, selected, &values, cb);
        if (g_row[which]) {
            uint8_t* storage     = peek_or<uint8_t*>(options, 0x50, nullptr);
            const unsigned count = storage ? peek_or<unsigned>(storage, 0x30, 0) : 0;
            if (position > count) position = count;
            (*reinterpret_cast<void (***)(void*, int, void*)>(options))[0x40 / 8](options, static_cast<int>(position), g_row[which]);
        }
    }
    release_ui(text);
    release_ui(values);
}
bool same_label(void* a, void* b) {
    if (!a || !b) return false;
    const int n = peek_or<int>(a, 0x30, 0);
    if (n <= 0 || n > 256 || n != peek_or<int>(b, 0x30, 0)) return false;
    const wchar_t* x = peek_or<const wchar_t*>(a, 0x28, nullptr);
    const wchar_t* y = peek_or<const wchar_t*>(b, 0x28, nullptr);
    return x && y && std::memcmp(x, y, static_cast<size_t>(n) * sizeof(wchar_t)) == 0;
}
void clear_rows() {
    for (void*& r : g_row) release_ui(r), r = nullptr;
    g_division_ids.clear();
    g_street = false;
}
void add_rows(void* page) {
    clear_rows();
    void* options     = peek_or<void*>(page, 0x410, nullptr);
    uint8_t* storage  = options ? peek_or<uint8_t*>(options, 0x50, nullptr) : nullptr;
    if (!storage || peek_or<int>(storage, 0x30, 0) <= 0) return;
    // a street race (RaceModes.Id 1): Traffic
    struct {
        uint8_t* p;
        uint8_t* ctrl;
    } route{};
    at<void* (*)(void*, void*)>(0x1212820)(static_cast<uint8_t*>(page) + 0x418, &route);
    g_street = route.p && peek_or<int>(route.p, 0x738, 0) == 1;
    if (route.ctrl && InterlockedDecrement(reinterpret_cast<volatile LONG*>(route.ctrl + 8)) == 0) {
        (*reinterpret_cast<Action**>(route.ctrl))[0](route.ctrl);
        if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(route.ctrl + 0xC)) == 0) (*reinterpret_cast<Action**>(route.ctrl))[1](route.ctrl);
    }
    // Teams and Collisions out (not for a solo race)
    {
        void *teams = localized(24658), *collisions = localized(17841);
        const int count = peek_or<int>(storage, 0x30, 0);
        for (int i = count - 1; i >= 0; --i) {
            uint8_t* arr = peek_or<uint8_t*>(storage, 0x28, nullptr);
            void** data  = arr ? peek_or<void**>(arr, 0x28, nullptr) : nullptr;
            void* title  = data && data[i] ? peek_or<void*>(data[i], 0x70, nullptr) : nullptr;
            if (same_label(title, teams) || same_label(title, collisions)) (*reinterpret_cast<void (***)(void*, int)>(options))[0x60 / 8](options, i);
        }
        release_ui(teams);
        release_ui(collisions);
    }
    // Car Division (at 1): Any, then the game's divisions with a car installed (evoptions.cpp's list)
    if (void* items = choices()) {
        append(items, 0, localized(17999));
        g_division_ids.push_back(0);
        for (const EvDivision& d : evoptions_divisions()) {
            append(items, static_cast<int>(g_division_ids.size()), label(d.name));
            g_division_ids.push_back(d.id);
        }
        // L10N(max=24): a row of the game's EVENT OPTIONS page, EventLab's (as Extra Options' row): the race's car division (Hot Hatch, JDM Icons...)
        if (g_division_ids.size() > 1) add_row(options, kRowDivision, 1, wide(FH2_TR(g_api, g_mod, "offline.row.division", "Car Division")), items, 0);
        else release_ui(items), g_division_ids.clear();
    }
    // Drivatar Count (0 to 11), Grid Order, Stock Cars Only, and on a street race Traffic
    if (void* items = choices()) {
        for (int i = 0; i <= 11; ++i) append(items, i, label(std::to_wstring(i)));
        // L10N(max=24): a row of the game's EVENT OPTIONS page, EventLab's: how many Drivatars race (0 to 11)
        add_row(options, kRowDrivatars, 2, wide(FH2_TR(g_api, g_mod, "offline.row.drivatars", "Drivatar Count")), items, 11);
    }
    if (void* items = choices()) {
        // L10N(max=24): a choice of EVENT OPTIONS' Grid Order row: the game's own order
        append(items, 0, label(wide(FH2_TR(g_api, g_mod, "offline.grid.default", "Default"))));
        // L10N(max=24): a choice of EVENT OPTIONS' Grid Order row
        append(items, 1, label(wide(FH2_TR(g_api, g_mod, "offline.grid.random", "Random"))));
        // L10N(max=24): a choice of EVENT OPTIONS' Grid Order row: the slowest cars (lowest Performance Index) at the front
        append(items, 2, label(wide(FH2_TR(g_api, g_mod, "offline.grid.lowest", "Lowest PI First"))));
        // L10N(max=24): a choice of EVENT OPTIONS' Grid Order row: the fastest cars (highest Performance Index) at the front
        append(items, 3, label(wide(FH2_TR(g_api, g_mod, "offline.grid.highest", "Highest PI First"))));
        // L10N(max=24): a row of the game's EVENT OPTIONS page, EventLab's: the order of the cars on the start grid
        add_row(options, kRowGrid, 3, wide(FH2_TR(g_api, g_mod, "offline.row.grid", "Grid Order")), items, 0);
    }
    for (int w = kRowStock; w <= (g_street ? kRowTraffic : kRowStock); ++w) {
        if (void* items = choices()) {
            append(items, 0, localized(2491));    // Off
            append(items, 1, localized(29301));   // On
            add_row(options, w, static_cast<unsigned>(w + 1), wide(w == kRowStock
                                                                       // L10N(max=24): a row of the game's EVENT OPTIONS page, EventLab's: the Drivatars race stock cars of the class, not upgraded ones
                                                                       ? FH2_TR(g_api, g_mod, "offline.row.stock", "Stock Cars Only")
                                                                       // L10N(max=24): a row of the game's EVENT OPTIONS page, EventLab's (street races): traffic on the roads
                                                                       : FH2_TR(g_api, g_mod, "offline.row.traffic", "Traffic")),
                    items, w == kRowTraffic ? 1 : 0);
        }
    }
}
int row_index(int which, int fallback, int maximum) {
    const int v = g_row[which] ? peek_or<int>(g_row[which], 0x78, -1) : -1;
    return v >= 0 && v <= maximum ? v : fallback;
}
int selected_division() {
    const int i = row_index(kRowDivision, 0, static_cast<int>(g_division_ids.size()) - 1);
    return i >= 0 && static_cast<size_t>(i) < g_division_ids.size() ? g_division_ids[i] : 0;
}

using BuildMenu = void (*)(void*);
BuildMenu o_build_menu = nullptr;
void d_build_menu(void* page) {
    o_build_menu(page);
    if (enabled() && !call_guarded([](void* p) { add_rows(p); }, page)) logf("offline: EVENT OPTIONS' rows crashed");
}

// ---- the race's options, kept from EVENT OPTIONS to the race ------------------------------------------------------
std::shared_mutex g_opt_mu;
struct Shared {
    uint8_t* object;
    uint8_t* counter;
};
void* g_options   = nullptr;   // a copy of the options taken at Continue (0x4940 bytes)
Shared g_owner{};              // the start point's component that took them (a weak reference)
int g_division    = 0;
bool g_stock_only = false;
bool owner_alive() { return g_owner.counter && InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(g_owner.counter + 8), 0, 0) > 0; }
void clear_options() {   // (g_opt_mu held)
    if (g_options) at<Action>(0x97DEF0)(g_options), at<Action>(0x31C7B0)(g_options), g_options = nullptr;
    if (g_owner.counter && InterlockedDecrement(reinterpret_cast<volatile LONG*>(g_owner.counter + 12)) == 0)
        (*reinterpret_cast<Action**>(g_owner.counter))[1](g_owner.counter);
    g_owner = {}, g_division = 0, g_stock_only = false;
}
bool remember_options(uint8_t* owner, void* options, bool stock_only) {
    const Shared ref = peek_or<Shared>(owner, 0x30, Shared{});
    if (ref.object != owner + 0x28 || !ref.counter) return false;
    void* copy = at<void* (*)(size_t)>(0x3229C0)(0x4940);
    if (!copy) return false;
    at<void* (*)(void*, const void*)>(0x97D270)(copy, options);
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(ref.counter + 12));
    std::unique_lock lk{g_opt_mu};
    clear_options();
    g_options = copy, g_owner = ref, g_division = selected_division(), g_stock_only = stock_only;
    return true;
}

using SetByte = void (*)(void*, unsigned char);
void configure_grid(uint8_t* o, unsigned drivatars, unsigned grid, bool traffic) {
    at<Action>(0x98F580)(o);
    at<SetByte>(0x17D9E20)(o, static_cast<unsigned char>(drivatars + 1));
    at<SetByte>(0x17D9E00)(o, static_cast<unsigned char>(drivatars));
    if (o[0x4770] > drivatars) at<SetByte>(0x17D9E10)(o, static_cast<unsigned char>(drivatars));   // no cached online profiles
    at<SetByte>(0x17D9E30)(o, 1);
    at<SetByte>(0x17D9CC0)(o, 1);
    at<SetByte>(0x17E9B00)(o, 0);
    at<SetByte>(0x17D9DE0)(o, static_cast<unsigned char>(g_street && traffic));
    void* ov = o + 0x4218;   // the game's stock override also strips the player's car: off (Stock Cars Only is EventLab's)
    (*reinterpret_cast<SetByte**>(ov))[0x28 / 8](ov, 0);
    if (grid) {
        void* g = o + 0x3BC0;
        (*reinterpret_cast<SetByte**>(g))[0x28 / 8](g, static_cast<unsigned char>(grid == 1 ? 5 : 1));
        (*reinterpret_cast<SetByte**>(g))[0x38 / 8](g, static_cast<unsigned char>(grid == 2));
    }
    const unsigned buckets = o[0x268];
    for (unsigned i = 0; i < buckets && i < 8; ++i) {
        void* b = o + 0x360 + i * 0x700;
        (*reinterpret_cast<SetByte**>(b))[7](b, 0);
        (*reinterpret_cast<SetByte**>(b))[9](b, static_cast<unsigned char>(i ? 0 : 1));
        (*reinterpret_cast<SetByte**>(b))[0x58 / 8](b, static_cast<unsigned char>(drivatars + 1));
    }
}

using ApplyFn = void (*)(void*, void*);
ApplyFn o_apply_setup = nullptr;   // 0x615B90 at EVENT OPTIONS' Continue
ApplyFn o_prepare     = nullptr;   // 0x615B90 at activate_offline_race
std::atomic<bool> g_active{false};   // EventLab's race set up offline: its rewards, results and countdown as one race's
int g_active_track = 0, g_active_route = 0;
void d_apply_setup(void* owner, void* options) {
    if (!enabled()) return o_apply_setup(owner, options);
    g_active               = false;
    const unsigned drivatars = static_cast<unsigned>(row_index(kRowDrivatars, 11, 11));
    const unsigned grid      = static_cast<unsigned>(row_index(kRowGrid, 0, 3));
    const bool stock         = row_index(kRowStock, 0, 1) == 1;
    const bool traffic       = g_street && row_index(kRowTraffic, 1, 1) == 1;
    configure_grid(static_cast<uint8_t*>(options), drivatars, grid, traffic);
    if (!remember_options(static_cast<uint8_t*>(owner), options, stock)) return logf("offline: the race's options couldn't be kept; nothing set up");
    at<ApplyFn>(0x615AE0)(owner, options);
    logf("offline: EVENT OPTIONS taken: %u Drivatars, grid %u, stock only %d, traffic %d", drivatars, grid, stock ? 1 : 0, traffic ? 1 : 0);
}

int g_event_id = 0;   // the event being prepared
using BuildOptions = void* (*)(void*, void*);
BuildOptions o_build_options = nullptr;
void* d_build_options(void* event, void* options) {
    g_event_id = peek_or<int>(event, 0xB0, 0);
    return o_build_options(event, options);
}

// AI cars: Extra Options' pool (class, division, PI near the player's), shuffled
std::vector<int> g_cars, g_car_pi;
unsigned g_next_car = 0;
int g_pi_center = 0, g_pi_lower = 0, g_pi_upper = 0, g_pi_spread = 0;
bool g_stock_race = false, g_grid_preparing = false;
void prepare_pi(unsigned car_class) {
    g_pi_center = g_pi_lower = g_pi_upper = g_pi_spread = 0;
    void* mgr     = at<void* (*)()>(0x327270)();
    void* player  = mgr ? (*reinterpret_cast<void* (***)(void*)>(mgr))[0x50 / 8](mgr) : nullptr;
    void* choices = player ? (*reinterpret_cast<void* (***)(void*)>(player))[0x100 / 8](player) : nullptr;
    if (!choices) return;
    const float rating = (*reinterpret_cast<float (***)(void*)>(choices))[0x120 / 8](choices);
    if (!(rating > 0.f && rating <= 1.1f)) return;
    const int player_pi = static_cast<int>(rating * 1000000.0f + 0.5f);
    void* rows = query("SELECT Id,CAST(ROUND(MaxPerformanceIndex*1000000) AS INTEGER) AS MaxPI,MaxDisplayPerformanceIndex AS MaxDisplayPI FROM CarClasses ORDER BY Id");
    if (!rows) return;
    const int count = row_count(rows);
    int previous = 0, previous_display = 100;
    for (int i = 0; i < count; ++i) {
        const int id = row_int(rows, "Id"), maximum = row_int(rows, "MaxPI"), display = row_int(rows, "MaxDisplayPI");
        if ((car_class < 8 ? id == static_cast<int>(car_class) : player_pi <= maximum) && maximum > previous && display >= previous_display) {
            g_pi_lower  = previous + 1;
            g_pi_upper  = maximum;
            g_pi_center = player_pi < g_pi_lower ? g_pi_lower : player_pi > g_pi_upper ? g_pi_upper : player_pi;
            const int width = display - previous_display;
            g_pi_spread     = width > 0 ? (maximum - previous) * 15 / width : 0;
            break;
        }
        previous = maximum, previous_display = display;
        row_next(rows);
    }
    release_object(rows);
}
int balanced_pi(int stock_pi, unsigned slot) {
    static const int offsets[] = {-15, 6, -6, 12, 0, -9, 9, -12, 15, 3, -3};
    int target = g_pi_center + g_pi_spread * offsets[slot % 11] / 15;
    target     = target < g_pi_lower ? g_pi_lower : target > g_pi_upper ? g_pi_upper : target;
    return target < stock_pi ? stock_pi : target;   // the game can't upgrade a car below its own PI
}
bool collect_cars(unsigned car_class, int division) {
    g_cars.clear(), g_car_pi.clear(), g_next_car = 0;
    if (car_class >= 8 && !division && !g_pi_center && !g_stock_race) return true;   // any car: the game's own choice
    std::string avail = "IsCarInstalled(Id) AND HasCarMedia(MediaName)";
    if (division > 0) avail += " AND Id IN(SELECT CarId FROM Data_Car_Buckets WHERE CarBucket=" + std::to_string(division) + ")";
    std::string sql = "SELECT Id,CAST(ROUND(PerformanceIndex*1000000) AS INTEGER) AS StockPI FROM Drivable_Data_Car WHERE " + avail;
    if (car_class < 8) {
        if (g_stock_race) sql += " AND ClassID=" + std::to_string(car_class);
        else if (division > 0 || g_pi_center) sql += " AND ClassID<=" + std::to_string(car_class);   // a small division may have one car in its top class
        else sql += " AND ClassID=(SELECT MAX(ClassID) FROM Drivable_Data_Car WHERE " + avail + " AND ClassID<=" + std::to_string(car_class) + ")";
    }
    sql += " ORDER BY Id";
    void* rows = query(sql);
    if (!rows) return false;
    const int count = row_count(rows);
    int nearest_id = 0, nearest_pi = 0;
    const int ceiling = g_pi_center + g_pi_spread > g_pi_upper ? g_pi_upper : g_pi_center + g_pi_spread;
    for (int i = 0; i < count && g_cars.size() < 4096; ++i) {
        const int id = row_int(rows, "Id"), pi = row_int(rows, "StockPI");
        if (id > 0) {
            if (!nearest_id || pi < nearest_pi) nearest_id = id, nearest_pi = pi;
            if (!g_pi_center || pi <= ceiling) g_cars.push_back(id), g_car_pi.push_back(pi);
        }
        row_next(rows);
    }
    release_object(rows);
    if (g_cars.empty() && nearest_id) g_cars.push_back(nearest_id), g_car_pi.push_back(nearest_pi);
    unsigned random = static_cast<unsigned>(GetTickCount64());
    for (size_t i = g_cars.size(); i > 1; --i) {
        random          = random * 1664525u + 1013904223u;
        const size_t j  = random % i;
        std::swap(g_cars[i - 1], g_cars[j]);
        std::swap(g_car_pi[i - 1], g_car_pi[j]);
    }
    return !g_cars.empty();
}
// the event made the career's current race (the race's metadata); refused when there's a career race (never a
// championship's race under EventLab's)
bool set_race_metadata(void* options) {
    void* cache = peek_or<void*>(reinterpret_cast<void*>(g_base + 0x34D5DF8), 0, nullptr);
    void* car   = career();
    if (!cache || !car) return false;
    void* event = at<void* (*)(void*, int)>(0x3AA8B0)(cache, g_event_id);
    if (!event) return false;
    if (peek_or<int>(event, 0x20, 0) != 1) at<SetByte>(0x17D9DE0)(options, 0);   // traffic only on a street race
    void* current = static_cast<uint8_t*>(car) + 0x20;
    if (career_race_set(current)) return false;
    at<void* (*)(void*, const void*)>(0x3A2660)(current, event);
    g_active_track = peek_or<int>(event, 8, 0);
    g_active_route = peek_or<int>(event, 12, 0);
    g_active       = true;
    return true;
}

void d_prepare_race(void* owner, void* opts) {
    if (!enabled()) return o_prepare(owner, opts);
    bool matches = false, stock = false;
    {
        std::shared_lock lk{g_opt_mu};
        matches = g_options && g_owner.object == static_cast<uint8_t*>(owner) + 0x28 && owner_alive();
        if (matches) at<Action>(0x97DEF0)(opts), at<void* (*)(void*, const void*)>(0x97D270)(opts, g_options);
        stock = matches && g_stock_only;
    }
    if (!matches) return logf("offline: the race's preparation had no options of EventLab's; not started");
    uint8_t* o             = static_cast<uint8_t*>(opts);
    const unsigned klass   = o[0x4D8];
    g_stock_race           = stock;
    if (stock) g_pi_center = g_pi_lower = g_pi_upper = g_pi_spread = 0;
    else prepare_pi(klass);
    const unsigned drivatars = o[0x248];
    int division             = 0;
    {
        std::shared_lock lk{g_opt_mu};
        division = g_division;
    }
    if ((drivatars && !collect_cars(klass, division)) || !set_race_metadata(opts))
        return logf("offline: the race's details or its AI cars couldn't be found; not started");
    logf("offline: the race set up: class %u, division %d, stock only %d, traffic %d, %zu AI cars to choose from, the player's PI %d",
         klass, division, stock ? 1 : 0, o[0x47D0], g_cars.size(), g_pi_center);
    g_grid_preparing = true;
    at<Action>(0x97F0D0)(opts);
    g_grid_preparing = false;
    at<ApplyFn>(0x615AE0)(owner, opts);
}

using AssignCar = void (*)(int, void*);
AssignCar o_assign_car = nullptr;
void d_assign_car(int car_id, void* settings) {
    int target = 0;
    if (g_grid_preparing && !g_cars.empty()) {
        const unsigned slot = g_next_car++;
        const size_t i      = slot % g_cars.size();
        car_id              = g_cars[i];
        (*reinterpret_cast<void (***)(void*, int)>(settings))[0x1B8 / 8](settings, car_id);
        (*reinterpret_cast<Action**>(settings))[0x1D8 / 8](settings);
        target = g_pi_center ? balanced_pi(g_car_pi[i], slot) : 0;
    }
    if (g_grid_preparing) {   // the game's target-PI fields (ForzaPlayerChoices)
        static_cast<uint8_t*>(settings)[0x26C]                       = target != 0;
        *reinterpret_cast<float*>(static_cast<uint8_t*>(settings) + 0x270) = static_cast<float>(target) / 1000000.0f;
    }
    o_assign_car(car_id, settings);
}

// ---- the car: its class and division (the eligibility check and the car screens) ----------------------------------
int selected_class(int* division) {
    *division = 0;
    void* car = career();
    if (!enabled() || !car || career_race_set(static_cast<uint8_t*>(car) + 0x20)) return -1;
    std::shared_lock lk{g_opt_mu};
    if (!g_options || !owner_alive()) return -1;
    const unsigned v = static_cast<uint8_t*>(g_options)[0x4D8];
    *division        = g_division;
    return v < 8 ? static_cast<int>(v) : -1;
}
bool car_in_division(void* car, int division) {
    const int id = at<int (*)(void*)>(0x1762B40)(car);
    if (id <= 0 || division <= 0) return false;
    void* rows = query("SELECT CarId FROM Data_Car_Buckets WHERE CarId=" + std::to_string(id) + " AND CarBucket=" + std::to_string(division));
    if (!rows) return false;
    const int n = row_count(rows);
    release_object(rows);
    return n > 0;
}
using CheckCar = void* (*)(unsigned char*, void*, int);
CheckCar o_check_car = nullptr;
void* d_check_car(unsigned char* result, void* garage, int race_id) {
    int division        = 0;
    const int car_class = selected_class(&division);
    if (car_class < 0 && !division) {
        o_check_car(result, garage, race_id);
        logf("offline: the car's eligible? (the game's check, race %d): %d %d", race_id, result[0], result[1]);
        return result;
    }
    void* car = nullptr;
    at<void* (*)(void*, void**)>(0x2DCA30)(garage, &car);
    const int has = car ? at<int (*)(void*)>(0x2DB060)(car) : -1;
    result[0]     = car && (car_class < 0 || has == car_class) && (!division || car_in_division(car, division));
    result[1]     = 1;
    logf("offline: the car's eligible? class %d (the race's %d), division %d: %s", has, car_class, division, result[0] ? "yes" : "no");
    release_object(car);
    return result;
}
// the car screens' list (`call [rax+0x80]`, r8 its WHERE): only cars of the class and division
std::string g_where[2];
void restrict_where(FH2Context* ctx, void* user) {
    int division        = 0;
    const int car_class = selected_class(&division);
    if (car_class < 0 && !division) return;
    const char* where = reinterpret_cast<const char*>(ctx->r8);
    std::string& out  = g_where[reinterpret_cast<uintptr_t>(user)];
    out               = "(" + std::string(where && *where ? where : "1=1") + ")";
    if (car_class >= 0) out += " AND Garage.ClassId=" + std::to_string(car_class);
    if (division > 0) out += " AND Data_Car_Buckets.CarBucket=" + std::to_string(division);
    ctx->r8 = reinterpret_cast<uint64_t>(out.c_str());
}

// ---- after the race ---------------------------------------------------------------------------------------------
bool has_rewards(void* info) {
    if (career_race_set(info)) return true;
    return g_active.load() && !in_network_session() && peek_or<int>(info, 8, 0) == g_active_track && peek_or<int>(info, 12, 0) == g_active_route;
}
bool standalone() {
    void* car = career();
    if (!g_active.load() || !car) return false;
    void* info = static_cast<uint8_t*>(car) + 0x20;
    return !career_race_set(info) && has_rewards(info);
}
using HasRewards = unsigned char (*)(void*);
HasRewards o_has_rewards_a = nullptr, o_has_rewards_b = nullptr;
unsigned char d_has_rewards_a(void* info) { return has_rewards(info) ? 1 : 0; }
unsigned char d_has_rewards_b(void* info) { return has_rewards(info) ? 1 : 0; }
ApplyFn o_save_results = nullptr;
void d_save_results(void* rewards, void* player) {
    void* info = peek_or<void*>(rewards, 0x190, nullptr);
    if (g_active.load() && info && !career_race_set(info) && has_rewards(info)) return logf("offline: the race's results aren't a career race's: not saved as one");
    o_save_results(rewards, player);
}
using Countdown = void (*)(void*, float);
Countdown o_finish_countdown = nullptr, o_countdown_update = nullptr;
void d_finish_countdown(void* mgr, float seconds) {
    if (!standalone()) o_finish_countdown(mgr, seconds);
}
void d_countdown_update(void* comp, float dt) {
    if (!standalone()) o_countdown_update(comp, dt);
}
using Mode = unsigned char (*)(void*, unsigned char);
Mode o_single_a = nullptr, o_single_b = nullptr;
unsigned char d_single_a(void* m, unsigned char mode) { return o_single_a(m, mode) || standalone() ? 1 : 0; }
unsigned char d_single_b(void* m, unsigned char mode) { return o_single_b(m, mode) || standalone() ? 1 : 0; }
Action o_xp = nullptr;
void d_xp(void* model) {
    o_xp(model);
    uint8_t* d = static_cast<uint8_t*>(model);
    if (standalone() && peek_or<void*>(d, 0x80, nullptr) == peek_or<void*>(d, 0x88, nullptr))
        at<Action>(0xE673D0)(model), at<Action>(0xE67640)(model), at<Action>(0xE65E40)(model);
}
using Loc = void* (*)(void*, const char*, unsigned);
Loc o_solo_label = nullptr;
void* d_solo_label(void* out, const char* table, unsigned key) {
    if (standalone()) table = "PauseMenu", key = 32820;
    return o_solo_label(out, table, key);
}
Action o_prerace_menu = nullptr;
void d_prerace_menu(void* page) {
    o_prerace_menu(page);
    if (!standalone()) return;
    void *loc = nullptr, *title = nullptr;
    at<void* (*)(void*, int)>(0xB4E040)(&loc, g_active_track);   // (EventLab's track name hook gives its race's name)
    if (!loc) return;
    at<void* (*)(void*, void*)>(0xB27DD0)(&title, &loc);   // (takes the reference)
    if (title) {
        at<ApplyFn>(0xE6ECD0)(page, title);
        release_ui(title);
    }
}

}  // namespace

bool offline_eo_present() {
    static const bool present = eo_dll();
    return present;
}

void offline_install_files() {
    if (offline_eo_present()) {   // Extra Options' race: none of EventLab's files (ones left from before go)
        for (const char* f : kFlowFiles) g_api->clear_file(g_mod, f);
        return logf("offline: Extra Options is there: EventLab's races use its offline race");
    }
    const std::string act = edit_activation(media_zip_file("stateflow.zip", "race_trigger_activation.xml"));
    const std::string race = edit_guards(media_zip_file("stateflow.zip", "race_flow.xml"), false);
    const std::string post = edit_guards(media_zip_file("stateflow.zip", "post_race_flow.xml"), true);
    if (act.empty() || race.empty() || post.empty())
        return logf("offline: the game's race flow isn't as expected (activation %s, race %s, post race %s); no races without Extra Options",
                    act.empty() ? "no" : "ok", race.empty() ? "no" : "ok", post.empty() ? "no" : "ok");
    const std::string* data[] = {&act, &race, &post};
    int written               = 0;
    for (int i = 0; i < 3; ++i) written += g_api->set_file(g_mod, kFlowFiles[i], data[i]->data(), data[i]->size()) != 0;
    if (written != 3) {
        for (const char* f : kFlowFiles) g_api->clear_file(g_mod, f);
        return logf("offline: the race flow files couldn't all be written (%d of 3); no races without Extra Options", written);
    }
    g_files = true;
    logf("offline: the race flow files written (EventLab's own offline race)");
}

void offline_install() {
    if (!g_files.load()) return;
    struct Call {
        uintptr_t site;
        const char* name;
        void* detour;
        void** original;
    };
    const Call calls[] = {
        {0x8161C1, "EVENT OPTIONS' Continue: the race's options (EventLab's offline race)", reinterpret_cast<void*>(&d_apply_setup), reinterpret_cast<void**>(&o_apply_setup)},
        {0x7D7EC8, "the offline race's event (EventLab's offline race)", reinterpret_cast<void*>(&d_build_options), reinterpret_cast<void**>(&o_build_options)},
        {0x7D7EE8, "the offline race's options and grid (EventLab's offline race)", reinterpret_cast<void*>(&d_prepare_race), reinterpret_cast<void**>(&o_prepare)},
        {0x97F5C2, "an AI car of the grid (EventLab's offline race)", reinterpret_cast<void*>(&d_assign_car), reinterpret_cast<void**>(&o_assign_car)},
        {0xD8200D, "EVENT OPTIONS' rows (EventLab's offline race)", reinterpret_cast<void*>(&d_build_menu), reinterpret_cast<void**>(&o_build_menu)},
        {0x89ABE4, "is the car eligible (EventLab's offline race)", reinterpret_cast<void*>(&d_check_car), reinterpret_cast<void**>(&o_check_car)},
        {0x626BF1, "saving career results (not for EventLab's offline race)", reinterpret_cast<void*>(&d_save_results), reinterpret_cast<void**>(&o_save_results)},
        {0x626748, "a race's rewards (EventLab's offline race)", reinterpret_cast<void*>(&d_has_rewards_a), reinterpret_cast<void**>(&o_has_rewards_a)},
        {0xE35620, "the results' race (EventLab's offline race)", reinterpret_cast<void*>(&d_has_rewards_b), reinterpret_cast<void**>(&o_has_rewards_b)},
        {0x2D0DB5, "the finish countdown (not in EventLab's offline race)", reinterpret_cast<void*>(&d_finish_countdown), reinterpret_cast<void**>(&o_finish_countdown)},
        {0xE5B6C2, "the race intro as a single race's (EventLab's offline race)", reinterpret_cast<void*>(&d_single_a), reinterpret_cast<void**>(&o_single_a)},
        {0xE3EDD1, "the results as a single race's (EventLab's offline race)", reinterpret_cast<void*>(&d_single_b), reinterpret_cast<void**>(&o_single_b)},
        {0xE5BE37, "the pre-race menu's title (EventLab's offline race)", reinterpret_cast<void*>(&d_prerace_menu), reinterpret_cast<void**>(&o_prerace_menu)},
        {0xE58739, "the XP list (EventLab's offline race)", reinterpret_cast<void*>(&d_xp), reinterpret_cast<void**>(&o_xp)},
        {0xE591C6, "the solo race's label (EventLab's offline race)", reinterpret_cast<void*>(&d_solo_label), reinterpret_cast<void**>(&o_solo_label)},
    };
    std::vector<FH2Hook*> hooks;
    bool ok = true;
    for (const Call& c : calls) {
        FH2Hook* h = g_api->hook_call(g_mod, c.name, reinterpret_cast<void*>(g_base + c.site), c.detour, c.original);
        if (!h) {
            ok = false;
            logf("offline: %s can't be hooked (at game+0x%llX)", c.name, static_cast<unsigned long long>(c.site));
            continue;
        }
        hooks.push_back(h);
    }
    if (FH2Hook* h = g_api->hook_pointer(g_mod, "the finish countdown's update (not in EventLab's offline race)", reinterpret_cast<void**>(g_base + 0x2CDCDC8),
                                         reinterpret_cast<void*>(&d_countdown_update), reinterpret_cast<void**>(&o_countdown_update)))
        hooks.push_back(h);
    else ok = false, logf("offline: the finish countdown's update can't be hooked");
    if (g_api->api_version >= 7 && g_api->hook_instruction) {
        FH2Hook* a = g_api->hook_instruction(g_mod, "the car screen's list (EventLab's offline race: the class and division)", reinterpret_cast<void*>(g_base + 0xCCA8D3), restrict_where,
                                             reinterpret_cast<void*>(0));
        FH2Hook* b = g_api->hook_instruction(g_mod, "the buy car screen's list (EventLab's offline race: the class and division)", reinterpret_cast<void*>(g_base + 0xCCA7FE), restrict_where,
                                             reinterpret_cast<void*>(1));
        if (a) hooks.push_back(a);
        if (b) hooks.push_back(b);
        if (!a || !b) logf("offline: the car screens' lists can't be hooked; they show every car (the race still checks the car)");
    }
    if (!ok) {
        for (FH2Hook* h : hooks) g_api->disable_hooks(g_mod, h);
        return logf("offline: EventLab's offline race isn't ready (above); no races without Extra Options");
    }
    for (FH2Hook* h : hooks)
        if (!g_api->enable_hooks(g_mod, h)) ok = false;
    if (!ok) {
        for (FH2Hook* h : hooks) g_api->disable_hooks(g_mod, h);
        return logf("offline: EventLab's offline race's hooks couldn't all be switched on; no races without Extra Options");
    }
    g_ready = true;
    logf("offline: EventLab's own offline race is ready (%zu hooks)", hooks.size());
}

bool offline_ready() { return g_ready.load(); }

void offline_race_over() {
    g_active = false;
    std::unique_lock lk{g_opt_mu};
    clear_options();
}

}  // namespace el
