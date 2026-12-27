// ui/mod_settings/mod_settings_profile.h -- what the Profile section adds to the settings table: the skin and the
// backup skin rows (each a picture and a button that opens the kit's picture list), the name colour (a preset combo and
// an exact text row that stay in step), their values, and the tick that bakes the skin pictures while the section is on
// screen. A private header of ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ui::mod_settings::detail::profile {

// Whether a pick staged over `was` is older than the move that left the body holding `held`: the later deed wins, so it
// is dropped and Apply writes nothing of it. A move that leaves the pick as it was (the body's stand-in) keeps it.
constexpr bool StagedPickIsStale(std::string_view was, std::string_view held) { return was != held; }
static_assert(StagedPickIsStale("kerfur_maid", "my_own_skin"), "a pick staged over the older skin is dropped");
static_assert(!StagedPickIsStale("kerfur_maid", "kerfur_maid"), "a staged pick stands while the skin does");

// The "Add a skin" row's act.
void AddSkin();
// See ui::mod_settings::SetCovered.
void SetCovered(bool covered);

// The skin row's value: the skin the local player wears, or the one just written until the local body has taken it.
std::string SkinRead();
// The skin row's writer: the local body's own request (resolved before it is persisted or announced). Refused for an invalid
// name.
coop::config::SetResult SkinWrite(const std::string& token);

// How many requests the skin row's writer has made of the local body (the dev red arm's skipped ones are not counted).
uint32_t SkinWrites();

// The backup skin row: the shipped skin others see where they lack the picked one. Its writer is the local body's own.
std::string BackupRead();
coop::config::SetResult BackupWrite(const std::string& token);

// What a skin row's list offers: every skin that loads here, and for the backup the shipped ones among them.
void OptionsSkin(std::vector<Option>& out);
void OptionsBackupSkin(std::vector<Option>& out);

// Whether a row of this section stands now (the backup skin only while others may lack the skin chosen on the screen),
// and whether a change of `row` moves that.
bool Shows(const coop::config_registry::Row* row, ChosenFn chosen);
bool Reads(const coop::config_registry::Row* row);

// The name colour. The combo's token is "default", "custom" or the preset's RRGGBB; its writer sets nothing (the exact row is the
// only writer of the config row) and its value is derived from the config. The text row's token is "" (the surfaces' own colours)
// or "#RRGGBB".
std::string             ColourPresetRead();
coop::config::SetResult ColourPresetWrite(const std::string& token);
std::string             ColourTextRead();
coop::config::SetResult ColourTextWrite(const std::string& token);
void                    OptionsColour(std::vector<Option>& out);

// What the other row of the colour pair (the caller finds it by its Link) must do after a change of the row `changed` to `token`:
// its widget set to `token` (touch), and the value staged for it (stage), or its stage dropped.
struct LinkAction {
    bool        touch = false;
    bool        stage = false;
    std::string token;
};
LinkAction ColourLink(Link changed, const std::string& token);

// A skin row's slot `row` attached to the section's `body` inside a box as tall as its picture, so the rows below move
// down.
bool AttachPicture(void* body, void* row);
// A skin row's widgets: the picture and the skin's label put into the slot's button, and its click bound to that row's
// list. `e` is the row's entry, whose `options` the list holds; `changed` is called with the row's index when a pick in
// a list changes the row.
bool BuildPicture(size_t index, const Entry& e, void* slot, void* button, ChangedFn changed, const char** why);
// The skin row at table index `index` shows `token`: its label, and its picture when there is one.
void FillPicture(size_t index, const std::string& token);
// What that row holds as its token (the skin shown).
std::string PictureToken(size_t index);

// Whether the settings screen holding the sections is up, the Binds screen over it counting too (the meter rows are read only
// then). One test while none is up.
bool ScreenUp();

// Once per frame tail (ui::mod_settings::TickProfile): see its comment in mod_settings.h.
void Tick();
// The pick was moved by another surface, or taken as Apply asked: the body's own word outranks what the writer remembered,
// which is let go. The skin row's table index, SIZE_MAX while it is not built.
size_t TakeSkinMoved();
// Subscribes the skin rows to the skin library's news (ui::mod_settings::InstallProfile).
void SubscribeSkins();

// The screen started again: what the writer remembered of the last write is let go.
void OnOpened();
// The Settings button of `menu` was pressed and the sections stand in the screen it shows: the Profile section can be on screen.
void OnScreenUp(void* menu);
// The settings screen `screen` was left: when it is the one holding the sections, it is not on screen.
void OnScreenGone(void* screen);
// A key reached the menu `menu` (its OnKeyDown has run). The game's Escape leaves the settings screen through the screen's resume,
// a Blueprint-to-Blueprint call no process-event observer sees and the script gate sees only while held, and ends in the menu's
// root page with no Back handler run: the page the switcher holds is read here, once per key, while the screen is up, and a
// screen found left is taken as gone.
void OnMenuKey(void* menu);
// The sections were dropped: the open list and the held widgets are given up.
void OnUnmade();

}  // namespace ui::mod_settings::detail::profile
