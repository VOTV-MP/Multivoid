// ui/host_session_settings_state.h -- INTERNAL to ui/host_session_settings*.cpp: the second hosting
// window's widget handles, layout constants and the two functions the build half
// (host_session_settings_build.cpp) shares with the window's logic (host_session_settings.cpp).
// Not part of the window's interface; nothing outside those two files includes it.

#pragma once

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ui/host_session_choices.h"
#include "ui/native_screen.h"
#include "ui/native_screen_page.h"
#include "ui/native_text_field.h"

#include <cstdint>
#include <string>

namespace ui::host_session_settings::detail {

namespace HC = ui::host_session_choices;
namespace NS = ui::native_screen;
namespace TF = ui::native_text_field;

// A looked-up (UTF-8) text widened for a native text block: `Wide(l10n::T("..."))`.
inline std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// ---- layout ----
// The same width as step one, so the next page reads as the next page; shorter, less to decide.
inline constexpr float kWindowW  = 980.f;
// One height across both lock states (a window that resizes as you click inside it is worse than
// one with slack): sized for the locked state, the tallest cell; the fit probe logs an error the
// moment a cell overflows.
inline constexpr float kWindowH  = 690.f;
inline constexpr float kBorderPx = 2.f;
inline constexpr float kPadPx    = 6.f;
inline constexpr float kFieldW   = 420.f;
// The server name's bound in bytes (what the field counts and what travels): 24 codepoints at the
// 4-byte worst case, about 96 in Latin; a name, not a paragraph, drawn in one browser row.
inline constexpr int32_t kNameMaxBytes = 96;

inline const ue_wrap::FLinearColor kPanel  = NS::Panel();
inline const ue_wrap::FLinearColor kRowBg  = NS::RowBg();
inline const ue_wrap::FLinearColor kRowSel = NS::RowSel();
inline const ue_wrap::FLinearColor kText   = NS::Text();
inline const ue_wrap::FLinearColor kAccent = NS::Accent();
inline const ue_wrap::FLinearColor kHover  = NS::Hover();
inline const ue_wrap::FLinearColor kDim    = NS::Dim();
inline const ue_wrap::FLinearColor kBad    = NS::Bad();
inline const ue_wrap::FLinearColor kAmber  = NS::Amber();   // the DIRECT/LAN caveat on the hint line

// ---- the two answers to the one question ----
// Each line says what the choice costs. Typed as the selector's own `Answer`, not a look-alike.
inline constexpr HC::Answer kWho[2] = {
    {L10N_MARK("Anyone can join"),
     L10N_MARK("Your session is open to everyone who finds it.")},
    {L10N_MARK("Password required"),
     L10N_MARK("Only players you give the password to.")},
};

// ---- the second question: can anyone find it ----
// The same control as the ~ menu's "Show in server browser", decided at creation, before the
// announce goes out, with the same positive polarity. Rows, not a checkbox: they must state the
// truth on AUTOMATIC (always listed; the master is the only rendezvous) and be movable on DIRECT.
inline constexpr HC::Answer kVis[2] = {
    {L10N_MARK("Show in server browser"),
     L10N_MARK("Anyone can find your game in the list.")},
    {L10N_MARK("Hidden"),
     L10N_MARK("Only friends you give your address to.")},
};

// ---- the state the build writes (game thread only; defined in host_session_settings.cpp) ----
extern void* g_root;
extern void* g_box;
extern void* g_scrim;
extern void* g_backBtn;
extern void* g_hostBtn;
extern void* g_status;
extern void* g_pwBlock;
extern void* g_pwHint;
extern void* g_visHint;
extern void* g_recapWorld;
extern void* g_recapConn;
extern void* g_recapMaster;
extern HC::Selector g_who;
extern HC::Selector g_vis;
extern TF::Field* g_pwField;
extern TF::Field* g_nameField;
// The window's page in the menu's switcher: the latch, the page it came from, a held hide.
extern NS::PageOwner g_page;
extern int     g_buildAttempts;
extern bool    g_toldTheUser;

// Every early return from the build past the first TF::Create comes through here, so no path can
// forget a release: the fields, and the bind-table rows of the two buttons and the selectors' rows.
void ReleaseScreen();

// Binds Back's and Host's clicks and every selector row's click, hover and unhover to the window's handlers
// (host_session_settings.cpp), once both selectors and both buttons are built. False when one refused.
bool BindEvents();

// Builds the window's widget tree into the menu's switcher; false means retry on a later tick.
// Defined in host_session_settings_build.cpp.
bool BuildScreen(void* switcher);

}  // namespace ui::host_session_settings::detail
