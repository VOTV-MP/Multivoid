// ui/host_session_settings_state.h -- INTERNAL to ui/host_session_settings*.cpp: the session window's widget handles, layout
// constants and the functions the build half (host_session_settings_build.cpp) shares with the window's logic
// (host_session_settings.cpp). Not part of the window's interface; nothing outside those two files includes it.

#pragma once

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::host_session_settings::detail {

namespace NS = ui::native_screen;
namespace TF = ui::native_text_field;

// A looked-up (UTF-8) text widened for a native text block: `Wide(l10n::T("..."))`.
inline std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// ---- layout ----
// The window is the dialogs' (ui/native_window_frame, 800 wide) and its height follows its content.
inline constexpr int    kWindowW = 800;
inline constexpr float  kFieldW  = 300.f;
inline constexpr float  kStatusH = 64.f;   // the status box's least height: a longer text makes the box and the window taller
// The viewport layer: above the game's menu and its screens, as the picture list's (ui/native_screen_picture_list).
inline constexpr int    kZOrder  = 1000;
// The session name's bound in bytes (what the field counts and what travels): 24 codepoints at the 4-byte worst case, about 96
// in Latin; a name, not a paragraph, drawn in one browser row.
inline constexpr int32_t kNameMaxBytes = 96;

// ---- the state the build writes (game thread only; defined in host_session_settings.cpp) ----
// Set while the window is open, null otherwise. The tree is built when the window opens and goes with it.
extern void* g_backBtn;
extern void* g_hostBtn;
extern void* g_turnOnBtn;    // Turn on, shown while Master server and relay hold the server list back
extern void* g_status;
extern void* g_rules;        // the amber lines under the status text: cheats and changed rules
extern void* g_saveLine;     // the quiet line naming the save
extern void* g_profileLine;  // the quiet line at the bottom about the player's profile, null when it is not due
extern void* g_listedBtn;    // Show in the server browser
extern void* g_listedImage;
extern void* g_limitCombo;   // Player limit
extern void* g_typeCombo;    // Connection type
extern bool  g_direct;       // the game will be a port forwarding one, as the drop-down stands; read before the build
extern std::string g_limit;  // the player limit's token, as the drop-down stands; read before the build
extern std::vector<std::string> g_limitTokens;   // the tokens of the Player limit drop-down's options, in their order
extern TF::Field* g_pwField;
extern TF::Field* g_nameField;

// Every early return from the build past the first TF::Create comes through here, so no path can forget a release: the fields,
// the bind-table rows of the buttons and drop-downs, and the handles.
void ReleaseScreen();

// Binds every button's click and every drop-down's choice to the window's handlers (host_session_settings.cpp), once all are
// built. False when one refused.
bool BindEvents();

// Builds the window's widget tree and returns its root (outer: the game instance), not yet shown; null on a failure, with the
// handles released.
// Defined in host_session_settings_build.cpp.
void* BuildScreen();

}  // namespace ui::host_session_settings::detail
