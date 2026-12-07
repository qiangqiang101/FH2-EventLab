// The EventLab hub: the page Pause > COMMUNITY > EVENTLAB opens (the FORZA HUB tile, renamed).
//
// One page of the platform's (add_page on the "ForzaHub" tile, of our own design: set_page_xaml), in FH2's own look,
// with five views, switched by slot 1 (the platform gives a mod one page per tile):
//   0  the hub: EVENT BLUEPRINTS 2x2, then MY EVENTS over CREATE ROUTE, then PREFABS over FIND PREFABS, all 1x1 (the
//      pause menu's tiles); CREATE ROUTE starts the editor once the player's back on the road (as F9 does)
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
#include "editor.hpp"
#include "eventlab.hpp"
#include "layout.hpp"
#include "gamerace.hpp"
#include "race.hpp"
#include "keyboard.hpp"
#include "pictures.hpp"
#include "route.hpp"
#include "world.hpp"

#include <algorithm>
#include <mutex>
#include <cctype>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace el {
namespace {

constexpr const char* kPage = "Hub";
enum { kViewHub, kViewBlueprints, kViewMyEvents, kViewPrefabs, kViewFind, kViews };
// Each view's list has a slot of its own (4 + view - 1): a list told to select an item it hasn't got (one slot shared
// by lists of different lengths) crashed the game in CommonListBox::Update.
enum { kSlotHub = 0, kSlotView = 1, kSlotShown = 3, kSlotFirstList = 4 };
int list_slot(int view) { return kSlotFirstList + view - 1; }
constexpr size_t kMaxItems = 48;   // per view (each item adds its own panels)

std::string xml(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7F) o += c;
        }
    }
    return o;
}
std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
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
struct Blueprint {
    const char* title;
    const char* line2;
    const char* description;
    const char* picture;
    bool ready;
};
const Blueprint kBlueprints[] = {
    {"FREE ROAM", "LAYOUT", "Props anywhere in the world, placed with the editor", "PauseMenuTileBackgrounds/OnlineFreeroam", true},
    {"TIME TRIAL", "", "Your own checkpoints, against the clock", "PauseMenuTileBackgrounds/StartRaceEvent", false},
    {"CIRCUIT", "RACE", "Laps of your own route, against Drivatars", "PauseMenuTileBackgrounds/Showcases", false},
    {"SPRINT", "RACE", "From A to B on your own route, against Drivatars", "PauseMenuTileBackgrounds/OnlineRoadtrip", false},
};
constexpr size_t kBlueprintCount = sizeof kBlueprints / sizeof kBlueprints[0];

// A saved layout or prefab, with what the panels say about it.
struct Item {
    std::string name;
    size_t props = 0, kinds = 0;
    std::string most;   // the prop it has most of
    float size = 0;     // metres across (prefabs)
    std::string creator;   // its file's "creator", if it has one (prefabs)
    std::string title;     // an event's name (its route's title: the game's race shows it); "" for none
    std::string shown() const { return title.empty() ? name : title; }   // what the page calls it
};
std::vector<Item> g_events, g_prefabs;   // as shown (the UI thread's)

std::string short_name(const std::string& n) {
    std::string s = n;
    for (const char* pre : {"GEN_OBJ_", "FRA_OBJ_", "ITA_OBJ_", "GEN_VEG_", "FRA_VEG_", "ITA_VEG_", "FEST_OBJ_", "GEN_VEH_"})
        if (s.rfind(pre, 0) == 0) s = s.substr(std::strlen(pre));
    std::replace(s.begin(), s.end(), '_', ' ');
    return s;
}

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
        if (c > best) best = c, it.most = short_name(n);
    if (!props.empty()) it.size = std::max(hi[0] - lo[0], hi[1] - lo[1]);
    return it;
}

// a file's "creator": "..." (the layout reader skips keys it doesn't know)
std::string file_creator(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    char buf[4096];
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    buf[n]          = 0;
    const char* k   = std::strstr(buf, "\"creator\"");
    const char* q   = k ? std::strchr(k + 9, '"') : nullptr;
    const char* end = q ? std::strchr(q + 1, '"') : nullptr;
    return q && end ? std::string(q + 1, end) : std::string();
}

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
        Item it  = describe(n, props);
        it.title = r.title;
        g_events.push_back(it);
    }
    g_prefabs.clear();
    names = prefab_files();
    std::sort(names.begin(), names.end());
    for (const std::string& n : names) {
        if (g_prefabs.size() >= kMaxItems) break;
        std::vector<Prop> props;
        prefab_load(n, &props);
        Item it = describe(n, props);
        it.creator = file_creator(prefabs_dir() + "\\" + n + ".json");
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
            <local:TileMenuDataItem x:Key="EL_Item_Blueprints" Heading="EVENT BLUEPRINTS" UseAlternateColors="True" Icon="/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png"/>
            <local:TileMenuDataItem x:Key="EL_Item_MyEventsBig" Heading="MY EVENTS" UseAlternateColors="True" Icon="/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png"/>
            <local:TileMenuDataItem x:Key="EL_Item_MyEvents" Heading="MY EVENTS" Icon="/ForzaUI;component/Textures/Anthem/Icons/PauseMenu/RoadTripProgress.png"/>
            <local:TileMenuDataItem x:Key="EL_Item_Prefabs" Heading="PREFABS" Icon="/ForzaUI;component/Textures/Anthem/Icons/PauseMenu/VinylGroups.png"/>
            <local:TileMenuDataItem x:Key="EL_Item_CreateRoute" Heading="CREATE ROUTE" UseAlternateColors="True" Icon="/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/FestivalRoutes.png"/>
            <local:TileMenuDataItem x:Key="EL_Item_FindPrefabs" Heading="FIND PREFABS" Icon="/ForzaUI;component/Textures/Anthem/Icons/PauseMenu/CommunityNews.png"/>

            <!-- EVENT BLUEPRINTS: the Bucket Lists' tiles -->
            <ControlTemplate x:Key="EL_Blueprint" TargetType="{x:Type Button}">
                <Grid Width="560" Height="560" Margin="0,0,6,0" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Style="{StaticResource A_Style_FZMaterial_TileShadow}" VerticalAlignment="Stretch" HorizontalAlignment="Stretch"/>
                    <Grid>
                        <local:FZMaterial ImageSource="{Binding Icon}"/>
                        <Viewbox Margin="30,20,30,0" VerticalAlignment="Top" HorizontalAlignment="Left" Stretch="Uniform" StretchDirection="DownOnly" MaxWidth="500">
                            <StackPanel>
                                <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_AnthemA}" FontSize="78" Color="#FFF5F5F5" Text="{Binding Heading}"/>
                                <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_AnthemA}" FontSize="78" Color="#FFF5F5F5" Text="{Binding Description}" Margin="0,-20,0,0"/>
                            </StackPanel>
                        </Viewbox>
                        <local:FZTextBlock Style="{StaticResource A_Style_FZTextBlock_AnthemB}" FontSize="42" LineHeight="40" LineStackingStrategy="BlockLineHeight" Color="#FFF5F5F5"
                                           Text="{Binding (local:BindingProxy.A), RelativeSource={RelativeSource TemplatedParent}}" TextWrapping="Wrap" Width="420"
                                           VerticalAlignment="Bottom" HorizontalAlignment="Left" Margin="30,0,30,30"/>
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
            <ControlTemplate x:Key="EL_GridTile" TargetType="{x:Type Button}">
                <Grid Width="226" Height="226" Margin="0,0,6,6" Style="{StaticResource A_Style_FrameworkElement_DefaultTransition}" local:UIPageTransitionManager.TransitionIndex="{Binding (local:UIPageTransitionManager.TransitionIndex), RelativeSource={RelativeSource TemplatedParent}}">
                    <local:FZMaterial Color="{StaticResource A_Color_Tile_Background}"/>
                    <local:FZMaterial ImageSource="{Binding Icon}" Width="140" Height="140" Opacity="0.6" Margin="0,0,-10,-10" VerticalAlignment="Bottom" HorizontalAlignment="Right"/>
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
std::string view_in(int view) {
    return "<StackPanel.Style><Style TargetType=\"{x:Type StackPanel}\"><Style.Triggers><DataTrigger Binding=\"{Binding FH2Mod_Slot_1_Is_" +
           std::to_string(view) +
           "}\" Value=\"True\"><DataTrigger.EnterActions><BeginStoryboard><Storyboard>"
           "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"Opacity\"><DiscreteDoubleKeyFrame KeyTime=\"0\" Value=\"0\"/>"
           "<EasingDoubleKeyFrame KeyTime=\"0:0:0.3\" Value=\"1\"/></DoubleAnimationUsingKeyFrames>"
           "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(local:ZPanel.ZOffset)\"><DiscreteDoubleKeyFrame KeyTime=\"0\" Value=\"300\"/>"
           "<EasingDoubleKeyFrame KeyTime=\"0:0:0.3\" Value=\"0\"><EasingDoubleKeyFrame.EasingFunction><QuarticEase EasingMode=\"EaseOut\"/>"
           "</EasingDoubleKeyFrame.EasingFunction></EasingDoubleKeyFrame></DoubleAnimationUsingKeyFrames>"
           "</Storyboard></BeginStoryboard></DataTrigger.EnterActions></DataTrigger></Style.Triggers></Style></StackPanel.Style>";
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
           "><ContentControl Style=\"{StaticResource A_Style_ContentControl_ScreenTitleBlock}\" Tag=\"" + std::string(tab) + "\" Content=\"" + name +
           "\"/></Grid>";
}
// A data item for one tile: its title, picture or icon, and a second line.
std::string data_item(const std::string& key, const std::string& heading, const std::string& icon, const std::string& description = "") {
    return "<local:TileMenuDataItem x:Key=\"" + key + "\" Heading=\"" + xml(heading) + "\" Description=\"" + xml(description) + "\" Icon=\"" + icon + "\"/>";
}

std::string hub_view() {
    // in the list's order, the columns fill top to bottom: MY EVENTS 2x2 | CREATE ROUTE, PREFABS (the player's layout)
    struct T {
        const char *name, *item, *size, *tmpl;
    };
    const T tiles[] = {{"FirstItem", "EL_Item_MyEventsBig", "2x2", "A_ControlTemplate_SquareImageTile_NormalTitle"},
                       {"CreateRoute", "EL_Item_CreateRoute", "1x1", "A_ControlTemplate_SquareImageTile_NormalTitle"},
                       {"Prefabs", "EL_Item_Prefabs", "1x1", "A_ControlTemplate_IconTile"}};
    std::string list;
    int k = 1;
    for (const T& t : tiles)
        list += std::string("<Button x:Name=\"") + t.name + "\" Margin=\"0,0,6,6\" DataContext=\"{StaticResource " + t.item +
                "}\" Style=\"{StaticResource A_Style_Button_Tile_" + t.size + "}\" Template=\"{StaticResource " + t.tmpl +
                "}\" local:TileMenuNavigationManager.TileState=\"Enabled\"" + anim_index(k++) + "/>";
    return "<StackPanel Visibility=\"" + shown(kViewHub) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(kViewHub) + title("COMMUNITY", "EVENTLAB") +
           "<local:CommonListBox x:Name=\"OptionsList\" Template=\"{StaticResource EL_Wrap}\" ItemContainerStyle=\"{StaticResource EL_NoItem}\""
           " SelectedIndex=\"{Binding FH2Mod_Slot_0, Mode=TwoWay}\" IsEnabled=\"" + enabled(kViewHub) + "\" KeyboardNavigation.DirectionalNavigation=\"Contained\">" +
           list + "</local:CommonListBox></StackPanel>";
}


// MY EVENTS (layouts) or PREFABS: the Showcases' layout.
std::string showcase_view(int view, const std::vector<Item>& items, const char* name, [[maybe_unused]] const char* icon, const char* empty, std::string* res) {
    const std::string v = std::to_string(view);
    std::string panels_l, panels_m, panels_r, tiles;
    for (size_t i = 0; i < items.size(); ++i) {
        const Item& it = items[i];
        const std::string key = "EL_V" + v + "_" + std::to_string(i);
        *res += data_item(key, it.name, own_picture(view, it.name, i));   // the tile shows the big picture's photo too
        char props[32], kinds[32], size[32];
        std::snprintf(props, sizeof props, "%zu", it.props);
        std::snprintf(kinds, sizeof kinds, "%zu", it.kinds);
        std::snprintf(size, sizeof size, "%.0f m", it.size);
        const std::string desc = view == kViewMyEvents
                                     ? "A layout of " + std::string(props) + " props. Press A to put it in the world; it replaces the props there now. Press X to delete it."
                                     : "A prefab of " + std::string(props) + " props, " + size + " across. Press A to put it down with the editor's A.";
        panels_l += "<local:FZTextBlock Visibility=\"" + item_shown(i) + "\" Text=\"" + xml(desc) +
                    "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\" TextWrapping=\"Wrap\"/>";
        panels_m += "<Grid Visibility=\"" + item_shown(i) + "\"><local:FZMaterial MinWidth=\"1010\" Height=\"516\" ClipToBounds=\"True\" Stretch=\"UniformToFill\" ImageSource=\"" +
                    own_picture(view, it.name, i) + "\"/><local:FZTextBlock Text=\"" + name_text(view, i, true, it.shown()) +
                    "\" Style=\"{StaticResource A_Style_FZTextBlock_AnthemB}\" Color=\"{StaticResource A_Color_Header_Text}\" FontSize=\"90\" TextWrapping=\"Wrap\" Margin=\"30,8,30,3\"/></Grid>";
        auto stat = [](const char* label, const std::string& value) {
            return std::string("<local:FZTextBlock Text=\"") + label + "\" Style=\"{StaticResource A_Style_FZTextBlock_HeaderBlockSmallInactive}\" Margin=\"30,8\"/>"
                   "<local:FZTextBlock Text=\"" + xml(value) + "\" Style=\"{StaticResource A_Style_FZTextBlock_AnthemB}\" Color=\"{StaticResource A_Color_Header_Text}\""
                   " FontSize=\"54\" Margin=\"30,-18,30,0\"/><local:FZMaterial Style=\"{StaticResource A_Style_FZMaterial_Panel_HorizontalDivider}\"/>";
        };
        panels_r += "<StackPanel Visibility=\"" + item_shown(i) + "\">" + stat("PROPS", props) + stat("KINDS OF PROP", kinds) +
                    stat("MOST USED", it.most.empty() ? "-" : upper(it.most)) + "</StackPanel>";
        const std::string tile = "<Button x:Name=\"V" + v + "_" + std::to_string(i) + "\" DataContext=\"{StaticResource " + key +
                                 "}\" Template=\"{StaticResource EL_ShowcaseTile}\" Tag=\"" + name_text(view, i, false, it.shown(), true) + "\"" +
                                 anim_index(4 + static_cast<int>(std::min<size_t>(i, 6))) + "/>";
        // MY EVENTS' tiles in a Grid of the page's DataContext, which hides it once it's deleted (the tile's own is its item)
        tiles += view == kViewMyEvents ? "<Grid><Control Style=\"{StaticResource A_Style_Control_Carousel6EmptyItemStyle}\" Focusable=\"False\"" +
                                             deleted_shown(i) + "/><Grid" + deleted_hidden(i) + ">" + tile + "</Grid></Grid>"
                                       : tile;
    }
    if (items.empty())   // as the game's empty pages (Recommended Designs): nothing to pick, a message in the middle
        return "<StackPanel Visibility=\"" + shown(view) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(view) + title("EVENTLAB", name) +
               "<Grid Height=\"516\"><Grid.ColumnDefinitions><ColumnDefinition Width=\"330\"/><ColumnDefinition Width=\"Auto\"/><ColumnDefinition Width=\"330\"/>"
               "</Grid.ColumnDefinitions>"
               "<local:FZMaterial Grid.Column=\"0\" Color=\"{StaticResource A_Color_Description_Background}\"" + anim(1) + "/>"
               "<Grid Grid.Column=\"1\" Margin=\"6,0,6,0\" Width=\"1010\"" + anim(2) + "><local:FZMaterial Color=\"{StaticResource A_Color_Header_Background}\"/>"
               "<local:FZTextBlock Text=\"" + xml(empty) + "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" Color=\"{StaticResource A_Color_Header_Text}\""
               " TextWrapping=\"Wrap\" TextAlignment=\"Center\" Width=\"760\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\"/></Grid>"
               "<local:FZMaterial Grid.Column=\"2\" Color=\"{StaticResource A_Color_Description_Background}\"" + anim(3) + "/></Grid>"
               "<StackPanel Orientation=\"Horizontal\" Margin=\"0,6,0,0\" Width=\"1682\" HorizontalAlignment=\"Left\" ClipToBounds=\"True\">" +
               placeholders(6, 286, 180, "0,0,6,0") + "</StackPanel></StackPanel>";
    const char* right_title = view == kViewMyEvents ? "LAYOUT STATS" : "PREFAB STATS";
    return "<StackPanel Visibility=\"" + shown(view) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(view) + title("EVENTLAB", name) +
           "<Grid><Grid.ColumnDefinitions><ColumnDefinition Width=\"330\"/><ColumnDefinition Width=\"Auto\"/><ColumnDefinition Width=\"330\"/></Grid.ColumnDefinitions>"
           "<DockPanel Grid.Column=\"0\"" + anim(1) + "><local:FZMaterial Color=\"{StaticResource A_Color_Header_Background}\" DockPanel.Dock=\"Top\">"
           "<local:FZTextBlock Text=\"{local:Loc ScreenTitles.IDS_Description}\" Style=\"{StaticResource A_Style_FZTextBlock_HeaderBlock}\"/></local:FZMaterial>"
           "<local:FZMaterial Color=\"{StaticResource A_Color_Description_Background}\"><Grid Margin=\"30\">" + panels_l + "</Grid></local:FZMaterial></DockPanel>"
           "<Grid Grid.Column=\"1\" Margin=\"6,0,6,0\" Width=\"1010\" Height=\"516\"" + anim(2) + ">" + panels_m + "</Grid>"
           "<DockPanel Grid.Column=\"2\"" + anim(3) + "><local:FZMaterial Color=\"{StaticResource A_Color_Header_Background}\" DockPanel.Dock=\"Top\">"
           "<local:FZTextBlock Text=\"" + right_title + "\" Style=\"{StaticResource A_Style_FZTextBlock_HeaderBlock}\"/></local:FZMaterial>"
           "<local:FZMaterial Color=\"{StaticResource A_Color_Description_Background}\"><Grid>" + panels_r + "</Grid></local:FZMaterial></DockPanel></Grid>"
           // the row as the game's carousels (Shared_Carousel.xaml, RECOMMENDED DESIGNS): the chosen tile always the
           // second, the row sliding a tile at each step, faint tiles where there's nothing
           // (30 px of room above and below: the chosen tile grows over the row, as the game's list gives it)
           "<Grid Margin=\"0,-24,0,-30\" Width=\"1682\" Height=\"240\" HorizontalAlignment=\"Left\" ClipToBounds=\"True\">"
           "<local:CommonListBox x:Name=\"V" + v + "_List\" Template=\"{StaticResource EL_Row}\"" + list_attrs(view) +
           " HorizontalAlignment=\"Left\" Width=\"1682\" Height=\"240\">" + tiles + "</local:CommonListBox></Grid></StackPanel>";
}

// FIND PREFABS: Vinyl Select's layout.
std::string find_view(std::string* res) {
    std::string info, tiles;
    for (size_t i = 0; i < g_prefabs.size(); ++i) {
        const Item& it = g_prefabs[i];
        const std::string key = "EL_V4_" + std::to_string(i);
        char props[32], size[32];
        const std::string photo = pictures_for("prefabs", it.name);
        *res += data_item(key, it.name, photo.empty() ? tex("Icons/PauseMenu/VinylGroups") : photo, std::to_string(it.props) + " PROPS");
        std::snprintf(props, sizeof props, "%zu", it.props);
        std::snprintf(size, sizeof size, "%.0f m across", it.size);
        auto row = [](const char* label, const std::string& value, bool bound = false) {
            return std::string("<local:FZTextBlock Margin=\"15,20,15,0\" Text=\"") + label +
                   "\" Style=\"{StaticResource A_Style_FZTextBlock_Heading_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>"
                   "<local:FZTextBlock Margin=\"15,0,15,0\" Text=\"" + (bound ? value : xml(value)) +
                   "\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>";
        };
        info += "<StackPanel Visibility=\"" + item_shown(i) + "\">" + row("FILENAME", name_text(kViewFind, i, false, it.name), true) + row("CREATOR", it.creator.empty() ? "-" : it.creator) + row("PROPS", props) + row("SIZE", size) +
                row("MOST USED", it.most.empty() ? "-" : it.most) + "</StackPanel>";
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
                  "A_Color_Header_Background}\"/><local:FZTextBlock Text=\"Your prefabs show here. In the editor, select props with X, then save them with SAVE "
                  "PREFAB in its menu. Prefabs others have shared go in fh2-mods\\EventLab\\prefabs.\" Style=\"{StaticResource A_Style_FZTextBlock_Body_Tight}\" "
                  "Color=\"{StaticResource A_Color_Header_Text}\" TextWrapping=\"Wrap\" TextAlignment=\"Center\" Width=\"760\" HorizontalAlignment=\"Center\" "
                  "VerticalAlignment=\"Center\"/></Grid>";
    else info += "<local:FZTextBlock Margin=\"15,30,15,0\" Text=\"Shared prefabs are .json files: put them in fh2-mods\\EventLab\\prefabs.\" TextWrapping=\"Wrap\""
            " Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_InactiveTitle_Text}\"/>" +
            (g_texts ? std::string("<local:FZTextBlock Margin=\"15,20,15,0\" Text=\"{Binding FH2Mod_Text_EventLab_Search}\" TextWrapping=\"Wrap\""
                                   " Style=\"{StaticResource A_Style_FZTextBlock_Body_Minimum}\" Color=\"{StaticResource A_Color_Header_Text}\"/>")
                     : std::string());
    return "<StackPanel Visibility=\"" + shown(kViewFind) + "\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\">" + view_in(kViewFind) + title("EVENTLAB", "PREFABS") +
           "<StackPanel Orientation=\"Horizontal\"><Grid Width=\"344\" Height=\"696\" VerticalAlignment=\"Top\" Margin=\"0,0,6,0\"" + anim(1) + ">"
           "<local:FZMaterial Color=\"{StaticResource A_Color_InactiveTitle_Background}\" Preset=\"{StaticResource A_FZMaterialPresetGlass_Standard}\"/>"
           "<StackPanel>" + info + "</StackPanel></Grid>"
           "<Grid Height=\"696\" VerticalAlignment=\"Top\"><WrapPanel Orientation=\"Vertical\" Height=\"696\" Width=\"1416\" VerticalAlignment=\"Top\" HorizontalAlignment=\"Left\">" +
           placeholders(18, 226, 226, "0,0,6,6") + "</WrapPanel>"
           "<local:CommonListBox x:Name=\"V4_List\" Template=\"{StaticResource EL_Grid}\"" + list_attrs(kViewFind) + " Height=\"696\">" + tiles +
           "</local:CommonListBox>" + message + "</Grid></StackPanel></StackPanel>";
}

void write_page() {
    read_items();
    std::string res = kResources;
    {   // the MY EVENTS tile's picture: EventLab's own (art.cpp), if it could be written
        const std::string from = "Icon=\"/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png\"/>";
        const size_t at        = res.find("x:Key=\"EL_Item_MyEventsBig\"");
        const size_t icon      = at == std::string::npos ? at : res.find(from, at);
        if (icon != std::string::npos) res.replace(icon, from.size(), "Icon=\"" + art_path(kArtTileMyEvents, "/ForzaUI;component/Textures/Anthem/PauseMenuTileBackgrounds/StartRaceEvent.png") + "\"/>");
    }
    std::string content = "<Grid>" + hub_view();
    content += showcase_view(kViewMyEvents, g_events, "MY EVENTS", "Icons/PauseMenu/RoadTripProgress",
                             "Your events show here. Drive a route of your own with CREATE ROUTE, or build in the Blueprint Builder (F9, or LB + RB + "
                             "D-pad up) and save it as you leave.", &res);
    content += find_view(&res);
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
    // the hub's (and any other view's): neither MY EVENTS nor PREFABS
    const std::string help = "<Grid Visibility=\"" + when(kViewFind, "FH2Mod_HideIf") + "\">" +
                             bar(" x:Name=\"DefaultHelpPanel\"", "", when(kViewMyEvents, "FH2Mod_HideIf")) + "</Grid>" +
                             bar("", g_events.empty() ? "" : " local:ControllerButtonPanel.XDescription=\"Delete\" local:ControllerButtonPanel.YDescription=\"Rename\"",
                                 when(kViewMyEvents, "FH2Mod_ShowIf"),
                                 !g_events.empty()) +
                             bar("", std::string(g_prefabs.empty() ? "" : " local:ControllerButtonPanel.YDescription=\"Rename\"") +
                                         " local:ControllerButtonPanel.BackDescription=\"{local:Loc HelpButtons.IDS_Search}\"",
                                 when(kViewFind, "FH2Mod_ShowIf"),
                                 !g_prefabs.empty());
    if (!g_api->set_page_xaml(g_mod, kPage, res.c_str(), content.c_str(), help.c_str())) logf("hub: the platform refused the hub's XAML (see above)");
}

// ---- what the buttons do ------------------------------------------------------------------------------------

// The route creator, the event page and the Blueprint Builder are drawn on the HUD layer: in a session without it
// (the platform leaves it out after a session that crashed as the HUD page was written) they'd be unseen and take the pad.
constexpr const char* kScreensOff = "EventLab's screens didn't load this session (the mod platform's HUD layer isn't in the game's HUD; "
                                    "platform.log says why). Restart the game to create or edit events.";
constexpr const char* kEditOff    = "Enter Event: the game's own race on this route. Edit Event comes back after a restart: EventLab's "
                                    "screens didn't load this session.";

// close_menus is API 12: an older platform's FH2ModApi ends before it.
bool can_close_menus() {
    return g_api->api_version >= 12 && g_api->size >= offsetof(FH2ModApi, close_menus) + sizeof g_api->close_menus && g_api->close_menus;
}

void message(const char* title_text, const std::string& text) {
    static const char* ok[] = {"OK"};
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = "Note";
    box.no_back      = 1;   // it only says something: OK (B still closes it)
    box.title        = title_text;
    box.message      = text.c_str();
    box.choices      = ok;
    box.choice_count = 1;
    g_api->show_message_box(g_mod, &box);
}

void new_layout_chosen(void*, const char*, uint32_t choice) {
    if (choice != 0) return;
    std::vector<Prop> gone;
    {
        std::scoped_lock lk{g_layout_mu};
        gone.swap(g_layout);
        g_layout_name = "untitled";
    }
    world_retire(std::move(gone));
    logf("hub: a new, empty layout");
}

void open_view(const char* key, int view) {
    g_api->set_page_slot(g_mod, key, kSlotView, view);
    g_api->set_page_slot(g_mod, key, list_slot(view), 0);
    g_api->set_page_slot(g_mod, key, kSlotShown, 0);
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
    if (choice != 0 || i < 0 || static_cast<size_t>(i) >= g_events.size()) return;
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
        why = "Couldn't delete " + g_events[i].name + ": " +
              (e == ERROR_FILE_NOT_FOUND ? std::string("its file isn't there any more (it was deleted or moved).")
               : e == ERROR_ACCESS_DENIED ? std::string("its file is read-only, or Windows won't let it be changed.")
               : e == ERROR_SHARING_VIOLATION ? std::string("another program has its file open.")
                                              : "Windows error " + std::to_string(e) + ".");
        logf("hub: layout %s can't be deleted (error %lu)", g_events[i].name.c_str(), e);
        static const char* ok[] = {"OK"};
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "DeleteFailed";
        box.no_back      = 1;   // only OK (EventLab's platform)
        box.title        = "DELETE LAYOUT";
        box.message      = why.c_str();
        box.choices      = ok;
        box.choice_count = 1;
        g_api->show_message_box(g_mod, &box);
        return FH2_PAGE_HANDLED_SELECT;
    }
    CloseHandle(h);
    g_delete_index = i;
    static std::string text;
    text = "Are you sure you want to delete " + g_events[i].shown() + "? Its file and picture are deleted for good.";
    static const char* choices[] = {"YES", "NO"};
    FH2MessageBox box{};
    box.size         = sizeof box;
    box.key          = "Delete";
    box.title        = "DELETE LAYOUT";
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
        keyboard_open("RENAME EVENT", "Your event's name: the game's race shows it.", list[i].title, rename_typed);
    else
        keyboard_open(view == kViewMyEvents ? "RENAME LAYOUT" : "RENAME PREFAB", "Its file's new name: letters, digits, spaces, - and _.", list[i].name,
                      rename_typed);
    return FH2_PAGE_HANDLED_SELECT;
}

// ---- PREFABS' search (View) ----
// The Xbox keyboard (keyboard.cpp, Azimuth's box) asks for the text; its answer comes on a thread of EventLab's, which
// shows what it found there: the other prefabs' tiles hidden (slot kSlotFirstFound + i), the first found focused (the
// platform does both at the game's next tick, API 12). Nothing typed shows them all again; nothing found says so on
// the page (a page text: a message box can only come from the page's own callbacks).
std::mutex g_search_mu;
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string g_search_note;   // "No prefab has ..." on the page (page text EventLab_Search)
void search_note(void*, void*, char* out, size_t size) {
    std::scoped_lock lk{g_search_mu};
    std::snprintf(out, size, "%s", g_search_note.c_str());
}
void show_search(const std::string& want);
void search_typed(void*, bool typed, const char* text) {
    if (!typed) return;   // Esc: the search stays as it was
    Sleep(300);           // Azimuth's box gone
    show_search(lower(text ? text : ""));
}
int press_search(const char*) {
    keyboard_open("SEARCH PREFABS", "Enter text to search for in prefab names and creators (nothing shows them all).", "", search_typed);
    return FH2_PAGE_HANDLED_SELECT;
}
void show_search(const std::string& want) {
    const char* key = kPage;
    std::vector<std::string> names;
    {
        std::scoped_lock lk{g_names_mu};
        names = g_names[kViewFind];
    }
    int first = -1, found = 0;
    for (size_t i = 0; i < g_prefabs.size(); ++i) {
        const bool hit = want.empty() || (i < names.size() && lower(names[i]).find(want) != std::string::npos) ||
                         lower(g_prefabs[i].creator).find(want) != std::string::npos;
        if (hit && first < 0) first = static_cast<int>(i);
        found += hit;
    }
    logf("hub: prefab search \"%s\": %d of %zu", want.c_str(), found, g_prefabs.size());
    {
        std::scoped_lock lk{g_search_mu};
        g_search_note = found ? "" : "No prefab's name or creator has \"" + want + "\" in it.";
    }
    if (g_texts) g_api->page_text_changed(g_mod, "EventLab_Search", nullptr);
    if (!found) return;
    for (size_t i = 0; i < g_prefabs.size(); ++i) {
        const bool hit = want.empty() || (i < names.size() && lower(names[i]).find(want) != std::string::npos) ||
                         lower(g_prefabs[i].creator).find(want) != std::string::npos;
        g_api->set_page_slot(g_mod, key, kSlotFirstFound + static_cast<int>(i), hit ? 0 : 1);
    }
    g_api->set_page_slot(g_mod, key, kSlotShown, first);
    g_api->set_page_slot(g_mod, key, list_slot(kViewFind), first);
    g_api->focus_page_element(g_mod, key, ("V" + std::to_string(kViewFind) + "_" + std::to_string(first)).c_str());
}

int on_button(void*, const char* key, int button) {
    sync_names();
    // X and Y do nothing here. Not handled, they'd go on to the game's HUD options page the hub is built on, where Y
    // restores its defaults: a click, and "unsaved changes" when leaving (the player saw it).
    const int view = g_api->get_page_slot(g_mod, key, kSlotView);
    if (g_focus_next >= 0) {   // after a delete: the focus where the selection went
        if (view == kViewMyEvents) g_api->focus_page_element(g_mod, key, ("V" + std::to_string(kViewMyEvents) + "_" + std::to_string(g_focus_next)).c_str());
        g_focus_next = -1;
    }
    if (button == FH2_BUTTON_X && view == kViewMyEvents) return ask_delete(key);
    if (button == FH2_BUTTON_VIEW && view == kViewFind) return press_search(key);
    if (button == FH2_BUTTON_Y && (view == kViewMyEvents || view == kViewFind)) return press_rename(key, view);
    clear_delete_hint(key);   // "Layout deleted" goes with the next press
    if (button == FH2_BUTTON_X || button == FH2_BUTTON_Y) return FH2_PAGE_HANDLED;
    if (view == kViewHub) {
        if (button != FH2_BUTTON_A) return FH2_PAGE_IGNORED;   // B leaves the page
        int i = g_api->get_page_slot(g_mod, key, kSlotHub);
        if (i == 1) {   // CREATE ROUTE: straight back to the road (the hub and the pause menu closed), and route mode starts
            if (!editor_screens_ok()) {
                message("CREATE ROUTE", kScreensOff);
                return FH2_PAGE_HANDLED_SELECT;
            }
            route_start_when_driving();
            if (!can_close_menus() || !g_api->close_menus(g_mod))   // the platform leaves the pause menu for the road
                message("CREATE ROUTE", "Press B twice to go back to the road and drive your route.");
            return FH2_PAGE_HANDLED_SELECT;
        }
        static const int kViewOf[] = {kViewMyEvents, -1, kViewFind};   // MY EVENTS, CREATE ROUTE, PREFABS (the grid)
        if (i < 0 || i > 2) i = 0;
        open_view(key, kViewOf[i]);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (button == FH2_BUTTON_B) {   // back to the hub, on the tile it came from
        g_api->set_page_slot(g_mod, key, kSlotView, kViewHub);
        g_api->focus_page_element(g_mod, key, view == kViewFind || view == kViewPrefabs ? "Prefabs" : "FirstItem");
        return FH2_PAGE_HANDLED_BACK;
    }
    if (button != FH2_BUTTON_A) return FH2_PAGE_IGNORED;
    const int i = g_api->get_page_slot(g_mod, key, kSlotShown);
    if (view == kViewBlueprints) {
        if (i < 0 || static_cast<size_t>(i) >= kBlueprintCount) return FH2_PAGE_HANDLED;
        if (!kBlueprints[i].ready) {
            message(kBlueprints[i].title, std::string(kBlueprints[i].description) + ": coming in a later EventLab build.");
            return FH2_PAGE_HANDLED_SELECT;
        }
        static const char* choices[] = {"Start a new layout"};
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "NewLayout";
        box.title        = "FREE ROAM LAYOUT";
        box.message      = "Takes the props in the world away for a new, empty layout (save the one you have first in the editor's menu). "
                           "Then open the editor with F9, or LB + RB + D-pad up, while driving.";
        box.choices      = choices;
        box.choice_count = 1;
        box.on_choose    = new_layout_chosen;
        g_api->show_message_box(g_mod, &box);
        return FH2_PAGE_HANDLED_SELECT;
    }
    if (view == kViewMyEvents) {
        if (i < 0 || static_cast<size_t>(i) >= g_events.size()) return FH2_PAGE_HANDLED;
        const std::string err = world_load_layout(g_events[i].name);
        if (!err.empty()) {
            message("MY EVENTS", "Couldn't load " + g_events[i].name + ": " + err);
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
                message("MY EVENTS", g_events[i].name + " is in the world now.");
                return FH2_PAGE_HANDLED_SELECT;
            }
            static const char* no_route[] = {"Edit Event", "Keep in the World"};
            static std::string text;
            text = (r.title.empty() ? g_events[i].name : r.title + " (" + g_events[i].name + ")") +
                   ": its objects, no route yet. Edit Event: the event page; CREATE/CHOOSE ROUTE there draws its route. Keep in the World: "
                   "the objects stay where they are, to drive around.";
            FH2MessageBox box{};
            box.size         = sizeof box;
            box.key          = "NoRoute";
            box.title        = "MY EVENTS";
            box.message      = text.c_str();
            box.choices      = no_route;
            box.choice_count = 2;
            box.on_choose    = +[](void*, const char*, uint32_t choice) {
                if (choice == FH2_BOX_BACK) return world_unload_all();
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
                message("MY EVENTS", kScreensOff);
                return FH2_PAGE_HANDLED_SELECT;
            }
            static const char* race_only[] = {"Enter Event"};
            FH2MessageBox box{};
            box.size         = sizeof box;
            box.key          = "RaceIt";
            box.title        = "MY EVENTS";
            box.message      = kEditOff;
            box.choices      = race_only;
            box.choice_count = 1;
            box.on_choose    = +[](void*, const char*, uint32_t choice) {
                if (choice == FH2_BOX_BACK) return world_unload_all();
                world_unload_after_race(true);
                gamerace_request(true);
                gamerace_start_when_driving();
                if (can_close_menus()) g_api->close_menus(g_mod);
            };
            g_api->show_message_box(g_mod, &box);
            return FH2_PAGE_HANDLED_SELECT;
        }
        static const char* with_race[] = {"Enter Event", "Edit Event"};
        static const char* page_only[] = {"Edit Event"};
        static std::string text;
        text = (r.title.empty() ? g_events[i].name : r.title + " (" + g_events[i].name + ")") +
               std::string(r.type == kRouteCircuit ? ": a circuit." : ": a sprint.") +
               std::string(full ? " Enter Event: the game's own solo race on this route (event options, your car, Drivatars, "
                                  "results; no championship); it starts straight away."
                                : " The full race needs Extra Options with its Show All Events switched on.") +
               (full && r.line.size() < 30 ? " This route was made before EventLab recorded the line driven: its Drivatars only follow "
                                             "roads, so drive it again in CREATE ROUTE for a full race off the road."
                                           : "") +
               " Edit Event: the event page, with its name, description, settings, flyer, test drive and publishing.";
        FH2MessageBox box{};
        box.size         = sizeof box;
        box.key          = "RaceIt";
        box.title        = "MY EVENTS";
        box.message      = text.c_str();
        box.choices      = full ? with_race : page_only;
        box.choice_count = full ? 2 : 1;
        box.on_choose    = +[](void*, const char*, uint32_t choice) {
            const bool full = gamerace_available();
            if (choice == FH2_BOX_BACK) return world_unload_all();   // not raced: nothing's left in the world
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
    const std::vector<Item>& list = g_prefabs;   // PREFABS and FIND PREFABS
    if (i < 0 || static_cast<size_t>(i) >= list.size()) return FH2_PAGE_HANDLED;
    editor_select_item("prefab:" + list[i].name);
    message("PREFABS",
            list[i].name + " is what the editor puts down next: open it with F9, or LB + RB + D-pad up, and press A.");
    return FH2_PAGE_HANDLED_SELECT;
}

// A view's list's selection goes to -1 while the focus is outside it: slot 3 keeps the last item it was on.
void on_slot(void*, const char* key, int slot, int value) {
    sync_names();
    const int view = g_api->get_page_slot(g_mod, key, kSlotView);
    if (view > kViewHub && slot == list_slot(view) && value >= 0) g_api->set_page_slot(g_mod, key, kSlotShown, value);
    if (slot == list_slot(view) && value >= 0 && std::find(deleted_now.begin(), deleted_now.end(), value) == deleted_now.end() &&
        value != g_focus_next)
        clear_delete_hint(key), g_focus_next = -1;   // moved on: "Layout deleted" goes
}

void on_open(void*, const char* key) {
    deleted_now.clear();
    g_delete_index = -1;
    g_focus_next   = -1;
    g_delete_hint  = false;
    static const char* hints[] = {"Couldn't delete that layout's file"};
    g_api->set_page_hints(g_mod, key, hints, 1);
    write_page();
    if (g_reopen.view > 0) {   // opened again after a rename: on its view, the renamed one chosen
        g_api->set_page_slot(g_mod, key, kSlotView, g_reopen.view);
        g_api->set_page_slot(g_mod, key, kSlotShown, g_reopen.item);
        g_api->set_page_slot(g_mod, key, list_slot(g_reopen.view), g_reopen.item);
        g_api->focus_page_element(g_mod, key, ("V" + std::to_string(g_reopen.view) + "_" + std::to_string(g_reopen.item)).c_str());   // at the next press
        g_reopen = Reopen{};
    }
}

} // namespace

void hub_register() {
    // the names as page texts (API 11): one per place a name shows
    if (g_api->api_version >= 11 && g_api->add_page_text) {
        bool ok = g_api->add_page_text(g_mod, "EventLab_Search", search_note, nullptr) != 0;
        for (int v : {kViewMyEvents, kViewPrefabs, kViewFind})
            for (size_t i = 0; i < kMaxItems && ok; ++i) {
                const uintptr_t u = (static_cast<uintptr_t>(v) << 8) | i;
                ok = g_api->add_page_text(g_mod, text_name(v, i, false).c_str(), page_name, reinterpret_cast<void*>(u)) != 0;
                if (ok && v != kViewFind)
                    ok = g_api->add_page_text(g_mod, text_name(v, i, true).c_str(), page_name, reinterpret_cast<void*>(u | 0x10000)) != 0;
            }
        g_texts = ok;
        if (!ok) logf("hub: the page texts couldn't all be added: names show as the page opens");
    }
    FH2Page p{};
    p.size        = sizeof p;
    p.key         = kPage;
    p.title       = "EventLab";
    p.description = "Your events, layouts and prefabs.";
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
