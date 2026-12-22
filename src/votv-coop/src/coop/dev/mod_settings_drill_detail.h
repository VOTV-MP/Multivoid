// coop/dev/mod_settings_drill_detail.h -- what the mod-settings drill's files share. A private header of
// coop/dev/mod_settings_drill*.cpp (src tree, not include/).

#pragma once

#include "coop/config/config_registry.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::mod_settings_drill::detail {

inline constexpr const char* kTag = "mod-settings-drill";

// A widget's rect on screen, a real one (a pixel each way); false when it cannot be read.
inline bool Rect(void* w, ue_wrap::FVector2D& tl, ue_wrap::FVector2D& sz) {
    return w && ue_wrap::umg::WidgetScreenRect(w, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f;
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
// own setBind let through on our rows, or the hold's release on Escape taken away, for the binds arm, or the boot's return before the
// menu is installed, or the thanks roll left shown under its row, for the menuline arm, or the state function kept off, for the
// server arm, or two rows of the expected order swapped, for the headers arm.
enum class RedArm { Off, Back, Binds, Escape, MenuLine, Thanks, Server, Headers };
RedArm RedNow();

// The nameplates arm: the drill that opens Settings at the main menu and judges the Nameplates section's gate (the Custom rows are
// closed under every style but Custom and show that style's values), the Copy to Custom staging, Back, and the preview's tree. Once
// per frame tail while the arm is on. Game thread.
namespace nameplates {
void OnFrameTail();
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
// scrolls the game's last sections and the mod's together into view, and judges each header: its text starts with the prefix the
// catalogue gives the first one, it reads as the section was built, and it is not cut; first it proves the cut check on a header
// given a text no view holds. `pictures`: the pictures arm, which opens Settings the same way, photographs each section a page at a
// time and judges nothing. Once per frame tail while either arm is on. Game thread.
namespace headers {
void OnFrameTail(bool pictures);
}

// The menuline arm: the drill that judges the main menu with multiplayer_menu_off on -- our line absent, the host bar on Start
// game, the server browser opening -- and the line following the row. Once per frame tail while the arm is on. Game thread.
namespace menuline {
void OnFrameTail();
}

// The pause arm: the drill that opens the pause menu in a gameplay world, presses its Settings button, and says whether the screen
// that is shown took the sections. Once per frame tail while the arm is on. Game thread.
namespace pause {
// `server`: the arm hands over to server::Tick once the sections stand in the screen it opened, instead of ending on the pause verdict.
void OnFrameTail(bool server);
// A session milestone (rig_ready.h): the server arm sends its Escape only after `hosting` (the host) or `joined` (a client).
void OnMilestone(const char* milestone);
// The player's Escape event, which opens the pause menu; false when the local player has no such event.
bool SendEscape();
}

// The server arm: judges the host's rows (Multiplayer: Hosting, Multiplayer: Co-op rules and Voice range) in the pause menu's
// Settings at the host and at the client of one run, and says `rig: VERDICT mod-settings-server`. Feed gives it the process's session, once per frame tail; Tick is one step, called by the pause arm
// once the sections stand. Game thread.
namespace server {
void Feed(coop::net::Session* session);
void Tick();
}

}  // namespace coop::dev::mod_settings_drill::detail
