#ifndef FALLOUT_SETTINGS_H_
#define FALLOUT_SETTINGS_H_

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "character_editor.h"
#include "game_config.h"
#include "svga.h"

namespace fallout {

enum class SettingValueType {
    Boolean,
    Integer,
    Real,
    Text,
    Choice,
    KeyBinding,
};

// WIP
enum class SettingCategory {
    Uncategorized,
    System,
    Screen,
    Interface,
    Gameplay,
    Preferences,
    Audio,
    Debug,
    CombatAi,
    QualityOfLife,
    Mapper,
};

enum class SettingApplyPolicy {
    OnClose,
    NextGame,
    Restart,
};

using SettingValue = std::variant<bool, int, double, std::string>;

struct SettingChoice {
    int value;
    std::string fallbackLabel;
};

struct SettingDescriptor {
    std::string id;
    std::string source = "fallout2.cfg";
    std::string section;
    std::string key;
    SettingValueType valueType = SettingValueType::Boolean;
    SettingCategory category = SettingCategory::Uncategorized;
    SettingApplyPolicy applyPolicy = SettingApplyPolicy::Restart;
    SettingValue defaultValue;
    bool readOnly = false;
    bool sensitive = false;
    bool applicable = true;
    bool commandLineOverride = false;
    int categoryOrder = 0;
    std::string subsection;
    int labelMessageId = -1;
    int descriptionMessageId = -1;
    std::string fallbackLabel;
    std::string fallbackDescription;
    std::string asset;
    std::vector<SettingChoice> choices;
    std::optional<SettingValue> vanillaValue;
};

struct SystemSettings {
    std::string executable = "game";
    std::string master_dat_path = "master.dat";
    std::string master_patches_path = "data";
    std::string f2_res_dat_path = "f2_res.dat";
    std::string sfall_dat_path = "";
    std::string sfall_patches_path = "";
    std::string critter_dat_path = "critter.dat";
    std::string critter_patches_path = "data";
    std::string language = ENGLISH;
    int scroll_lock = 0;
    bool interrupt_walk = true;
    int art_cache_size = 32;
    bool color_cycling = true;
    int cycle_speed_factor = 1;
    bool hashing = true;
    int splash = 0;
    int free_space = 20480;
    int times_run = 0;
    std::string screenshots_format = "png";

    bool executableIsMapper() const;
};

struct ScreenSettings {
    int resolution_x = 640;
    int resolution_y = 480;
    WindowMode windowed = WindowMode::Fullscreen;
    bool mouse_lock = false;
    int scale = 1;
    // Fallout Classic: take the resolution and scale from the display instead
    // of resolution_x, resolution_y and scale (svga.cc).
    bool auto_resolution = false;
    // Fallout Classic: with auto_resolution, how much larger than the
    // whole-number scale the game is drawn, in percent (svga.cc).
#if __ANDROID__
    int auto_resolution_zoom = 112;
#else
    int auto_resolution_zoom = 100;
#endif
    // Fallout Classic: with auto_resolution, how the picture is filtered when
    // the zoom leaves a scale that is not a whole number: 0 - nearest,
    // 1 - linear, 2 - sharp (nearest to the whole number below, linear for
    // the rest).
    int auto_resolution_filter = 2;
};

// Fallout Classic: touch screens.
struct InputSettings {
    // "trackpad": a finger moves the cursor and a tap clicks where the
    // cursor is, everywhere. "direct": the cursor jumps to the finger on the
    // map and in the screens that ask for it, as fallout2-ce has it.
#if __ANDROID__
    std::string touch_mode = "trackpad";
#else
    std::string touch_mode = "direct";
#endif
    // Trackpad cursor speed in percent; 100 moves the cursor 160 game pixels
    // for an inch of finger travel, on any screen.
    int touch_cursor_speed = 120;
    // Trackpad: how far a finger may wander, in Android's density-independent
    // pixels (160 an inch), and still hold rather than move.
    int touch_hold_deadzone = 10;
    // Trackpad: when the cursor stops this close to something the cursor
    // mode can act on, in 1/160 inch, it settles onto it; 0 is off.
#if __ANDROID__
    int touch_snap_radius = 16;
#else
    int touch_snap_radius = 0;
#endif
    // Vibration strength in percent for clicks, hits, a level-up and the
    // long press, on the phone (and the controller in use); 0 is off.
    int haptics = 60;
    // Controller cursor speed in percent; 100 crosses 480 game pixels in a
    // second with the left stick all the way over.
    int controller_cursor_speed = 100;
    // How much faster the cursor gets over a second of the stick held all
    // the way over, in percent of the speed; 0 keeps it even.
    int controller_cursor_acceleration = 100;
};

struct UISettings {
    // Main menu background scaling mode.
    // 0 - native size
    // 1 - aspect-fit background only
    // 2 - aspect-fit background and scale controls to match
    int main_menu_scale_mode = 1;

    // Show the Help option in the in-game options menu.
    bool in_game_menu_help = true;

    // Whether to keep the main menu visible behind 640x480 main-menu subwindows
    // like load, options, and new game when the effective menu background is larger.
    bool main_menu_overlay_subscreens = false;

    // Should the game window stretch all the way to the bottom or sit at the top of the interface bar (default).
    bool iface_bar_mode = false;

    // This will increase the width of the interface bar expanding the area used to display text.
    int iface_bar_width = 800;

    // 0 - Black, No Iface-bar side art used.
    // 1 - Metal look Iface-bar side art used.
    // 2 - Leather look Iface-bar side art used.
    int iface_bar_side_art = 2;

    // Iface-bar side graphics extend from the Screen edges to the Iface-Bar if true (otherwise from bar to edges).
    bool iface_bar_sides_ori = false;

    // Draw progress bar for perk ranks.
    bool perks_progress_bar = false;

    // 0 - vanilla ammo lights, 1 - alternate ammo meter with burst segments, 2 - also segment low-capacity single-shot weapons.
    int alternate_ammo_meter = 0;

    // Extends AP bar to 16 dots instead of 10.
    bool extend_ap_bar = false;

    // SFALL: ExpandWorldMap. 1 - the 890x720 world map window, 2 - the same,
    // with town maps drawn for it (entrances are not moved).
    int expand_world_map = 0;

    // sfall 5's WideWorldMap: with expand_world_map, the 1280x720 window when
    // the chapter has worldmap_wide.frm and the screen is wide enough.
    bool wide_world_map = false;

    // sfall 5's WorldMapBlackTranslucency: unexplored world map tiles are
    // drawn dark instead of black, so the terrain shows through.
    bool world_map_translucent_unexplored = false;

    // sfall 5's DisplayCityReputation: the character screen shows each town's
    // reputation value beside its name.
    bool display_city_reputation = false;

    // Expands barter/trade window vertically, adding a 4th item slot per side.
    bool expand_barter_window = false;

    // Scales the splash screen to fit the screen
    int splash_screen_size = 1;

    // Scales the death screen to fit the screen while preserving aspect ratio.
    int death_screen_size = 1;

    // Scales endgame slideshow images to fit the screen.
    int end_slide_size = 1;

    // Whether to scale movies to fit the screen while preserving aspect ratio.
    bool movie_aspect_fit = true;

    // Whether to load EDG files (HRP format) when loading maps. If loaded, they override default edge clipping and scroll blocking behavior.
    bool edg_support = true;

    // Disables the player-centered map scroll limit.
    bool ignore_scroll_limit = false;

    // Disables map edges, including vanilla scroll blockers and CE hi-res stencil.
    bool ignore_map_edges = false;

    // Quick skills toolbar above the interface bar, on iOS and Android. No-op
    // on other platforms.
#if __ANDROID__
    bool quick_toolbar_visible = true;
#else
    bool quick_toolbar_visible = false;
#endif

    // Fallout Classic: the thumb bar of touch buttons at one side of the game
    // picture (thumb_bar.cc): "right", "left" or "off".
#if __ANDROID__
    std::string thumb_bar = "right";
#else
    std::string thumb_bar = "off";
#endif

    // TODO: add to setting window
    // Speed of various UI transition animations. 1.0 represents vanilla speeds.
    double anim_speed = 1.0;

    // sfall's CombatPanelAnimDelay and DialogPanelAnimDelay: the length in
    // milliseconds of the combat panel's opening and closing (1000) and of a
    // step of the dialogue panel's slide (33), before anim_speed.
    int combat_panel_anim_delay = 1000;
    int dialog_panel_anim_delay = 33;

    // Olympus's MapBlurFX (a Direct3D 9 shader there): the map behind the
    // inventory, character, Pip-Boy, automap, Esc menu and dialogue screens
    // is blurred, greyed a little and dimmed.
    bool map_blur = false;

    // Olympus's radiation warning (RadsWarn.fx there): a radiation sign
    // blinks in the top right corner when the player takes radiation.
    bool radiation_warning_icon = false;

    int skip_opening_movies = 0;
    bool display_karma_changes = false;
    bool display_bonus_damage = false;
    bool numbers_in_dialogue = false;
    bool party_member_extra_info = false;

    // Whether to use high resolution art for dialog borders.
    bool dialog_border = true;
    // The HRP's DIALOG_SCRN_BACKGROUND: the map and interface bar are hidden
    // behind black while the dialogue screen is up.
    bool dialog_hide_map = false;
    // The HRP's FADE_TIME_MODIFIER: 60 is the original length of a screen
    // fade, smaller is quicker.
    int fade_time_modifier = 60;
    // The HRP's NumPathNodes: how far path finding searches, in multiples of
    // the original 2000 nodes. 0 keeps this engine's own limit.
    int path_nodes = 0;
    int auto_quick_save = 0;
    bool enable_high_resolution_stencil = true;
    // Maximum number of columns in inventory and loot windows
    int inventory_columns = 1;

    // Category buttons beside the item lists of the inventory, loot and
    // barter windows (Mr.Stalin's Inventory Filter, built in).
    bool inventory_filter = false;

    // 0 - No indicator, vanilla
    // 1 - Simple indicator
    // 2 - Detailed indicator, works with inventory_columns > 1 only
    // 3 - Size indicator for containers
    int loot_weight_indicator = 1;

    // 0   - Container indicator is always visible
    // XX  - Container indicator is visible when size reaches XX percent
    // 100 - Container indicator is visible when fully loaded
    int loot_container_size_indicator_threshold = 50;
};

// These are settings handled by preferences UI and saved in save games.
struct GameplaySettings {
    PerkCarryOverMode perk_carryover = PERK_CARRY_OVER_MODE_ON;
};

struct PreferencesSettings {
    GameDifficulty game_difficulty = GAME_DIFFICULTY_NORMAL;
    CombatDifficulty combat_difficulty = COMBAT_DIFFICULTY_NORMAL;
    ViolenceLevel violence_level = VIOLENCE_LEVEL_MAXIMUM_BLOOD;
    TargetHighlight target_highlight = TARGET_HIGHLIGHT_TARGETING_ONLY;
    bool item_highlight = true;
    bool combat_looks = false;
    bool combat_messages = true;
    bool combat_taunts = true;
    bool language_filter = false;
    bool running = false;
    bool subtitles = false;
    int combat_speed = 0;
    bool player_speedup = false;
    double text_base_delay = 3.5;
    double text_line_delay = 1.399994;
    double brightness = 1.0;
    double mouse_sensitivity = 1.0;
    bool running_burning_guy = true;
};

struct SpeedSettings {
    bool enabled = true;
    int initial_percent = 100;
    int preset_0 = 50;
    int preset_1 = 100;
    int preset_2 = 200;
    int preset_3 = 300;
    // sfall has ten presets; 4 to 9 are off unless a key is set for them.
    int preset_4 = 100;
    int preset_5 = 100;
    int preset_6 = 100;
    int preset_7 = 100;
    int preset_8 = 100;
    int preset_9 = 100;
    // DirectInput scancodes, as used by sfall. Defaults: Ctrl + numpad 0..3.
    int key_0 = 0x52;
    int key_1 = 0x4F;
    int key_2 = 0x50;
    int key_3 = 0x51;
    int key_4 = 0;
    int key_5 = 0;
    int key_6 = 0;
    int key_7 = 0;
    int key_8 = 0;
    int key_9 = 0;
    int modifier_key = -1;
    int toggle_key = 0;
};

struct SoundSettings {
    bool initialize = true;
    bool debug = false;
    bool debug_sfxc = true;
    bool sounds = true;
    bool music = true;
    bool speech = true;
    // Voiced floats and Pip-Boy lines, only when [speech] is on too.
    bool float_speech = true;
    bool pipboy_speech = true;
    int master_volume = 22281;
    int music_volume = 22281;
    int sndfx_volume = 22281;
    int speech_volume = 22281;
    // TODO: Separate volumes for voiced floats and Pip-Boy lines, once they
    // have a place in the preferences screen. Both use speech_volume for now.
    // int float_volume = 22281;
    // int pipboy_volume = 22281;
    int cache_size = 448;
    std::string music_path1 = "sound\\music\\";
    std::string music_path2 = "sound\\music\\";
    int gapless_music = 1;
    // Audio channel pools, see audio_channels.h for limits.
    int music_channels = 1;
    int speech_channels = 1;
    int sfx_channels = 4;
    int movie_channels = 1;
    int script_channels = 4;
    int float_channels = 4;
    int pipboy_channels = 1;
};

struct DebugSettings {
    std::string mode = "environment";
    bool show_fps = false;
    bool show_tile_num = false;
    bool show_script_messages = false;
    bool show_load_info = false;
    bool output_map_data_info = false;
    int window_width = 300;
    int window_height = 192;
    std::string console_output_path;
    // Fallout Classic: a virtual controller driven from
    // virtual_controller.txt in the game folder, for tests (controller.cc).
    bool virtual_controller = false;
};

struct CombatAiSettings {
    // Sfall NPCsTryToSpendExtraAP: minimum remaining AP for an AI retry; 0 disables.
    int npcs_try_to_spend_extra_ap = 0;
};

struct QolSettings {
    int use_walk_distance = 3;
    bool walk_when_sneaking = false;
    bool auto_open_doors = false;
    bool party_trade_from_menu = true;
    bool party_loot_and_barter = false;
    bool fast_ammo_load = true;
    bool move_landing_marker = true;
    // DirectInput scancode of the key the middle mouse button presses, as
    // sfall's MiddleMouse. The default, B, switches between the two hands.
    int middle_mouse_key = 0x30;
    // DirectInput scancode of a key that, held, moves a whole stack without the
    // "Move Items" window, as sfall's ItemFastMoveKey. 0 is off. (Ctrl-click
    // already moves a stack without dragging.)
    int item_fast_move_key = 0;
    // DirectInput scancode of a key that reloads the weapon in the active
    // hand, or uses the item there, as sfall's ReloadWeaponKey. 0 is off.
    int reload_weapon_key = 0;
    // sfall's InstantWeaponEquip: 1 - weapons are put away and taken out
    // without their animations; 2 - only around climbing a ladder, using an
    // object and picking something up.
    int instant_weapon_equip = 0;
};

struct MapperSettings {
    bool override_librarian = false;
    bool librarian = false;
    bool use_art_not_protos = false;
    bool rebuild_protos = false;
    bool fix_map_objects = false;
    bool fix_map_inventory = false;
    bool ignore_rebuild_errors = false;
    bool show_pid_numbers = false;
    bool save_text_maps = false;
    bool run_mapper_as_game = false;
    bool default_f8_as_game = true;
    bool sort_script_list = false;
    std::string map;
    // CE: switch between vanilla grid item picker and simpler list-based one.
    bool use_grid_item_picker = true;
    // CE: change mapper path for saving various data.
    std::string dev_path;
};

struct Settings {
    SystemSettings system;
    ScreenSettings screen;
    InputSettings input;
    UISettings ui;
    GameplaySettings gameplay;
    PreferencesSettings preferences;
    SpeedSettings speed;
    SoundSettings sound;
    DebugSettings debug;
    CombatAiSettings combat_ai;
    QolSettings qol;
    MapperSettings mapper;
};

extern Settings settings;

bool settingsInit(bool isMapper, int argc, char** argv);
bool settingsSave();
void settingsWriteToConfig(bool onlyAdd = false);
bool settingsExit(bool shouldSave);
void settingsMarkCommandLineOverride(const char* section, const char* key);
const std::vector<SettingDescriptor>& settingsGetDescriptors();
SettingValue settingsGetValue(const SettingDescriptor& descriptor);
// Includes committed restart-required edits without changing the active runtime value.
SettingValue settingsGetConfiguredValue(const SettingDescriptor& descriptor);
bool settingsValidateValue(const SettingDescriptor& descriptor, const SettingValue& value, std::string* error = nullptr);
// Honors applyPolicy. NextGame is rejected until a game lifecycle apply path exists.
bool settingsSetValue(const SettingDescriptor& descriptor, const SettingValue& value, std::string* error = nullptr);

} // namespace fallout

#endif /* FALLOUT_SETTINGS_H_ */
