// Sharing events and prefabs on the CommunityGarage community server (see community.cpp, docs/community.md).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace el {

struct CommunityItem {
    int id = 0;
    std::string kind;           // "event" or "prefab"
    std::string title, description, creator, date;
    std::string info;           // a line for its tile: "SPRINT 0.7 KM, 7 GATES, 142 OBJECTS"
    int track = 542;            // the map it's made for (the game's track id; 542 the mainland, 549 Storm Island)
    int downloads = 0;
    int popularity = 0;         // 0..5 stars: how many players have it in their FAVORITES (the server's)
    std::string code;           // its share code from the server, 9 digits ("" from an older server or list)
    bool mine = false, hidden = false;
    bool picture = false;       // its picture is in its slot (community_picture_xaml)
    bool tried   = false;       // its picture asked for (in or not): its tile's spinner goes
};

struct CommunityList {
    bool loading = false;
    std::string error;          // for the player ("" none)
    std::vector<CommunityItem> items;
    bool more       = false;
    uint32_t serial = 0;        // changes each time the list (or a picture in it) changes
};

constexpr int kCommunityItems = 50;   // a page of the server's list (and picture slots; the server's PAGE)

std::string community_location(int track);
std::string community_code_text(const std::string& code);   // "482 913 057" (the digits in threes), "" for none   // a map's name for the player: MAINLAND, STORM ISLAND...
std::string community_can_share();    // why the player can't share, report or remove (no CommunityGarage: no key), or ""
std::string community_unavailable();   // why sharing can't work (no CommunityGarage server set), or ""
// fetched on a thread; `by` what the query's looked for in: "name" (titles), "creator" (gamertags), "code" (share codes),
// "" all of them
void community_list(const std::string& kind, const std::string& query, bool mine, const std::string& by = "");
// the search menu's: name in the titles, creator in the gamertags, code a share code; those that aren't "" together
// sort: "" or "latest" (newest first), "popularity", "downloads"
void community_find(const std::string& kind, const std::string& name, const std::string& creator, const std::string& code,
                    const std::string& sort = "");
CommunityList community_list_now();
// a saved event (layouts) or prefab, by file name; update: the player's own earlier share of it replaced (the same share
// code, downloads and favourites), or shared as new if the server has none of theirs with its share code
void community_share(const std::string& kind, const std::string& name, bool update = false);
// a saved event's or prefab's share code if the player shared it (its file has one and they're its creator), else ""
std::string community_own_share_code(const std::string& kind, const std::string& name);
void community_download(const CommunityItem& it);
void community_fetch(const CommunityItem& it);   // a shared event into fh2-mods\EventLab\community\<id>.json, to race (not MY EVENTS)
bool community_fetched(int id);
std::vector<CommunityItem> community_favorites();          // FAVORITES (kept on this PC), newest first
bool community_is_favorite(int id);
bool community_toggle_favorite(const CommunityItem& it);    // in or out; true: it's a favorite now
std::vector<CommunityItem> community_history();            // HISTORY: community events raced, newest first
void community_history_add(const CommunityItem& it);
void community_show(const std::vector<CommunityItem>& items);   // a list of the player's own as the list shown (pictures fetched)                  // it's there
std::string community_folder();                  // that folder
void community_report(int id);
void community_remove(int id);
bool community_busy();                    // a share, download, report or remove is under way
std::string community_take_note();        // the last one's outcome, for the player, once ("" none)
std::string community_picture_xaml(int i);   // slot i's picture (the i-th item of the list)
void community_on_change(void (*fn)());
bool community_take_relist();   // an item of the player's was removed since: the list should be loaded again (once)      // called (on a thread of community.cpp's) when the list, a picture or the note changes

} // namespace el
