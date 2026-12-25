// coop/dev/mod_settings_drill_detail.h -- what the mod-settings drill's files share. A private header of
// coop/dev/mod_settings_drill*.cpp (src tree, not include/).

#pragma once

#include "coop/config/config_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_screen.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::chat_channels_file { struct Stored; }
namespace coop::net { class Session; }
namespace coop::plate_style { struct PlateSpec; }

namespace coop::dev::mod_settings_drill::detail {

inline constexpr const char* kTag = "mod-settings-drill";

// A widget's rect on screen, a real one (a pixel each way); false when it cannot be read.
inline bool Rect(void* w, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    return w && ue_wrap::umg::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
}

// The screen's "I'm feeling lucky" button, shown: the game shows it only in its joke mode (Construct reads lib_C.isFunny), so an
// arm that judges the button row's room for it shows it itself, before the frame it measures. The next opening of Settings
// makes a new screen. Null when it cannot be found or shown.
inline void* ShowLucky() {
    void* const screen = ui::mod_settings::Screen();
    void* const lucky = screen ? ui::native_screen::DonorField(screen, L"button_lucky") : nullptr;
    return lucky && ue_wrap::engine::SetWidgetVisibility(lucky, 0) ? lucky : nullptr;
}

// Whether the widget lies inside the screen's scroll box: a row outside it is not painted, so its rect is a stale one.
inline bool InView(void* scroll, void* w) {
    ue_wrap::FVector2D stl{}, ssz{}, wtl{}, wsz{};
    if (!Rect(scroll, stl, ssz) || !Rect(w, wtl, wsz)) return false;
    const float cx = wtl.X + wsz.X * 0.5f;
    return cx >= stl.X && cx < stl.X + ssz.X && wtl.Y >= stl.Y && wtl.Y + wsz.Y <= stl.Y + ssz.Y + 1.f;
}

// A comparison of the game's settingsCopy against its baseline: the same bytes, a difference, or no reading.
enum class Snap { Unchanged, Changed, Unread };

// The game's own settings, as the screen holds them in settingsCopy. The sections write no field of it, so Apply and a change leave
// it byte-identical; a drill takes the bytes once the sections stand and compares them after Apply.
namespace game {
bool Baseline(void* screen);
Snap Compare(void* screen, const char* at, std::string& where);
}

// What a step of a leg answers. Wait: ask again on the next tick; Done: the step is over; Invalid: the leg ends INVALID for `why`
// (valid until the next call).
enum class Pace { Wait, Done, Invalid };

// A row scrolled to the top of a screen's view (`scroll` is its scroll box), and settled there, before any leg presses it: the box
// moves it as far as it takes it. `requested` is the leg's own flag for the request having been made; `what` names the row in the
// log. Game thread.
namespace scroll {
Pace ToTop(void* scroll, void* w, bool& requested, const char* what, const char*& why);
// The same, with the place in the view named: ue_wrap::umg::ScrollWhere::BottomOrRight puts a widget at the foot of the view, so
// what stands above it shows as far as the view reaches.
Pace ToView(void* scroll, void* w, bool& requested, const char* what, const char*& why, ue_wrap::umg::ScrollWhere where);
}

// The developer red arm that is set (mod_settings_drill_red): the stage writing through, for the menu arm's Back leg, or the game's
// own setBind let through on our rows, or the hold's release on Escape taken away, or the refusal of a key the mod uses taken
// away, for the binds arm, or the boot's return before the menu is installed, or the thanks roll left shown under its row, for
// the menuline arm, or the state function kept off, for the server arm, or two rows of the expected order swapped, an act staged
// as a value, the microphone row kept up or the Forget answer clearing nothing, for the headers arm, or the preview drawn under
// the style Off, for the nameplates arm, or the page button doing nothing, for the page arm; for the guestrules arm a guest's page writing his own file with the config's door
// open, a wildcard opening the cheats switch, or one budget for every command line; Apply writing no chat choice, for the
// chat arm; Done working on a table the check refuses, for the chateditor arm; Apply leaving the foot alone, for the refused arm;
// the Messages rows left open whatever the host's rule says, for the closed arm.
enum class RedArm {
    Off, Back, Binds, Escape, Owned, MenuLine, Thanks, Server, Headers, ActStaged, MeterAlways, OffDraws, ForgetNothing,
    GuestOwnWrite, CheatsWildcard, GuestBudget, ChatApplyOff, ChatEditorCheckOff, PageStays, RefusedSilent, MessagesRuleOff
};
RedArm RedNow();

// The closed arms: rows that another row's choice or the host's rule closes or hides, judged as a player meets them,
// `rig: VERDICT mod-settings-closed`. `closed` runs at the main menu (mod_settings_drill_closed.cpp), `closedguest` on a host
// and a guest of one session (mod_settings_drill_closed_pair.cpp). Game thread.
namespace closed {
inline constexpr const char* kVerdictTag = "mod-settings-closed";
// What a closed row says under the pointer: the msgids the product marks.
inline constexpr const char* kWhyGuest = "These messages are off for everyone in this game.";
inline constexpr const char* kWhyHost = "These messages are off for everyone: the switch is further down this page.";
inline constexpr const char* kWhySpeakers = "To choose a device here, turn off Play voices through the game's sound.";
inline constexpr const char* kWhyCopy = "To change it, press Copy to Custom.";
inline constexpr const char* kWhyNoPlates = "No nameplates are shown.";
inline constexpr const char* kWhyCustom = "The style is already Custom.";
inline constexpr const char* kWhySize = "The style is Off, so there is no plate to size.";

// A row as a player meets it: whether it stands, whether it answers, and its words under the pointer. False when unread.
struct Look {
    bool         stands = false;
    bool         answers = false;
    std::wstring words;
};
bool Read(const coop::config_registry::Row* row, Look& out);
// The same for a slot of the screen that is no row of the table: `widget` its slot, `control` what answers a press.
bool ReadSlot(void* widget, void* control, Look& out);
// Each is empty when the row is as named, else what is wrong. Closed: it says `why`, a blank line and `own`; open: `own` alone.
std::string WrongClosed(const coop::config_registry::Row* row, const char* why, const std::wstring& own);
std::string WrongOpen(const coop::config_registry::Row* row, const std::wstring& own);
std::string WrongHidden(const coop::config_registry::Row* row);

void OnFrameTail();
}
namespace closed_pair {
void Feed(coop::net::Session* session);
void Tick();
}

// The chat arm (mod_settings_drill_chat.cpp): the two chat rows of Co-op rules, at the main menu's Settings, or in the pause
// menu's at a peer of role host. Once per frame tail while the arm is on. Game thread.
namespace chat {
void OnFrameTail();
// What the two chat drills stand on (mod_settings_drill_chat_stage.cpp). Take: the hosted server's chat.json and the
// install's rows are held as they are; returns what the file chooses.
coop::chat_channels_file::Stored Take();
// Both are put back as taken; a no-op when nothing is held. Every ending of a drill runs it.
void PutBack();
// `tick` once per frame tail once the mod's sections stand in the Settings of the pause menu (a peer of role host), else
// in the main menu's, which is pressed once as its button does. `invalid` once, when they never stand.
void Drive(void (*tick)(), void (*invalid)(const char* why));
void* Menu();   // the menu whose Settings Drive brought up; null while there is none
}

// The chateditor arm (mod_settings_drill_chat_editor.cpp): the channel editor behind [Set up...], on the same stage. Once
// per frame tail while the arm is on. Game thread.
namespace chat_editor {
void OnFrameTail();
}

// The nameplates arm's judges of the preview (mod_settings_drill_preview.cpp): the style Off and the size row. False with `why`.
// Game thread.
namespace preview {
// With Off picked: no plate in the preview, a caption that says so, Copy and the Size row closed.
bool JudgeOff(std::string& why);
// A style that draws is picked, then a size; false when the preview did not stand at its own size in between.
bool PickSize(std::string& why);
// The size is staged and the preview was built again at it.
bool JudgeSize(std::string& why);
}

// The headers arm's judges of the Help section (mod_settings_drill_help.cpp). Game thread.
namespace help_section {
inline constexpr const char* kReportBug = "help_report_bug";        // the report act's identifier in the table
inline constexpr const char* kOpenFolder = "help_settings_folder";   // the act's identifier in the table
// The fact row against the census of the other mods: shown with their count and names, or hidden with none. `mods` is the count.
bool JudgeOtherMods(size_t& mods, std::string& why);
// Before [Open folder] is pressed: the opener records and opens nothing.
void ArmPress();
// After the press. Wait: nothing was asked for yet. Holds: the settings file was asked for and nothing is staged.
enum class Act { Wait, Holds, Fails };
Act JudgePress(std::string& why);
// After the press on [Write a report]. Wait: no window yet. Holds: the report window is up, and it was closed.
Act JudgeReport();
// On every exit: the opener opens again and the report window is closed.
void End();
}

// The headers arm's leg of the Custom content section's act (mod_settings_drill_content.cpp): several presses, one judge
// asked every tick after each. Game thread.
namespace content_section {
inline constexpr const char* kForget = "content_forget";   // the act's identifier in the table
// Before the first press: what is remembered is kept aside and the drill's own server is added.
void Begin();
// The widget the leg presses now, null while it is not there to press; whether it stands in the screen's scroll box; its name.
void* Target();
bool InScroll();
const char* TargetName();
// Wait: ask again. Press: press Target() next. Holds: every step held and the remembered servers are as before. Fails and
// Invalid: `why`. `handled`: the last press has been handled to its end.
enum class Leg { Wait, Press, Holds, Fails, Invalid };
Leg Judge(bool handled, std::string& why);
// On every exit: the dialog is closed, the red is off and the remembered servers are as before.
void End();
}

// The headers arm's judge of the microphone row (mod_settings_drill_meter.cpp). Game thread.
namespace meter_row {
// The row is hidden in Push to talk, stands in Open mic and is hidden again, nothing is staged for it and its slider takes no
// pointer. It picks as a player does, applies nothing and puts the picks back.
bool Judge(std::string& why);
// On every exit: the red arm is taken off.
void End();
}

// The nameplates arm: the drill that opens Settings at the main menu and judges the Nameplates section's gate (the Custom rows are
// closed under every style but Custom and show that style's values), the Copy to Custom staging, Back, and the preview's tree. Once
// per frame tail while the arm is on. Game thread.
namespace nameplates {
void OnFrameTail();

// What the arm's legs share, for the judges in mod_settings_drill_copy.cpp. The twelve Custom rows by element index, and the
// token the arm seeds each with.
const coop::config_registry::Row* ElementRow(int k);
const char* SeedToken(int k);
// The preview's health element a style's table names.
int HealthKind(const coop::plate_style::PlateSpec& spec);
// The twelve rows hold `spec`'s values and are closed or open; false with `why`.
bool JudgeRows(const coop::plate_style::PlateSpec& spec, bool open, const char* what, char* why, size_t len,
               bool allowStaged = false);
// The preview's health element is of kind `want`; false with `why`.
bool PreviewIs(int want, const char* what, char* why, size_t len);
}

// The nameplates arm's judges of the legs from Copy to Custom on (mod_settings_drill_copy.cpp): the copy, Back, the screen
// opened again, Apply and Reset. False with `why`. Game thread.
namespace copy {
// Before the press: the button reads its words. Pass: press it; else the leg ends with this outcome and `why`.
coop::rig_verdict::Outcome JudgeButton(std::string& why);
bool JudgeCopy(std::string& why);
// After Back: nothing is staged and the config holds `seeded`.
bool JudgeBack(const std::vector<ui::mod_settings::SavedValue>& seeded, std::string& why);
bool JudgeReopened(std::string& why);
bool JudgeFollow(std::string& why);
bool JudgeApply(std::string& why);
bool JudgeReset(std::string& why);
}

// The binds arm: the drill that opens Settings and its Binds screen with posted clicks, gives our push-to-talk row a key, presses its
// reset, the game's own Reset and the screen's Back, and says whether the game's input mappings stayed as they were and the
// script-gate hold was given back. Once per frame tail while the arm is on. `pause` runs it from the pause menu of a gameplay world
// (the player's Escape event opens it), and its last leg is Back, Binds again and Escape. Game thread.
namespace binds {
void OnFrameTail(bool pause);
}

// The combo leg's own steps: the seed of its row, the wait for its list to open, and the press on the list's first row. Game thread.
namespace combo {
void Use(const coop::config_registry::Row* row);   // the combo row the steps below act on (the connection choice by default)
bool PopupOpen();                              // the list is open and the press is on its row
void Seed();                                   // the row holds its second option, once the screen stands and before any leg
void End();                                    // the leg's change was judged
Pace WaitOpen(const char*& why);
Pace WaitPopup(const char*& why);
void PressPoint(const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz, float& x, float& y);
}

// The binds arm's Escape probe (mod_settings_escape_probe): one log line per call of the five Blueprint bodies the posted Escape may
// reach. Arm registers the watches and holds the gate until each settled live or dead (Wait: ask again); Begin starts the lines, at
// the post; End stops them and gives everything back, and is a no-op when nothing was armed. Game thread.
namespace escape {
// The index the menu's page switcher holds active (0 is the main menu page), nullopt when it cannot be asked.
std::optional<int32_t> ActiveIndex(void* menu);
Pace Arm();
void Begin();
void End();
}

// The profile arm: the drill that presses Settings at the main menu, waits for the Profile section's skin pictures, picks a skin from
// its list and a name colour, presses Apply and judges what the local body, the ini and the colour row hold, types a preset's hex and
// an invalid colour into the exact row, presses Reset, then picks again, types again and presses Back. Once per frame tail while the
// arm is on. Game thread.
namespace profile {
void OnFrameTail();
}

// The headers arm: the drill that presses Settings at the main menu, folds each of the mod's sections through its header's own press,
// scrolls the mod's sections into view together on our page, and judges each header: its text starts with the prefix the
// catalogue gives the first one, it reads as the section was built, and it is not cut; first it proves the cut check on a header
// given a text no view holds. `pictures`: the pictures arm, which photographs the button row, then each section a page at a
// time and judges nothing. Once per frame tail while either arm is on. Game thread.
namespace headers {
void OnFrameTail(bool pictures);
}

// The refused arm (mod_settings_drill_refused.cpp): what the page's foot says about a value a writer refuses,
// `rig: VERDICT mod-settings-refused`. Once per frame tail while the arm is on. Game thread.
namespace refused {
void OnFrameTail();
}

// The page arm (mod_settings_drill_page.cpp): our page of Settings by the cursor alone, `rig: VERDICT mod-settings-page`. Once
// per frame tail while the arm is on. Game thread.
namespace page_arm {
void OnFrameTail();
}

// The menuline arm: the drill that judges the main menu with multiplayer_menu_off on -- our line absent, the host bar on Start
// game, the server browser opening -- and the line following the row. Once per frame tail while the arm is on. Game thread.
namespace menuline {
void OnFrameTail();
}

// The pause arm: the drill that opens the pause menu in a gameplay world, presses its Settings button, and says whether the screen
// that is shown took the sections. Once per frame tail while the arm is on. Game thread.
namespace pause {
// `arm`: called once per frame tail once the sections stand in the screen it opened, instead of ending on the pause verdict;
// null for the pause arm alone.
void OnFrameTail(void (*arm)());
// A session milestone (rig_ready.h): an arm's Escape is sent only after `hosting` (the host) or `joined` (a client).
void OnMilestone(const char* milestone);
// The screen is opened again after a new milestone, for an arm whose session ended under it and begins anew.
void Reopen();
// The player's Escape event, which opens the pause menu; false when the local player has no such event.
bool SendEscape();
// The game's own resume, which closes it; false when there is no pause menu or it has no such event.
bool Resume();
}

// The server arm: judges the host's rows (Multiplayer: Hosting, Multiplayer: Co-op rules and Voice range) in the pause menu's
// Settings at the host and at the client of one run, and says `rig: VERDICT mod-settings-server`. Feed gives it the process's session, once per frame tail; Tick is one step, called by the pause arm
// once the sections stand. Game thread.
namespace server {
void Feed(coop::net::Session* session);
void Tick();
}

// The guestrules arm (mod_settings_drill_guestrules.cpp and _guest.cpp): a guest the host trusts with the co-op rules changes
// them from his own Settings, on a host and a client of one session; `rig: VERDICT mod-settings-guestrules`. Feed gives the
// session and pumps the two peers' chat lines, once per frame tail; Tick is one step, called by the pause arm.
namespace guestrules {
void Feed(coop::net::Session* session);
void Tick();
}

}  // namespace coop::dev::mod_settings_drill::detail
