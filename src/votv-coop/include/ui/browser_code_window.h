// ui/browser_code_window.h -- the Join by code window's own parts: what its label and boxes say for the selected server list and
// for what holds a join by code back, what its confirm does with the two typed texts, and how the view is written onto the
// widgets the window was built from. The window itself, built and shown with the two other input windows, is
// ui/browser_input_screens.
//
// A game code is a capability, so nothing here logs one, stores one or keeps one: the typed text is classified, handed to the
// session door and let go.

#pragma once

#include "l10n/mark.h"
#include "ui/settings_door.h"

#include <string>

namespace ui::browser_code_window {

// The two names the code box's label takes, marked for the template and looked up where drawn. The custom list has no name of its
// own to show.
inline constexpr const char* kLabelPublic = L10N_MARK("Game code (public list)");
inline constexpr const char* kLabelCustom = L10N_MARK("Game code (custom list)");

// What the window says in place of its boxes while Online services are off: the Public list is the server list a code is asked of.
// The window then offers Join by IP, Open Settings and no code box; the text names where the switch is, and the button goes there.
inline constexpr const char* kLabelServicesOff = L10N_MARK(
    "Joining by code uses the server list, and Online services are off. Turn them on in Settings > Multiplayer: Connection, or join by IP.");

// What the window shows for the selected list and for what holds a join by code back (lobby_code::CodeJoinRefusalReason): the
// label's msgid, and whether the boxes and the confirm are there. Without the boxes the window offers Join by IP instead.
struct View {
    std::string label;      // the msgid to look up
    bool        boxes = true;
};
// The view when Online services hold the join back (`servicesOff`) or not, for the selected list's index (master_slots'). Pure.
View ViewFor(bool servicesOff, int selectedSlot);
// The view right now: lobby_code's refusal and the selected list.
View CurrentView();

// The widgets the view is written onto, as the window built them: a null one is skipped. `box1` and `box2` are the typed-text
// boxes themselves (native_text_field::Box), which collapse with their labels.
struct Widgets {
    void* label    = nullptr;
    void* box1     = nullptr;
    void* label2   = nullptr;
    void* box2     = nullptr;
    void* okBtn    = nullptr;   // the footer's Join
    void* altBtn   = nullptr;   // Join by IP
    void* settingsBtn = nullptr;   // Open Settings
};
// Writes CurrentView() onto the widgets, at every showing and again when a confirm finds Online services gone off under the open
// window: the label, the boxes shown or collapsed, the Join enabled and shown only with the boxes, and Join by IP and Open
// Settings shown only without them. A hidden button goes with the room it takes, so the row keeps to the window's width. Game
// thread.
void ApplyView(const Widgets& w);

// What a confirm did: `joined` when the session door took the join (the window hides and keeps the code until it ends), else
// `says`, the English text the window shows under the boxes (empty when the refusal is on screen already as the connect-failed
// notice). `servicesOff` is set when Online services went off under the open window: nothing was sent or shown, and the caller
// puts the window's services-off view up (CurrentView). Neither the code nor any piece of it is in either.
struct Verdict {
    bool        joined = false;
    std::string says;
    bool        servicesOff = false;
};
// Asks the refusal again first (the switch can flip while the window is open), then classifies `typedCode`, checks the selected
// server list can be sent one, and calls session_manager::JoinByCode with it and the typed `password` (empty when the host has
// none). Game thread.
Verdict Confirm(const std::string& typedCode, const std::string& typedPassword);

// The window's Open Settings button: the game's Settings at the Online services row, and the Back that follows calls `back`, which
// opens this window again, and it then decides its view anew. Game thread.
void OpenSettings(ui::settings_door::BackFn back);

// Whether `text` has the shape of a game code: what lobby_code::NormaliseForSend takes (8 characters of the codes' alphabet, a dash
// allowed at the fifth place), so never a text with a dot or a colon. The Join by IP window refuses such a text rather than guess
// which window it was meant for. Pure; never logs.
bool LooksLikeCode(const std::string& text);

// The pure parts' own check: the label per list, a refusal taking the boxes' place, and the shape of a code against the shapes of
// addresses. Logs; true when every check passed. Latched.
bool RunSelftest();

}  // namespace ui::browser_code_window
