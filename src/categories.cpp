// FH2's breakable objects (media\audio\AudioCollisionInfo.xml's names) sorted into FH5's Blueprint Builder
// categories by what their names say. The first rule a name matches decides; whatever matches none is Decoration.
// FH2 has nothing for FH5's Dinosaurs, Horizon History, Hot Wheels or HALO, so those tabs don't show.
#include "categories.hpp"

#include "eventlab.hpp"
#include "layout.hpp"
#include "world.hpp"
#include "worldmodels.hpp"
#include "travel.hpp"
#include "eventlab_objnames.inc"   // kObjectNames (objinc.py from l10n/objects/objects.pot)

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <set>
#include <mutex>

namespace el {
namespace {

bool has(const std::string& name, const char* part) {
    auto it = std::search(name.begin(), name.end(), part, part + std::strlen(part),
                          [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
    return it != name.end();
}
bool any(const std::string& name, std::initializer_list<const char*> parts) {
    for (const char* p : parts)
        if (has(name, p)) return true;
    return false;
}

enum Cat {
    kRamps,
    kShapes,
    kRoads,
    kWalls,
    kSigns,
    kGameplay,
    kDecoration,
    kLighting,
    kCarPark,
    kVehicles,
    kIndustrial,
    kUrban,
    kRural,
    kNatural,
    kFestival,
    kHotWheels,   // add-on pieces from packs (packs.cpp)
    kCats
};
const char* const kNames[kCats] = {"RAMPS & PLATFORMS", "SHAPES", "ROADS & RACING", "WALLS & FENCES", "SIGNS & FLAGS",
                                   "GAMEPLAY", "DECORATION", "LIGHTING", "CAR PARK", "VEHICLES",
                                   "INDUSTRIAL", "URBAN", "RURAL", "NATURAL", "FESTIVAL", "HOT WHEELS"};

// A tab's name as shown, in the game's language (kNames stay English: the catalog's tabs are matched against them).
std::string shown_name(int c) {
    switch (c) {
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kRamps: return FH2_TR(g_api, g_mod, "cat.RampsPlatforms", "RAMPS & PLATFORMS");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kShapes: return FH2_TR(g_api, g_mod, "cat.Shapes", "SHAPES");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kRoads: return FH2_TR(g_api, g_mod, "cat.RoadsRacing", "ROADS & RACING");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kWalls: return FH2_TR(g_api, g_mod, "cat.WallsFences", "WALLS & FENCES");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kSigns: return FH2_TR(g_api, g_mod, "cat.SignsFlags", "SIGNS & FLAGS");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kGameplay: return FH2_TR(g_api, g_mod, "cat.Gameplay", "GAMEPLAY");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kDecoration: return FH2_TR(g_api, g_mod, "cat.Decoration", "DECORATION");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kLighting: return FH2_TR(g_api, g_mod, "cat.Lighting", "LIGHTING");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kCarPark: return FH2_TR(g_api, g_mod, "cat.CarPark", "CAR PARK");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kVehicles: return FH2_TR(g_api, g_mod, "cat.Vehicles", "VEHICLES");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kIndustrial: return FH2_TR(g_api, g_mod, "cat.Industrial", "INDUSTRIAL");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kUrban: return FH2_TR(g_api, g_mod, "cat.Urban", "URBAN");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kRural: return FH2_TR(g_api, g_mod, "cat.Rural", "RURAL");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kNatural: return FH2_TR(g_api, g_mod, "cat.Natural", "NATURAL");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kFestival: return FH2_TR(g_api, g_mod, "cat.Festival", "FESTIVAL");
    // L10N(max=18): a tab of the Blueprint Builder's object library (shown in capitals)
    case kHotWheels: return FH2_TR(g_api, g_mod, "cat.HotWheels", "HOT WHEELS");
    default: return kNames[c];
    }
}

int category_of(const std::string& n) {
    if (any(n, {"_VEG_", "Bush_", "Prickly_Pear"}) || n.rfind("VEG_", 0) == 0) return kNatural;
    if (any(n, {"BIKE_", "Golf_Carts", "Plane_Tow", "TruckTrailer", "Warehouse_Trolley", "VEH_", "Truck_Debris"})) return kVehicles;
    if (any(n, {"FEST_OBJ", "Horizon_", "Flag_Sail", "EZUpTent", "TrippleBanner", "RewardBoard", "Spotlights", "Bunting", "ElectronicBillboard",
                "MobileMatrix"}))
        return kFestival;
    if (any(n, {"Cone"})) return kRoads;   // some have lights ("TrafficCone_Medium_Light_01"): cones first
    if (any(n, {"Light", "Lamp"})) return kLighting;
    if (any(n, {"Parking", "Garage_Cover", "BikeHolder", "TowSign", "gas_pump"})) return kCarPark;
    if (any(n, {"Ramp", "Gangway", "Mound_"})) return kRamps;
    if (any(n, {"Concrete_Block", "Palette_Concrete"})) return kShapes;
    if (any(n, {"Fence", "Fencing", "Chainlink", "Mesh", "Plastic_Cloth", "Barrier_Wooden", "Scooter_Rail", "WireTarp", "WireWicker",
                "DrivingRange_Net"}))
        return kWalls;
    if (any(n, {"Cone", "Barrel01", "Bollard", "Barrier", "Chevron", "Checkpoint", "Reflector", "SpeedCamera", "SpeedTrap", "Runway",
                "Sign_BLTarget"}))
        return kRoads;
    if (any(n, {"Sign", "Flag", "Billboard", "AdvertisingBoard", "AdvertBoard"})) return kSigns;
    if (any(n, {"Crate", "Barrel", "Pallet", "Hay", "cellophane", "Planks", "Tiles", "Debris"})) return kGameplay;
    if (any(n, {"Warehouse", "Pipe", "Container", "Septic", "JunctionBox", "Hut_TempOffice", "PortaLoo", "Airfield", "Palette_Materials", "RadioAnt",
                "Machinery", "CCTV"}))
        return kIndustrial;
    if (any(n, {"Orchard", "PolyTunnel", "Hothouse", "Wicker", "Wine"})) return kRural;
    if (any(n, {"Bin", "Shelter", "Telephone", "PostBox", "Vendor", "FoodStand", "TouristStand", "Tourist_Sign", "Bottlebank", "fountain", "Bench",
                "Table", "Chairs", "Parasol", "Umbrella", "Stall", "SandwichBoard"}))
        return kUrban;
    return kDecoration;
}

// Props never drawn away from where the game itself has them, left out of the library: one list per map, as each map
// loads its own models. The mainland's (assets/library_hidden.txt, from tools/prop_pictures/propzones.py): models no PVS
// zone lists. Storm Island's (library_hidden_549.txt, 2026-12-09): the 7 props whose models no file of either map has,
// and the 32 borrowed from the mainland (worldmodels.cpp) that need textures the island has no pictures of (drawn black).
bool listed_hidden(const std::string& n) {
    static std::mutex mu;
    static std::map<int, std::vector<std::string>> lists;   // by track
    const int track = worldmodels_track();
    std::scoped_lock lk{mu};
    auto [it, fresh] = lists.try_emplace(track);
    if (fresh) {
        const std::string file = track == kTrackMainland || track <= 0 ? "library_hidden.txt" : "library_hidden_" + std::to_string(track) + ".txt";
        if (FILE* f = std::fopen((eventlab_folder("") + "\\" + file).c_str(), "rb")) {
            char line[256];
            while (std::fgets(line, sizeof line, f)) {
                std::string s = line;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
                if (!s.empty()) it->second.push_back(s);
            }
            std::fclose(f);
        }
    }
    return std::find(it->second.begin(), it->second.end(), n) != it->second.end();
}
bool hidden(const std::string& n) { return any(n, {"proxy", " - Copy"}) || listed_hidden(n); }

} // namespace

std::vector<Category> library_categories(const std::vector<std::string>& props, const std::vector<std::string>& models,
                                         const std::vector<std::pair<std::string, std::string>>& catalog,
                                         const std::vector<std::string>& prefabs) {
    std::vector<Category> cats(kCats);
    for (int i = 0; i < kCats; ++i) cats[static_cast<size_t>(i)].name = shown_name(i);
    for (const std::string& p : props)
        if (!hidden(p)) cats[static_cast<size_t>(category_of(p))].items.push_back(p);
    // the world's models (ramps, roads, buildings...) in the tab the catalog gives them
    for (const auto& [name, tab] : catalog)
        for (int i = 0; i < kCats; ++i)
            if (tab == kNames[i]) cats[static_cast<size_t>(i)].items.push_back(name);
    for (Category& c : cats) {   // by the names shown (each looked up once)
        std::vector<std::pair<std::string, std::string>> by;
        for (std::string& i : c.items) by.emplace_back(library_name(i), std::move(i));
        std::sort(by.begin(), by.end());
        c.items.clear();
        for (auto& [shown, i] : by) c.items.push_back(std::move(i));
    }
    // L10N(max=18): a tab of the Blueprint Builder's object library: the player's own saved prefabs (shown in capitals)
    Category mine{FH2_TR(g_api, g_mod, "cat.MyPrefabs", "MY PREFABS"), {}};
    for (const std::string& f : prefabs) mine.items.push_back("prefab:" + f);
    cats.push_back(std::move(mine));
    // the ones copied in the world (L3) that aren't the catalog's
    std::vector<std::string> own;
    for (const std::string& m : models)
        if (worldmodels_display(m).empty()) own.push_back(m);
    // L10N(max=18): a tab of the Blueprint Builder's object library: objects copied from the game's world (shown in capitals)
    cats.push_back(Category{FH2_TR(g_api, g_mod, "cat.WorldObjects", "WORLD OBJECTS"), own});
    cats.erase(std::remove_if(cats.begin(), cats.end(), [](const Category& c) { return c.items.empty(); }), cats.end());
    return cats;
}

int library_tab_index(const std::string& n) {
    if (n.rfind("model:", 0) == 0) {
        const std::string tab = worldmodels_tab(n);
        for (int i = 0; i < kCats; ++i)
            if (tab == kNames[i]) return i;
        return kCats;
    }
    return category_of(n);
}

bool library_knockable(const std::string& prop) {
    const int c = category_of(prop);
    return c == kGameplay || c == kRoads || c == kNatural;
}

std::string library_key(const std::string& n) {
    if (n.rfind("prefab:", 0) == 0) return "";
    if (n.rfind("model:", 0) == 0) return worldmodels_display(n);
    std::string s = n;
    for (const char* pre : {"GEN_OBJ_", "FRA_OBJ_", "ITA_OBJ_", "GEN_VEG_", "FRA_VEG_", "ITA_VEG_", "FEST_OBJ_", "GEN_VEH_", "ITA_SF_", "FRA_SF_",
                            "GEN_SF_", "VEH_", "OBJ_", "VEG_", "GEN_", "ITA_", "FRA_"})
        if (s.size() > std::strlen(pre) && s.compare(0, std::strlen(pre), pre) == 0) {
            s = s.substr(std::strlen(pre));
            break;
        }
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '_') {
            if (!out.empty() && out.back() != ' ') out += ' ';
            continue;
        }
        // a capital after a small letter starts a word ("TrafficCone" -> "Traffic Cone"), as do digits after letters and
        // letters after digits ("Barrel01single" -> "Barrel 01 Single")
        const unsigned char u = static_cast<unsigned char>(c), v = i ? static_cast<unsigned char>(s[i - 1]) : 0;
        const bool starts = i && ((std::isupper(u) && std::islower(v)) || (std::isdigit(u) && std::isalpha(v)) || (std::isalpha(u) && std::isdigit(v)));
        if (starts && !out.empty() && out.back() != ' ') out += ' ';
        out += (out.empty() || out.back() == ' ') ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
    }
    return out;
}

// The tidy English for each made name and its translations: l10n/objects (objects.pot, <lang>.po), looked up by
// "obj.<made name>"; a name that isn't there is shown as made.
std::string library_name(const std::string& n) {
    if (n.rfind("prefab:", 0) == 0) return n.substr(7);
    const std::string key = library_key(n);
    // L10N(max=24): the name of an object copied from the game's world that has no name of its own; {number} is its number
    if (key.empty()) return fh2_fill(FH2_TR(g_api, g_mod, "cat.WorldObjectNumbered", "World object {number}"), {{"number", n.substr(n.rfind(':') + 1)}});
    const auto* end = std::end(kObjectNames);
    const auto* it  = std::lower_bound(std::begin(kObjectNames), end, key,
                                       [](const ObjectName& o, const std::string& k) { return std::strcmp(o.key, k.c_str()) < 0; });
    const char* english = it != end && key == it->key ? it->english : key.c_str();
    return fh2_tr(g_api, g_mod, ("obj." + key).c_str(), english);   // keys made at run time: l10n/objects, not the .pot
}

std::vector<std::string> library_prefabs_here(const std::vector<std::string>& prefabs) {
    const std::vector<CatalogItem> cat = world_catalog();
    if (cat.empty()) return prefabs;
    std::set<std::string> here;
    for (const CatalogItem& c : cat)
        if (!hidden(c.name)) here.insert(c.name);
    std::vector<std::string> out;
    for (const std::string& name : prefabs) {
        std::vector<Prop> props;
        if (!prefab_load(name, &props).empty()) continue;
        const bool fits = std::all_of(props.begin(), props.end(), [&](const Prop& p) {
            return p.name.rfind("model:", 0) == 0 ? worldmodels_model_of(p.name) >= 0 : here.count(p.name) > 0;
        });
        if (fits) out.push_back(name);
    }
    return out;
}

} // namespace el
