// EVENT OPTIONS (the game's online event options page, OnlineEventOptions, which Extra Options opens offline): an
// event's creator's settings set on its rows, and those rows locked.
//   OnlineEventOptions vf145 (0xD81EF0, vtable slot game+0x2E0D060; void(page)) builds the page: the game's rows
//   (0xD78E50: Car Class, Weather, Time of Day, Laps), then Extra Options' (Car Division at 1; Drivatar Count, Grid
//   Order, Stock Cars Only after it). The rows: an OnlineEventOptionItemCollection at page+0x410; its list at +0x50,
//   the count at list+0x30, the rows at [[list+0x28]+0x28][i]. A row (OnlineEventOptionsItem, made by 0xD709F0): its
//   title at +0x70, its choices (a collection as above) at +0x80, its chosen index at +0x78, its change callback a
//   std::function at +0x88 (the function at +0x90). The index is set with a property-changed notice (0xD83260(row,
//   SelectedIndex 0xD9D260())); the screen sets it through 0xD91C40(?, row, value), the int at value+0x28.
//   Choices (as the page shows them): Car Class D C B A S1 S2 Any (0-6); Weather Current Clear Wet Rain Storm; Time of
//   Day Current Sunrise Midday Sunset Midnight; Drivatar Count 0-11; Car Division Any, then Extra Options' list.
#include "evoptions.hpp"

#include "eventlab.hpp"
#include "game.hpp"
#include "gamerace.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <windows.h>

namespace el {
namespace {

constexpr uintptr_t kPageVf145 = 0x2E0D060, kPageBuild = 0xD81EF0, kSetIndex = 0xD91C40, kNotify = 0xD83260, kIndexProp = 0xD9D260;
constexpr uintptr_t kClassChanged = 0xD6EFB0, kTodChanged = 0xD6F0E0;

std::mutex g_mu;
int g_want[kEvOptCount] = {-1, -1, -1, -1, -1};   // the values to lock (-1: the player's)
bool g_locking = false;
std::unordered_map<uint8_t*, int> g_locked;        // a row of the page now up: its locked index
std::atomic<uint8_t*> g_page{nullptr};
std::unordered_map<uint8_t*, int> g_redraw;        // a locked row the screen changed: the value it shows
std::wstring g_want_division;                     // the division to lock, by its name in the game's language

// An AVUI::String's text (its wchar_t* at +0x28)
std::wstring avui_text(uint8_t* s) {
    const wchar_t* w = peek_or<const wchar_t*>(s, 0x28, nullptr);
    std::wstring out;
    for (int i = 0; w && i < 200; ++i) {
        const wchar_t c = peek_or<wchar_t>(const_cast<wchar_t*>(w), i * 2, 0);
        if (!c) break;
        out += c;
    }
    return out;
}

uint8_t* list_item(uint8_t* coll, int i) {
    uint8_t* list = peek_or<uint8_t*>(coll, 0x50, nullptr);
    uint8_t* arr  = peek_or<uint8_t*>(peek_or<uint8_t*>(list, 0x28, nullptr), 0x28, nullptr);
    return peek_or<uint8_t*>(arr, i * 8, nullptr);
}
int list_count(uint8_t* coll) { return peek_or<int>(peek_or<uint8_t*>(coll, 0x50, nullptr), 0x30, -1); }
int choices(uint8_t* row) { return list_count(peek_or<uint8_t*>(row, 0x80, nullptr)); }
uintptr_t callback(uint8_t* row) { return peek_or<uintptr_t>(row, 0x90, 0); }
bool in_game(uintptr_t f) { return f >= g_base && f < g_base + kGameImageSize; }

// The page's rows by kind (nullptr: not found), without their titles (they're in the game's language)
void find_rows(uint8_t* page, uint8_t* rows[kEvOptCount]) {
    for (int k = 0; k < kEvOptCount; ++k) rows[k] = nullptr;
    uint8_t* coll = peek_or<uint8_t*>(page, 0x410, nullptr);
    const int n   = list_count(coll);
    for (int i = 0; i < n && i < 32; ++i) {
        uint8_t* row       = list_item(coll, i);
        const uintptr_t cb = callback(row);
        if (cb == g_base + kClassChanged) {
            rows[kEvOptClass] = row;
        } else if (cb == g_base + kTodChanged) {
            rows[kEvOptTod] = row;
            // Weather: the game's own row just before it (no callback of its own), with its 5 choices
            uint8_t* prev = i > 0 ? list_item(coll, i - 1) : nullptr;
            if (prev && !callback(prev) && choices(prev) == 5) rows[kEvOptWeather] = prev;
        } else if (cb && !in_game(cb)) {   // Extra Options' rows: Car Division the first, Drivatar Count's 12 choices
            if (!rows[kEvOptDivision]) rows[kEvOptDivision] = row;
            else if (!rows[kEvOptDrivatars] && choices(row) == 12) rows[kEvOptDrivatars] = row;
        }
    }
}

void notify_index(uint8_t* row) {
    void* prop = reinterpret_cast<void* (*)()>(g_base + kIndexProp)();
    reinterpret_cast<void (*)(uint8_t*, void*)>(g_base + kNotify)(row, prop);
}

void set_index(uint8_t* row, int index) {
    if (peek_or<int>(row, 0x78, -1) == index) return;
    poke<int>(row, 0x78, index);
    notify_index(row);
}

const char* const kNames[kEvOptCount] = {"Car Class", "Car Division", "Drivatar Count", "Weather", "Time of Day"};

void lock_page(uint8_t* page) {
    std::scoped_lock lk{g_mu};
    g_locked.clear();
    // (only for EventLab's own race: a lock left from one backed out of never reaches another race's page)
    if (!g_locking || !gamerace_armed()) return;
    uint8_t* rows[kEvOptCount];
    find_rows(page, rows);
    std::string said;
    // the division: Extra Options' row lists them in its own order; found by name
    if (!g_want_division.empty() && rows[kEvOptDivision]) {
        uint8_t* ch = peek_or<uint8_t*>(rows[kEvOptDivision], 0x80, nullptr);
        const int n = list_count(ch);
        g_want[kEvOptDivision] = -2;   // (not found)
        for (int i = 0; i < n && i < 200; ++i)
            if (avui_text(list_item(ch, i)) == g_want_division) g_want[kEvOptDivision] = i;
        if (g_want[kEvOptDivision] == -2) logf("evopts: EVENT OPTIONS has no division called that; left to the player");
    }
    for (int k = 0; k < kEvOptCount; ++k) {
        if (g_want[k] < 0) continue;
        char b[112];
        if (!rows[k]) {
            std::snprintf(b, sizeof b, " %s: no such row (left to the player);", kNames[k]);
        } else if (g_want[k] >= choices(rows[k])) {
            std::snprintf(b, sizeof b, " %s: %d isn't one of its %d choices (left to the player);", kNames[k], g_want[k], choices(rows[k]));
        } else {
            set_index(rows[k], g_want[k]);
            g_locked[rows[k]] = g_want[k];
            std::snprintf(b, sizeof b, " %s %d;", kNames[k], g_want[k]);
        }
        said += b;
    }
    logf("evopts: EVENT OPTIONS locked:%s", said.c_str());
}

using PageFn = void (*)(uint8_t* page);
PageFn o_page_build = nullptr;
void d_page_build(uint8_t* page) {
    o_page_build(page);
    g_page = page;
    if (!call_guarded([](void* p) { lock_page(static_cast<uint8_t*>(p)); }, page)) logf("evopts: locking EVENT OPTIONS' rows crashed");
}

// The screen changing a row: a locked one keeps its value (and the screen is told it again, so it shows it)
using SetIndexFn = void (*)(void*, uint8_t* row, uint8_t* value);
SetIndexFn o_set_index = nullptr;
void d_set_index(void* a, uint8_t* row, uint8_t* value) {
    int keep = -1;
    {
        std::scoped_lock lk{g_mu};
        if (const auto it = g_locked.find(row); it != g_locked.end()) keep = it->second;
    }
    if (keep < 0) return o_set_index(a, row, value);
    // the screen's own copy already shows the new value, and a notice now (inside its change) doesn't redraw it: at
    // the next frame (evoptions_frame) the row's told a change to that value and back, so it shows the locked one
    const int asked = peek_or<int>(value, 0x28, keep);
    if (asked == keep) return;
    std::scoped_lock lk{g_mu};
    g_redraw[row] = asked;
}

std::string g_dump;
void dump_call(void*) {
    g_dump.clear();
    uint8_t* page = g_page.load();
    if (!page) {
        g_dump = "no EVENT OPTIONS page seen yet";
        return;
    }
    uint8_t* coll = peek_or<uint8_t*>(page, 0x410, nullptr);
    uint8_t* rows[kEvOptCount];
    find_rows(page, rows);
    const int n = list_count(coll);
    for (int i = 0; i < n && i < 32; ++i) {
        uint8_t* row     = list_item(coll, i);
        const char* kind = "";
        for (int k = 0; k < kEvOptCount; ++k)
            if (rows[k] == row) kind = kNames[k];
        const uintptr_t cb = callback(row);
        char b[160];
        std::snprintf(b, sizeof b, "row %d: index %d of %d choices, callback %s%llX%s%s\n", i, peek_or<int>(row, 0x78, -1), choices(row),
                      in_game(cb) ? "game+" : "", static_cast<unsigned long long>(in_game(cb) ? cb - g_base : cb), *kind ? ": " : "", kind);
        g_dump += b;
    }
}

}  // namespace

void evoptions_install() {
    void** slot = reinterpret_cast<void**>(g_base + kPageVf145);
    if (*slot != reinterpret_cast<void*>(g_base + kPageBuild)) {
        logf("evopts: EVENT OPTIONS' build slot isn't the game's (%p): its rows aren't locked", *slot);
        return;
    }
    FH2Hook* h = g_api->hook_pointer(g_mod, "OnlineEventOptions: the page built (EventLab: the event's settings locked)", slot,
                                     reinterpret_cast<void*>(&d_page_build), reinterpret_cast<void**>(&o_page_build));
    FH2Hook* s = g_api->hook_function(g_mod, "OnlineEventOptionsItem: an option changed (EventLab: locked ones kept)",
                                      reinterpret_cast<void*>(g_base + kSetIndex), reinterpret_cast<void*>(&d_set_index),
                                      reinterpret_cast<void**>(&o_set_index));
    if (!h || !s || !g_api->enable_hooks(g_mod, h) || !g_api->enable_hooks(g_mod, s)) logf("evopts: couldn't hook EVENT OPTIONS: its rows aren't locked");
}

void evoptions_frame() {
    std::unordered_map<uint8_t*, int> redraw;
    {
        std::scoped_lock lk{g_mu};
        if (g_redraw.empty()) return;
        redraw.swap(g_redraw);
        for (auto it = redraw.begin(); it != redraw.end();) it = g_locked.count(it->first) ? std::next(it) : redraw.erase(it);
    }
    struct Call {
        std::unordered_map<uint8_t*, int>* redraw;
    } c{&redraw};
    call_guarded([](void* p) {
        std::scoped_lock lk{g_mu};
        for (auto& [row, shown] : *static_cast<Call*>(p)->redraw) {
            const auto it = g_locked.find(row);
            if (it == g_locked.end()) continue;
            poke<int>(row, 0x78, shown);
            notify_index(row);
            poke<int>(row, 0x78, it->second);
            notify_index(row);
        }
    }, &c);
}

void evoptions_lock(const int values[kEvOptCount], const std::wstring& division) {
    std::scoped_lock lk{g_mu};
    g_locking       = false;
    g_want_division = values ? division : std::wstring();
    for (int k = 0; k < kEvOptCount; ++k) {
        g_want[k] = values ? values[k] : -1;
        if (g_want[k] >= 0) g_locking = true;
    }
    if (!g_want_division.empty()) g_locking = true;
    if (!g_locking) g_locked.clear();
}

// ---- the game's car divisions (CarBuckets): Extra Options' list, its query, with the names in the game's language ----
namespace {
struct MsvcStr {
    const char* p;
    uintptr_t unused;
    size_t len, cap;
};
std::vector<EvDivision> g_divisions;
bool g_divisions_read = false;
void read_divisions(void*) {
    uint8_t* manager = peek_or<uint8_t*>(reinterpret_cast<void*>(g_base + 0x34ABA60), 0, nullptr);
    uint8_t* db      = peek_or<uint8_t*>(manager, 0x40, nullptr);
    if (!db) return;
    auto query = [&](const char* sql) -> void* {
        MsvcStr q{sql, 0, std::strlen(sql), std::strlen(sql) < 16 ? 16 : std::strlen(sql)};
        void* rows = nullptr;
        reinterpret_cast<void* (*)(void*, void**, MsvcStr*)>((*reinterpret_cast<void***>(db))[9])(db, &rows, &q);
        return rows;
    };
    // (as Extra Options lists them: divisions with a car that's installed; else every division)
    void* rows = query("SELECT B.Id,B.Name FROM CarBuckets B WHERE B.ParentBucketId<>0 AND EXISTS("
                       "SELECT 1 FROM Data_Car_Buckets D JOIN Drivable_Data_Car C ON C.Id=D.CarId "
                       "WHERE D.CarBucket=B.Id AND IsCarInstalled(C.Id) AND HasCarMedia(C.MediaName)) "
                       "ORDER BY (SELECT SortPriority FROM CarBuckets WHERE Id=B.ParentBucketId),B.SortPriority,B.Id");
    if (!rows) rows = query("SELECT B.Id,B.Name FROM CarBuckets B WHERE B.ParentBucketId<>0 "
                            "ORDER BY (SELECT SortPriority FROM CarBuckets WHERE Id=B.ParentBucketId),B.SortPriority,B.Id");
    if (!rows) return;
    void** vt       = *reinterpret_cast<void***>(rows);
    const int count = reinterpret_cast<int (*)(void*)>(vt[0x148 / 8])(rows);
    MsvcStr id{"Id", 0, 2, 16}, name{"Name", 0, 4, 16};
    for (int i = 0; i < count && i < 200; ++i) {
        const int v = reinterpret_cast<int (*)(void*, MsvcStr*)>(vt[0x110 / 8])(rows, &id);
        void* ref   = nullptr;
        reinterpret_cast<void* (*)(void*, void**, MsvcStr*)>(vt[0x100 / 8])(rows, &ref, &name);
        if (v > 0 && ref) {
            uint8_t* label = nullptr;
            reinterpret_cast<void* (*)(uint8_t**, void**)>(g_base + 0x140AF10)(&label, &ref);
            if (label) {
                const std::wstring w = avui_text(label);
                if (!w.empty()) g_divisions.push_back({v, w});
                if (_InterlockedDecrement(reinterpret_cast<volatile long*>(label + 0x10)) == 0)
                    reinterpret_cast<void (*)(uint8_t*)>(g_base + 0x257730)(label);
            }
        }
        if (ref) reinterpret_cast<void (*)(void*)>((*reinterpret_cast<void***>(ref))[3])(ref);
        reinterpret_cast<void (*)(void*, unsigned char)>(vt[0x160 / 8])(rows, 1);
    }
    reinterpret_cast<void (*)(void*)>(vt[3])(rows);
}
}  // namespace

const std::vector<EvDivision>& evoptions_divisions() {
    if (!g_divisions_read) {
        g_divisions_read = true;
        if (!call_guarded(read_divisions, nullptr)) logf("evopts: reading the car divisions crashed");
        logf("evopts: %zu car divisions", g_divisions.size());
    }
    return g_divisions;
}

std::string evoptions_dump() { return call_guarded(dump_call, nullptr) ? g_dump : "faulted"; }

}  // namespace el
