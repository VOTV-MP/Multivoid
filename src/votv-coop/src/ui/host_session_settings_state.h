// ui/host_session_settings_state.h -- INTERNAL to ui/host_session_settings*.cpp: the session window's widget handles, layout
// constants and the two functions the build half (host_session_settings_build.cpp) shares with the window's logic
// (host_session_settings.cpp). Not part of the window's interface; nothing outside those two files includes it.

#pragma once

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/gc_pin.h"

#include <cstdint>
#include <string>

namespace ui::host_session_settings::detail {

namespace NS = ui::native_screen;
namespace TF = ui::native_text_field;

// A looked-up (UTF-8) text widened for a native text block: `Wide(l10n::T("..."))`.
inline std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// ---- layout ----
// The input windows' width (browser_input_screens), the footer standard. Tall enough for the section's five rows, the status box
// and the footer; the fit probe logs an error the moment a cell overflows.
inline constexpr float kWindowW  = 620.f;
inline constexpr float kWindowH  = 470.f;
inline constexpr float kFieldW   = 300.f;
inline constexpr float kStatusH  = 64.f;
// The viewport layer: above the game's menu and its screens, as the picture list's (ui/native_screen_picture_list).
inline constexpr int   kZOrder   = 1000;
// The session name's bound in bytes (what the field counts and what travels): 24 codepoints at the 4-byte worst case, about 96
// in Latin; a name, not a paragraph, drawn in one browser row.
inline constexpr int32_t kNameMaxBytes = 96;

// ---- the state the build writes (game thread only; defined in host_session_settings.cpp) ----
extern void* g_root;
extern void* g_box;
extern void* g_scrim;
extern void* g_backBtn;
extern void* g_hostBtn;
extern void* g_status;
extern void* g_whoBtn;       // Who may join: Anyone / Password
extern void* g_hostingBtn;   // Hosted with: Automatic / Open port
extern void* g_listedBtn;    // Show in the server browser
extern void* g_listedImage;
extern TF::Field* g_pwField;
extern TF::Field* g_nameField;
// The window is an overlay on the game's viewport, above whatever page the switcher is on; the switcher is never written. The
// pin keeps the root alive (the viewport holds only its Slate tree), `g_rootIdx` is its slot for the liveness read, and
// `g_shown` is whether it is up, over the page `g_openPage`.
extern ue_wrap::GcPin g_rootPin;
extern int32_t g_rootIdx;
extern bool    g_shown;
extern int32_t g_openPage;
extern int     g_buildAttempts;
extern bool    g_toldTheUser;

// Every early return from the build past the first TF::Create comes through here, so no path can forget a release: the fields,
// the bind-table rows of the buttons, and the root's pin and place on the viewport.
void ReleaseScreen();

// Binds every button's click to the window's handler (host_session_settings.cpp), once all are built. False when one refused.
bool BindEvents();

// Builds the window's widget tree into the menu's switcher; false means retry on a later tick.
// Defined in host_session_settings_build.cpp.
bool BuildScreen(void* switcher);

}  // namespace ui::host_session_settings::detail
