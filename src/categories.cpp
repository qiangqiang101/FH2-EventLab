// FH2's breakable objects (media\audio\AudioCollisionInfo.xml's names) sorted into FH5's Blueprint Builder
// categories by what their names say. The first rule a name matches decides; whatever matches none is Decoration.
// FH2 has nothing for FH5's Dinosaurs, Horizon History, Hot Wheels or HALO, so those tabs don't show.
#include "categories.hpp"

#include "layout.hpp"
#include "worldmodels.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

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

// models no PVS zone lists (assets/library_hidden.txt, from tools/prop_pictures/propzones.py): never drawn away from
// where the game itself has them, so they're left out
bool listed_hidden(const std::string& n) {
    static std::vector<std::string> list = [] {
        std::vector<std::string> v;
        if (FILE* f = std::fopen((eventlab_folder("") + "\\library_hidden.txt").c_str(), "rb")) {
            char line[256];
            while (std::fgets(line, sizeof line, f)) {
                std::string s = line;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
                if (!s.empty()) v.push_back(s);
            }
            std::fclose(f);
        }
        return v;
    }();
    return std::find(list.begin(), list.end(), n) != list.end();
}
bool hidden(const std::string& n) { return any(n, {"proxy", " - Copy"}) || listed_hidden(n); }

} // namespace

std::vector<Category> library_categories(const std::vector<std::string>& props, const std::vector<std::string>& models,
                                         const std::vector<std::pair<std::string, std::string>>& catalog,
                                         const std::vector<std::string>& prefabs) {
    std::vector<Category> cats(kCats);
    for (int i = 0; i < kCats; ++i) cats[static_cast<size_t>(i)].name = kNames[i];
    for (const std::string& p : props)
        if (!hidden(p)) cats[static_cast<size_t>(category_of(p))].items.push_back(p);
    // the world's models (ramps, roads, buildings...) in the tab the catalog gives them
    for (const auto& [name, tab] : catalog)
        for (int i = 0; i < kCats; ++i)
            if (tab == kNames[i]) cats[static_cast<size_t>(i)].items.push_back(name);
    for (Category& c : cats)
        std::sort(c.items.begin(), c.items.end(), [](const std::string& a, const std::string& b) { return library_name(a) < library_name(b); });
    Category mine{"MY PREFABS", {}};
    for (const std::string& f : prefabs) mine.items.push_back("prefab:" + f);
    cats.push_back(std::move(mine));
    // the ones copied in the world (L3) that aren't the catalog's
    std::vector<std::string> own;
    for (const std::string& m : models)
        if (worldmodels_display(m).empty()) own.push_back(m);
    cats.push_back(Category{"WORLD OBJECTS", own});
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

std::string library_name(const std::string& n) {
    if (n.rfind("prefab:", 0) == 0) return n.substr(7);
    if (n.rfind("model:", 0) == 0) {
        const std::string d = worldmodels_display(n);
        return d.empty() ? "World object " + n.substr(n.rfind(':') + 1) : d;
    }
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

} // namespace el
