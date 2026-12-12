// The EventLab hub: the page Pause > COMMUNITY > EVENTLAB opens (the FORZA HUB tile, renamed).
//
// One page of the platform's (add_page on the "ForzaHub" tile, of our own design: set_page_xaml), in FH2's own look,
// with five views, switched by slot 1 (the platform gives a mod one page per tile):
//   0  the hub: BLUEPRINT EVENTS 2x2, then CREATE EVENT over PREFABS, 1x1 (the pause menu's tiles); CREATE EVENT
//      starts route mode once the player's back on the road
//   1  EVENT BLUEPRINTS, laid out as the game's Bucket Lists (A_BucketListSelect.xaml): big picture tiles in a row
//   2  MY EVENTS, as the Rivals Showcases (A_DetailedRivalsMenu.xaml, Shared_Rivals.xaml): a description panel, a
//      big picture with the name, a stats panel, and the layouts as tiles along the bottom; A loads one
//   3  PREFABS, the same, for the prefabs; A makes one what the editor puts down
//   4  FIND PREFABS, as Vinyl Select (A_LiveryVinylSelect.xaml): an info panel and a grid of every prefab file
// The game's pages fill their lists from its own data; ours are written out, item by item, each time the page opens
// (on_open), so they show the files as they are. Slots: 0 the hub's selection, 1 the view, 3 the last item selected
// in the view's list (what the panels show), 4 to 7 the views' lists' selections (-1 while the focus is outside).
#include "hub.hpp"

#include <windows.h>

#include "art.hpp"
#include "categories.hpp"
#include "community.hpp"
#include "editor.hpp"
#include "eventlab.hpp"
#include "layout.hpp"
#include "gamerace.hpp"
#include "keyboard.hpp"
#include "pictures.hpp"
#include "route.hpp"
#include "world.hpp"
#include "worldmodels.hpp"
#include "travel.hpp"

#include <algorithm>
#include <mutex>
#include <cctype>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace el {
namespace {

constexpr const char* kPage = "Hub";
enum { kViewHub, kViewBlueprints /* (no page: the numbers stay as the XAML has them) */, kViewMyEvents, kViewPrefabs, kViewFind, kViewCommunity, kViewCommEvents, kViews };
// Each view's list has a slot of its own (4 + view - 1): a list told to select an item it hasn't got (one slot shared
// by lists of different lengths) crashed the game in CommonListBox::Update.
enum { kSlotHub = 0, kSlotView = 1, kSlotShown = 3, kSlotFirstList = 4 };
// (COMMUNITY's list has slot 16: 8 on are the deleted layouts')
int list_slot(int view) { return view == kViewCommunity ? 16 : view == kViewCommEvents ? 18 : kSlotFirstList + view - 1; }
constexpr size_t kMaxItems = 48;   // per view (each item adds its own panels)
// the community tabs' search menu: its chosen row, open or not; the events tabs switched to (no slide in); the chosen
// community event's popularity (0..5 stars)
constexpr int kSlotSearchRow = 19, kSlotTabSwitch = 20, kSlotStars = 21, kSlotSearchOpen = 22, kSlotSortRow = 23;
// the events galleries' first column shown (MY EVENTS, the community events tabs): gallery_page slides the grid to it
constexpr int kSlotGalleryMine = 26, kSlotGalleryComm = 27;
// GridCarMenu's car grid: three rows of 289 x 223 tiles, in 298 x 232 cells (the same 9 px gap across as down)
constexpr int kGalleryRows = 3, kGalleryCellW = 298, kGalleryCellH = 232;
// As GridCarMenu's: at the start, columns 0 to 4 beside the panel; scrolled, the grid sits kGalleryNudge further left,
// the column at place 0 partly under the glass panel, the chosen one in places 1 to 4 and a sliver of the next at the
// screen's edge. The slot: 0 not scrolled, v the column at place 0 + 1.
constexpr int kGalleryColumns = 5;    // columns in view at the start
constexpr int kGalleryNudge   = 82;
int gallery_slot(int view) { return view == kViewMyEvents ? kSlotGalleryMine : view == kViewCommEvents ? kSlotGalleryComm : -1; }
// keep the chosen tile's column in view (as a ScrollViewer does: the grid moves only when it would leave)
void gallery_follow(const char* key, int view, int item) {
    const int slot = gallery_slot(view);
    if (slot < 0 || item < 0) return;
    const int col = item / kGalleryRows, v = g_api->get_page_slot(g_mod, key, slot);
    const int lo = v == 0 ? 0 : v, hi = v == 0 ? kGalleryColumns - 1 : v + kGalleryColumns - 2;   // the chosen column's room
    int to = v;
    if (col > hi) to = col - kGalleryColumns + 2;   // in the last place
    else if (col < lo) to = col <= 1 ? 0 : col;      // in place 1 (back at the start for the first two)
    if (to != v) g_api->set_page_slot(g_mod, key, slot, to);
}
// kSlotSearchOpen: 0 closed, 1 the search menu, 2 its SORT SELECTION

// Text for a XAML attribute: escaped, and letters beyond ASCII (UTF-8: translations, names) as the hex character
// references the game decodes (it reads a page a byte a character); a text starting with { (a translation's) isn't
// taken for a markup extension.
std::string xml(const std::string& s) {
    std::string o = !s.empty() && s[0] == '{' ? "{}" : "";
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:
                if (c >= 0x20 && c < 0x7F) o += static_cast<char>(c);
                else if (c >= 0xC2 && c <= 0xF4) {   // a UTF-8 sequence; anything else (a stray byte) is left out
                    const size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
                    uint32_t cp    = c & (n == 2 ? 0x1F : n == 3 ? 0x0F : 0x07);
                    bool ok        = i + n <= s.size();
                    for (size_t k = 1; ok && k < n; ++k) {
                        const unsigned char d = static_cast<unsigned char>(s[i + k]);
                        ok                    = (d & 0xC0) == 0x80;
                        cp                    = (cp << 6) | (d & 0x3F);
                    }
                    if (!ok) break;
                    i += n - 1;
                    if (cp > 0xFFFF) o += '?';   // beyond the game's fonts
                    else if (cp >= 0xA0) {
                        char ref[16];
                        std::snprintf(ref, sizeof ref, "&#x%x;", static_cast<unsigned>(cp));
                        o += ref;
                    }
                }
        }
    }
    return o;
}
std::string upper(const std::string& s) { return text_upper(s); }
std::string tex(const char* path) { return std::string("/ForzaUI;component/Textures/Anthem/") + path + ".png"; }

// Pictures for the big panels, from the pause menu's own tiles, taken in turn.
const char* const kPictures[] = {"PauseMenuTileBackgrounds/StartRaceEvent", "PauseMenuTileBackgrounds/Showcases",
                                 "PauseMenuTileBackgrounds/OnlineRoadtrip",  "PauseMenuTileBackgrounds/OnlineFreeroam",
                                 "PauseMenuTileBackgrounds/FeatureTile1",    "PauseMenuTileBackgrounds/FeatureTile2",
                                 "PauseMenuTileBackgrounds/MyRivals",        "PauseMenuTileBackgrounds/FindNewDesign"};
std::string picture(size_t i) { return tex(kPictures[i % (sizeof kPictures / sizeof kPictures[0])]); }
// a layout's or prefab's own picture (taken as it was saved, pictures.cpp), else one of the game's
std::string own_picture(int view, const std::string& name, size_t i) {
    const std::string own = pictures_for(view == kViewMyEvents ? "layouts" : "prefabs", name);
    return own.empty() ? picture(i) : own;
}

// ---- what the views show ------------------------------------------------------------------------------------

// A saved layout or prefab, with what the panels say about it.
struct Item {
    std::string name;
    size_t props = 0, kinds = 0;
    std::string most;   // the prop it has most of
    float size = 0;     // metres across (prefabs)
    std::string creator;   // its file's "creator", if it has one (prefabs)
    std::string title;     // an event's name (its route's title: the game's race shows it); "" for none
    std::string code;      // its share code, once shared or downloaded (community.cpp keeps it in the file); "" none
    std::string route;     // an event's route: "CIRCUIT  3.9 KM" ("" none)
    std::string about;     // an event's description
    std::string location;  // an event's map (MAINLAND, STORM ISLAND...)
    std::string shown() const { return title.empty() ? name : title; }   // what the page calls it
};
std::vector<Item> g_events, g_prefabs;   // as shown (the UI thread's)

Item describe(const std::string& name, const std::vector<Prop>& props) {
    Item it;
    it.name  = name;
    it.props = props.size();
    std::map<std::string, int> count;
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    for (const Prop& p : props) {
        ++count[p.name];
        lo[0] = std::min(lo[0], p.pos[0]), lo[1] = std::min(lo[1], p.pos[2]);
        hi[0] = std::max(hi[0], p.pos[0]), hi[1] = std::max(hi[1], p.pos[2]);
    }
    it.kinds = count.size();
    int best = 0;
    for (auto& [n, c] : count)
        if (c > best) best = c, it.most = library_name(n);
    if (!props.empty()) it.size = std::max(hi[0] - lo[0], hi[1] - lo[1]);
    return it;
}

// a file's "creator": "..." or "share_code": "..." (near its start; the layout reader skips keys it doesn't know)
std::string file_key(const std::string& path, const char* key) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    char buf[4096];
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    buf[n]                = 0;
    const std::string want = std::string("\"") + key + "\"";
    const char* k   = std::strstr(buf, want.c_str());
    const char* q   = k ? std::strchr(k + want.size(), '"') : nullptr;
    const char* end = q ? std::strchr(q + 1, '"') : nullptr;
    return q && end ? std::string(q + 1, end) : std::string();
}
std::string file_creator(const std::string& path) { return file_key(path, "creator"); }

// The names on the page are page texts (API 11): a tile's (its Button's Tag), the big title (in capitals) and
// FILENAME, one text per place, so a rename changes them where they are (page_text_changed) without the page being
// opened again. g_names is what they read (any thread); g_events and g_prefabs take it back on the UI thread.
std::mutex g_names_mu;
std::vector<std::string> g_names[kViews];   // the files' names (what the buttons load, delete, rename)
std::vector<std::string> g_shown[kViews];   // what the page shows: an event's name, else its file's
bool g_names_new = false;   // a rename: g_events / g_prefabs take the names back (sync_names)
bool g_texts     = false;   // the page texts were added: the XAML binds them
std::string text_name(int view, size_t i, bool caps) {
    return std::string("EventLab_") + (caps ? "U" : "N") + std::to_string(view) + "_" + std::to_string(i);
}
void page_name(void* user, void*, char* out, size_t size) {
    const uintptr_t u = reinterpret_cast<uintptr_t>(user);
    const int view = static_cast<int>((u >> 8) & 0xFF), i = static_cast<int>(u & 0xFF);
    std::string name;
    {
        std::scoped_lock lk{g_names_mu};
        if (view < kViews && static_cast<size_t>(i) < g_shown[view].size()) name = g_shown[view][static_cast<size_t>(i)];
    }
    if (u >> 16)
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    std::snprintf(out, size, "%s", name.c_str());
}
void names_from_items();
void sync_names();

void read_items() {
    g_events.clear();
    std::vector<std::string> names = layout_files();
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
        if (g_events.size() >= kMaxItems) break;
        std::vector<Prop> props;
        Route r;
        layout_load(n, &props, &r);
        Item it    = describe(n, props);
        it.title   = r.title;
        it.creator = file_creator(layouts_dir() + "\\" + n + ".json");
        it.about   = r.description;
        if (const int track = layout_track(n); track > 0) it.location = community_location(track);
        if (r.type != kRouteNone)   // as the community tabs' details (community.cpp's info_line)
            it.route = fh2_fill(FH2_TR(g_api, g_mod, "community.info.event", "{type}, {km} KM, {n} OBJECTS"),
                                {{"type", r.type == kRouteCircuit ? FH2_TR(g_api, g_mod, "community.info.circuit", "CIRCUIT")
                                                                  : FH2_TR(g_api, g_mod, "community.info.sprint", "SPRINT")},
                                 {"km", fh2_number(g_api, r.length / 1000.0, 1)},
                                 {"n", std::to_string(props.size())}});
        g_events.push_back(it);
    }
    g_prefabs.clear();
    names = library_prefabs_here(prefab_files());   // the ones for the map the player's on
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
        if (g_prefabs.size() >= kMaxItems) break;
        std::vector<Prop> props;
        prefab_load(n, &props);
        Item it = describe(n, props);
        it.creator = file_creator(prefabs_dir() + "\\" + n + ".json");
        it.code    = file_key(prefabs_dir() + "\\" + n + ".json", "share_code");
        g_prefabs.push_back(it);
    }
    names_from_items();
}
void names_from_items() {
    std::scoped_lock lk{g_names_mu};
    for (auto& v : g_names) v.clear();
    for (auto& v : g_shown) v.clear();
    for (const Item& it : g_events) g_names[kViewMyEvents].push_back(it.name), g_shown[kViewMyEvents].push_back(it.shown());
    for (const Item& it : g_prefabs) {
        g_names[kViewPrefabs].push_back(it.name), g_names[kViewFind].push_back(it.name);
        g_shown[kViewPrefabs].push_back(it.name), g_shown[kViewFind].push_back(it.name);
    }
    g_names_new = false;
}
// on the UI thread (the page's callbacks): a rename's names into the lists the buttons use
void sync_names() {
    std::scoped_lock lk{g_names_mu};
    if (!g_names_new) return;
    for (size_t i = 0; i < g_events.size() && i < g_names[kViewMyEvents].size(); ++i) {
        g_events[i].name = g_names[kViewMyEvents][i];
        if (!g_events[i].title.empty() && i < g_shown[kViewMyEvents].size()) g_events[i].title = g_shown[kViewMyEvents][i];
    }
    for (size_t i = 0; i < g_prefabs.size() && i < g_names[kViewFind].size(); ++i) g_prefabs[i].name = g_names[kViewFind][i];
    g_names_new = false;
}
// a name's place in the XAML: its page text, or (an older platform) the name itself
std::string name_text(int view, size_t i, bool caps, const std::string& name, bool from_template = false) {
    if (!g_texts) {
        std::string n = name;
        if (caps)
            for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return xml(n);
    }
    return "{Binding FH2Mod_Text_" + text_name(view, i, caps) +
           (from_template ? ", RelativeSource={RelativeSource FindAncestor, AncestorType={x:Type Page}}}" : "}");
}

// ---- the XAML -----------------------------------------------------------------------------------------------
// Everything named here is the game's (the Global_* and Shared_* dictionaries every page has) or defined below.
const char* const kResources = R"XAML(
            <Style x:Key="EL_NoItem" TargetType="{x:Type ListBoxItem}">
                <Setter Property="Focusable" Value="False"/>
                <Setter Property="FocusVisualStyle" Value="{x:Null}"/>
                <Setter Property="Template">
                    <Setter.Value>
                        <ControlTemplate TargetType="{x:Type ListBoxItem}">
                            <ContentPresenter/>
                            <ControlTemplate.Triggers>
                                <Trigger Property="IsKeyboardFocusWithin" Value="True">
                                    <Setter Property="IsSelected" Value="True"/>
                                    <Setter Property="Panel.ZIndex" Value="20"/>
                                </Trigger>
                            </ControlTemplate.Triggers>
                        </ControlTemplate>
                    </Setter.Value>
                </Setter>
            </Style>
            <Style x:Key="EL_TabButton" TargetType="{x:Type Button}">
                <Setter Property="Focusable" Value="False"/>
                <Setter Property="IsTabStop" Value="False"/>
                <Setter Property="Template">
                    <Setter.Value>
                        <ControlTemplate TargetType="{x:Type Button}">
                            <ContentPresenter/>
                        </ControlTemplate>
                    </Setter.Value>
                </Setter>
            </Style>
            <ControlTemplate x:Key="EL_Wrap" TargetType="{x:Type local:CommonListBox}">
                <Grid HorizontalAlignment="Left" VerticalAlignment="Top">
                    <ScrollViewer Focusable="False" HorizontalScrollBarVisibility="Disabled" VerticalScrollBarVisibility="Disabled">
                        <WrapPanel IsItemsHost="True" Orientation="Vertical" Height="570"/>
                    </ScrollViewer>
                </Grid>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_Row" TargetType="{x:Type local:CommonListBox}">
                <local:VirtualizingScrollPanel FocusItemIndex="1" ItemHeight="180" ItemWidth="292" IsItemsHost="True" Padding="292,0,0,0" Margin="0,30,0,0"
                    SlideDuration="0:0:0.267" EmptyItemStyle="{StaticResource A_Style_Control_Carousel6EmptyItemStyle}"
                    KeyboardNavigation.DirectionalNavigation="Contained"/>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_Grid" TargetType="{x:Type local:CommonListBox}">
                <Grid HorizontalAlignment="Left" VerticalAlignment="Top">
                    <ScrollViewer Focusable="False" HorizontalScrollBarVisibility="Auto" VerticalScrollBarVisibility="Disabled" Width="1416">
                        <WrapPanel IsItemsHost="True" Orientation="Vertical" Height="696"/>
                    </ScrollViewer>
                </Grid>
            </ControlTemplate>
            <!-- MY EVENTS and the community events tabs: GridCarMenu's Photo Gallery (A_PhotoCuration.xaml): two rows of
                 289 x 223 tiles (its car grid's three rows), a faint tile where a deleted event was. GridCarMenu makes its rows by hooking the game's
                 VirtualizingScrollPanel (one row on its own), so here they're a WrapPanel the page slides (gallery_page) -->
            <Color x:Key="EL_Color_SubText">#FF6A747D</Color>
            <Style x:Key="EL_GalleryEmpty" TargetType="{x:Type Control}">
                <Setter Property="Focusable" Value="False"/>
                <Setter Property="Panel.ZIndex" Value="-10"/>
                <Setter Property="Template">
                    <Setter.Value>
                        <ControlTemplate>
                            <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileEmpty_Background}" Width="289" Height="223" HorizontalAlignment="Left" VerticalAlignment="Top" Margin="4,4,5,5"/>
                        </ControlTemplate>
                    </Setter.Value>
                </Setter>
            </Style>
            <ControlTemplate x:Key="EL_Gallery" TargetType="{x:Type local:CommonListBox}">
                <!-- a Canvas: nothing clips the tiles (a ScrollViewer's always does), they run under the glass panel and off the
                     screen's edge as GridCarMenu's; gallery_page slides them a column at a time -->
                <Canvas HorizontalAlignment="Left" VerticalAlignment="Top" Margin="0,12,0,0">
                    <WrapPanel IsItemsHost="True" Orientation="Vertical" Height="696"/>
                </Canvas>
            </ControlTemplate>
            <!-- a gallery tile: the frame (the tile, its growing and its outline when chosen); what's on it is the button's Content -->
            <ControlTemplate x:Key="EL_GalleryTile" TargetType="{x:Type Button}">
                <ControlTemplate.Resources>
                    <Storyboard x:Key="EL_GTileUp">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="1.065"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="1.065"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Highlight" Storyboard.TargetProperty="(UIElement.Opacity)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="1"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                    <Storyboard x:Key="EL_GTileDown">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Highlight" Storyboard.TargetProperty="(UIElement.Opacity)"><EasingDoubleKeyFrame KeyTime="0:0:0.15" Value="0"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                </ControlTemplate.Resources>
                <Canvas Width="289" Height="223" Margin="4,4,5,5" HorizontalAlignment="Left" VerticalAlignment="Top" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <Grid x:Name="Scaled" Width="289" Height="223" RenderTransformOrigin="0.5,0.5">
                        <Grid.RenderTransform><TransformGroup><ScaleTransform/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></Grid.RenderTransform>
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_Tile_Background}"/>
                        <ContentPresenter/>
                        <Border x:Name="Highlight" Opacity="0" BorderThickness="5" IsHitTestVisible="False">
                            <Border.BorderBrush><SolidColorBrush Color="{StaticResource A_Color_TileSelected_Background}"/></Border.BorderBrush>
                        </Border>
                    </Grid>
                </Canvas>
                <ControlTemplate.Triggers>
                    <Trigger Property="IsFocused" Value="True">
                        <Setter Property="Panel.ZIndex" Value="20"/>
                        <Trigger.EnterActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_GTileUp}"/></Trigger.EnterActions>
                        <Trigger.ExitActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_GTileDown}"/></Trigger.ExitActions>
                    </Trigger>
                </ControlTemplate.Triggers>
            </ControlTemplate>
)XAML";
// the hub's tiles (their headings in the game's language): between kResources and kResourcesTiles
std::string tile_items() {
    auto item = [](const char* key, const char* heading, bool alternate, const char* icon) {
        return std::string("            <local:TileMenuDataItem x:Key=\"") + key + "\" Heading=\"" + xml(heading) + "\"" +
               (alternate ? " UseAlternateColors=\"True\"" : "") + " Icon=\"/ForzaUI;component/Textures/Anthem/" + icon + ".png\"/>\n";
    };
    // L10N(max=22): the hub's big tile heading, opening the events page (community events, the player's own, favorites, history); Blueprint as in Blueprint Builder (EventLab's editor)
    return item("EL_Item_MyEventsBig", FH2_TR(g_api, g_mod, "hub.tile.blueprintevents", "BLUEPRINT EVENTS"), true, "PauseMenuTileBackgrounds/StartRaceEvent") +
           // L10N(max=18): a tile heading on the hub page: the events page (not shown at present)
           item("EL_Item_MyEvents", FH2_TR(g_api, g_mod, "hub.tile.events", "EVENTS"), false, "Icons/PauseMenu/RoadTripProgress") +
           // L10N(max=18): a tile heading on the hub page (the prefabs grid)
           item("EL_Item_Prefabs", FH2_TR(g_api, g_mod, "hub.tile.prefabs", "PREFABS"), false, "Icons/PauseMenu/VinylGroups") +
           // L10N(max=18): a tile heading on the hub page: starts a new event (its route is driven first, then its objects placed)
           item("EL_Item_CreateRoute", FH2_TR(g_api, g_mod, "hub.tile.createevent", "CREATE EVENT"), true, "PauseMenuTileBackgrounds/FestivalRoutes") +
           // L10N(max=18): a tile heading on the hub page (not shown at present)
           item("EL_Item_FindPrefabs", FH2_TR(g_api, g_mod, "hub.tile.findprefabs", "FIND PREFABS"), false, "Icons/PauseMenu/CommunityNews");
}
const char* const kResourcesTiles = R"XAML(
            <!-- the game's A_ControlTemplate_SquareImageTile_NormalTitle, its picture covering the tile (cropped, not squashed) -->
            <ControlTemplate x:Key="EL_CoverTile" TargetType="{x:Type Button}">
                <Grid Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <Grid Style="{StaticResource A_Style_Grid_HiddenWhenLocked}">
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileShadow}"/>
                    </Grid>
                    <Grid Style="{StaticResource A_Style_Grid_MotionBlur}">
                        <Grid ClipToBounds="True">
                            <local:FZMaterial ImageSource="{Binding DataContext.Icon, RelativeSource={RelativeSource TemplatedParent}}" Stretch="UniformToFill" StretchDirection="Both" HorizontalAlignment="Stretch" VerticalAlignment="Stretch"/>
                        </Grid>
                        <Grid Margin="{StaticResource A_Thickness_TilePadding}">
                            <local:FZTextBlock Name="Heading" Text="{Binding DataContext.Heading, RelativeSource={RelativeSource TemplatedParent}}" Style="{StaticResource A_Style_FZTextBlock_TileTitle}" TextWrapping="Wrap" HorizontalAlignment="Left" TextAlignment="Left"/>
                        </Grid>
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                    </Grid>
                </Grid>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_ComingSoon" TargetType="{x:Type Button}">
                <Grid Width="560" Height="560" Margin="0,0,6,0" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileShadow}" VerticalAlignment="Stretch" HorizontalAlignment="Stretch"/>
                    <Grid>
                        <local:FZMaterial Preset="{StaticResource A_FZMaterialPresetGlass_Standard}" Color="#00000000"/>
                        <Image Source="/ForzaUI;component/Textures/Data_Bound/Anthem/BucketList_Tiles/Coming_Soon.png" Stretch="Uniform"/>
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                        <Grid VerticalAlignment="Center" HorizontalAlignment="Center" RenderTransformOrigin="0.5,0.5">
                            <Grid.RenderTransform>
                                <TransformGroup>
                                    <TranslateTransform X="0" Y="5"/>
                                    <RotateTransform Angle="-45"/>
                                </TransformGroup>
                            </Grid.RenderTransform>
                            <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_AnthemA}" FontSize="130" Color="#B3F5F5F5" Text="{local:Loc BucketList.IDS_ComingSoon}" MaxWidth="700"/>
                        </Grid>
                        <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_AnthemA}" FontSize="60" Color="#FFF5F5F5" Text="{Binding Heading}" Margin="30,20,30,0"
                                           VerticalAlignment="Top" HorizontalAlignment="Left"/>
                    </Grid>
                </Grid>
            </ControlTemplate>

            <!-- MY EVENTS and PREFABS: the Showcases' tiles along the bottom -->
            <!-- a carousel tile as the game's (Shared_Carousel.xaml, A_DataTemplate_Carousel6ListItem): the focused one grows
                 to 1.12 over 0.3 s, over its neighbours, its drop shadow growing from 0.75 under it -->
            <ControlTemplate x:Key="EL_ShowcaseTile" TargetType="{x:Type Button}">
                <ControlTemplate.Resources>
                    <Storyboard x:Key="EL_TileUp">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.12"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.12"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                    <Storyboard x:Key="EL_TileDown">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="0.75"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="0.75"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                </ControlTemplate.Resources>
                <Grid Width="286" Height="180" Margin="0,0,6,0" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <Canvas>
                        <local:FZMaterial x:Name="Shadow" ImageSource="/ForzaUI;component/Textures/Anthem/Shadows/DropShadow.png" Width="380" Height="255" Canvas.Left="-47" Canvas.Top="-38" RenderTransformOrigin="0.5,0.5" Opacity="0.4">
                            <local:FZMaterial.RenderTransform><TransformGroup><ScaleTransform ScaleX="0.75" ScaleY="0.75"/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></local:FZMaterial.RenderTransform>
                        </local:FZMaterial>
                    </Canvas>
                    <Grid x:Name="Scaled" RenderTransformOrigin="0.5,0.5" ClipToBounds="True">
                        <Grid.RenderTransform><TransformGroup><ScaleTransform/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></Grid.RenderTransform>
                        <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                        <!-- the event's own photo (its flyer), filling the tile without stretching; its name on a band -->
                        <local:FZMaterial ImageSource="{Binding Icon}" Stretch="UniformToFill" ClipToBounds="True"/>
                        <local:FZMaterial Color="{StaticResource A_Color_Header_Background}" Opacity="0.75" Height="44" VerticalAlignment="Bottom"/>
                        <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Heading_ExtraSmall}" Color="{StaticResource A_Color_Header_Text}" Text="{Binding Tag, RelativeSource={RelativeSource TemplatedParent}}"
                                           HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,10"/>
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                    </Grid>
                </Grid>
                <ControlTemplate.Triggers>
                    <Trigger Property="IsFocused" Value="True">
                        <Trigger.EnterActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_TileUp}"/></Trigger.EnterActions>
                        <Trigger.ExitActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_TileDown}"/></Trigger.ExitActions>
                    </Trigger>
                </ControlTemplate.Triggers>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_CommShowcaseTile" TargetType="{x:Type Button}">
                <ControlTemplate.Resources>
                    <Storyboard x:Key="EL_CTileUp">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.12"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.12"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                    <Storyboard x:Key="EL_CTileDown">
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Scaled" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="1.0"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleX)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="0.75"/></DoubleAnimationUsingKeyFrames>
                        <DoubleAnimationUsingKeyFrames Storyboard.TargetName="Shadow" Storyboard.TargetProperty="(UIElement.RenderTransform).(TransformGroup.Children)[0].(ScaleTransform.ScaleY)"><EasingDoubleKeyFrame KeyTime="0:0:0.3" Value="0.75"/></DoubleAnimationUsingKeyFrames>
                    </Storyboard>
                </ControlTemplate.Resources>
                <Grid Width="286" Height="180" Margin="0,0,6,0" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <Canvas>
                        <local:FZMaterial x:Name="Shadow" ImageSource="/ForzaUI;component/Textures/Anthem/Shadows/DropShadow.png" Width="380" Height="255" Canvas.Left="-47" Canvas.Top="-38" RenderTransformOrigin="0.5,0.5" Opacity="0.4">
                            <local:FZMaterial.RenderTransform><TransformGroup><ScaleTransform ScaleX="0.75" ScaleY="0.75"/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></local:FZMaterial.RenderTransform>
                        </local:FZMaterial>
                    </Canvas>
                    <Grid x:Name="Scaled" RenderTransformOrigin="0.5,0.5" ClipToBounds="True">
                        <Grid.RenderTransform><TransformGroup><ScaleTransform/><SkewTransform/><RotateTransform/><TranslateTransform/></TransformGroup></Grid.RenderTransform>
                        <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                        <!-- the event's own photo (its flyer), filling the tile without stretching; its name on a band -->
                        <local:FZMaterial ImageSource="{Binding Content, RelativeSource={RelativeSource TemplatedParent}}" Stretch="UniformToFill" ClipToBounds="True"/>
                        <local:FZMaterial Color="{StaticResource A_Color_Header_Background}" Opacity="0.75" Height="44" VerticalAlignment="Bottom"/>
                        <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Heading_ExtraSmall}" Color="{StaticResource A_Color_Header_Text}" Text="{Binding Tag, RelativeSource={RelativeSource TemplatedParent}}"
                                           HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,10"/>
                        <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                    </Grid>
                </Grid>
                <ControlTemplate.Triggers>
                    <Trigger Property="IsFocused" Value="True">
                        <Trigger.EnterActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_CTileUp}"/></Trigger.EnterActions>
                        <Trigger.ExitActions><BeginStoryboard HandoffBehavior="SnapshotAndReplace" Storyboard="{StaticResource EL_CTileDown}"/></Trigger.ExitActions>
                    </Trigger>
                </ControlTemplate.Triggers>
            </ControlTemplate>

            <!-- PREFABS: Vinyl Select's grid tiles, 3 to a column; a prefab with a photo shows it -->
            <ControlTemplate x:Key="EL_GridPhotoTile" TargetType="{x:Type Button}">
                <Grid Width="226" Height="226" Margin="0,0,6,6" ClipToBounds="True" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                    <local:FZMaterial ImageSource="{Binding Icon}" Stretch="UniformToFill"/>
                    <local:FZMaterial Color="{StaticResource A_Color_Header_Background}" Opacity="0.75" Height="56" VerticalAlignment="Bottom"/>
                    <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Heading_ExtraSmall}" Color="{StaticResource A_Color_Header_Text}" Text="{Binding Tag, RelativeSource={RelativeSource TemplatedParent}}"
                                       HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,26"/>
                    <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Body_Minimum}" Color="{StaticResource A_Color_Header_Text}" Text="{Binding Description}"
                                       HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,8"/>
                    <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                </Grid>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_CommTile" TargetType="{x:Type Button}">
                <Grid Width="226" Height="226" Margin="0,0,6,6" ClipToBounds="True" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                    <local:FZMaterial ImageSource="{Binding Content, RelativeSource={RelativeSource TemplatedParent}}" Stretch="UniformToFill"/>
                    <local:FZMaterial Color="{StaticResource A_Color_Header_Background}" Opacity="0.75" Height="44" VerticalAlignment="Bottom"/>
                    <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Heading_ExtraSmall}" Color="{StaticResource A_Color_Header_Text}" Text="{Binding Tag, RelativeSource={RelativeSource TemplatedParent}}"
                                       HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,10"/>
                    <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                </Grid>
            </ControlTemplate>
            <ControlTemplate x:Key="EL_GridTile" TargetType="{x:Type Button}">
                <Grid Width="226" Height="226" Margin="0,0,6,6" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                    <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Heading_ExtraSmall}" Color="{StaticResource A_Color_Tile_Title}" Text="{Binding Tag, RelativeSource={RelativeSource TemplatedParent}}"
                                       TextWrapping="Wrap" HorizontalAlignment="Left" VerticalAlignment="Top" Margin="12,10,12,0"/>
                    <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_Body_Minimum}" Color="{StaticResource A_Color_Tile_Title}" Text="{Binding Description}"
                                       HorizontalAlignment="Left" VerticalAlignment="Bottom" Margin="12,0,12,14"/>
                    <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileSelectionBar}"/>
                </Grid>
            </ControlTemplate>
)XAML";

// The game's page transitions: elements fade in and come forward in turn (their index) as the page opens, and go
// back out as it closes. The platform's page has the UIPageTransitionManager; each element joins with this style.
std::string anim(int index) {
    return " Style=\"{StaticResource A_Style_FrameworkElement_DefaultTransition}\" local:UIPageTransitionManager.TransitionIndex=\"" +
           std::to_string(index) + "\"";
}
// for a Button whose template takes the index from the button (the game's tile templates and ours)
std::string anim_index(int index) { return " local:UIPageTransitionManager.TransitionIndex=\"" + std::to_string(index) + "\""; }

// Switching views (the hub, MY EVENTS, PREFABS) happens in one page, so the page's own transition (as it opens) doesn't
// play: each view's panel plays the game's element transition (Global_Transitions' A_Style_FrameworkElement_DefaultTransition
// transition_in: opacity 0 to 1, ZPanel.ZOffset 300 to 0, 0.3 s, quartic ease out) as its view comes up.
// (EVENTS' tabs, MY EVENTS and the community ones, and PREFABS' two are views too: switching tab (slot kSlotTabSwitch 1)
// doesn't slide in.)
std::string view_in(int view) {
    const bool tabs = view == kViewMyEvents || view == kViewCommEvents || view == kViewFind || view == kViewCommunity;
    const std::string on = tabs ? "<MultiDataTrigger><MultiDataTrigger.Conditions><Condition Binding=\"{Binding FH2Mod_Slot_1_Is_" + std::to_string(view) +
                                      "}\" Value=\"True\"/><Condition Binding=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotTabSwitch) +
                                      "_Is_0}\" Value=\"True\"/></MultiDataTrigger.Conditions><MultiDataTrigger.EnterActions>"
                                : "<DataTrigger Binding=\"{Binding FH2Mod_Slot_1_Is_" + std::to_string(view) + "}\" Value=\"True\"><DataTrigger.EnterActions>";
    const std::string off = tabs ? "</MultiDataTrigger.EnterActions></MultiDataTrigger>" : "</DataTrigger.EnterActions></DataTrigger>";
    return "<StackPanel.Style><Style TargetType=\"{x:Type StackPanel}\"><Style.Triggers>" + on + "<BeginStoryboard><Storyboard>"
           "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"Opacity\"><DiscreteDoubleKeyFrame KeyTime=\"0\" Value=\"0\"/>"
           "<EasingDoubleKeyFrame KeyTime=\"0:0:0.3\" Value=\"1\"/></DoubleAnimationUsingKeyFrames>"
           "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:ZPanel.ZOffset)\"><DiscreteDoubleKeyFrame KeyTime=\"0\" Value=\"300\"/>"
           "<EasingDoubleKeyFrame KeyTime=\"0:0:0.3\" Value=\"0\"><EasingDoubleKeyFrame.EasingFunction><QuarticEase EasingMode=\"EaseOut\"/>"
           "</EasingDoubleKeyFrame.EasingFunction></EasingDoubleKeyFrame></DoubleAnimationUsingKeyFrames>"
           "</Storyboard></BeginStoryboard>" + off + "</Style.Triggers></Style></StackPanel.Style>";
}
std::string shown(int view) { return "{Binding FH2Mod_Slot_1_Is_" + std::to_string(view) + ", Converter={StaticResource FH2Mod_ShowIf}}"; }
// MY EVENTS' X deletes a layout: its tile goes at once (the page's XAML is only read again as it opens) through slot
// kSlotFirstDeleted + i % 8 holding i + 1. Two deleted the same visit whose places differ by a multiple of 8 share a
// slot: the first comes back until EVENTLAB is opened again.
constexpr int kSlotFirstDeleted = 8;
constexpr int kSlotFirstFound   = 32;   // PREFABS' search: slot 32 + i is 1 while prefab i isn't one it found (to 32 + kMaxItems)
std::string deleted_hidden(size_t i) {
    return " Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotFirstDeleted + i % 8) + "_Is_" + std::to_string(i + 1) +
           ", Converter={StaticResource FH2Mod_HideIf}}\"";
}
// In its place, the carousel's own empty tile (the look of the row's end): the row places tiles by their place in the
// list, so a hidden one left a hole (the last one deleted: a gap before the row's faint tiles)
std::string deleted_shown(size_t i) {
    return " Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotFirstDeleted + i % 8) + "_Is_" + std::to_string(i + 1) +
           ", Converter={StaticResource FH2Mod_ShowIf}}\"";
}
// The game fills a strip or grid with empty tiles where it has no items (Monthly Rivals, Vinyl Select): a layer of
// them under the list, the tiles over them.
std::string placeholders(int count, int w, int h, const char* margin) {
    std::string out;
    for (int k = 0; k < count; ++k)
        out += "<Grid Width=\"" + std::to_string(w) + "\" Height=\"" + std::to_string(h) + "\" Margin=\"" + margin +
               "\"><local:FZMaterial Color=\"{StaticResource A_Color_Tile_Background}\" Opacity=\"0.35\"/></Grid>";
    return out;
}
std::string item_shown(size_t i) { return "{Binding FH2Mod_Slot_3_Is_" + std::to_string(i) + ", Converter={StaticResource FH2Mod_ShowIf}}"; }
std::string enabled(int view) { return "{Binding FH2Mod_Slot_1_Is_" + std::to_string(view) + "}"; }
std::string list_attrs(int view) {
    return " ItemContainerStyle=\"{StaticResource EL_NoItem}\" SelectedIndex=\"{Binding FH2Mod_Slot_" + std::to_string(list_slot(view)) +
           ", Mode=TwoWay}\" IsEnabled=\"" + enabled(view) +
           "\" KeyboardNavigation.DirectionalNavigation=\"Contained\"";
}
std::string title(const char* tab, const char* name) {
    return "<Grid HorizontalAlignment=\"Left\" Margin=\"0,0,0,12\"" + anim(0) +
           "><ContentControl Style=\"{StaticResource A_Style_ContentControl_ScreenTitleBlock}\" Tag=\"" + xml(tab) + "\" Content=\"" + xml(name) +
           "\"/></Grid>";
}
// A data item for one tile: its title, picture or icon, and a second line.
std::string data_item(const std::string& key, const std::string& heading, const std::string& icon, const std::string& description = "") {
    return "<local:TileMenuDataItem x:Key=\"" + key + "\" Heading=\"" + xml(heading) + "\" Description=\"" + xml(description) + "\" Icon=\"" + icon + "\"/>";
}

std::string hub_view() {
    // in the list's order, the columns fill top to bottom: BLUEPRINT EVENTS 2x2 | CREATE EVENT, PREFABS (the player's layout)
    struct T {
        const char *name, *item, *size, *tmpl;
    };
    const T tiles[] = {{"FirstItem", "EL_Item_MyEventsBig", "2x2", "A_ControlTemplate_SquareImageTile_NormalTitle"},
                       {"CreateRoute", "EL_Item_CreateRoute", "1x1", "EL_CoverTile"},
                       {"Prefabs", "EL_Item_Prefabs", "1x1", "A_ControlTemplate_IconTile"}};
    std::string list;
    int k = 1;
    for (const T& t : tiles)
        list += std::string("<Button x:Name=\"") + t.name + "\" Margin=\"0,0,6,6\" DataContext=\"{StaticResource " + t.item +
                "}\" Style=\"{StaticResource A_Style_Button_Tile_" + t.size + "}\" Template=\"{StaticResource " + t.tmpl +
                "}\" local:TileMenuNavigationManager.TileState=\"Enabled\"" + anim_index(k++) + "/>";
    return "<StackPanel Visibility=\"" + shown(kViewHub) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(kViewHub) +
           // L10N(max=22): the small heading over the hub page's title EVENTLAB: the pause menu tab it's under
           title(FH2_TR(g_api, g_mod, "hub.title.community", "COMMUNITY"), "EVENTLAB") +
           "<local:CommonListBox x:Name=\"OptionsList\" Template=\"{StaticResource EL_Wrap}\" ItemContainerStyle=\"{StaticResource EL_NoItem}\""
           " SelectedIndex=\"{Binding FH2Mod_Slot_0, Mode=TwoWay}\" IsEnabled=\"" + enabled(kViewHub) + "\" KeyboardNavigation.DirectionalNavigation=\"Contained\">" +
           list + "</local:CommonListBox></StackPanel>";
}


// Each tab is a button that can't take the focus, its Tag what a click on it is for FH2 Mouse & Keyboard: as many LB or
// RB presses as get there ("FH2Mouse:RB 2"; "FH2Mouse:" on the tab that's up: nothing), as GridCarMenu's tabs.
std::string tab_bar(const std::vector<const char*>& labels, int active) {
    std::string x = "<StackPanel Orientation=\"Horizontal\" Height=\"57\" HorizontalAlignment=\"Left\" Margin=\"0,0,0,12\"" + anim(1) + ">"
                    "<Button Style=\"{StaticResource A_Style_Button_TabTitleLB}\" Focusable=\"False\" IsTabStop=\"False\" Tag=\"FH2Mouse:LB 1\"/>";
    for (size_t i = 0; i < labels.size(); ++i) {
        const bool on   = static_cast<int>(i) == active;
        const int steps = static_cast<int>(i) - active;
        if (i) x += "<local:FZMaterial Style=\"{StaticResource A_Style_FZMaterial_Divider}\"/>";
        x += "<Button Style=\"{StaticResource EL_TabButton}\" Tag=\"FH2Mouse:" +
             (steps ? std::string(steps > 0 ? "RB " : "LB ") + std::to_string(steps > 0 ? steps : -steps) : std::string()) + "\">";
        x += std::string("<local:FZMaterial Height=\"57\" Color=\"{StaticResource ") + (on ? "A_Color_Ribbon_Selected" : "A_Color_Ribbon_Unselected") +
             "}\"><local:FZTextBlock Text=\"" + xml(labels[i]) + "\" Style=\"{StaticResource A_Style_FZTextBlock_AnthemB}\" FontSize=\"30\" Color=\"" +
             (on ? "Black" : "{StaticResource A_Color_Tile_Background}") + "\" Margin=\"18,0\" VerticalAlignment=\"Center\"/></local:FZMaterial></Button>";
    }
    return x + "<Button Style=\"{StaticResource A_Style_Button_TabTitleRB}\" Focusable=\"False\" IsTabStop=\"False\" Tag=\"FH2Mouse:RB 1\"/></StackPanel>";
}
// L10N(max=24): the events page's tab of events other players shared on the community server
const char* tab_comm_events() { return FH2_TR(g_api, g_mod, "community.tab.events", "COMMUNITY EVENTS"); }
// L10N(max=24): the events page's tab of the player's own events
const char* tab_my_events() { return FH2_TR(g_api, g_mod, "community.tab.myevents", "MY EVENTS"); }
// L10N(max=24): the prefabs page's tab of prefabs other players shared on the community server
const char* tab_comm_prefabs() { return FH2_TR(g_api, g_mod, "community.tab.prefabs", "COMMUNITY PREFABS"); }
// L10N(max=24): the prefabs page's tab of the player's own prefabs
const char* tab_my_prefabs() { return FH2_TR(g_api, g_mod, "community.tab.myprefabs", "MY PREFABS"); }
// L10N(max=22): the events page's title (both tabs)
const char* events_title() { return FH2_TR(g_api, g_mod, "community.title.events", "EVENTS"); }
// L10N(max=24): the events page's tab of community events the player marked as favorites (Y)
const char* tab_favorites() { return FH2_TR(g_api, g_mod, "community.tab.favorites", "FAVORITES"); }
// L10N(max=24): the events page's tab of community events the player has raced
const char* tab_history() { return FH2_TR(g_api, g_mod, "community.tab.history", "HISTORY"); }
// the events page's tabs: 0 COMMUNITY EVENTS, 1 MY EVENTS, 2 FAVORITES, 3 HISTORY; the prefabs page's: COMMUNITY, MY
constexpr int kEvTabs = 4;
std::string events_tabs(int active) { return tab_bar({tab_comm_events(), tab_my_events(), tab_favorites(), tab_history()}, active); }
std::string prefab_tabs(int active) { return tab_bar({tab_comm_prefabs(), tab_my_prefabs()}, active); }

// FIND PREFABS: Vinyl Select's layout.
std::string find_view(std::string* res) {
    std::string info, tiles;
    for (size_t i = 0; i < g_prefabs.size(); ++i) {
        const Item& it = g_prefabs[i];
        const std::string key = "EL_V4_" + std::to_string(i);
        const std::string photo = pictures_for("prefabs", it.name);
        const std::string props = fh2_number(g_api, static_cast<double>(it.props));
        *res += data_item(key, it.name, photo.empty() ? pictures_community_xaml(-1, -1) : photo,   // (no picture: the grey none; the Vinyl Groups icon's page curl hung out of the tile)
                          // L10N(max=20): the second line on a prefab's tile in the PREFABS grid; {n} is how many props it has
                          fh2_fill(FH2_TR_PLURAL(g_api, g_mod, "hub.find.tile.props", "{n} PROP", "{n} PROPS", static_cast<int64_t>(it.props)), {{"n", props}}));
        // L10N(max=30): a prefab's size in the PREFABS info panel; {metres} is the number
        const std::string size = fh2_fill(FH2_TR(g_api, g_mod, "hub.find.size", "{metres} m across"), {{"metres", fh2_number(g_api, it.size)}});
        auto row = [](const char* label, const std::string& value, bool bound = false) {
            return std::string("<local:FZTextBlock Margin=\"15,20,15,0\" Text=\"") + xml(label) +
                   "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>"
                   "<local:FZTextBlock Margin=\"15,0,15,0\" Text=\"" + (bound ? value : xml(value)) +
                   "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>";
        };
        info += "<StackPanel Visibility=\"" + item_shown(i) + "\">" +
                // L10N(max=16): a label in the PREFABS info panel, over the prefab's file name
                row(FH2_TR(g_api, g_mod, "hub.find.row.filename", "FILENAME"), name_text(kViewFind, i, false, it.name), true) +
                // L10N(max=16): a label in the PREFABS info panel, over the name of who made the prefab
                row(FH2_TR(g_api, g_mod, "hub.find.row.creator", "CREATOR"), it.creator.empty() ? "-" : it.creator) +
                // L10N(max=16): a label in the PREFABS info panel, over how many props the prefab has
                row(FH2_TR(g_api, g_mod, "hub.find.row.props", "PROPS"), props) +
                // L10N(max=16): a label in the PREFABS info panel, over the prefab's size
                row(FH2_TR(g_api, g_mod, "hub.find.row.size", "SIZE"), size) +
                // L10N(max=16): a label in the PREFABS info panel, over the prop it has most of (its name stays English)
                row(FH2_TR(g_api, g_mod, "hub.find.row.mostused", "MOST USED"), it.most.empty() ? "-" : it.most) + "</StackPanel>";
        tiles += "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotFirstFound + i) +
                 "_Is_1, Converter={StaticResource FH2Mod_HideIf}}\"><Button x:Name=\"V4_" + std::to_string(i) + "\" DataContext=\"{StaticResource " + key +
                 "}\" Template=\"{StaticResource " + (photo.empty() ? "EL_GridTile" : "EL_GridPhotoTile") + "}\" Tag=\"" +
                 name_text(kViewFind, i, false, it.name, true) + "\"" +
                 anim_index(2 + static_cast<int>(std::min<size_t>(i, 10))) + "/></Grid>";
    }
    // with none: the game's empty look (Recommended Designs, MY EVENTS): a plain panel, the placeholders, and the message
    // in a dark panel over them
    std::string message;
    if (g_prefabs.empty())
        message = "<Grid Width=\"1000\" Height=\"300\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\"><local:FZMaterial Color=\"{StaticResource "
                  "A_Color_Header_Background}\"/><local:FZTextBlock Text=\"" +
                  // L10N(max=250): PREFABS with no prefabs yet, in the middle of the page; SAVE PREFAB is the editor menu's item; {folder} is a folder name
                  xml(fh2_fill(FH2_TR(g_api, g_mod, "hub.find.empty",
                                      "Your prefabs show here. In the editor, select props with X, then save them with SAVE PREFAB in its menu. "
                                      "Prefabs others have shared go in {folder}."),
                               {{"folder", "fh2-mods\\EventLab\\prefabs"}})) +
                  "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" "
                  "Color=\"{StaticResource A_Color_Header_Text}\" TextWrapping=\"Wrap\" TextAlignment=\"Center\" Width=\"760\" HorizontalAlignment=\"Center\" "
                  "VerticalAlignment=\"Center\"/></Grid>";
    else info += "<local:FZTextBlock Margin=\"15,30,15,0\" Text=\"" +
            // L10N(max=120): under the PREFABS info panel; {folder} is a folder name
            xml(fh2_fill(FH2_TR(g_api, g_mod, "hub.find.shared2", "Press X to share one in COMMUNITY PREFABS. They're .json files in {folder}."),
                         {{"folder", "fh2-mods\\EventLab\\prefabs"}})) +
            "\" TextWrapping=\"Wrap\""
            " Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>" +
            (g_texts ? std::string("<local:FZTextBlock Margin=\"15,20,15,0\" Text=\"{Binding FH2Mod_Text_EventLab_Search}\" TextWrapping=\"Wrap\""
                                   " Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_Header_Text}\"/>")
                     : std::string());
    return "<StackPanel Visibility=\"" + shown(kViewFind) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(kViewFind) +
           // L10N(max=22): the PREFABS grid page's title
           title("EVENTLAB", FH2_TR(g_api, g_mod, "hub.prefabs.title", "PREFABS")) + prefab_tabs(1) +
           "<StackPanel Orientation=\"Horizontal\"><Grid Width=\"344\" Height=\"696\" VerticalAlignment=\"Top\" Margin=\"0,0,6,0\"" + anim(1) + ">"
           "<local:FZMaterial Color=\"{StaticResource A_Color_InactiveTitle_Background}\" Preset=\"{StaticResource A_FZMaterialPresetGlass_Standard}\"/>"
           "<StackPanel>" + info + "</StackPanel></Grid>"
           "<Grid Height=\"696\" VerticalAlignment=\"Top\"><WrapPanel Orientation=\"Vertical\" Height=\"696\" Width=\"1416\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Left\">" +
           placeholders(18, 226, 226, "0,0,6,6") + "</WrapPanel>"
           "<local:CommonListBox x:Name=\"V4_List\" Template=\"{StaticResource EL_Grid}\"" + list_attrs(kViewFind) + " Height=\"696\">" + tiles +
           "</local:CommonListBox>" + message + "</Grid></StackPanel></StackPanel>";
}

// ---- COMMUNITY: events and prefabs shared on the community server (community.cpp, docs/community.md) -------------
// The events page's tabs COMMUNITY EVENTS, FAVORITES and HISTORY (view kViewCommEvents, MY EVENTS' design: the
// chosen one's description, big picture and stats, the list as a row of tiles), and the prefabs page's COMMUNITY
// PREFABS (view kViewCommunity, the grid). Their lists come as they come (community.cpp: the server's, or FAVORITES' and
// HISTORY's kept on this PC), so the tiles' titles and lines are page texts and their pictures slots of their own.
// A on an event races it (ENTER EVENT: fetched into fh2-mods\EventLab\community, not MY EVENTS), on a prefab downloads
// it into PREFABS; X reports; Y makes an event a favorite (or not), removes one of the player's own prefabs; View
// searches the server's. Slot 17 is the events page's tab, 80 + i is 1 while the list has an item i.
std::mutex g_search_mu;
std::string g_search_note;   // "No prefab has ..." on MY PREFABS (page text EventLab_Search; also a prefab's SHARE outcome)
constexpr int kSlotEvTab = 17, kSlotCommItem = 80;
// a community item's slot (0 none, 1 its picture's coming, 2 all in): 80..127, then 24.. (the page has 128; 32..79 are
// PREFABS' search's, 19..23 the dialogs')
int comm_slot(int i) { return i < 48 ? kSlotCommItem + i : 24 + (i - 48); }
std::mutex g_comm_mu;
CommunityList g_comm;          // as shown
int g_comm_view = 0;           // kViewCommEvents or kViewCommunity while one's up, else 0
int g_ev_tab    = 0;           // the events page's community tab: 0 COMMUNITY EVENTS, 2 FAVORITES, 3 HISTORY
std::string g_search[3];   // the search menu's fields: name, creator (gamertag), share code ("" any)
int g_sort = 0;            // the community list's order: 0 latest (newest first), 1 popularity, 2 downloads
std::string g_comm_status;     // a line for the player: loading, an error, a note
int g_comm_sel = 0;            // the item the panels show

std::string comm_kind() { return g_comm_view == kViewCommunity ? "prefab" : "event"; }

// The page texts: 0 + i an item's title, 100 + i its line; 200 the status; the chosen one's 201 title, 202 creator,
// 203 details, 204 description, 205 downloads, 206 marks (FAVORITE, SHARED BY YOU)
std::string comm_text_name(int code) {
    if (code >= 400) return "EventLab_CR" + std::to_string(code - 400);   // an item's creator
    if (code >= 300) return "EventLab_CX" + std::to_string(code - 300);
    if (code < 100) return "EventLab_C" + std::to_string(code);
    if (code < 200) return "EventLab_CI" + std::to_string(code - 100);
    return "EventLab_CP" + std::to_string(code - 200);
}
constexpr int kCommPanelLast = 208;   // 208: the share code
void comm_text(void* user, void*, char* out, size_t size) {
    const int code = static_cast<int>(reinterpret_cast<intptr_t>(user));
    if (code >= 300 && code < 400) {   // a picture's path: its slot once it's come, the grey none till then
        std::snprintf(out, size, "%s", community_picture_xaml(code - 300).c_str());
        return;
    }
    std::string t;
    {
        std::scoped_lock lk{g_comm_mu};
        const auto& items = g_comm.items;
        if (code >= 400) {
            if (static_cast<size_t>(code - 400) < items.size()) t = items[static_cast<size_t>(code - 400)].creator;
        } else if (code < 100 && static_cast<size_t>(code) < items.size()) t = items[static_cast<size_t>(code)].title;
        else if (code >= 100 && code < 200 && static_cast<size_t>(code - 100) < items.size()) t = items[static_cast<size_t>(code - 100)].info;
        else if (code == 200) t = g_comm_status;
        else if (code > 200 && g_comm_sel >= 0 && static_cast<size_t>(g_comm_sel) < items.size()) {
            const CommunityItem& it = items[static_cast<size_t>(g_comm_sel)];
            switch (code) {
                case 201: t = text_upper(it.title); break;
                case 202: t = it.creator; break;
                case 203: t = it.info; break;
                case 204: t = it.description.empty() && it.kind == "event" ? "-" : it.description; break;   // (events: "-" under DESCRIPTION)
                case 205: t = fh2_number(g_api, it.downloads); break;
                case 207: t = community_location(it.track); break;
                case 208:
                    if (const std::string c = community_code_text(it.code); !c.empty())
                        // L10N(max=40): on the chosen community event or prefab: its share code; {code} is 9 digits in threes (482 913 057)
                        t = fh2_fill(FH2_TR(g_api, g_mod, "community.panel.code", "SHARE CODE {code}"), {{"code", c}});
                    break;
                case 206:
                    if (it.mine)
                        // L10N(max=40): on the chosen community event or prefab: the player shared it
                        t = FH2_TR(g_api, g_mod, "community.panel.mine", "SHARED BY YOU");
                    else if (it.kind == "event" && community_is_favorite(it.id))
                        // L10N(max=40): on the chosen community event: it's one of the player's favorites
                        t = FH2_TR(g_api, g_mod, "community.panel.favorite", "IN YOUR FAVORITES");
                    break;
                default: break;
            }
        }
    }
    std::snprintf(out, size, "%s", t.c_str());
}
std::string comm_bind(int code, bool from_template = false) {
    return "{Binding FH2Mod_Text_" + comm_text_name(code) + (from_template ? ", RelativeSource={RelativeSource FindAncestor, AncestorType={x:Type Page}}}" : "}");
}

// What's shown, again: the tiles there are, the texts (from community.cpp's thread too: the platform takes both from
// a thread of ours while the page is up)
void comm_refresh() {
    CommunityList now = community_list_now();
    std::string note = community_take_note();
    if (!g_comm_view && !note.empty()) {   // a prefab's SHARE from MY PREFABS: its outcome in its panel (the search's line)
        {
            std::scoped_lock lk{g_search_mu};
            g_search_note = note;
        }
        if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Search", nullptr);
        note.clear();
    }
    size_t n = 0;
    int stars = 0;
    {
        std::scoped_lock lk{g_comm_mu};
        g_comm = now;
        n      = g_comm.items.size();
        if (g_comm_sel >= 0 && static_cast<size_t>(g_comm_sel) < n) stars = std::clamp(g_comm.items[static_cast<size_t>(g_comm_sel)].popularity, 0, 5);
        // L10N(max=60): on the community tabs while a list is coming
        const char* loading = FH2_TR(g_api, g_mod, "community.status.loading", "Loading...");
        if (!note.empty()) g_comm_status = note;
        else if (g_comm.loading) g_comm_status = loading;
        else if (!g_comm.error.empty()) g_comm_status = g_comm.error;
        else if (g_comm.items.empty()) {
            if (g_comm_view == kViewCommunity)
                // L10N(max=120): COMMUNITY PREFABS with none
                g_comm_status = FH2_TR(g_api, g_mod, "community.status.noprefabs", "No shared prefabs here yet.");
            else if (g_ev_tab == 2)
                // L10N(max=160): FAVORITES with none
                g_comm_status = FH2_TR(g_api, g_mod, "community.status.nofavorites", "No favorites yet. Press Y on a community event to add it here.");
            else if (g_ev_tab == 3)
                // L10N(max=160): HISTORY with none
                g_comm_status = FH2_TR(g_api, g_mod, "community.status.nohistory", "The community events you race show here.");
            else
                // L10N(max=120): COMMUNITY EVENTS with none
                g_comm_status = FH2_TR(g_api, g_mod, "community.status.noevents", "No shared events here yet.");
        } else if (g_comm_status == loading) g_comm_status.clear();
        if (g_comm_sel >= static_cast<int>(n)) g_comm_sel = 0;
    }
    g_api->set_page_slot(g_mod, kPage, kSlotStars, stars);   // (the chosen one's, in the list as it is now)
    if (!g_comm_view) return;
    // 0 none, 1 there but its picture's coming (a spinner on its tile), 2 all in; and 2 + 1 a favorite (a heart on the
    // events' tile) + 2 shared by the player (the upload icon): 2..5
    for (int i = 0; i < kCommunityItems; ++i) {
        int v = 0;
        {
            std::scoped_lock lk{g_comm_mu};
            if (static_cast<size_t>(i) < g_comm.items.size()) {
                const CommunityItem& it = g_comm.items[static_cast<size_t>(i)];
                v = !it.tried ? 1 : 2 + (it.kind == "event" && community_is_favorite(it.id) ? 1 : 0) + (it.mine ? 2 : 0);
            }
        }
        g_api->set_page_slot(g_mod, kPage, comm_slot(i), v);
    }
    static size_t had = 0;   // the list came: its first tile focused (the view opened with none to focus)
    if (n && !had) g_api->focus_page_element(g_mod, kPage, ("V" + std::to_string(g_comm_view) + "_0").c_str());
    had = n;
    if (!g_texts) return;
    for (int i = 0; i < kCommunityItems; ++i) {
        g_api->page_text_changed(g_mod, comm_text_name(i).c_str(), nullptr);
        g_api->page_text_changed(g_mod, comm_text_name(100 + i).c_str(), nullptr);
        g_api->page_text_changed(g_mod, comm_text_name(300 + i).c_str(), nullptr);
        g_api->page_text_changed(g_mod, comm_text_name(400 + i).c_str(), nullptr);
    }
    for (int c = 200; c <= kCommPanelLast; ++c) g_api->page_text_changed(g_mod, comm_text_name(c).c_str(), nullptr);
}
void comm_load() {
    {
        std::scoped_lock lk{g_comm_mu};
        g_comm.items.clear();
        g_comm_status.clear();
    }
    if (g_comm_view == kViewCommEvents && g_ev_tab == 2) community_show(community_favorites());
    else if (g_comm_view == kViewCommEvents && g_ev_tab == 3) community_show(community_history());
    else community_find(comm_kind(), g_search[0], g_search[1], g_search[2], g_sort == 1 ? "popularity" : g_sort == 2 ? "downloads" : "latest");
    comm_refresh();
}
void comm_selected(int i) {
    int stars = 0;
    {
        std::scoped_lock lk{g_comm_mu};
        g_comm_sel = i;
        if (i >= 0 && static_cast<size_t>(i) < g_comm.items.size()) stars = std::clamp(g_comm.items[static_cast<size_t>(i)].popularity, 0, 5);
    }
    g_api->set_page_slot(g_mod, kPage, kSlotStars, stars);
    if (g_texts)
        for (int c = 201; c <= kCommPanelLast; ++c) g_api->page_text_changed(g_mod, comm_text_name(c).c_str(), nullptr);
}

// COMMUNITY PREFABS: the grid
std::string community_view(std::string* res) {
    std::string tiles;
    for (int i = 0; i < kCommunityItems; ++i) {
        const std::string key = "EL_C_" + std::to_string(i);
        *res += data_item(key, "", community_picture_xaml(i));
        tiles += "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(comm_slot(i)) +
                 "_Is_0, Converter={StaticResource FH2Mod_HideIf}}\"><Button x:Name=\"V" + std::to_string(kViewCommunity) + "_" + std::to_string(i) +
                 "\" DataContext=\"{StaticResource " + key + "}\" Template=\"{StaticResource EL_CommTile}\" Tag=\"" + comm_bind(i, true) + "\" Content=\"" +
                 comm_bind(300 + i, true) + "\"" + anim_index(2 + std::min(i, 10)) + "/>" + "<ProgressBar IsIndeterminate=\"True\" Style=\"{StaticResource A_Style_ProgressBar_WaitSpinnerDark}\" Height=\"56\" Margin=\"0,0,0,44\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" IsHitTestVisible=\"False\" Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(comm_slot(i)) + "_Is_1, Converter={StaticResource FH2Mod_ShowIf}}\"/>" + "</Grid>";
    }
    auto line = [](const std::string& text, const char* style, const char* color, const char* margin) {
        return std::string("<local:FZTextBlock Margin=\"") + margin + "\" Text=\"" + text + "\" TextWrapping=\"Wrap\" Style=\"{StaticResource " + style +
               "}\" Color=\"{StaticResource " + color + "}\"/>";
    };
    const std::string panel = g_texts ? line(comm_bind(201), "A_Style_FZTextBlock_Heading_Small", "A_Color_Header_Text", "15,20,15,0") +
                                            line(comm_bind(202), "A_Style_FZTextBlock_Body_Minimum", "A_Color_InactiveTitle_Text", "15,6,15,0") +
                                            line(comm_bind(203), "A_Style_FZTextBlock_Body_Minimum", "A_Color_InactiveTitle_Text", "15,14,15,0") +
                                            line(comm_bind(204), "A_Style_FZTextBlock_Body_Minimum", "A_Color_InactiveTitle_Text", "15,14,15,0") +
                                            line(comm_bind(208), "A_Style_FZTextBlock_Body_Minimum", "A_Color_Header_Text", "15,14,15,0") +
                                            line(comm_bind(206), "A_Style_FZTextBlock_Body_Minimum", "A_Color_Header_Text", "15,14,15,0") +
                                            line(comm_bind(200), "A_Style_FZTextBlock_Body_Minimum", "A_Color_Header_Text", "15,24,15,0")
                                      : std::string();
    return "<StackPanel Visibility=\"" + shown(kViewCommunity) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(kViewCommunity) +
           title("EVENTLAB", FH2_TR(g_api, g_mod, "hub.prefabs.title", "PREFABS")) + prefab_tabs(0) +
           "<StackPanel Orientation=\"Horizontal\"><Grid Width=\"344\" Height=\"696\" VerticalAlignment=\"Top\" Margin=\"0,0,6,0\"" + anim(1) + ">"
           "<local:FZMaterial Color=\"{StaticResource A_Color_InactiveTitle_Background}\" Preset=\"{StaticResource A_FZMaterialPresetGlass_Standard}\"/>"
           "<StackPanel>" + panel + "</StackPanel></Grid>"
           "<Grid Height=\"696\" VerticalAlignment=\"Top\"><WrapPanel Orientation=\"Vertical\" Height=\"696\" Width=\"1416\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Left\">" +
           placeholders(18, 226, 226, "0,0,6,6") + "</WrapPanel>"
           "<local:CommonListBox x:Name=\"V" + std::to_string(kViewCommunity) + "_List\" Template=\"{StaticResource EL_Grid}\"" + list_attrs(kViewCommunity) +
           " Height=\"696\">" + tiles + "</local:CommonListBox></Grid></StackPanel></StackPanel>";
}

// ---- MY EVENTS and the community events tabs: GridCarMenu's Photo Gallery (its A_PhotoCuration.xaml) ----------
// The title with the tabs beside it, a glass panel on the left about the chosen event (its picture, name, creator,
// route and more), and the events as a grid of tiles (EL_Gallery): name, creator, picture, route.
// GridCarMenu's car tile icons (its heart, in the icons' colour) and an upload one in the same look
const char* const kIconHeart =
    "M17.0,13.0 L17.0,12.7 L17.3,11.7 L17.9,10.3 L19.0,8.7 L20.6,7.3 L22.7,6.4 L25.0,6.1 L27.4,6.5 L29.6,7.6 L31.4,9.4 L32.6,11.6 L33.0,14.0 "
    "L32.6,16.5 L31.4,18.9 L29.6,21.3 L27.4,23.5 L25.0,25.6 L22.7,27.6 L20.6,29.5 L19.0,31.3 L17.9,32.8 L17.3,34.0 L17.0,34.7 L17.0,35.0 L17.0,34.7 "
    "L16.7,34.0 L16.1,32.8 L15.0,31.3 L13.4,29.5 L11.3,27.6 L9.0,25.6 L6.6,23.5 L4.4,21.3 L2.6,18.9 L1.4,16.5 L1.0,14.0 L1.4,11.6 L2.6,9.4 L4.4,7.6 "
    "L6.6,6.5 L9.0,6.1 L11.3,6.4 L13.4,7.3 L15.0,8.7 L16.1,10.3 L16.7,11.7 L17.0,12.7 Z";
const char* const kIconUpload = "M17,1 L28,12 L21,12 L21,23 L13,23 L13,12 L6,12 Z M2,19 L7,19 L7,28 L27,28 L27,19 L32,19 L32,33 L2,33 Z";
std::string tile_icon(const char* data, const std::string& visibility) {
    return std::string("<Path Width=\"20\" Height=\"20\" Stretch=\"Uniform\" Fill=\"#dc111111\" Margin=\"4,0,0,0\" Data=\"") + data +
           "\" Visibility=\"" + visibility + "\"/>";
}
std::string gallery_tile_content(const std::string& name, const std::string& creator, const std::string& picture, const std::string& route,
                                 const std::string& icons = "") {
    auto line = [](const std::string& text, const char* size, const char* color, const char* margin, int row) {
        return "<local:FZTextBlock Grid.Row=\"" + std::to_string(row) + "\" Text=\"" + text + "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Small}\"" +
               (size ? std::string(" FontSize=\"") + size + "\"" : std::string()) + " Color=\"{StaticResource " + color +
               "}\" TextTrimming=\"CharacterEllipsis\" Width=\"265\" TextAlignment=\"Center\" HorizontalAlignment=\"Center\" Margin=\"" + margin + "\"/>";
    };
    return "<Grid><Grid.RowDefinitions><RowDefinition Height=\"Auto\"/><RowDefinition Height=\"Auto\"/><RowDefinition Height=\"Auto\"/><RowDefinition Height=\"*\"/>"
           "<RowDefinition Height=\"22\"/></Grid.RowDefinitions>" +
           line(name, nullptr, "A_Color_Tile_Text", "12,4,12,0", 0) + line(creator, "21", "EL_Color_SubText", "12,-8,12,0", 1) +
           line(route, "18", "EL_Color_SubText", "12,-4,12,0", 2) +
           "<local:FZMaterial Grid.Row=\"3\" ImageSource=\"" + picture +
           "\" Stretch=\"UniformToFill\" ClipToBounds=\"True\" Width=\"224\" Height=\"126\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Margin=\"0,2,0,0\"/>" +
           (icons.empty() ? std::string()
                          : "<StackPanel Grid.Row=\"4\" Orientation=\"Horizontal\" HorizontalAlignment=\"Right\" VerticalAlignment=\"Center\" Margin=\"0,0,6,0\">" +
                                icons + "</StackPanel>") +
           "</Grid>";
}
// the panel's blocks, as the Photo Gallery's (the designs page's info blocks)
std::string gallery_info(const char* label, const std::string& value) {
    return std::string("<ItemsControl Style=\"{StaticResource A_Style_ItemsControl_DesignSelection_InfoBlock}\">") + "<local:FZTextBlock Text=\"" + xml(label) +
           "\" Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoLabel}\"/><local:FZTextBlock Text=\"" + value +
           "\" Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoValue}\" TextWrapping=\"Wrap\"/></ItemsControl>";
}
// the panel's line between blocks, and DESCRIPTION over the description (the game's own word)
const char* const kGalleryDivider = "<local:FZMaterial Style=\"{StaticResource A_Style_FZMaterial_Panel_Divider}\" Height=\"2\" VerticalAlignment=\"Top\"/>";
std::string gallery_description(const std::string& text) {
    return std::string("<StackPanel Margin=\"25,14,25,0\"><local:FZTextBlock Text=\"{local:Loc ScreenTitles.IDS_Description}\""
                       " Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoLabel}\"/></StackPanel>") +
           "<local:FZTextBlock Text=\"" + text + "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\""
           " TextWrapping=\"Wrap\" Margin=\"25,4,25,0\"/>";
}
std::string gallery_header(const std::string& name) {
    return "<ContentControl Content=\"" + name + "\" Style=\"{StaticResource A_Style_ContentControl_Header}\"/>";
}
std::string gallery_body(const std::string& text) {
    return "<local:FZTextBlock Text=\"" + text + "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\""
           " TextWrapping=\"Wrap\" Margin=\"25,10,25,0\"/>";
}
// MODS > EventLab's "Empty tile placeholders" (GridCarMenu's): the game's frosted empty tile in the grid's empty
// cells, a layer under the tiles sliding with them: the 4 columns before the first (under the glass panel, off the
// screen) and the cells after the last item to the column after it (at least to the screen's edge, column 3).
// cell(k) gives cell k's own (empty: it keeps its place), from the first column.
constexpr int kGalleryHolesBefore = 4;
std::string gallery_hole(const std::string& attrs = "") {
    return "<Control Style=\"{StaticResource EL_GalleryEmpty}\"" + attrs + "/>";
}
template <class Cell> std::string gallery_holes(int cells, Cell cell) {
    if (ini_int("Hub", "Placeholders", 0) == 0) return "";
    std::string out;
    for (int k = 0; k < kGalleryHolesBefore * kGalleryRows; ++k) out += gallery_hole();
    for (int k = 0; k < cells; ++k)
        out += "<Grid Width=\"" + std::to_string(kGalleryCellW) + "\" Height=\"" + std::to_string(kGalleryCellH) + "\">" + cell(k) + "</Grid>";
    return "<Canvas HorizontalAlignment=\"Left\" VerticalAlignment=\"Top\" Margin=\"0,12,0,0\" IsHitTestVisible=\"False\"><WrapPanel Orientation=\"Vertical\""
           " Height=\"696\" Canvas.Left=\"" + std::to_string(-kGalleryCellW * kGalleryHolesBefore) + "\">" + out + "</WrapPanel></Canvas>";
}

// the page: the title and tabs, then the panel and the grid
std::string gallery_page(int view, const std::string& tabs, const std::string& panel, const std::string& tiles, const std::string& holes) {
    const std::string v = std::to_string(view);
    // the grid slides (GridCarMenu's 0.267 s) to the column its slot holds
    std::string slides;
    for (int c = 0; c <= static_cast<int>(std::max<size_t>(kMaxItems, kCommunityItems)) / kGalleryRows; ++c)
        slides += "<DataTrigger Binding=\"{Binding FH2Mod_Slot_" + std::to_string(gallery_slot(view)) + "_Is_" + std::to_string(c) +
                  "}\" Value=\"True\"><DataTrigger.EnterActions><BeginStoryboard HandoffBehavior=\"SnapshotAndReplace\"><Storyboard>"
                  "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.RenderTransform).(TranslateTransform.X)\">"
                  "<EasingDoubleKeyFrame KeyTime=\"0:0:0.267\" Value=\"" + std::to_string(c == 0 ? 0 : -kGalleryNudge - kGalleryCellW * (c - 1)) + "\"><EasingDoubleKeyFrame.EasingFunction>"
                  "<QuadraticEase EasingMode=\"EaseOut\"/></EasingDoubleKeyFrame.EasingFunction></EasingDoubleKeyFrame></DoubleAnimationUsingKeyFrames></Storyboard></BeginStoryboard></DataTrigger.EnterActions></DataTrigger>";
    return "<StackPanel Visibility=\"" + shown(view) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Width=\"1764\">" + view_in(view) +
           "<Grid Width=\"1764\" HorizontalAlignment=\"Left\"><Grid.ColumnDefinitions><ColumnDefinition Width=\"Auto\" MinWidth=\"368\"/><ColumnDefinition Width=\"*\"/>"
           "</Grid.ColumnDefinitions>" + title("EVENTLAB", events_title()) + "<Grid Grid.Column=\"1\" VerticalAlignment=\"Bottom\">" + tabs + "</Grid></Grid>"
           "<Grid Height=\"720\"><Grid.ColumnDefinitions><ColumnDefinition Width=\"360\"/><ColumnDefinition Width=\"8\"/><ColumnDefinition/></Grid.ColumnDefinitions>"
           "<local:FZMaterialGlassCapture Grid.Column=\"0\" Panel.ZIndex=\"5\"/>"
           "<Grid Panel.ZIndex=\"10\" Grid.Column=\"0\" VerticalAlignment=\"Top\" Margin=\"0,12,0,0\" Height=\"696\"" + anim(1) + ">"
           "<local:FZMaterial Style=\"{StaticResource A_Style_FZMaterial_GlassPanel_Background}\"/><Grid ClipToBounds=\"True\">" + panel + "</Grid></Grid>"
           "<Grid Grid.Column=\"2\" KeyboardNavigation.DirectionalNavigation=\"Contained\"><Grid.RenderTransform><TranslateTransform/></Grid.RenderTransform>"
           "<Grid.Style><Style TargetType=\"{x:Type Grid}\"><Style.Triggers>" + slides + "</Style.Triggers></Style></Grid.Style>" + holes +
           "<local:CommonListBox x:Name=\"V" + v + "_List\" Template=\"{StaticResource EL_Gallery}\"" + list_attrs(view) +
           " ClipToBounds=\"False\" Width=\"1396\" Height=\"720\" HorizontalAlignment=\"Left\" VerticalAlignment=\"Top\">" + tiles +
           "</local:CommonListBox></Grid></Grid></StackPanel>";
}

// MY EVENTS
std::string my_events_gallery(const std::vector<Item>& items, const char* empty, std::string* res) {
    const int view = kViewMyEvents;
    const std::string v = std::to_string(view);
    std::string panels, tiles;
    for (size_t i = 0; i < items.size(); ++i) {
        const Item& it         = items[i];
        const std::string key  = "EL_V" + v + "_" + std::to_string(i);
        const std::string pic  = own_picture(view, it.name, i);
        const std::string name = name_text(view, i, true, it.shown());
        *res += data_item(key, it.name, pic);
        panels += "<StackPanel Visibility=\"" + item_shown(i) + "\">" + gallery_header(name) +
                  // L10N(max=16): MY EVENTS' panel: who made the event
                  gallery_info(FH2_TR(g_api, g_mod, "community.stat.creator", "CREATOR"), xml(it.creator.empty() ? "-" : it.creator)) +
                  // L10N(max=16): the events' panel (MY EVENTS, COMMUNITY EVENTS): the event's details (circuit or sprint, its length, its objects)
                  gallery_info(FH2_TR(g_api, g_mod, "hub.stat.details", "DETAILS"), xml(it.route.empty() ? "-" : it.route)) +
                  gallery_info(FH2_TR(g_api, g_mod, "community.stat.location", "LOCATION"), xml(it.location.empty() ? "-" : it.location)) +
                  gallery_description(xml(it.about.empty() ? "-" : it.about)) + "</StackPanel>";
        const std::string tile = "<Button x:Name=\"V" + v + "_" + std::to_string(i) + "\" DataContext=\"{StaticResource " + key +
                                 "}\" Template=\"{StaticResource EL_GalleryTile}\" Tag=\"" + name_text(view, i, false, it.shown(), true) + "\"" +
                                 anim_index(4 + static_cast<int>(std::min<size_t>(i, 6))) + ">" +
                                 gallery_tile_content(name_text(view, i, true, it.shown(), true), xml(it.creator), pic, xml(it.route)) + "</Button>";
        // in a Grid of the page's DataContext, which hides it once it's deleted (its place a faint tile)
        tiles += "<Grid><Control Style=\"{StaticResource EL_GalleryEmpty}\"" + deleted_shown(i) + "/><Grid" + deleted_hidden(i) + ">" + tile + "</Grid></Grid>";
    }
    if (items.empty()) panels = "<local:FZTextBlock Text=\"" + xml(empty) + "\" Style=\"{StaticResource A_Style_FZTextBlock_BodyActive}\" FontSize=\"24\""
                                " TextWrapping=\"Wrap\" Margin=\"30\" VerticalAlignment=\"Center\" TextAlignment=\"Center\"/>";
    const int n = static_cast<int>(items.size()), last = std::max((n - 1) / kGalleryRows + 1, kGalleryColumns);   // the last column with holes
    const std::string holes = gallery_holes((last + 1) * kGalleryRows, [n](int k) { return k < n ? std::string() : gallery_hole(); });
    return gallery_page(view, events_tabs(1), panels, tiles, holes);
}

// COMMUNITY EVENTS, FAVORITES, HISTORY: filled as the list comes
std::string comm_events_view(std::string* res) {
    const std::string v = std::to_string(kViewCommEvents);
    std::string tiles;
    // a favorite: a heart (slot 3 or 5); shared by the player: the upload icon (4 or 5)
    auto icons = [](int i) {
        const std::string slot = "{Binding FH2Mod_Slot_" + std::to_string(comm_slot(i)) + "_Is_";
        // (in the tile: its DataContext is its data item, so from the page, as comm_bind's)
        auto when = [&](int v) {
            return slot + std::to_string(v) + ", RelativeSource={RelativeSource FindAncestor, AncestorType={x:Type Page}}, Converter={StaticResource FH2Mod_ShowIf}}";
        };
        return tile_icon(kIconHeart, when(3)) + tile_icon(kIconHeart, when(5)) + tile_icon(kIconUpload, when(4)) + tile_icon(kIconUpload, when(5));
    };
    for (int i = 0; i < kCommunityItems; ++i) {
        const std::string key = "EL_CE_" + std::to_string(i);
        *res += data_item(key, "", community_picture_xaml(i));
        const std::string has = "{Binding FH2Mod_Slot_" + std::to_string(comm_slot(i)) + "_Is_0, Converter={StaticResource ";
        // a spot with no event takes no room (as COMMUNITY PREFABS' grid)
        tiles += "<Grid Visibility=\"" + has + "FH2Mod_HideIf}}\"><Button x:Name=\"V" + v + "_" + std::to_string(i) + "\" DataContext=\"{StaticResource " + key +
                 "}\" Template=\"{StaticResource EL_GalleryTile}\" Tag=\"" + comm_bind(i, true) + "\"" + anim_index(4 + std::min(i, 6)) + ">" +
                 gallery_tile_content(comm_bind(i, true), comm_bind(400 + i, true), comm_bind(300 + i, true), comm_bind(100 + i, true), icons(i)) + "</Button>" +
                 "<ProgressBar IsIndeterminate=\"True\" Style=\"{StaticResource A_Style_ProgressBar_WaitSpinnerDark}\" Height=\"56\" HorizontalAlignment=\"Center\""
                 " VerticalAlignment=\"Center\" IsHitTestVisible=\"False\" Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(comm_slot(i)) +
                 "_Is_1, Converter={StaticResource FH2Mod_ShowIf}}\"/></Grid>";
    }
    std::string stars;
    for (int s = 0; s <= 5; ++s) {
        stars += "<StackPanel Orientation=\"Horizontal\" Margin=\"0,8,0,0\" Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotStars) + "_Is_" +
                 std::to_string(s) + ", Converter={StaticResource FH2Mod_ShowIf}}\">";
        for (int k = 0; k < 5; ++k)
            stars += std::string("<local:FZMaterial ImageSource=\"/ForzaUI;component/Textures/Anthem/A_Star.png\" Stretch=\"Uniform\" Width=\"24\" Height=\"24\""
                                 " Margin=\"0,0,4,0\" Color=\"{StaticResource ") + (k < s ? "A_Color_Header_Text" : "A_Color_Background_Text") + "}\"/>";
        stars += "</StackPanel>";
    }
    auto when_tab = [](int t) {
        return "{Binding FH2Mod_Slot_" + std::to_string(kSlotEvTab) + "_Is_" + std::to_string(t) + ", Converter={StaticResource FH2Mod_ShowIf}}";
    };
    const std::string none = "{Binding FH2Mod_Slot_" + std::to_string(kSlotCommItem) + "_Is_0, Converter={StaticResource ";
    const std::string panel =
        "<StackPanel Visibility=\"" + none + "FH2Mod_HideIf}}\">" + gallery_header(comm_bind(201)) +
        gallery_info(FH2_TR(g_api, g_mod, "community.stat.creator", "CREATOR"), comm_bind(202)) +
        gallery_info(FH2_TR(g_api, g_mod, "hub.stat.details", "DETAILS"), comm_bind(203)) +
        // L10N(max=16): a stat label on the community events tabs: the map the event is on (MAINLAND, STORM ISLAND)
        gallery_info(FH2_TR(g_api, g_mod, "community.stat.location", "LOCATION"), comm_bind(207)) +
        // DOWNLOADS and POPULARITY side by side (the panel's last block: no divider under it)
        "<Grid Margin=\"25,16,25,0\"><Grid.ColumnDefinitions><ColumnDefinition/><ColumnDefinition/></Grid.ColumnDefinitions><StackPanel>"
        // L10N(max=16): a stat label on the community events tabs: how many times it was downloaded
        "<local:FZTextBlock Text=\"" + xml(FH2_TR(g_api, g_mod, "community.stat.downloads", "DOWNLOADS")) +
        "\" Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoLabel}\"/><local:FZTextBlock Text=\"" + comm_bind(205) +
        "\" Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoValue}\"/></StackPanel>"
        "<local:FZMaterial Style=\"{StaticResource A_Style_FZMaterial_Panel_Divider}\" Width=\"2\" Height=\"Auto\" HorizontalAlignment=\"Right\""
        " VerticalAlignment=\"Stretch\" Margin=\"0,-16,12,-14\"/><StackPanel Grid.Column=\"1\">"
        // L10N(max=16): a stat label on the community events tabs: how popular the event is (stars from how many players have it in their FAVORITES)
        "<local:FZTextBlock Text=\"" + xml(FH2_TR(g_api, g_mod, "community.stat.popularity", "POPULARITY")) +
        "\" Style=\"{StaticResource A_Style_FZTextBlock_DesignSelection_InfoLabel}\"/>" + stars + "</StackPanel></Grid>" +
        "<Grid Margin=\"0,14,0,0\">" + kGalleryDivider + "</Grid>" + gallery_description(comm_bind(204)) +
        gallery_body(comm_bind(200)) + "</StackPanel>"   // (the share code: in the box A opens)
        // none (loading, or nothing here): the status in the middle
        "<local:FZTextBlock Text=\"" + comm_bind(200) + "\" Style=\"{StaticResource A_Style_FZTextBlock_BodyActive}\" FontSize=\"24\" TextWrapping=\"Wrap\""
        " Margin=\"30\" VerticalAlignment=\"Center\" TextAlignment=\"Center\" Visibility=\"" + none + "FH2Mod_ShowIf}}\"/>";
    const std::string tabs = "<Grid Visibility=\"" + when_tab(0) + "\">" + events_tabs(0) + "</Grid><Grid Visibility=\"" + when_tab(2) + "\">" + events_tabs(2) +
                             "</Grid><Grid Visibility=\"" + when_tab(3) + "\">" + events_tabs(3) + "</Grid>";
    // a hole where there's no event, to the column after the last one (a column past 3 only if the one before has one)
    const std::string holes = gallery_holes(kCommunityItems + kGalleryRows, [](int k) {
        const int c = k / kGalleryRows;
        const std::string before = c > kGalleryColumns ? " Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(comm_slot(kGalleryRows * (c - 1))) +
                                                             "_Is_0, Converter={StaticResource FH2Mod_HideIf}}\""
                                                       : std::string();
        if (k >= kCommunityItems) return gallery_hole(before);
        return "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(comm_slot(k)) + "_Is_0, Converter={StaticResource FH2Mod_ShowIfHidden}}\">" +
               gallery_hole(before) + "</Grid>";
    });
    return gallery_page(kViewCommEvents, tabs, panel, tiles, holes);
}

std::string sort_xaml();
bool menu_button();   // below: Menu reaches our page
std::string search_xaml();   // below: the community tabs' search menu
std::string act_xaml();      // below: a prefab's menu
void write_page() {
    read_items();
    std::string res = kResources + tile_items() + kResourcesTiles;
    {   // the MY EVENTS tile's picture: EventLab's own (art.cpp), if it could be written
        const std::string from = "Icon=\"/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png\"/>";
        const size_t at        = res.find("x:Key=\"EL_Item_MyEventsBig\"");
        const size_t icon      = at == std::string::npos ? at : res.find(from, at);
        if (icon != std::string::npos) res.replace(icon, from.size(), "Icon=\"" + art_path(kArtTileMyEvents, "/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png") + "\"/>");
    }
    std::string content = "<Grid>" + hub_view();
    content += my_events_gallery(g_events,
                             // L10N(max=250): MY EVENTS with no events yet, in the middle of the page; CREATE EVENT is the hub's tile, Blueprint Builder EventLab's editor, EDIT BLUEPRINT a row of the event's page
                             FH2_TR(g_api, g_mod, "hub.myevents.empty3",
                                    "Your events show here. Make one with CREATE EVENT: drive its route, then put its objects in with the Blueprint Builder "
                                    "(EDIT BLUEPRINT on the event's page)."),
                             &res);
    content += find_view(&res);
    content += community_view(&res);
    content += comm_events_view(&res);
    content += search_xaml();
    content += act_xaml();
    content += "</Grid>";
    // The help bar: the game's own (A_HUDOptions' DefaultHelpPanel, the bar every options page has), (A) Select and
    // (B) Back, and on MY EVENTS (X) Delete too: two of them, one shown at a time by the view (slot 1). The platform's
    // own help bar (set_page_help) is one for the whole page, every view.
    auto bar = [](const char* name, const std::string& extra, const std::string& visibility, bool select = true) {
        return std::string("<ContentControl") + name + (select ? " local:ControllerButtonPanel.ADescription=\"{local:Loc HelpButtons.IDS_Select}\"" : "") +
               ""
               " local:ControllerButtonPanel.BDescription=\"{local:Loc HelpButtons.IDS_Back}\"" + extra +
               " Style=\"{StaticResource A_Style_ContentControl_DefaultButtonBar}\" Visibility=\"" + visibility + "\"/>";
    };
    auto when = [](int view, const char* conv) {
        return "{Binding FH2Mod_Slot_1_Is_" + std::to_string(view) + ", Converter={StaticResource " + conv + "}}";
    };
    // L10N(max=20): the help bar's Y prompt on MY EVENTS and PREFABS: rename the chosen layout or prefab
    const char* rename_prompt = FH2_TR(g_api, g_mod, "hub.prompt.rename", "Rename");
    // the hub's (and any other view's): neither MY EVENTS nor PREFABS
    const std::string help = "<Grid Visibility=\"" + when(kViewFind, "FH2Mod_HideIf") + "\"><Grid Visibility=\"" + when(kViewCommunity, "FH2Mod_HideIf") +
                             "\"><Grid Visibility=\"" + when(kViewCommEvents, "FH2Mod_HideIf") + "\">" +
                             bar(" x:Name=\"DefaultHelpPanel\"", "", when(kViewMyEvents, "FH2Mod_HideIf")) + "</Grid></Grid></Grid>" +
                             bar("",
                                 // L10N(max=20): the community events tabs' help bar: A races the chosen event
                                 " local:ControllerButtonPanel.ADescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.race", "Race")) +
                                     "\" local:ControllerButtonPanel.XDescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.report", "Report")) +
                                     "\" local:ControllerButtonPanel.BackDescription=\"{local:Loc HelpButtons.IDS_Search}\"" +
                                     // L10N(max=20): the community events tabs' help bar: the Menu button picks the list's order
                                     (menu_button() ? " local:ControllerButtonPanel.StartDescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.sort", "Sort")) + "\"" : std::string()),
                                 when(kViewCommEvents, "FH2Mod_ShowIf"), false) +
                             bar("",
                                 // L10N(max=20): COMMUNITY's help bar: A downloads the chosen event or prefab
                                 " local:ControllerButtonPanel.ADescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.download", "Download")) +
                                     // L10N(max=20): COMMUNITY's help bar: X reports the chosen one to the moderators
                                     "\" local:ControllerButtonPanel.XDescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.report", "Report")) +
                                     // L10N(max=24): COMMUNITY's help bar: Y removes one the player shared from the server
                                     "\" local:ControllerButtonPanel.YDescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.remove", "Remove Mine")) +
                                     "\" local:ControllerButtonPanel.BackDescription=\"{local:Loc HelpButtons.IDS_Search}\"",
                                 when(kViewCommunity, "FH2Mod_ShowIf"), false) +
                             bar("", g_events.empty() ? std::string()
                                                      // L10N(max=20): the help bar's X prompt on MY EVENTS: delete the chosen layout
                                                      : " local:ControllerButtonPanel.XDescription=\"" + xml(FH2_TR(g_api, g_mod, "hub.prompt.delete", "Delete")) + "\"",
                                 when(kViewMyEvents, "FH2Mod_ShowIf"),
                                 !g_events.empty()) +
                             bar("", (g_prefabs.empty() ? std::string()
                                                        : " local:ControllerButtonPanel.YDescription=\"" + xml(rename_prompt) + "\"" +
                                                              // L10N(max=20): PREFABS' help bar: X shares the chosen prefab on the community server
                                                              " local:ControllerButtonPanel.XDescription=\"" + xml(FH2_TR(g_api, g_mod, "community.prompt.share", "Share")) + "\"") +
                                         " local:ControllerButtonPanel.BackDescription=\"{local:Loc HelpButtons.IDS_Search}\"",
                                 when(kViewFind, "FH2Mod_ShowIf"),
                                 !g_prefabs.empty());
    const std::string search_open_is = "{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchOpen) + "_Is_0, Converter={StaticResource ";
    const std::string all_help = "<Grid Visibility=\"" + search_open_is + "FH2Mod_ShowIf}}\">" + help + "</Grid>" +
                                 bar("", "", search_open_is + "FH2Mod_HideIf}}");
    tracef("hub: the page's XAML: %zu bytes of resources, %zu of content, %zu of help", res.size(), content.size(), all_help.size());
    if (!g_api->set_page_xaml(g_mod, kPage, res.c_str(), content.c_str(), all_help.c_str())) logf("hub: the platform refused the hub's XAML (see above)");
}

// ---- what the buttons do ------------------------------------------------------------------------------------

// The route creator, the event page and the Blueprint Builder are drawn on the HUD layer: in a session without it
// (the platform leaves it out after a session that crashed as the HUD page was written) they'd be unseen and take the pad.
const char* screens_off() {
    // L10N(max=200): a message box when EventLab's screens didn't load; platform.log is a file name
    return FH2_TR(g_api, g_mod, "hub.box.screensoff",
                  "EventLab's screens didn't load this session (the mod platform's HUD layer isn't in the game's HUD; "
                  "platform.log says why). Restart the game to create or edit events.");
}
// message box titles
const char* create_route_title() {
    // L10N(max=28): a message box's title, after the hub's CREATE EVENT tile
    return FH2_TR(g_api, g_mod, "hub.box.createevent.title", "CREATE EVENT");
}
const char* my_events_title() {
    // L10N(max=28): a message box's title, over an event chosen in MY EVENTS
    return FH2_TR(g_api, g_mod, "hub.box.myevents.title", "MY EVENTS");
}
// an event's name in a box: its own name, with its file's after it
std::string event_label(const std::string& title_text, const std::string& file) {
    if (title_text.empty()) return file;
    // L10N(max=60): an event's name with its file's name after it ({title} the event's, {file} the file's)
    return fh2_fill(FH2_TR(g_api, g_mod, "hub.box.eventandfile", "{title} ({file})"), {{"title", title_text}, {"file", file}});
}
// MY EVENTS' box: Rename Event (the keyboard, as Y did); the layout loaded for the box goes, as with Back
const char* rename_event_choice() {
    // L10N(max=28): a choice in the box over one of the player's events (MY EVENTS): rename it
    return FH2_TR(g_api, g_mod, "hub.box.renameevent", "Rename Event");
}
int press_rename(const char* key, int view);
void rename_from_box() {
    world_unload_all();
    press_rename(kPage, kViewMyEvents);
}
const char* enter_event_choice() {
    // L10N(max=20): a choice in the box over an event: race it (the box's message names it too)
    return FH2_TR(g_api, g_mod, "hub.box.enterevent", "Enter Event");
}
const char* edit_event_choice() {
    // L10N(max=20): a choice in the box over an event: open its event page (the box's message names it too)
    return FH2_TR(g_api, g_mod, "hub.box.editevent", "Edit Event");
}
const char* edit_off() {
    // L10N(max=200): a message box over an event when EventLab's screens didn't load; Enter Event and Edit Event are the box's choices (hub.box.enterevent, hub.box.editevent)
    return FH2_TR(g_api, g_mod, "hub.box.editoff",
                  "Enter Event: the game's own race on this route. Edit Event comes back after a restart: EventLab's "
                  "screens didn't load this session.");
}

// The Menu button reaches a page of our own (FH2_BUTTON_MENU, the platform EventLab ships with): EVENTS' Sort.
bool menu_button() { return true; }
// close_menus is API 12: an older platform's FH2ModApi ends before it.
bool can_close_menus() {
    return g_api->api_version >= 12 && g_api->size >= offsetof(FH2ModApi, close_menus) + sizeof g_api->close_menus && g_api->close_menus;
}

// The tile a box was opened over (each press notes it: on_button), focused again when the box closes with the page still
// up (backed out of, NO, OK): the game left the focus on nothing, and the d-pad moved nothing until the page was
// opened again. The strip also goes back to its start as the box closes, and it only makes the tiles it shows: a tile
// further along (the last event's) isn't there to focus. So once the box has gone (a thread: the platform moves it at
// the game's next tick) the list's selection is set to it again (cleared first, so it's a change), which brings it
// back into the strip, and then it's focused.
int g_box_view = -1, g_box_item = -1;
void refocus_box_tile() {
    if (g_box_view <= kViewHub || g_box_item < 0) return;
    static int view, item;
    view = g_box_view, item = g_box_item;
    CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        const std::string element = "V" + std::to_string(view) + "_" + std::to_string(item);
        Sleep(300);
        g_api->set_page_slot(g_mod, kPage, list_slot(view), -1);
        Sleep(100);
        g_api->set_page_slot(g_mod, kPage, list_slot(view), item);
        g_api->set_page_slot(g_mod, kPage, kSlotShown, item);
        Sleep(200);
        // (not if the search or sort dialog was opened meanwhile: the focus is its, and taking it back left the dialog
        // up with the focus on the tile behind)
        if (g_api->get_page_slot(g_mod, kPage, kSlotSearchOpen) == 0) g_api->focus_page_element(g_mod, kPage, element.c_str());
        return 0;
    }, nullptr, 0, nullptr);
}

void message(const char* title_text, const std::string& text) {
    static const char* ok[1];
    // L10N(max=20): a message box's only button
    ok[0]            = FH2_TR(g_api, g_mod, "hub.box.ok", "OK");
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = "Note";
    box.no_back      = 1;   // it only says something: OK (B still closes it)
    box.title        = title_text;
    box.message      = text.c_str();
    box.choices      = ok;
    box.choice_count = 1;
    box.on_choose    = +[](void*, const char*, uint32_t) { refocus_box_tile(); };
    g_api->show_message_box(g_mod, &box);
}

void open_view(const char* key, int view, bool tab = false) {
    g_api->set_page_slot(g_mod, key, kSlotTabSwitch, tab ? 1 : 0);   // (first: the view's slide in looks at it)
    g_api->set_page_slot(g_mod, key, kSlotView, view);
    g_api->set_page_slot(g_mod, key, list_slot(view), 0);
    g_api->set_page_slot(g_mod, key, kSlotShown, 0);
    if (gallery_slot(view) >= 0) g_api->set_page_slot(g_mod, key, gallery_slot(view), 0);   // the gallery from its start
    g_api->focus_page_element(g_mod, key, ("V" + std::to_string(view) + "_0").c_str());
}

// ---- deleting a layout (MY EVENTS, X) ----
// X asks, in the game's own box (as its CHANGE PROFILE: YES / NO); YES deletes the layout's file and picture, and its
// tile goes at once and the focus moves to the next layout (the platform takes a slot's change and a focus from a box's
// on_choose over the page: its settings.cpp, pages_set_slot, and pages_focus, as YES's A is let go on the page).
std::vector<int> deleted_now;   // this visit's (their tiles are hidden)
int g_delete_index = -1;        // the layout the box is about
int g_focus_next   = -1;        // where the focus goes at the next press
bool g_delete_hint = false;     // "Layout deleted" is up
enum { kHintDeleteFailed = 0 };   // (a delete that worked says nothing: its tile goes)
void clear_delete_hint(const char* key) {
    if (!g_delete_hint) return;
    g_delete_hint = false;
    g_api->show_page_hint(g_mod, key, -1, FH2_HINT_ATTENTION);
}
void delete_chosen(void*, const char*, uint32_t choice) {
    const int i      = g_delete_index;
    g_delete_index   = -1;
    if (choice != 0 || i < 0 || static_cast<size_t>(i) >= g_events.size()) return refocus_box_tile();   // NO, or backed out
    const std::string name = g_events[i].name;
    const std::string dir  = layouts_dir();
    const bool gone        = std::remove((dir + "\\" + name + ".json").c_str()) == 0;
    std::remove((dir + "\\" + name + ".swatchbin").c_str());   // its picture
    logf("hub: layout %s %s", name.c_str(), gone ? "deleted" : "couldn't be deleted");
    if (!gone) {
        g_api->show_page_hint(g_mod, kPage, kHintDeleteFailed, FH2_HINT_FAULT);
        g_delete_hint = true;
        return;
    }
    {
        std::scoped_lock lk{g_layout_mu};
        if (g_layout_name == name) g_layout_name = "untitled";   // what's in the world stays, as a new layout
    }
    g_api->set_page_slot(g_mod, kPage, kSlotFirstDeleted + i % 8, i + 1);
    deleted_now.push_back(i);
    // the next one along (or the one before) is shown, and focused at the next press
    int next     = -1;
    const int n  = static_cast<int>(g_events.size());
    auto deleted = [](int k) { return std::find(deleted_now.begin(), deleted_now.end(), k) != deleted_now.end(); };
    for (int k = i + 1; k < n && next < 0; ++k)
        if (!deleted(k)) next = k;
    for (int k = i - 1; k >= 0 && next < 0; --k)
        if (!deleted(k)) next = k;
    if (next >= 0) {
        g_api->set_page_slot(g_mod, kPage, kSlotShown, next);
        g_api->set_page_slot(g_mod, kPage, list_slot(kViewMyEvents), next);
        g_focus_next = next;   // focused as YES's A is let go (the platform), else at the next press here
        g_api->focus_page_element(g_mod, kPage, ("V" + std::to_string(kViewMyEvents) + "_" + std::to_string(next)).c_str());
        // and once the box has gone, focused from a thread of EventLab's: the platform moves it at the game's next tick
        // (API 12; an older one at the page's next press)
        static int focus_after;
        focus_after = next;
        CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
            Sleep(400);
            g_api->focus_page_element(g_mod, kPage, ("V" + std::to_string(kViewMyEvents) + "_" + std::to_string(focus_after)).c_str());
            return 0;
        }, nullptr, 0, nullptr);
    }
}
int ask_delete(const char* key) {
    const int i = g_api->get_page_slot(g_mod, key, kSlotShown);
    if (i < 0 || static_cast<size_t>(i) >= g_events.size() || std::find(deleted_now.begin(), deleted_now.end(), i) != deleted_now.end())
        return FH2_PAGE_HANDLED;
    // can it be deleted? (opened to write, shared with nothing: not read-only, not in use; a box can't come from the
    // YES box's answer, so it's asked now, with the game's box and only OK)
    const std::string path = layouts_dir() + "\\" + g_events[i].name + ".json";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        static std::string why;
        const char* tmpl =
            e == ERROR_FILE_NOT_FOUND
                // L10N(max=200): a message box when a layout can't be deleted; {name} is its file's name
                ? FH2_TR(g_api, g_mod, "hub.box.deletefailed.gone", "Couldn't delete {name}: its file isn't there any more (it was deleted or moved).")
            : e == ERROR_ACCESS_DENIED
                // L10N(max=200): a message box when a layout can't be deleted; {name} is its file's name
                ? FH2_TR(g_api, g_mod, "hub.box.deletefailed.readonly", "Couldn't delete {name}: its file is read-only, or Windows won't let it be changed.")
            : e == ERROR_SHARING_VIOLATION
                // L10N(max=200): a message box when a layout can't be deleted; {name} is its file's name
                ? FH2_TR(g_api, g_mod, "hub.box.deletefailed.inuse", "Couldn't delete {name}: another program has its file open.")
                // L10N(max=200): a message box when a layout can't be deleted; {name} is its file's name, {code} a Windows error number
                : FH2_TR(g_api, g_mod, "hub.box.deletefailed.error", "Couldn't delete {name}: Windows error {code}.");
        why = fh2_fill(tmpl, {{"name", g_events[i].name}, {"code", std::to_string(e)}});
        logf("hub: layout %s can't be deleted (error %lu)", g_events[i].name.c_str(), e);
        static const char* ok[1];
        ok[0] = FH2_TR(g_api, g_mod, "hub.box.ok", "OK");
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "DeleteFailed";
        box.no_back      = 1;   // only OK (EventLab's platform)
        // L10N(max=28): the title of the box asking to delete a layout, or saying it couldn't be
        box.title        = FH2_TR(g_api, g_mod, "hub.box.delete.title", "DELETE LAYOUT");
        box.message      = why.c_str();
        box.choices      = ok;
        box.choice_count = 1;
        g_api->show_message_box(g_mod, &box);
        return FH2_PAGE_HANDLED_SELECT;
    }
    CloseHandle(h);
    g_delete_index = i;
    static std::string text;
    // L10N(max=200): the box asking to delete a layout; {name} is the event's or file's name
    text = fh2_fill(FH2_TR(g_api, g_mod, "hub.box.delete.message", "Are you sure you want to delete {name}? Its file and picture are deleted for good."),
                    {{"name", g_events[i].shown()}});
    static const char* choices[2];
    // L10N(max=20): a choice in the box asking to delete a layout
    choices[0]       = FH2_TR(g_api, g_mod, "hub.box.delete.yes", "YES");
    // L10N(max=20): a choice in the box asking to delete a layout
    choices[1]       = FH2_TR(g_api, g_mod, "hub.box.delete.no", "NO");
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = "Delete";
    box.title        = FH2_TR(g_api, g_mod, "hub.box.delete.title", "DELETE LAYOUT");
    box.message      = text.c_str();
    box.choices      = choices;
    box.choice_count = 2;
    box.on_choose    = delete_chosen;
    g_api->show_message_box(g_mod, &box);
    return FH2_PAGE_HANDLED_SELECT;
}

// ---- renaming a layout or prefab (Y) ----
// The keyboard asks for the new name (its file's: letters, digits, spaces, - and _). The page's names are page texts,
// so the renamed one changes where it is (page_text_changed, from this thread; the page reads it at the game's next
// tick); the list is sorted again the next time the page opens.
struct Reopen {
    int view = -1, item = -1;
} g_reopen;
std::mutex g_rename_mu;
std::string g_rename_from, g_rename_kind;
bool g_rename_title = false;   // the event's name (its route's title), not its file's
int g_rename_view = -1;
std::string clean_file_name(const std::string& s) {
    std::string out;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_') out += c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(0, 1);
    return out.substr(0, 60);
}
void rename_typed(void*, bool typed, const char* text) {
    std::string from, kind;
    int view;
    bool title;
    {
        std::scoped_lock lk{g_rename_mu};
        from = g_rename_from, kind = g_rename_kind, view = g_rename_view, title = g_rename_title;
    }
    if (title) {   // the event's name: in its file, where its tile and title are
        std::string name = text ? text : "";
        while (!name.empty() && name.back() == ' ') name.pop_back();
        while (!name.empty() && name.front() == ' ') name.erase(0, 1);
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        name = name.substr(0, 22);   // as Rename race keeps it
        if (!typed || name.empty()) return;
        const std::string err = layout_set_title(from, name);
        if (!err.empty()) {
            logf("hub: event %s couldn't be renamed: %s", from.c_str(), err.c_str());
            return;
        }
        logf("hub: event %s named %s", from.c_str(), name.c_str());
        std::vector<size_t> changed;
        {
            std::scoped_lock lk{g_names_mu};
            for (size_t i = 0; i < g_names[kViewMyEvents].size(); ++i)
                if (g_names[kViewMyEvents][i] == from) g_shown[kViewMyEvents][i] = name, changed.push_back(i);
            g_names_new = true;
        }
        if (g_texts)
            for (size_t i : changed) {
                g_api->page_text_changed(g_mod, text_name(kViewMyEvents, i, false).c_str(), nullptr);
                g_api->page_text_changed(g_mod, text_name(kViewMyEvents, i, true).c_str(), nullptr);
            }
        return;
    }
    const std::string to = clean_file_name(text ? text : "");
    if (!typed || to.empty() || to == from) return;
    const std::string dir = kind == "layouts" ? layouts_dir() : prefabs_dir();
    if (GetFileAttributesA((dir + "\\" + to + ".json").c_str()) != INVALID_FILE_ATTRIBUTES) {
        logf("hub: %s %s isn't renamed: %s is there already", kind.c_str(), from.c_str(), to.c_str());
        return;
    }
    if (!MoveFileA((dir + "\\" + from + ".json").c_str(), (dir + "\\" + to + ".json").c_str())) {
        logf("hub: %s %s couldn't be renamed (error %lu)", kind.c_str(), from.c_str(), GetLastError());
        return;
    }
    MoveFileA((dir + "\\" + from + ".swatchbin").c_str(), (dir + "\\" + to + ".swatchbin").c_str());   // its picture
    pictures_rename(kind.c_str(), from, to);
    {
        std::scoped_lock lk{g_layout_mu};
        if (kind == "layouts" && g_layout_name == from) g_layout_name = to;
    }
    logf("hub: %s %s renamed %s", kind.c_str(), from.c_str(), to.c_str());
    // the new name where the old one was, on every view that shows it
    const std::vector<int> views = kind == "layouts" ? std::vector<int>{kViewMyEvents} : std::vector<int>{kViewPrefabs, kViewFind};
    std::vector<std::pair<int, size_t>> changed;
    {
        std::scoped_lock lk{g_names_mu};
        for (int v : views)
            for (size_t i = 0; i < g_names[v].size(); ++i)
                if (g_names[v][i] == from) {
                    g_names[v][i] = to, changed.push_back({v, i});
                    if (i < g_shown[v].size() && g_shown[v][i] == from) g_shown[v][i] = to;
                }
        g_names_new = true;
    }
    (void)view;
    if (!g_texts) {
        logf("hub: the platform has no page texts (API 11): the new name shows the next time the page opens");
        return;
    }
    for (const auto& [v, i] : changed) {
        g_api->page_text_changed(g_mod, text_name(v, i, false).c_str(), nullptr);
        if (v != kViewFind) g_api->page_text_changed(g_mod, text_name(v, i, true).c_str(), nullptr);
    }
}
int press_rename(const char* key, int view) {
    const int i                  = g_api->get_page_slot(g_mod, key, kSlotShown);
    const std::vector<Item>& list = view == kViewMyEvents ? g_events : g_prefabs;
    if (i < 0 || static_cast<size_t>(i) >= list.size()) return FH2_PAGE_HANDLED;
    {
        std::scoped_lock lk{g_rename_mu};
        g_rename_from  = list[i].name;
        g_rename_kind  = view == kViewMyEvents ? "layouts" : "prefabs";
        g_rename_view  = view;
        g_rename_title = view == kViewMyEvents && !list[i].title.empty();
    }
    if (view == kViewMyEvents && !list[i].title.empty())   // an event: its name, as EDIT NAME and the game's race show it
        // L10N(max=28): the on-screen keyboard's title, renaming an event
        keyboard_open(FH2_TR(g_api, g_mod, "hub.keyboard.renameevent.title", "RENAME EVENT"),
                      // L10N(max=90): the line under the keyboard's title, renaming an event
                      FH2_TR(g_api, g_mod, "hub.keyboard.renameevent.description", "Your event's name: the game's race shows it."), list[i].title,
                      rename_typed);
    else
        keyboard_open(view == kViewMyEvents
                          // L10N(max=28): the on-screen keyboard's title, renaming a layout's file
                          ? FH2_TR(g_api, g_mod, "hub.keyboard.renamelayout.title", "RENAME LAYOUT")
                          // L10N(max=28): the on-screen keyboard's title, renaming a prefab's file
                          : FH2_TR(g_api, g_mod, "hub.keyboard.renameprefab.title", "RENAME PREFAB"),
                      // L10N(max=90): the line under the keyboard's title, renaming a file: only these characters are kept (- and _ are the characters themselves)
                      FH2_TR(g_api, g_mod, "hub.keyboard.rename.description", "Its file's new name: letters, digits, spaces, - and _."), list[i].name,
                      rename_typed);
    return FH2_PAGE_HANDLED_SELECT;
}

// ---- PREFABS' search (View) ----
// The Xbox keyboard (keyboard.cpp, Azimuth's box) asks for the text; its answer comes on a thread of EventLab's, which
// shows what it found there: the other prefabs' tiles hidden (slot kSlotFirstFound + i), the first found focused (the
// platform does both at the game's next tick, API 12). Nothing typed shows them all again; nothing found says so on
// the page (a page text: a message box can only come from the page's own callbacks).
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
void search_note(void*, void*, char* out, size_t size) {
    std::scoped_lock lk{g_search_mu};
    std::snprintf(out, size, "%s", g_search_note.c_str());
}
// MY PREFABS' search: the search menu's fields (g_search: part of a name, of a creator's gamertag, a share code), the
// prefabs that have all those that aren't empty shown, the others' tiles hidden (slot kSlotFirstFound + i); nothing
// found says so in the info panel and leaves them as they were. Deleted ones stay hidden.
std::vector<int> g_prefabs_gone;   // this visit's deleted prefabs
std::string digits(const std::string& s) {
    std::string d;
    for (char c : s)
        if (c >= '0' && c <= '9') d += c;
    return d;
}
bool prefab_found(size_t i, const std::vector<std::string>& names) {
    if (std::find(g_prefabs_gone.begin(), g_prefabs_gone.end(), static_cast<int>(i)) != g_prefabs_gone.end()) return false;
    const std::string name = lower(g_search[0]), creator = lower(g_search[1]), code = digits(g_search[2]);
    if (!name.empty() && (i >= names.size() || lower(names[i]).find(name) == std::string::npos)) return false;
    if (!creator.empty() && lower(g_prefabs[i].creator).find(creator) == std::string::npos) return false;
    if (!code.empty() && (g_prefabs[i].code.empty() || digits(g_prefabs[i].code).find(code) == std::string::npos)) return false;
    return true;
}
void show_search(const char* key) {
    std::vector<std::string> names;
    {
        std::scoped_lock lk{g_names_mu};
        names = g_names[kViewFind];
    }
    int first = -1, found = 0;
    for (size_t i = 0; i < g_prefabs.size(); ++i) {
        const bool hit = prefab_found(i, names);
        if (hit && first < 0) first = static_cast<int>(i);
        found += hit;
    }
    const bool any = !g_search[0].empty() || !g_search[1].empty() || !g_search[2].empty();
    tracef("hub: prefab search \"%s\" \"%s\" \"%s\": %d of %zu", g_search[0].c_str(), g_search[1].c_str(), g_search[2].c_str(), found, g_prefabs.size());
    {
        std::scoped_lock lk{g_search_mu};
        g_search_note = found || !any ? std::string()
                                      // L10N(max=120): in the PREFABS info panel when a search (name, creator, share code) finds nothing
                                      : std::string(FH2_TR(g_api, g_mod, "hub.find.nothingfound2", "No prefab has all of what you searched for."));
    }
    if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Search", nullptr);
    if (!found) return;
    for (size_t i = 0; i < g_prefabs.size(); ++i) g_api->set_page_slot(g_mod, key, kSlotFirstFound + static_cast<int>(i), prefab_found(i, names) ? 0 : 1);
    g_api->set_page_slot(g_mod, key, kSlotShown, first);
    g_api->set_page_slot(g_mod, key, list_slot(kViewFind), first);
    g_api->focus_page_element(g_mod, key, ("V" + std::to_string(kViewFind) + "_" + std::to_string(first)).c_str());
}

// ---- a prefab's menu (A on one in MY PREFABS): RENAME, SHARE, DELETE ----
// Over the page, as the search menu (kSlotSearchOpen 3), its row in slot kSlotActRow; the page's own buttons do what
// it chose, so their boxes (SHARE's and DELETE's YES / NO, RENAME's keyboard) come from on_button.
constexpr int kSlotActRow = 2;
std::string g_act_name;   // the prefab it's for (page text EventLab_Act)
int g_act_item = -1;
void act_title(void*, void*, char* out, size_t size) {
    std::scoped_lock lk{g_search_mu};
    std::snprintf(out, size, "%s", upper(g_act_name).c_str());
}
const char* act_label(int r) {
    if (r == 1) return FH2_TR(g_api, g_mod, "community.prompt.share", "Share");
    // L10N(max=20): a choice in a prefab's menu (A on one in MY PREFABS): delete its file
    if (r == 2) return FH2_TR(g_api, g_mod, "hub.prefab.delete", "Delete");
    return FH2_TR(g_api, g_mod, "hub.prompt.rename", "Rename");
}
std::string act_xaml() {
    std::string rows;
    for (int k = 0; k < 3; ++k)
        rows += "<ListBoxItem Style=\"{StaticResource A_Style_ListBoxItem_TextMenu_Default}\"><Button x:Name=\"Act_" + std::to_string(k) +
                "\" FocusVisualStyle=\"{x:Null}\"><Button.Template><ControlTemplate TargetType=\"{x:Type Button}\"><ContentPresenter/></ControlTemplate></Button.Template>"
                "<local:FZTextBlock Width=\"500\" Text=\"" + xml(upper(act_label(k))) + "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\"/></Button></ListBoxItem>";
    return "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchOpen) + "_Is_3, Converter={StaticResource FH2Mod_ShowIf}}\">"
           "<Grid Margin=\"-600,-400,-600,-400\"><local:FZMaterialGlassCapture/><local:FZMaterial Color=\"{StaticResource A_Color_ClearGlass}\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_ScreenBlurMedium}\"/></Grid>"
           "<StackPanel HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Width=\"540\">"
           "<local:FZTextBlock Text=\"" + (g_texts ? std::string("{Binding FH2Mod_Text_EventLab_Act}") : xml(upper(FH2_TR(g_api, g_mod, "hub.prefabs.title", "PREFABS")))) +
           "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Large_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\" Margin=\"10,0,0,6\""
           " TextTrimming=\"CharacterEllipsis\"/>"
           "<local:CommonListBox Style=\"{StaticResource A_Style_ListBox_TextMenu}\" SelectedIndex=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotActRow) +
           ", Mode=TwoWay}\" KeyboardNavigation.DirectionalNavigation=\"Contained\">" + rows + "</local:CommonListBox></StackPanel></Grid>";
}

// The community tabs' buttons (on_button)
void comm_ask(const char* box_key, const std::string& text, void (*yes)(int), int id) {
    // YES alone: the platform's box adds its own Back under the choices (a NO beside it did the same thing)
    static const char* yes_no[1];
    yes_no[0] = FH2_TR(g_api, g_mod, "community.box.yes", "YES");   // L10N(max=20): a YES / NO box's yes on the community tabs
    static std::string message;
    static void (*act)(int) = nullptr;
    static int act_id       = 0;
    message = text, act = yes, act_id = id;
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = box_key;
    // L10N(max=28): the title of the boxes on the community tabs
    box.title        = FH2_TR(g_api, g_mod, "community.title", "COMMUNITY");
    box.message      = message.c_str();
    box.choices      = yes_no;
    box.choice_count = 1;
    box.on_choose    = +[](void*, const char*, uint32_t choice) {
        if (choice == 0 && act) act(act_id);
        refocus_box_tile();
    };
    g_api->show_message_box(g_mod, &box);
}
// a field typed (the keyboard's, on a thread of its own): shown in its row
int g_search_field = 0;
void comm_search_typed(void*, bool typed, const char* text) {
    if (!typed) return;
    std::string t = text ? text : "";
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    g_search[g_search_field] = t;
    if (g_texts) g_api->page_text_changed(g_mod, ("EventLab_Srch" + std::to_string(g_search_field)).c_str(), nullptr);
}
const char* sort_name(int k) {
    if (k == 1)
        // L10N(max=24): the community list's order: most popular first
        return FH2_TR(g_api, g_mod, "community.sort.popularity", "POPULARITY");
    if (k == 2)
        // L10N(max=24): the community list's order: most downloaded first
        return FH2_TR(g_api, g_mod, "community.sort.downloads", "DOWNLOADS");
    // L10N(max=24): the community list's order: newest first (the default)
    return FH2_TR(g_api, g_mod, "community.sort.latest", "LATEST");
}
void search_value(void* user, void*, char* out, size_t size) {   // a row's value: what's typed, or what to type
    const int f = static_cast<int>(reinterpret_cast<intptr_t>(user));
    if (f == 3) {   // SORT BY: the order
        std::snprintf(out, size, "%s", sort_name(g_sort));
        return;
    }
    const char* none = f == 0 ? FH2_TR(g_api, g_mod, "community.search.entertext", "Enter text")   // L10N(max=20): an empty search field: type a name here
                       : f == 1 ? FH2_TR(g_api, g_mod, "community.search.entergamertag", "Enter Gamertag")   // L10N(max=20): an empty search field: type a gamertag here
                                : FH2_TR(g_api, g_mod, "community.search.entercode", "Enter Code");   // L10N(max=20): an empty search field: type a share code here
    std::snprintf(out, size, "%s", g_search[f].empty() ? none : (f == 2 ? community_code_text(g_search[f]).empty() ? g_search[f] : community_code_text(g_search[f]) : g_search[f]).c_str());
}
// A dialog's first row focused once the dialog shows: it's shown by a slot the page applies at its next update, and a
// focus asked for before that sometimes found the row still collapsed and stayed on the tile behind. So it's asked
// for now and again from a thread a moment later (applied at the game's next tick), while that dialog's still open.
void focus_dialog(const char* key, const std::string& name, int open_as) {
    g_api->focus_page_element(g_mod, key, name.c_str());
    std::thread([k = std::string(key), name, open_as] {
        for (int t = 0; t < 2; ++t) {
            Sleep(t == 0 ? 80 : 200);
            if (g_api->get_page_slot(g_mod, k.c_str(), kSlotSearchOpen) != open_as) return;
            g_api->focus_page_element(g_mod, k.c_str(), name.c_str());
        }
    }).detach();
}
void search_open(const char* key, bool open) {
    g_api->set_page_slot(g_mod, key, kSlotSearchOpen, open ? 1 : 0);
    if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Srch3", nullptr);
    if (open) {
        g_api->set_page_slot(g_mod, key, kSlotSearchRow, 0);
        focus_dialog(key, "Srch_0", 1);
    } else {   // closed from a press (on_button): the tile it was over, focused at once (no delay a quick reopen could race)
        const int view = g_api->get_page_slot(g_mod, key, kSlotView);
        const int item = g_api->get_page_slot(g_mod, key, kSlotShown);
        if (view > kViewHub && item >= 0) g_api->focus_page_element(g_mod, key, ("V" + std::to_string(view) + "_" + std::to_string(item)).c_str());
    }
}
// SORT SELECTION (as the game's car list's): over the search menu, its own list
std::string sort_xaml() {
    std::string rows;
    for (int k = 0; k < 3; ++k)
        rows += "<ListBoxItem Style=\"{StaticResource A_Style_ListBoxItem_TextMenu_Default}\"><Button x:Name=\"Sort_" + std::to_string(k) +
                "\" FocusVisualStyle=\"{x:Null}\"><Button.Template><ControlTemplate TargetType=\"{x:Type Button}\"><ContentPresenter/></ControlTemplate></Button.Template>"
                "<local:FZTextBlock Width=\"500\" Text=\"" + xml(sort_name(k)) + "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\"/></Button></ListBoxItem>";
    // (the search menu's rows stay under it, behind a second blur)
    return "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchOpen) + "_Is_2, Converter={StaticResource FH2Mod_ShowIf}}\">"
           "<Grid Margin=\"-600,-400,-600,-400\"><local:FZMaterialGlassCapture/><local:FZMaterial Color=\"{StaticResource A_Color_ClearGlass}\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_ScreenBlurMedium}\"/></Grid>"
           "<StackPanel HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Width=\"540\">"
           // L10N(max=28): the title of the list picking the community list's order
           "<local:FZTextBlock Text=\"" + xml(FH2_TR(g_api, g_mod, "community.sort.title", "SORT SELECTION")) +
           "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Large_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\" Margin=\"10,0,0,6\"/>"
           "<local:CommonListBox Style=\"{StaticResource A_Style_ListBox_TextMenu}\" SelectedIndex=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSortRow) +
           ", Mode=TwoWay}\" KeyboardNavigation.DirectionalNavigation=\"Contained\">" + rows + "</local:CommonListBox></StackPanel></Grid>";
}
// the menu's XAML: over the page, the page dimmed behind it
std::string search_xaml() {
    auto row = [](int i, const std::string& label, const std::string& value, bool by_view = false) {
        // (the name row: PREFAB NAME on the prefabs' tabs, EVENT NAME on the events tabs)
        const std::string lbl = by_view ? "<local:FZTextBlock Grid.Column=\"0\" Text=\"" + xml(FH2_TR(g_api, g_mod, "community.search.prefabname", "PREFAB NAME")) +
                                              "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\" Visibility=\"{Binding FH2Mod_Slot_1_Is_" +
                                              std::to_string(kViewCommEvents) + ", Converter={StaticResource FH2Mod_HideIf}}\"/><local:FZTextBlock Grid.Column=\"0\" Text=\"" +
                                              xml(FH2_TR(g_api, g_mod, "community.search.eventname", "EVENT NAME")) +
                                              "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\" Visibility=\"" + shown(kViewCommEvents) + "\"/>"
                                        : "<local:FZTextBlock Grid.Column=\"0\" Text=\"" + xml(label) + "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\"/>";
        // a Button in the row (the platform moves the focus to Buttons): focused, it selects its row (orange)
        return "<ListBoxItem Style=\"{StaticResource A_Style_ListBoxItem_TextMenu_Default}\"><Button x:Name=\"Srch_" + std::to_string(i) +
               "\" FocusVisualStyle=\"{x:Null}\"><Button.Template><ControlTemplate TargetType=\"{x:Type Button}\"><ContentPresenter/></ControlTemplate></Button.Template><Grid Width=\"760\">"
               "<Grid.ColumnDefinitions><ColumnDefinition/><ColumnDefinition/></Grid.ColumnDefinitions>" + lbl +
               (value.empty() ? std::string() : "<local:FZTextBlock Grid.Column=\"1\" Text=\"" + value + "\" Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Center\"/>") +
               "</Grid></Button></ListBoxItem>";
    };
    const std::string name_label = g_comm_view == kViewCommunity
                                       // L10N(max=24): the search menu's row on COMMUNITY PREFABS: the prefab's name
                                       ? FH2_TR(g_api, g_mod, "community.search.prefabname", "PREFAB NAME")
                                       // L10N(max=24): the search menu's row on COMMUNITY EVENTS: the event's name
                                       : FH2_TR(g_api, g_mod, "community.search.eventname", "EVENT NAME");
    return "<Grid Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchOpen) + "_Is_0, Converter={StaticResource FH2Mod_HideIf}}\">"
           "<Grid Margin=\"-600,-400,-600,-400\"><local:FZMaterialGlassCapture/><local:FZMaterial Color=\"{StaticResource A_Color_ClearGlass}\" Preset=\"{DynamicResource A_FZMaterialPresetGlass_ScreenBlurMedium}\"/></Grid><StackPanel HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Width=\"790\" Visibility=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchOpen) + "_Is_1, Converter={StaticResource FH2Mod_ShowIf}}\">"
           "<local:FZTextBlock Text=\"" + xml(FH2_TR(g_api, g_mod, "community.search.title", "SEARCH")) +
           "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Large_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\" Margin=\"10,0,0,6\"/>"
           "<local:CommonListBox Style=\"{StaticResource A_Style_ListBox_TextMenu}\" SelectedIndex=\"{Binding FH2Mod_Slot_" + std::to_string(kSlotSearchRow) +
           ", Mode=TwoWay}\" KeyboardNavigation.DirectionalNavigation=\"Contained\">" +
           row(0, name_label, "{Binding FH2Mod_Text_EventLab_Srch0}", true) +
           // L10N(max=24): the search menu's row: the creator's gamertag
           row(1, FH2_TR(g_api, g_mod, "community.search.creator", "CREATOR"), "{Binding FH2Mod_Text_EventLab_Srch1}") +
           // L10N(max=24): the search menu's row: a share code (9 digits)
           row(2, FH2_TR(g_api, g_mod, "community.search.sharecode", "SHARE CODE"), "{Binding FH2Mod_Text_EventLab_Srch2}") +
           // L10N(max=24): the search menu's last row: run the search
           row(3, FH2_TR(g_api, g_mod, "community.search.run", "SEARCH"), "") + "</local:CommonListBox></StackPanel></Grid>" + sort_xaml();
}
void comm_open(const char* key, int view);
// the events page's tab t (0 COMMUNITY EVENTS, 1 MY EVENTS, 2 FAVORITES, 3 HISTORY)
// LB on the first tab, RB on the last: the tabs stop there (held, they don't go round), with the menus' "can't do that"
int tab_end() {
    if (g_api->play_ui_sound) g_api->play_ui_sound(g_mod, FH2_SOUND_ERROR);
    return FH2_PAGE_HANDLED;
}
void events_tab(const char* key, int t) {
    if (t == 1) {
        g_comm_view = 0;
        open_view(key, kViewMyEvents, true);
        return;
    }
    g_ev_tab = t;
    open_view(key, kViewCommEvents, true);
    comm_open(key, kViewCommEvents);
}
// ENTER EVENT on a community event: fetched as the box shows (community_fetch), raced as it's chosen, as MY EVENTS'
// events are (the game's race, alone with the Drivatars; what it put in the world goes after it)
CommunityItem g_enter;
// The event loaded and its race started (the game's race, alone with the Drivatars; what it put in the world goes after
// it); "" when it's on its way, or why not. From the ENTER EVENT box, or after the trip to the event's map.
std::string race_community(const CommunityItem& it) {
    for (int k = 0; k < 80 && !community_fetched(it.id); ++k) Sleep(100);   // (a small file: here by now, as a rule)
    const std::string err = community_fetched(it.id) ? world_load_layout(std::to_string(it.id), community_folder())
                                                     // L10N(max=90): why a community event couldn't be raced: it didn't download
                                                     : std::string(FH2_TR(g_api, g_mod, "community.note.notfetched", "It didn't download from the community server."));
    Route r;
    {
        std::scoped_lock lk{g_layout_mu};
        r = g_route;
    }
    if (!err.empty() || r.type == kRouteNone || r.gates.size() < 2 || !gamerace_available()) {
        logf("hub: community event %d can't be raced: %s", it.id, err.empty() ? "no route, or races unavailable" : err.c_str());
        if (err.empty()) world_unload_all();
        return !err.empty() ? err : std::string(edit_off());
    }
    community_history_add(it);
    logf("hub: racing community event %d (%s)", it.id, it.title.c_str());
    world_unload_after_race(true);
    gamerace_request(true);
    gamerace_start_when_driving();
    return "";
}
// ENTER EVENT on an event made on another map than the player's: the game's own trip there at once (travel.cpp), and
// once they're driving there, its race as on their own map
CommunityItem g_after_trip;
void enter_chosen(uint32_t choice) {
    if (choice != 0) return refocus_box_tile();
    const CommunityItem it = g_enter;
    if (const int here = worldmodels_track(); here > 0 && it.track > 0 && it.track != here) {
        logf("hub: community event %d is on map %d, the player's on %d: the trip there, then its race", it.id, it.track, here);
        g_after_trip = it;
        travel_to(it.track, +[] {
            std::thread([] {
                if (const std::string why = race_community(g_after_trip); !why.empty()) logf("hub: after the trip, community event %d wasn't raced: %s", g_after_trip.id, why.c_str());
            }).detach();
        });
        if (can_close_menus()) g_api->close_menus(g_mod);   // free roam's next update starts the trip
        return;
    }
    if (const std::string why = race_community(it); !why.empty()) {
        {
            std::scoped_lock lk{g_comm_mu};
            g_comm_status = why;
        }
        comm_refresh();
        return refocus_box_tile();
    }
    if (can_close_menus()) g_api->close_menus(g_mod);
}
// The search menu's buttons (the community tabs' and MY PREFABS')
int search_button(const char* key, int view, int button) {
    {
        if (button == FH2_BUTTON_B) {
            search_open(key, false);
            return FH2_PAGE_HANDLED_SELECT;
        }
        if (button != FH2_BUTTON_A) return FH2_PAGE_HANDLED;
        const int r = g_api->get_page_slot(g_mod, key, kSlotSearchRow);
        if (r == 3) {   // SEARCH: on the server's list (FAVORITES and HISTORY aren't searched), or MY PREFABS' files
            search_open(key, false);
            if (view == kViewFind) {
                show_search(key);
                return FH2_PAGE_HANDLED_SELECT;
            }
            if (g_comm_view == kViewCommEvents) g_ev_tab = 0;
            g_api->set_page_slot(g_mod, key, kSlotEvTab, g_ev_tab);
            comm_load();
            return FH2_PAGE_HANDLED_SELECT;
        }
        if (r < 0 || r > 2) return FH2_PAGE_HANDLED;
        g_search_field = r;
        const char* titles[3] = {view != kViewCommEvents ? FH2_TR(g_api, g_mod, "community.search.prefabname", "PREFAB NAME")
                                                               : FH2_TR(g_api, g_mod, "community.search.eventname", "EVENT NAME"),
                                 FH2_TR(g_api, g_mod, "community.search.creator", "CREATOR"), FH2_TR(g_api, g_mod, "community.search.sharecode", "SHARE CODE")};
        const char* lines[3] = {
            // L10N(max=90): under the keyboard's title, the search menu's name row
            FH2_TR(g_api, g_mod, "community.keyboard.name", "Enter part of a name (nothing for any)."),
            // L10N(max=90): under the keyboard's title, the search menu's creator row
            FH2_TR(g_api, g_mod, "community.keyboard.gamertag", "Enter part of a gamertag (nothing for any)."),
            // L10N(max=90): under the keyboard's title, the search menu's share code row
            FH2_TR(g_api, g_mod, "community.keyboard.code", "Enter the 9-digit share code (nothing for any).")};
        keyboard_open(titles[r], lines[r], g_search[r], comm_search_typed);
        return FH2_PAGE_HANDLED_SELECT;
    }
    return FH2_PAGE_HANDLED;
}
int comm_button(const char* key, int view, int button) {
    if (g_api->get_page_slot(g_mod, key, kSlotSearchOpen) == 2) {   // SORT SELECTION: A takes the order and searches at once
        if (button == FH2_BUTTON_B) {
            search_open(key, false);
            return FH2_PAGE_HANDLED_SELECT;
        }
        if (button != FH2_BUTTON_A) return FH2_PAGE_HANDLED;
        g_sort = std::clamp(g_api->get_page_slot(g_mod, key, kSlotSortRow), 0, 2);
        search_open(key, false);
        if (g_comm_view == kViewCommEvents) g_ev_tab = 0;
        g_api->set_page_slot(g_mod, key, kSlotEvTab, g_ev_tab);
        comm_load();
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (g_api->get_page_slot(g_mod, key, kSlotSearchOpen) == 1) return search_button(key, view, button);


    if (button == FH2_BUTTON_LB || button == FH2_BUTTON_RB) {
        const int to = view == kViewCommunity ? (button == FH2_BUTTON_RB ? 1 : -1) : g_ev_tab + (button == FH2_BUTTON_RB ? 1 : -1);
        if (to < 0 || to >= (view == kViewCommunity ? 2 : kEvTabs)) return tab_end();
        if (view == kViewCommunity) {   // COMMUNITY PREFABS -> MY PREFABS
            g_comm_view = 0;
            open_view(key, kViewFind, true);
            show_search(key);   // (the search there, as it is now)
        } else events_tab(key, to);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_MENU && view == kViewCommEvents) {   // Sort: SORT SELECTION, on the order there is
        g_api->set_page_slot(g_mod, key, kSlotSearchOpen, 2);
        g_api->set_page_slot(g_mod, key, kSlotSortRow, g_sort);
        focus_dialog(key, "Sort_" + std::to_string(g_sort), 2);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_VIEW) {   // SEARCH: the search menu
        search_open(key, true);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (const std::string why = community_unavailable(); !why.empty() && (button == FH2_BUTTON_A || button == FH2_BUTTON_X || button == FH2_BUTTON_Y)) {
        message(FH2_TR(g_api, g_mod, "community.title", "COMMUNITY"), why);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (const std::string why = community_can_share();
        !why.empty() && (button == FH2_BUTTON_X || (button == FH2_BUTTON_Y && view == kViewCommunity))) {   // (Y on an event: FAVORITES, kept here)
        message(FH2_TR(g_api, g_mod, "community.title", "COMMUNITY"), why);
        return FH2_PAGE_HANDLED_SELECT;
    }
    CommunityItem it;
    {
        std::scoped_lock lk{g_comm_mu};
        const int i = g_api->get_page_slot(g_mod, key, kSlotShown);
        if (i < 0 || static_cast<size_t>(i) >= g_comm.items.size()) return FH2_PAGE_HANDLED;
        it = g_comm.items[static_cast<size_t>(i)];
    }
    if (button == FH2_BUTTON_A && view == kViewCommunity) {   // a prefab: into MY PREFABS
        community_download(it);
        {
            std::scoped_lock lk{g_comm_mu};
            // L10N(max=60): on COMMUNITY PREFABS while the chosen one downloads
            g_comm_status = FH2_TR(g_api, g_mod, "community.status.downloading", "Downloading...");
        }
        comm_refresh();
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_A) {   // an event: raced (its box: ENTER EVENT; the player's own can be taken off the server)
        community_fetch(it);
        g_enter = it;
        static const char* choices[3];
        choices[0] = enter_event_choice();
        choices[1] = community_is_favorite(it.id)
                         // L10N(max=28): a choice in the box over a community event that's in the player's FAVORITES: take it out
                         ? FH2_TR(g_api, g_mod, "community.box.unfavorite", "Remove from Favorites")
                         // L10N(max=28): a choice in the box over a community event: put it in the player's FAVORITES
                         : FH2_TR(g_api, g_mod, "community.box.favorite", "Add to Favorites");
        // L10N(max=24): a choice in the box over one of the player's own community events: take it off the server
        choices[2] = FH2_TR(g_api, g_mod, "community.box.removemine", "Remove from Community");
        static std::string text;
        text = it.title + (it.creator.empty() ? std::string() : " (" + it.creator + ")") + "\n" + it.info;
        if (const std::string c = community_code_text(it.code); !c.empty())
            text += "\n" + fh2_fill(FH2_TR(g_api, g_mod, "community.panel.code", "SHARE CODE {code}"), {{"code", c}});
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "CommEnter";
        box.title        = FH2_TR(g_api, g_mod, "community.title", "COMMUNITY");
        box.message      = text.c_str();
        box.choices      = choices;
        box.choice_count = it.mine ? 3 : 2;
        box.on_choose    = +[](void*, const char*, uint32_t choice) {
            if (choice == 1) {   // FAVORITES: in or out (the tile's heart shows it)
                community_toggle_favorite(g_enter);
                if (g_ev_tab == 2) comm_load();   // FAVORITES shown: it goes from the list
                else comm_refresh();
                return refocus_box_tile();
            }
            if (choice == 2) {
                community_remove(g_enter.id);
                return refocus_box_tile();
            }
            enter_chosen(choice);
        };
        g_api->show_message_box(g_mod, &box);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_X && it.mine) {
        {
            std::scoped_lock lk{g_comm_mu};
            // L10N(max=90): X (Report) on one of the player's own shared events or prefabs
            g_comm_status = view == kViewCommunity ? FH2_TR(g_api, g_mod, "community.note.ownprefab", "That's yours: Y takes it off COMMUNITY.")
                                                   // L10N(max=90): X (Report) on one of the player's own shared events
                                                   : FH2_TR(g_api, g_mod, "community.note.ownevent", "That's yours: A, then Remove from Community, takes it off.");
        }
        comm_refresh();
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_X && !it.mine) {
        // L10N(max=200): the box over Report on the community tabs; {name} is the event's or prefab's title
        comm_ask("CommReport", fh2_fill(FH2_TR(g_api, g_mod, "community.box.report", "Report {name} to the moderators as offensive or broken?"), {{"name", it.title}}),
                 community_report, it.id);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_Y && view == kViewCommunity && it.mine) {
        // L10N(max=200): the box over Remove Mine on COMMUNITY PREFABS; {name} is the title of the player's own shared prefab
        comm_ask("CommRemove", fh2_fill(FH2_TR(g_api, g_mod, "community.box.remove", "Remove {name} from COMMUNITY? Your own copy stays."), {{"name", it.title}}),
                 community_remove, it.id);
        return FH2_PAGE_HANDLED_SELECT;
    }
    return FH2_PAGE_HANDLED;
}
void comm_open(const char* key, int view) {
    static bool listening = false;
    if (!listening)
        community_on_change(+[] {
            if (community_take_relist()) comm_load();   // a remove: the list without it
            else comm_refresh();
        }),
            listening = true;
    g_comm_view = view;
    g_api->set_page_slot(g_mod, key, kSlotEvTab, g_ev_tab);
    comm_selected(0);
    if (const std::string why = community_unavailable(); !why.empty()) {
        community_show({});
        {
            std::scoped_lock lk{g_comm_mu};
            g_comm_status = why;
        }
        comm_refresh();
        return;
    }
    comm_load();
}

// SHARE: a prefab on the community server (community.cpp), after its YES
int share_prefab(int i) {
    {
        if (i < 0 || static_cast<size_t>(i) >= g_prefabs.size()) return FH2_PAGE_HANDLED;
        if (const std::string why = community_can_share(); !why.empty()) {
            message(FH2_TR(g_api, g_mod, "community.title", "COMMUNITY"), why);
            return FH2_PAGE_HANDLED_SELECT;
        }
        comm_ask("ShareFab",
                 // L10N(max=200): the box over SHARE on a prefab in PREFABS; {name} is the prefab's name
                 fh2_fill(FH2_TR(g_api, g_mod, "community.box.sharefab", "Share {name}? Everyone on the community server can download it."),
                          {{"name", g_prefabs[static_cast<size_t>(i)].name}}),
                 +[](int index) {
                     if (index >= 0 && static_cast<size_t>(index) < g_prefabs.size()) community_share("prefab", g_prefabs[static_cast<size_t>(index)].name);
                 },
                 i);
        return FH2_PAGE_HANDLED_SELECT;
    }
}
// a prefab's menu: opened over its tile, its first row focused
void act_open(const char* key, int i) {
    {
        std::scoped_lock lk{g_search_mu};
        g_act_name = g_prefabs[static_cast<size_t>(i)].name;
    }
    g_act_item = i;
    if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Act", nullptr);
    g_api->set_page_slot(g_mod, key, kSlotSearchOpen, 3);
    g_api->set_page_slot(g_mod, key, kSlotActRow, 0);
    focus_dialog(key, "Act_0", 3);
}
// DELETE: asked (YES / NO), then its file and picture go, and its tile with them
int g_delete_prefab = -1;
int ask_delete_prefab(int i) {
    if (i < 0 || static_cast<size_t>(i) >= g_prefabs.size()) return FH2_PAGE_HANDLED;
    g_delete_prefab = i;
    static std::string text;
    // L10N(max=200): the box asking to delete a prefab; {name} is its file's name
    text = fh2_fill(FH2_TR(g_api, g_mod, "hub.box.deleteprefab.message", "Are you sure you want to delete {name}? Its file and picture are deleted for good."),
                    {{"name", g_prefabs[static_cast<size_t>(i)].name}});
    static const char* choices[2];
    choices[0] = FH2_TR(g_api, g_mod, "hub.box.delete.yes", "YES");
    choices[1] = FH2_TR(g_api, g_mod, "hub.box.delete.no", "NO");
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = "DeletePrefab";
    // L10N(max=28): the title of the box asking to delete a prefab
    box.title        = FH2_TR(g_api, g_mod, "hub.box.deleteprefab.title", "DELETE PREFAB");
    box.message      = text.c_str();
    box.choices      = choices;
    box.choice_count = 2;
    box.on_choose    = +[](void*, const char*, uint32_t choice) {
        const int i     = g_delete_prefab;
        g_delete_prefab = -1;
        if (choice != 0 || i < 0 || static_cast<size_t>(i) >= g_prefabs.size()) return refocus_box_tile();
        const std::string name = g_prefabs[static_cast<size_t>(i)].name;
        const std::string base = prefabs_dir() + "\\" + name;
        const bool gone        = std::remove((base + ".json").c_str()) == 0;
        std::remove((base + ".swatchbin").c_str());   // its picture
        logf("hub: prefab %s %s", name.c_str(), gone ? "deleted" : "couldn't be deleted");
        if (!gone) {
            {
                std::scoped_lock lk{g_search_mu};
                // L10N(max=120): in the PREFABS info panel when a prefab's file couldn't be deleted; {name} is its name
                g_search_note = fh2_fill(FH2_TR(g_api, g_mod, "hub.find.deletefailed", "Couldn't delete {name}: its file is read-only or in use."), {{"name", name}});
            }
            if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Search", nullptr);
            return refocus_box_tile();
        }
        g_prefabs_gone.push_back(i);
        g_api->set_page_slot(g_mod, kPage, kSlotFirstFound + i, 1);
        // the next one shown along (or the one before) chosen and focused
        std::vector<std::string> names;
        {
            std::scoped_lock lk{g_names_mu};
            names = g_names[kViewFind];
        }
        int next = -1;
        const int n = static_cast<int>(g_prefabs.size());
        for (int k = i + 1; k < n && next < 0; ++k)
            if (prefab_found(static_cast<size_t>(k), names)) next = k;
        for (int k = i - 1; k >= 0 && next < 0; --k)
            if (prefab_found(static_cast<size_t>(k), names)) next = k;
        if (next < 0) {   // the last one the search found: the search goes, the others show
            for (std::string& f : g_search) f.clear();
            return show_search(kPage);
        }
        g_api->set_page_slot(g_mod, kPage, kSlotShown, next);
        g_api->set_page_slot(g_mod, kPage, list_slot(kViewFind), next);
        g_api->focus_page_element(g_mod, kPage, ("V" + std::to_string(kViewFind) + "_" + std::to_string(next)).c_str());
    };
    g_api->show_message_box(g_mod, &box);
    return FH2_PAGE_HANDLED_SELECT;
}
// its buttons: A does the row's (its box or keyboard from here, a page's button), B closes it
int act_button(const char* key, int button) {
    if (button == FH2_BUTTON_B) {
        search_open(key, false);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button != FH2_BUTTON_A) return FH2_PAGE_HANDLED;
    const int r = g_api->get_page_slot(g_mod, key, kSlotActRow), i = g_act_item;
    search_open(key, false);
    if (i < 0 || static_cast<size_t>(i) >= g_prefabs.size()) return FH2_PAGE_HANDLED_SELECT;
    g_api->set_page_slot(g_mod, key, kSlotShown, i);
    if (r == 0) return press_rename(key, kViewFind);
    if (r == 1) return share_prefab(i);
    if (r == 2) return ask_delete_prefab(i);
    return FH2_PAGE_HANDLED_SELECT;
}
int on_button(void*, const char* key, int button) {
    sync_names();
    // X and Y do nothing here. Not handled, they'd go on to the game's HUD options page the hub is built on, where Y
    // restores its defaults: a click, and "unsaved changes" when leaving (the player saw it).
    const int view = g_api->get_page_slot(g_mod, key, kSlotView);
    g_box_view = view, g_box_item = g_api->get_page_slot(g_mod, key, kSlotShown);   // the tile a box from this press is over
    if (g_focus_next >= 0) {   // after a delete: the focus where the selection went
        if (view == kViewMyEvents) g_api->focus_page_element(g_mod, key, ("V" + std::to_string(kViewMyEvents) + "_" + std::to_string(g_focus_next)).c_str());
        g_focus_next = -1;
    }
    if ((view == kViewCommunity || view == kViewCommEvents) && (button != FH2_BUTTON_B || g_api->get_page_slot(g_mod, key, kSlotSearchOpen) != 0))
        return comm_button(key, view, button);   // (B too while the search menu's open: it closes the menu)
    if (view == kViewMyEvents && (button == FH2_BUTTON_LB || button == FH2_BUTTON_RB)) {   // the events page's next tab
        events_tab(key, button == FH2_BUTTON_RB ? 2 : 0);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (view == kViewFind && (button == FH2_BUTTON_LB || button == FH2_BUTTON_RB)) {   // COMMUNITY PREFABS
        if (button == FH2_BUTTON_RB) return tab_end();   // MY PREFABS is the last tab
        open_view(key, kViewCommunity, true);
        comm_open(key, kViewCommunity);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_X && view == kViewMyEvents) return ask_delete(key);
    if (button == FH2_BUTTON_X && view == kViewFind) return share_prefab(g_api->get_page_slot(g_mod, key, kSlotShown));   // SHARE
    if (view == kViewFind && g_api->get_page_slot(g_mod, key, kSlotSearchOpen) == 1) return search_button(key, view, button);
    if (view == kViewFind && g_api->get_page_slot(g_mod, key, kSlotSearchOpen) == 3) return act_button(key, button);
    if (button == FH2_BUTTON_VIEW && view == kViewFind) {   // the search menu, as the community tabs'
        search_open(key, true);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_Y && view == kViewFind) return press_rename(key, view);   // (MY EVENTS: its box's Rename Event)
    clear_delete_hint(key);   // "Layout deleted" goes with the next press
    if (button == FH2_BUTTON_X || button == FH2_BUTTON_Y) return FH2_PAGE_HANDLED;
    if (view == kViewHub) {
        if (button != FH2_BUTTON_A) return FH2_PAGE_IGNORED;   // B leaves the page
        int i = g_api->get_page_slot(g_mod, key, kSlotHub);
        if (i == 1) {   // CREATE EVENT: straight back to the road (the hub and the pause menu closed), and route mode starts
            if (!editor_screens_ok()) {
                message(create_route_title(), screens_off());
                return FH2_PAGE_HANDLED_SELECT;
            }
            route_start_when_driving();
            if (!can_close_menus() || !g_api->close_menus(g_mod))   // the platform leaves the pause menu for the road
                // L10N(max=200): a message box after CREATE EVENT when the menus can't be closed for the player
                message(create_route_title(), FH2_TR(g_api, g_mod, "hub.box.createroute.pressb", "Press B twice to go back to the road and drive your route."));
            return FH2_PAGE_HANDLED_SELECT;
        }
        // MY EVENTS and PREFABS (the grid) open on their COMMUNITY tab (the game's TUNE SETUPS opens on SUGGESTED TUNES)
        if (i < 0 || i > 2) i = 0;
        if (i == 2) {
            open_view(key, kViewCommunity);
            comm_open(key, kViewCommunity);
        } else events_tab(key, 0);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_B) {   // back to the hub, on the tile it came from
        g_comm_view = 0;
        for (std::string& f : g_search) f.clear();   // (and the search with it)
        g_sort = 0;
        g_api->set_page_slot(g_mod, key, kSlotView, kViewHub);
        g_api->focus_page_element(g_mod, key, view == kViewFind || view == kViewPrefabs || view == kViewCommunity ? "Prefabs" : "FirstItem");
        return FH2_PAGE_HANDLED_BACK;
    }
    if (button != FH2_BUTTON_A) return FH2_PAGE_IGNORED;
    const int i = g_api->get_page_slot(g_mod, key, kSlotShown);
    if (view == kViewMyEvents) {
        if (i < 0 || static_cast<size_t>(i) >= g_events.size()) return FH2_PAGE_HANDLED;
        // made on another map than the player's: not loaded here (its objects at its coordinates on this map); its box
        // (Enter Event / Edit Event) takes them there first, with the game's own trip, and does it there
        std::string title;
        if (const int track = layout_track(g_events[i].name, "", &title), here = worldmodels_track(); track > 0 && here > 0 && track != here) {
            static std::string name, text;
            static int to = 0;
            static const char* choices[2];
            static bool race_choice[2];
            name = g_events[i].name, to = track;
            uint32_t n = 0;
            if (gamerace_available()) choices[n] = enter_event_choice(), race_choice[n++] = true;
            if (editor_screens_ok()) choices[n] = edit_event_choice(), race_choice[n++] = false;
            if (!n) {
                message(my_events_title(), screens_off());
                return FH2_PAGE_HANDLED_SELECT;
            }
            // L10N(max=160): the box over one of the player's events made on another map; {event} is its name, {map} where it is (STORM ISLAND, MAINLAND)
            text = fh2_fill(FH2_TR(g_api, g_mod, "hub.box.othermap", "{event} is on {map}: you'll travel there first."),
                            {{"event", event_label(title, name)}, {"map", community_location(track)}});
            FH2MessageBox box{};
            box.size         = sizeof box;
            box.key          = "RaceThere";
            box.title        = my_events_title();
            box.message      = text.c_str();
            box.choices      = choices;
            box.choice_count = n;
            box.on_choose    = +[](void*, const char*, uint32_t choice) {
                if (choice == FH2_BOX_BACK || choice > 1) return refocus_box_tile();
                static bool race = false;
                race = race_choice[choice];
                logf("hub: %s is on map %d: the trip there, then %s", name.c_str(), to, race ? "its race" : "its event page");
                travel_to(to, +[] {
                    std::thread([] {
                        if (const std::string err = world_load_layout(name); !err.empty())
                            return logf("hub: after the trip, %s didn't load: %s", name.c_str(), err.c_str());
                        Route r;
                        {
                            std::scoped_lock lk{g_layout_mu};
                            r = g_route;
                        }
                        if (race && r.type != kRouteNone && r.gates.size() >= 2) {   // the game's race on its route; the layout goes after it
                            world_unload_after_race(true);
                            gamerace_request(true);
                            gamerace_start_when_driving();
                        } else {   // the event page (an event with no route yet: there CREATE/CHOOSE ROUTE draws it)
                            if (gamerace_available()) gamerace_request(false);
                            route_event_when_driving();
                        }
                    }).detach();
                });
                if (can_close_menus()) g_api->close_menus(g_mod);   // free roam's next update starts the trip
            };
            g_api->show_message_box(g_mod, &box);
            return FH2_PAGE_HANDLED_SELECT;
        }
        const std::string err = world_load_layout(g_events[i].name);
        if (!err.empty()) {
            // L10N(max=200): a message box when a layout can't be loaded; {name} is its file's name, {error} why
            message(my_events_title(), fh2_fill(FH2_TR(g_api, g_mod, "hub.box.loadfailed", "Couldn't load {name}: {error}"),
                                                {{"name", g_events[i].name}, {"error", err}}));
            return FH2_PAGE_HANDLED_SELECT;
        }
        Route r;
        {
            std::scoped_lock lk{g_layout_mu};
            r = g_route;
        }
        if (r.type == kRouteNone || r.gates.size() < 2) {
            // objects and no route yet (QUIT, SAVE AND QUIT in route mode): Edit Event, whose CREATE/CHOOSE ROUTE draws it;
            // or the objects left in the world, as a blueprint
            if (!editor_screens_ok()) {
                // L10N(max=200): a message box after loading a layout with no route; {name} is its file's name
                message(my_events_title(), fh2_fill(FH2_TR(g_api, g_mod, "hub.box.inworld", "{name} is in the world now."), {{"name", g_events[i].name}}));
                return FH2_PAGE_HANDLED_SELECT;
            }
            static const char* no_route[3];
            no_route[0] = edit_event_choice();
            no_route[1] = rename_event_choice();
            // L10N(max=20): a choice in the box over an event with no route: leave its objects in the world
            no_route[2] = FH2_TR(g_api, g_mod, "hub.box.keepinworld", "Keep in the World");
            static std::string text;
            // the box over an event with no route yet
            // L10N(max=200): {event} is the event's name; Edit Event and Keep in the World are the box's choices (hub.box.editevent, hub.box.keepinworld); CREATE/CHOOSE ROUTE is a button on the event page
            text = fh2_fill(FH2_TR(g_api, g_mod, "hub.box.noroute",
                                   "{event}: its objects, no route yet. Edit Event: the event page; CREATE/CHOOSE ROUTE there draws its route. Keep in the World: "
                                   "the objects stay where they are, to drive around."),
                            {{"event", event_label(r.title, g_events[i].name)}});
            FH2MessageBox box{};
            box.size         = sizeof box;
            box.key          = "NoRoute";
            box.title        = my_events_title();
            box.message      = text.c_str();
            box.choices      = no_route;
            box.choice_count = 3;
            box.on_choose    = +[](void*, const char*, uint32_t choice) {
                if (choice == FH2_BOX_BACK) return refocus_box_tile(), world_unload_all();
                if (choice == 1) return rename_from_box();
                if (choice == 0) {
                    gamerace_request(false);
                    route_event_when_driving();
                }
                if (can_close_menus()) g_api->close_menus(g_mod);
            };
            g_api->show_message_box(g_mod, &box);
            return FH2_PAGE_HANDLED_SELECT;
        }
        // the game's own race (solo, never a championship's), and the event page; Back takes the layout away again
        const bool full = gamerace_available();
        if (!editor_screens_ok()) {   // the event page can't show: only the game's race, or nothing
            if (!full) {
                message(my_events_title(), screens_off());
                return FH2_PAGE_HANDLED_SELECT;
            }
            static const char* race_only[2];
            race_only[0] = enter_event_choice(), race_only[1] = rename_event_choice();
            FH2MessageBox box{};
            box.size         = sizeof box;
            box.key          = "RaceIt";
            box.title        = my_events_title();
            box.message      = edit_off();
            box.choices      = race_only;
            box.choice_count = 2;
            box.on_choose    = +[](void*, const char*, uint32_t choice) {
                if (choice == FH2_BOX_BACK) return refocus_box_tile(), world_unload_all();
                if (choice == 1) return rename_from_box();
                world_unload_after_race(true);
                gamerace_request(true);
                gamerace_start_when_driving();
                if (can_close_menus()) g_api->close_menus(g_mod);
            };
            g_api->show_message_box(g_mod, &box);
            return FH2_PAGE_HANDLED_SELECT;
        }
        static const char* with_race[3];
        static const char* page_only[2];
        with_race[0] = enter_event_choice(), with_race[1] = edit_event_choice(), with_race[2] = rename_event_choice();
        page_only[0] = edit_event_choice(), page_only[1] = rename_event_choice();
        static std::string text;
        // the box's message: whole sentences, one after another
        const std::string label = event_label(r.title, g_events[i].name);
        text = r.type == kRouteCircuit
                   // L10N(max=60): the start of the box over an event; {event} is its name
                   ? fh2_fill(FH2_TR(g_api, g_mod, "hub.box.race.circuit", "{event}: a circuit."), {{"event", label}})
                   // L10N(max=60): the start of the box over an event; {event} is its name
                   : fh2_fill(FH2_TR(g_api, g_mod, "hub.box.race.sprint", "{event}: a sprint."), {{"event", label}});
        text += ' ';
        text += full
                    // L10N(max=150): a sentence in the box over an event; Enter Event is the box's choice (hub.box.enterevent)
                    ? FH2_TR(g_api, g_mod, "hub.box.race.enter2", "Enter Event: the game's own solo race on this route, with Drivatars.")
                    // L10N(max=150): a sentence in the box over an event, when the Extra Options mod isn't installed; Extra Options is the mod's name
                    : FH2_TR(g_api, g_mod, "hub.box.race.needsextra2", "The full race needs the Extra Options mod.");
        if (full && r.line.size() < 30) {
            text += ' ';
            // L10N(max=170): a sentence in the box over an old event; CREATE/CHOOSE ROUTE is a row of the event's page (Edit Event)
            text += FH2_TR(g_api, g_mod, "hub.box.race.oldroute2",
                           "This route was made before EventLab recorded the line driven: its Drivatars only follow roads, so drive it again "
                           "(CREATE/CHOOSE ROUTE on the event's page) for a full race off the road.");
        }
        text += ' ';
        // L10N(max=120): the last sentence in the box over an event; Edit Event is the box's choice (hub.box.editevent)
        text += FH2_TR(g_api, g_mod, "hub.box.race.edit2", "Edit Event: its event page.");
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "RaceIt";
        box.title        = my_events_title();
        box.message      = text.c_str();
        box.choices      = full ? with_race : page_only;
        box.choice_count = full ? 3 : 2;
        box.on_choose    = +[](void*, const char*, uint32_t choice) {
            const bool full = gamerace_available();
            if (choice == FH2_BOX_BACK) return refocus_box_tile(), world_unload_all();   // not raced: nothing's left in the world
            if (choice == (full ? 2u : 1u)) return rename_from_box();
            if (full && choice == 0) {   // the game's race on this route; the layout goes after it
                world_unload_after_race(true);
                gamerace_request(true);
                gamerace_start_when_driving();
            } else {
                if (full) gamerace_request(false);
                route_event_when_driving();
            }
            if (can_close_menus()) g_api->close_menus(g_mod);   // straight back to the road, where it starts
        };
        g_api->show_message_box(g_mod, &box);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (i < 0 || static_cast<size_t>(i) >= g_prefabs.size()) return FH2_PAGE_HANDLED;   // PREFABS: its menu
    act_open(key, i);
    return FH2_PAGE_HANDLED_SELECT;
}

// A view's list's selection goes to -1 while the focus is outside it: slot 3 keeps the last item it was on.
void on_slot(void*, const char* key, int slot, int value) {
    sync_names();
    const int view = g_api->get_page_slot(g_mod, key, kSlotView);
    if (view > kViewHub && slot == list_slot(view) && value >= 0) g_api->set_page_slot(g_mod, key, kSlotShown, value), gallery_follow(key, view, value);
    if ((view == kViewCommunity || view == kViewCommEvents) && slot == list_slot(view) && value >= 0) comm_selected(value);
    if (slot == list_slot(view) && value >= 0 && std::find(deleted_now.begin(), deleted_now.end(), value) == deleted_now.end() &&
        value != g_focus_next)
        clear_delete_hint(key), g_focus_next = -1;   // moved on: "Layout deleted" goes
}

void on_open(void*, const char* key) {
    g_comm_view = 0;
    for (std::string& f : g_search) f.clear();   // a search lasts while the tab's open: opened again, everything shows
    g_prefabs_gone.clear();
    g_act_item = -1;
    g_sort = 0;
    deleted_now.clear();
    g_delete_index = -1;
    g_focus_next   = -1;
    g_delete_hint  = false;
    static const char* hints[1];
    // L10N(max=60): a hint on MY EVENTS when deleting a layout's file failed
    hints[0] = FH2_TR(g_api, g_mod, "hub.hint.deletefailed", "Couldn't delete that layout's file");
    g_api->set_page_hints(g_mod, key, hints, 1);
    write_page();
    if (g_reopen.view > 0) {   // opened again after a rename: on its view, the renamed one chosen
        g_api->set_page_slot(g_mod, key, kSlotView, g_reopen.view);
        g_api->set_page_slot(g_mod, key, kSlotShown, g_reopen.item);
        g_api->set_page_slot(g_mod, key, list_slot(g_reopen.view), g_reopen.item);
        gallery_follow(key, g_reopen.view, g_reopen.item);
        g_api->focus_page_element(g_mod, key, ("V" + std::to_string(g_reopen.view) + "_" + std::to_string(g_reopen.item)).c_str());   // at the next press
        g_reopen = Reopen{};
    }
}

} // namespace

void hub_register() {
    // the names as page texts (API 11): one per place a name shows
    if (g_api->api_version >= 11 && g_api->add_page_text) {
        bool ok = g_api->add_page_text(g_mod, "EventLab_Search", search_note, nullptr) != 0 &&
                  g_api->add_page_text(g_mod, "EventLab_Act", act_title, nullptr) != 0;
        for (intptr_t f = 0; f < 4 && ok; ++f)
            ok = g_api->add_page_text(g_mod, ("EventLab_Srch" + std::to_string(f)).c_str(), search_value, reinterpret_cast<void*>(f)) != 0;
        for (int v : {kViewMyEvents, kViewPrefabs, kViewFind})
            for (size_t i = 0; i < kMaxItems && ok; ++i) {
                const uintptr_t u = (static_cast<uintptr_t>(v) << 8) | i;
                ok = g_api->add_page_text(g_mod, text_name(v, i, false).c_str(), page_name, reinterpret_cast<void*>(u)) != 0;
                if (ok && v != kViewFind)
                    ok = g_api->add_page_text(g_mod, text_name(v, i, true).c_str(), page_name, reinterpret_cast<void*>(u | 0x10000)) != 0;
            }
        for (int c = 0; c < kCommunityItems && ok; ++c)
            ok = g_api->add_page_text(g_mod, comm_text_name(c).c_str(), comm_text, reinterpret_cast<void*>(static_cast<intptr_t>(c))) != 0 &&
                 g_api->add_page_text(g_mod, comm_text_name(100 + c).c_str(), comm_text, reinterpret_cast<void*>(static_cast<intptr_t>(100 + c))) != 0 &&
                 g_api->add_page_text(g_mod, comm_text_name(300 + c).c_str(), comm_text, reinterpret_cast<void*>(static_cast<intptr_t>(300 + c))) != 0 &&
                 g_api->add_page_text(g_mod, comm_text_name(400 + c).c_str(), comm_text, reinterpret_cast<void*>(static_cast<intptr_t>(400 + c))) != 0;
        for (int c = 200; c <= kCommPanelLast && ok; ++c) ok = g_api->add_page_text(g_mod, comm_text_name(c).c_str(), comm_text, reinterpret_cast<void*>(static_cast<intptr_t>(c))) != 0;
        g_texts = ok;
        if (!ok) logf("hub: the page texts couldn't all be added: names show as the page opens");
    }
    FH2Page p{};
    p.size        = sizeof p;
    p.key         = kPage;
    p.title       = "EventLab";
    // L10N(max=120): the hub page's description on EventLab's page under MODS
    p.description = FH2_TR(g_api, g_mod, "hub.page.description", "Your events, layouts and prefabs.");
    p.tile        = "ForzaHub";
    p.on_open     = on_open;
    p.on_button   = on_button;
    p.on_slot     = on_slot;
    if (!g_api->add_page(g_mod, &p)) {
        logf("hub: the platform didn't take the page (see above); EventLab's hub is only on its page under MODS");
        return;
    }
    // the tile's picture: EventLab's own (art.cpp: a car kicking up dust in the long grass) for FORZA HUB's logo, its
    // title white over it; only this tile (API 12: the PORSCHE tab's FORZA HUB keeps its logo)
    if (g_api->api_version >= 12 && g_api->size >= offsetof(FH2ModApi, set_page_tile_icon) + sizeof g_api->set_page_tile_icon && g_api->set_page_tile_icon &&
        g_api->set_page_tile_icon(g_mod, kPage, art_path(kArtTileEventLab, "/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png").c_str()))
        g_api->set_page_tile_colors(g_mod, kPage, 0, 0xFFFFFFFF);
    write_page();
    // (A) Select beside the platform's (B) Back
    // the help bar is written with the page's XAML (write_page): (X) Delete only on MY EVENTS
}

} // namespace el
