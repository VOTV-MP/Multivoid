// ui/pause_players/pause_players.h -- the Players page of the pause menu: a list of the session's players in the game's own save-slot shape,
// opened from a Players button in the pause menu's column.
//
// Four events drive it: the pause menu opening (a script-gate watch of ui_menu_C::enterPause), its closing (a watch of
// ui_menu_C::resume), a press of the Players button or of Back, and the session's end. One callback runs every frame: the post
// of a watch on the pause ticker's tick (ticker_paused_C::ReceiveTick), which carries the game's own Help & Info blink over to
// the Players label and returns at once on a frame where that colour did not change. The page is a child of the menu's switcher,
// built at the first press per menu instance and shown by writing the switcher's index; a level travel makes a new menu, and
// every entry point (the watches, the presses, the observers, the pause tick, the session end) first checks that the menu and
// the page root are still the ones it built in, dropping the widget side when they are not. The page's widgets are the root's
// descendants, so a live root means live widgets. The rows and the pick live in ui/pause_players/pause_players_model, which
// the roster, voice and skin observers keep current while the page is shown.
//
// Game thread only.

#pragma once

#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::pause_players {

namespace dev { struct VolumeView; struct HighlightView; }   // pause_players_dev.h

// Registers the watches (retried at the session milestones until the script gate takes them), the always-on observers and the
// session-end surface. Boot, once; idempotent.
void Install();

// The pause menu's own tick, registered by Install on coop::multiplayer_menu::pauseFrame: steps the picture bake while the page is shown and a picture is pending.
// Otherwise a pointer compare and a return. Game thread.
void OnPauseFrame(void* menu);

// The session ended: the button collapses, an open page closes and hands the switcher back, the model clears.
void OnSessionEnd();

// The host's join code, as the status line shows it. The page stores one value and applies it at each build and open; a
// session end clears it. Nothing in this package calls SetJoinCode: the join-code lane's client does. No character of a code
// is ever logged: the page logs state names only.
enum class CodeState : uint8_t { Empty, Getting, ServicesOff, Unreachable, Unsupported, Code };
struct JoinCodeView {
    CodeState   state = CodeState::Empty;
    std::string code;                  // the code's characters, for state Code
    bool        untilGameEnds = false; // the code works until this game ends (online services are off)
    void      (*renew)() = nullptr;    // New code is offered only when this is set
};
void SetJoinCode(const JoinCodeView& view);

namespace detail {

// ui/pause_players/pause_players_button.cpp: the Players button in the pause menu's column and the highlight it wears.
bool EnsureButton(void* menu, ue_wrap::widget_click::Handler onPressed);   // injected once per menu, press bound
void ShowButton(bool on);
bool ButtonShown();                  // shown now
void DropButton();                   // the menu died: the widget side is forgotten
void* ButtonNow();                   // [dev] the injected button, null before the first enterPause in a session
void FollowHelpBlink(void* menu);    // the pause ticker's tick has run: the label takes Help & Info's colour if it moved
void HighlightRead(void* menu, dev::HighlightView& out);   // [dev] the four colours as the widgets hold them

// The page, validated: false when it is not built or its menu died (the widget side is then dropped first).
bool PageLive();
// The page, validated, and shown.
bool PageShown();

// What the page's build is given by the edges: the handlers each widget family reports to.
struct PageHandlers {
    ue_wrap::widget_click::Handler back = nullptr;
    ue_wrap::widget_click::Handler cardClicked = nullptr;
    ue_wrap::widget_click::Handler cardHovered = nullptr;
    ue_wrap::widget_click::Handler cardUnhovered = nullptr;
    ue_wrap::widget_click::Handler scrolled = nullptr;
};

// The widgets of a built page, per menu instance.
struct Page {
    void* root = nullptr;           // the UUserWidget the switcher takes
    void* column = nullptr;         // the list panel's vertical box, under the list
    void* backButton = nullptr;
    void* details = nullptr;        // the details column's box, collapsed until a pick
    void* detailsColumn = nullptr;  // its vertical box
};

// ui/pause_players/pause_players_page.cpp: resolves the donors from the menu's switcher children, builds the page's widget tree and binds its
// events. False, with an [ERROR] naming what is missing, when a donor is absent, a widget did not spawn or a bind was refused;
// the page is then not built and the press does nothing. Not attached to the switcher: the caller does that and reads the
// page's index.
bool BuildPage(void* menu, void* switcher, const PageHandlers& handlers, Page& out);

// The page's widgets died with their menu: forgets the pool, the donors and the events.
void ForgetPage(const Page& page);

// ui/pause_players/pause_players_band.cpp: the action buttons under the list, the Ban and crematorium arms, the reply line.
bool BuildBand(void* column, void* donorBtn);
bool BuildReplyLine(void* column);
void BandRefresh();           // re-evaluates every button from the pick, the viewer's bits and the role
bool BandAnyShown();          // some button is on screen now
void BandClearArms();         // a Ban or crematorium arm is dropped (another press, or the pick changed)
void BandClose();             // the close work: arms off, the reply line empty
void ForgetBand();
void* BandButtonOf(int which);        // [dev] 0 tp, 1 tphere, 2 restore, 3 cremate, 4 kick, 5 ban
std::wstring BandLabelNow(int which);  // [dev] a band button's label as the widget holds it (the numbers of BandButtonOf)
void ReplyOpen();             // registers the reply observer (per open)
void ReplyClose();

// ui/pause_players/pause_players_status.cpp: the count line, the listed toggle, the join code line.
bool BuildStatus(void* column, void* donorBtn);
void StatusRefresh();
void StatusClose();           // the close work: the Copy label is restored
void StatusSessionEnd();      // the stored code clears and the mask returns
void ForgetStatus();
void* ListedButtonNow();              // [dev]
void* CopyButtonNow();                // [dev]
void* VolumeSliderNow();             // [dev]
void* MuteButtonNow();                // [dev]
unsigned VolumeWritesNow();           // [dev] every volume write the page made
bool SliderValueNow(float& out);      // [dev] the slider's own value
void VolumeStateNow(dev::VolumeView& out);   // [dev] the volume row's widgets and the pick's answer
int JoinCodeStateNow();               // [dev] the stored code state, a CodeState
std::wstring CountTextNow();          // [dev] the count line as the widget holds it

// ui/pause_players/pause_players_details.cpp: the details column's content, the voice volume and mute.
bool BuildDetails(void* menu, void* detailsBox, void* detailsColumn);
void DetailsRefresh();        // follows the pick: collapsed with none
void ForgetDetails();

}  // namespace detail
}  // namespace ui::pause_players
