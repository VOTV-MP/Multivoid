// ui/mod_settings/mod_settings.h -- the mod's own settings inside the game's own Settings screen.
//
// Eleven sections, each a header cloned from the game's Misc section over the game's own settings slots
// (uicomp_settingsSlot_C), are added to the ui_settings_C that is shown: the main menu's, and the pause menu's own in a world.
// They stand on a page of their own, a list beside the game's that a button in the screen's button row swaps in. The
// rows are listed in mod_settings_rows.inc. The game's model is kept: a change is staged, Apply writes it through the row's own
// writer, Back (or the screen opening again) drops it, Reset sends every row to its default but the player's own choices and the
// host's rules (mod_settings_state.cpp). A row carries a variableIndex no game switch has, so settingsCopy is never written.
// The sections are added when the player presses Settings; the press, the rows and Apply, Back and Reset are followed by
// process-event post observers on their widget-delegate handlers, with no script-gate hold. The one thing read on a clock is a
// meter row (the microphone's level), which nothing announces (mod_settings_watch).
// The one exception to the hold is the game's Binds screen, which lists the mod's keys (mod_settings_binds_*): the
// game's setBind and gen are called by name inside its graphs, so the gate is held from the Binds button until the screen is left
// (its Back, the game's Escape, the pause menu closing, a world change). Principle 7: the engine only through ue_wrap, the config
// only through the rows' own writers. The second half of this header is what coop/dev/mod_settings_drill reads. Game thread.

#pragma once

#include "coop/config/config_registry.h"
#include "coop/subscription/subscriber_list.h"

#include <cstddef>
#include <cstdint>
#include <string>   // tokens
#include <vector>

namespace coop::chat_channels { struct Table; }

namespace ui::mod_settings {

// Once per pump frame tail: registers the observers until all are (once a second, at most 300 times), and reads the meter rows
// every 50 ms while the settings screen is up with our page shown; a few tests otherwise.
void OnFrameTail();

// The menu's Settings button pressed as the player presses it: its bound event, run on `menu` (the main or the pause menu), and
// then our page shown, since whoever calls this opens Settings for one of our rows. False when the call was refused. Game
// thread. (mod_settings_watch.cpp, which holds the stub's name once.)
bool PressSettings(void* menu);

// Once, at boot: the skin rows follow the player's skin folder.
void InstallProfile();

// Once per pump frame tail: what the Profile section needs each frame. The settings screen is up from the Settings press to its
// Back, to a key that left it (the game's Escape, read from the menu's key event) or to the pause menu closing, and the Profile
// area is open from its own OnExpansionChanged. While the screen is up with our page shown and the area open, the skin pictures
// are baked (one a tick) and the open skin list is served. Every frame, in every world, the preview mannequin runs and the
// thumbnails take a world change; the rest is a few flag reads while no screen is up.
void TickProfile();

// The Profile section's "Add a skin" row was pressed; the argument is the ui_menu_C whose Settings holds it. Called on the
// game thread. Add site: ui::skins_screen::Install (harness boot).
extern coop::subscription::SubscriberList<void*> addSkinPressed;

// Another page of the menu's switcher stands over the settings screen and hands it back: while `covered`, the Profile
// section does not read that switch as leaving Settings, and bakes no picture.
void SetCovered(bool covered);

// The mod's language changed (coop/language): the standing sections and the Binds screen's rows are relabelled on the widgets
// that stand, so folded areas, the scroll offset, staged values and click bindings stay. Game thread.
void OnLanguageChanged();

// ---- our page ----

// Which list of the settings screen is shown: the game's own, or ours. Every press of the menu's Settings button starts at the
// game's; the screen's own button swaps them, and staged values, folds and scroll places stay.
enum class Page : uint8_t { Game, Ours };
// False when the sections do not stand. Game thread. (mod_settings_page.cpp.)
bool ShowPage(Page page);
Page PageShown();
void* PageButton();            // the button that swaps them, or null
void* GameScroll();            // the game's own list, or null
void DevPageStays(bool on);    // the page drill's red: a press of the button changes nothing

// ---- the areas and the rows ----

// The area of the mod's sections that holds `row` is opened, as the player's click on its header does; true when the call was made.
// The areas are opened once at the build and the player may fold one, so a caller that scrolls to a row opens its area first.
bool ExpandAreaOf(const coop::config_registry::Row* row);
// The row's slot widget (the label, the description and the control together), or null; `nth` as Control's.
void* RowWidget(const coop::config_registry::Row* row, size_t nth = 0);
// The shown and enabled state of every row is set again from the rules that decide it (the session's side and what a row's config
// declares, or a row's own state function), together with the search box's filter. A no-op while no sections stand. It sets
// states only, never a value. The config's own events (a row changed, a session began or ended), the screen's opening and a
// row's value being staged, applied, dropped or reset call it; an owner whose state no config row announces calls it from its own
// event. Game thread.
void RefreshStates();

// ---- for a surface that shows the host's rules ----

// The host's rows whose values reach every player, once each, in the order of the screen, whichever section holds them.
std::vector<const coop::config_registry::Row*> ReplicatedRows();
// The rows of the Co-op rules section that are config rows, once each, in the order of the screen.
std::vector<const coop::config_registry::Row*> CoopRuleRows();

// Whether a surface shows this row while the cheats switch reads `cheatsOn`; true for a row that is not about cheats. With
// cheats off nothing speaks of them: neither the switch's line nor the rows about the players' cheats (the guests' cheat
// row, the word to everyone about one, its place in Messages), which stand in a loaded Sandbox game all the same, where the
// first still rules a guest's Sandbox menu. The Settings page keeps the switch itself and does not ask for it.
bool CheatRowShown(const coop::config_registry::Row* row, bool cheatsOn);

// ---- for the drill ----

// Runs the settings screen's Apply or Back as its button does (the bound event), on the screen the sections stand in. False when
// no screen is built or the call was refused.
bool DevPressApply();
bool DevPressBack();

enum class WatchState { Pending, Live, Dead };
// Pending until every observer has settled, Live when all are live, Dead with the first dead one named.
WatchState Watches(const char** deadWhich);

// The sections stand in a screen (Screen), and nothing failed; a failed build is said once, here, for the drill's INVALID.
bool        Built();
const char* BuildFailure();                 // null while none
void*       Screen();                       // the ui_settings_C the sections were added to, or null
void*       Scroll();                       // our list's scroll box, or null
// The widget a player presses for this row, or null; `nth` picks among the entries of one row, as WidgetValue's does.
void*       Control(const coop::config_registry::Row* row, size_t nth = 0);

// What the row's widget holds as the row's token, and what is staged for it. False when unread / nothing staged. `nth` picks among
// the entries of one row: the name colour has two, the preset combo (0) and the exact text (1).
bool WidgetValue(const coop::config_registry::Row* row, std::string& token, size_t nth = 0);
bool Staged(const coop::config_registry::Row* row, std::string& token, size_t nth = 0);

// How many times each event has run, and the row the last change was of (null before any). `states` counts the state passes,
// `skinWrites` the skin row's writer's requests to the local body.
struct Counts {
    uint32_t start = 0, change = 0, apply = 0, back = 0, reset = 0, fill = 0, states = 0, skinWrites = 0;
    const coop::config_registry::Row* lastChanged = nullptr;
};
Counts Seen();

// Every entry's value as its token, and the same written back through the entries' own writers, the widgets then filled from them:
// a drill leaves the install as it found it. `entry` is the entry's place in the table; npos writes every entry of the row.
struct SavedValue {
    const coop::config_registry::Row* row;
    std::string                       token;
    size_t                            entry = static_cast<size_t>(-1);
};
std::vector<SavedValue> Snapshot();
void Restore(const std::vector<SavedValue>& saved);

// Dev red arm: a change is written through at once instead of staged.
void DevWriteThrough(bool on);
// Dev red arm: Apply says nothing about a refused value at the page's foot.
void DevRefusedSilent(bool on);
// Dev red arm: the skin row's writer takes the pick and asks the local body for nothing.
void DevSkipSkinWrite(bool on);
// Dev red arm: the backup skin row never stands.
void DevHideBackupRow(bool on);
// Dev red arm: the Profile area's OnExpansionChanged is not bound when the screen comes up, so the section never follows a fold.
void DevSkipExpansionBind(bool on);

// ---- the sections' headers, for the drill ----

size_t      SectionCount();                          // how many sections the mod adds, in the order of the table
std::string SectionTitle(size_t section);            // the header text the section is built with (the catalogue's lookup), empty out of range
void*       SectionHeader(size_t section);           // the area's header text block, the part a player presses to fold it; null when absent
void*       SectionArea(size_t section);             // the whole area, header and body; null when absent
const char* SectionEnglish(size_t section);          // the header's English text, the source of the catalogue's; empty out of range
bool        SectionAreaExpanded(size_t section);     // the area's own bIsExpanded, read live (what a player sees)
bool        SectionAreaShown(size_t section);        // the area's own visibility is not Collapsed or Hidden, read live
int         SectionOf(const coop::config_registry::Row* row);   // the section that holds the row's first entry, or -1
void*       SectionHead(size_t section);             // the text block of the section's head line; null when it has none

// One entry of the table as the screen shows it now, a hidden one too: its row (key and scope), its place in the table, whether its
// slot is shown (not Collapsed or Hidden) and whether its control is enabled, both read live from the widgets. Only the entries
// whose widgets stand. For the drill's judges, which must see what the player cannot (Snapshot lists the rows a person may change).
struct LiveRow {
    const coop::config_registry::Row* row;
    size_t                            entry;
    bool                              shown;
    bool                              enabled;
};
std::vector<LiveRow> DevRows();

// Dev: what the rule of a row's state answers now, whether or not the page stands: whether it is enabled, and what a closed row
// says (the marked msgid; null for an open one). False when the table places no such row. Game thread.
bool DevRowState(const coop::config_registry::Row* row, bool& enabled, const char*& why);

// An entry (its row's key, else its identifier) and the section it stands in, for the headers arm. DevScreenOrder reads them off the widgets: the areas by their place
// in the scroll box, each area's rows by their place in its body. DevTableOrder is what the table says that walk must give.
struct Placed {
    int         section;
    const char* name;   // the table's own pointer, so two walks of it compare by it
};
std::vector<Placed> DevScreenOrder();
std::vector<Placed> DevTableOrder();

// ---- the Profile section's skin list, for the drill ----

bool        ProfileShown();                  // the tick reads the Profile section as on screen (it bakes the pictures only then)
bool        ProfileExpansionBound();         // the Profile area's OnExpansionChanged is bound for this screen
bool        ProfileAreaExpanded();           // the area's own bIsExpanded, read live (what a player sees, not what the tick believes)
void*       ProfileHeader();                 // the area's header widget, the part a player presses to fold or open it; null when absent
// The kit's picture list of the skin row `skinRow` (the skin's or the backup skin's); another row has none.
bool        SkinListOpen(const coop::config_registry::Row* skinRow);              // it is open under the row
size_t      SkinListRows(const coop::config_registry::Row* skinRow);              // skins it lists, 0 when not open
std::string SkinListName(const coop::config_registry::Row* skinRow, size_t i);    // the skin its i-th picks, or empty
void*       SkinListButton(const coop::config_registry::Row* skinRow, size_t i);  // its button, or null
void        SkinListReveal(const coop::config_registry::Row* skinRow, size_t i);  // its i-th skin scrolled into the list
// Every row of the open list as it stands, a heading and a disabled row too: its words, and the skin it picks (empty for
// those two). False past the last row or when the list is not open.
bool        SkinListLine(const coop::config_registry::Row* skinRow, size_t line, std::wstring& label, std::string& name);

// ---- the Binds screen's key rows, for the drill ----

// How many times each event has run: the Binds button pressed, the screen's Back pressed, the script-gate hold taken and given
// back, the game's gen() rebuilding its list, a key given to one of our rows by a capture, a row's own reset, and the game's own
// Reset handler running, and a resume of the settings screen or of the menu (the game's Escape, the pause key) running while the hold
// is taken.
struct BindsCounts {
    uint32_t opened = 0, exits = 0, holds = 0, releases = 0, gens = 0, captures = 0, resets = 0, gameResets = 0, resumes = 0;
};
BindsCounts BindsSeen();
// Dev red arm: the game's own setBind runs on our rows (the watch counts them and lets them through), so the drill can show what
// the refusal keeps out of the game's key arrays.
void        DevBindsNoCancel(bool on);
// Dev red arm: leaving the screen by anything but its Back gives the hold back by no route (the resume watches and the page check
// are off), so the drill can show the leak those routes close.
void        DevBindsNoEscapeRelease(bool on);
// Dev red arm: a key a player gives a row is taken although another function of the mod's holds it.
void        DevBindsNoOwnedRefusal(bool on);
// The drill's own release, so a verdict decided mid-way leaves no hold taken.
void        DevBindsRelease(const char* why);
bool        BindsShown();               // the Binds screen is the page the menu's switcher holds active
bool        BindsGenWatchLive();        // the script gate's watch on the game's gen() settled live
bool        BindsHeld();              // the script gate is held for the Binds screen
const char* BindsFailure();             // the rows were not built, and why; null while none
bool        BindsListed();              // our area is in the screen's list and every row in it
void*       BindsScreen();              // the ui_keybinds_C the rows were added to, or null
void*       BindsScroll();              // its list's scroll box, or null
void*       BindsButton(const coop::config_registry::Row* row);        // the row's button a player presses to capture, or null
void*       BindsResetButton(const coop::config_registry::Row* row);   // the row's own reset button, or null
bool        BindsShownKey(const coop::config_registry::Row* row, std::wstring& out);   // the key the row's button shows
// The row's name as it stands, with the reason of a refused key beside it.
bool BindsShownName(const coop::config_registry::Row* row, std::wstring& out);
// Whether the row stands in the list: a line that stands only under a condition is collapsed otherwise.
bool BindsRowShown(const coop::config_registry::Row* row);
// Dev: while on, the cheats' lines stand with cheats off (the keys drill's red arm).
void DevBindsCheatRowsStay(bool on);

// ---- the Nameplates section, for the drill ----

// The health element of the preview plate as built: 0 none, 1 a number, 2 sticks, 3 a bar; -1 while no preview is built.
int   NameplatePreviewHealth();
// The Customize row and its button, or null.
void* NameplateCopyRow();
void* NameplateCopyButton();
// The preview's box, the last widget of the section, or null.
void* NameplatePreviewBox();
// The preview's caption, or null, and the size the preview plate is built at (0 while none is).
void* NameplatePreviewCaption();
float NameplatePreviewScale();
// Dev: while on, the preview draws a plate under the style Off too (the nameplates arm's red).
void  DevNameplateOffDraws(bool on);
// The widget of `row` takes `token` and its change handler runs, as a player's pick does (false when the row is not in the table);
// `nth` picks among the entries of one row, as WidgetValue's does.
bool  DevNameplatePick(const coop::config_registry::Row* row, const std::string& token, size_t nth = 0);
// Dev: while on, a closed Custom row stays enabled, so it stages its change (the nameplates arm's red step).
void  DevNameplateGateOff(bool off);
// The staged values are dropped and every widget is set from the config again, as the screen opening does.
void  DevDropStage();

// ---- the acts, the facts, the meters and the rules kept outside the config, for the drill ----

// The control and the slot widget of the entry named `ident` (its identifier in the table), or null.
void* NamedControl(const char* ident);
void* NamedRow(const char* ident);
// Whether something is staged for it, which only a rule ever has, and the staged token, false when nothing is.
bool  NamedStaged(const char* ident);
bool  NamedStagedToken(const char* ident, std::string& token);
// What a rule's widget holds as its token, and a player's pick of `token` on it; false when unread or absent.
bool  NamedWidgetValue(const char* ident, std::string& token);
bool  DevPickNamed(const char* ident, const std::string& token);
// The chat's own channels are staged, as Your own, for the next Apply.
void  StageOwnChannels(const coop::chat_channels::Table& table);
// Dev: while on, Apply takes the chat's choice and writes nothing (the chat arm's red).
void  DevChatWriteOff(bool off);
// Dev: while on, an act's press stages a value for it, as a row with a value does (the headers arm's red).
void  DevActsStage(bool on);
// Dev: while on, a meter's row stands whatever its own rule says; applied at the next state pass (the headers arm's red).
void  DevMeterAlways(bool on);
// Dev: while on, no Messages row closes under the host's rule; applied at the next state pass (the closed arm's red).
void  DevNoMessageRule(bool on);
// Dev: while on, the Forget dialog's Forget clears nothing (the headers arm's red).
void  DevForgetNothing(bool on);

// ---- the host's rows, for the drill ----

// Dev: while on, no row has a state of its own (every row is shown and enabled); the states apply at the next RefreshStates: the
// instrument's control, and the server arm's red.
void DevStatesOff(bool off);
// Dev: while on, the config's notice that the server rows changed reaches nobody: the open screen does not follow a put.
void DevServerRowsOff(bool off);
// Dev: while on, a joined player's Apply writes a rule through SetServerRow instead of sending it (a drill's red arm).
void DevPageWritesOwnFile(bool on);
// The game's search box takes `text` and its change handler runs, as typing does; empty clears it. False when it cannot be done.
bool DevSetSearch(const wchar_t* text);
// The screen's "I'm feeling lucky" and Reset buttons, pressed as their bound events: false when the call was refused.
bool DevPressLucky();
bool DevPressReset();

// ---- the folder rows, for the drill ----

// What the folder row named `ident` (MS_PLACE) shows beside its button. False when the row is not built.
bool DevPlaceValue(const char* ident, std::wstring& out);

// ---- the cheats' keys ----

// Hands the cheats' keys (ui/mod_keys) the switch as this screen shows it, the staged value else the stored one, which
// is what says in the main menu whether their lines stand. Boot, before any session.
void InstallCheatKeys();

}  // namespace ui::mod_settings
