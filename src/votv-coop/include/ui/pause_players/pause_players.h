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
// the roster, voice and skin observers keep current while the page is shown. A host's page holds tabs: Playing, and Seen
// before and Banned (ui/pause_players/pause_players_records), kept current by the two stores' observers. Game thread only.

#pragma once

#include "coop/subscription/subscriber_list.h"
#include "ui/pause_players/pause_players_code.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::moderation_window { struct Target; }   // ui/moderation_window.h

namespace ui::pause_players {

namespace dev { struct VolumeView; struct HighlightView; struct BuildRowView; }   // pause_players_dev.h

// Registers the watches (retried at the session milestones until the script gate takes them), the always-on observers and the
// session-end surface. Boot, once; idempotent.
void Install();

// The pause menu's own tick, registered by Install on coop::multiplayer_menu::pauseFrame: while the page is shown it
// compares the permission model's count and steps the picture bake while a picture is pending. Otherwise a pointer
// compare and a return. Game thread.
void OnPauseFrame(void* menu);

// The pause menu has opened (enterPause) and closed (resume): each subscriber is called with the ui_menu_C instance
// (compared, never owned) from the script gate's post of that function, after the Players page's own work there, in the
// order added. Game thread. Add site: ui::skins_screen::Install (harness boot, after Install).
inline coop::subscription::SubscriberList<void*> pauseEntered{"pause menu entered"};
inline coop::subscription::SubscriberList<void*> pauseResumed{"pause menu resumed"};

// The session ended: the button collapses, an open page closes and hands the switcher back, the model clears.
void OnSessionEnd();

// The mod's language changed (coop/language): the Players button is relabelled, and the page, built in the words of its day, is
// closed if it shows and let go, to be built at the next press.
void OnLanguageChanged();

// The host's join code and open port, as the status lines show them (the types: ui/pause_players/pause_players_code.h). The page
// stores one value and applies it at each build and open; a session end clears it. Install hands every change of coop::host_code here, and the
// Players-page drill injects its own.
void SetJoinCode(const JoinCodeView& view);

namespace detail {

// ui/pause_players/pause_players_button.cpp: the Players button in the pause menu's column and the highlight it wears.
bool EnsureButton(void* menu, ue_wrap::widget_click::Handler onPressed);   // injected once per menu, press bound
void ShowButton(bool on);
bool ButtonShown();                  // shown now
void DropButton();                   // the menu died: the widget side is forgotten
void RelabelButton();                // the mod's language changed: the standing button says its word anew
void* ButtonNow();                   // [dev] the injected button, null before the first enterPause in a session
void FollowHelpBlink(void* menu);    // the pause ticker's tick has run: the label takes Help & Info's colour if it moved
void HighlightRead(void* menu, dev::HighlightView& out);   // [dev] the four colours as the widgets hold them

// ui/pause_players/pause_players_arm.cpp: a button that asks to be pressed twice is armed by its first press, and at most one
// is. `drop` takes the arm off its button; another press, another player or the close drops it.
void HoldArm(void (*drop)());
void DropArm();

// ui/pause_players/pause_players_band.cpp: the action buttons under the list, the crematorium's arm, the reply line, and
// the page's ban and unban with their answers.
bool BuildBand(void* column, void* donorBtn, bool host);   // the host's has the buttons for everyone under it
bool BuildReplyLine(void* column);
// The ban's question (ui/moderation_window) for `target`. A host's answer is said on the reply line in words that name its nick.
void AskBan(ui::moderation_window::Target target);
// The command's word for the player in `slot` numbered `playerNo`: for a host their proved id, else (and for a guest, who
// knows no ids) "#<n>". Either names one player, however many share a nick.
std::string CommandWordOf(int slot, unsigned short playerNo);
// The host unbans `id`; the reply line says so, naming `nick`, or reads the command's own line.
void SubmitUnban(const std::string& id, const std::string& nick);
void BandRefresh();           // re-evaluates every button from the pick, the viewer's bits and the role
void BandFollow();            // each frame of the shown page: a changed list of owed lightning refreshes the band
void BandClose();             // the close work: the arm off, the reply line empty
void ShowReply(const std::wstring& text);   // the reply line reads `text`
std::wstring ReplyNow();      // [dev] the reply line as the widget holds it
void ForgetBand();
void* BandButtonOf(int which);        // [dev] 0 tp, 1 tphere, 2 restore, 3 cremate, 4 kick, 5 ban, 6 stuck, 7 lightning, 8 owed lightning
std::wstring BandLabelNow(int which);  // [dev] a band button's label as the widget holds it (the numbers of BandButtonOf)
void ReplyOpen();             // registers the reply observer (per open)
void ReplyClose();

// ui/pause_players/pause_players_status.cpp: the count line, the listed toggle, a guest's files line, the join code line, the
// password line, the port line.
bool BuildStatus(void* column, void* donorBtn, bool host);
void ShowMissingFiles(uint32_t files);   // the files line says `files`; collapsed at 0 and on a host's page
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
std::wstring DescNow();               // [dev] the details column's text as the widget holds it
std::wstring OwnRightsNow();          // [dev] the guest's own row as the widget holds it
std::wstring SkinNow();               // [dev] the Skin row's value as the widget holds it
bool NotHereNow();                    // [dev] the line under it about a skin that is not here stands
bool BuildRowNow(dev::BuildRowView& out);   // [dev] the picked player's build row and its meaning, as drawn
int JoinCodeStateNow();               // [dev] the stored code state, a CodeState
bool JoinCodeIsNow(const std::string& code);   // [dev] the page holds this code as its Code state
uint16_t OpenPortNow();               // [dev] the stored open port, 0 with none
std::wstring PortTextNow();           // [dev] the port line's value as the widget holds it, empty while the line is not shown
void* PortCopyButtonNow();            // [dev]
void* PasswordChangeButtonNow();      // [dev]
void* PasswordShowButtonNow();        // [dev]
std::wstring PasswordTextNow();       // [dev] the password line's value as the widget holds it, empty while it is not shown
std::wstring FilesTextNow();          // [dev] a guest's files line as the widget holds it, empty while it is collapsed
std::wstring CountTextNow();          // [dev] the count line as the widget holds it

// ui/pause_players/pause_players_details.cpp: the details column's content, the voice volume and mute.
bool BuildDetails(void* menu, void* detailsBox, void* detailsColumn, void* donorBtn);
void DetailsRefresh();        // follows the pick: collapsed with none
void ForgetDetails();

}  // namespace detail
}  // namespace ui::pause_players
