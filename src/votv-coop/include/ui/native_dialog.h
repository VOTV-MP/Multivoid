// ui/native_dialog.h -- the one dialog kit, in the shape of the game's own message box (ui_mess_C): a full-screen dim scrim, a
// framed window with a yellow title band and centred text, and one or two chrome buttons that straddle the window's bottom edge,
// the Back button at the left and the Confirm button at the right. Drawn from the game's own materials and sounds
// (ue_wrap/slate_brush), shown over the menu or over the world through ui/native_surface.
//
// An owner (the end-of-session notice, the game-build check, the install-problem warning) states the dialog as a Spec and
// opens it; the kit builds the widget tree when the dialog's turn comes and a viewport exists, so Open is safe at boot and from
// any thread. Texts arrive already in the player's language. One dialog is up at a time; the rest wait in the order they were
// opened. A button's click, and Escape / Enter for the button of that role, close the dialog FIRST and then run the handler.
// A dialog removed by a level travel (or by the menu going) is not answered: its `onDropped` runs instead, so an owner whose
// question is still owed opens it again.
//
// Game thread for everything except Open and IsOpen.

#pragma once

#include <functional>
#include <string>
#include <vector>

namespace ui::native_dialog {

// Body is the message's own colour (white); Detail is the quiet grey under it.
enum class Tone { Body, Detail };

// Back sits at the left and answers Escape; Confirm sits at the right and answers Enter. A lone button is centred and answers both.
enum class Role { Back, Confirm };

struct Line {
    std::string text;      // UTF-8; wrapped to the window's width
    Tone tone = Tone::Body;
};

struct Button {
    std::string label;     // UTF-8; the button widens to fit it, never wraps
    Role role = Role::Confirm;
    std::function<void()> onClick;
};

struct Spec {
    std::string tag;                   // names the dialog: opening a second one with the same tag replaces the first; may be empty
    std::string title;
    std::vector<Line> body;
    std::vector<Button> buttons;       // one or two
    int width = 512;                   // the window's width in Slate units
    std::function<void()> onDropped;   // the dialog was taken away unanswered
};

// Queues the dialog (any thread; from another thread than the game's it is posted). It shows when no other dialog is up and a
// viewport exists.
void Open(Spec spec);

// A dialog is up or waiting (any thread, a cheap load); one with this tag is (game thread).
bool IsOpen();
bool IsOpen(const std::string& tag);

// Takes the dialog away without running any handler: the one up now, or the one with this tag (up or waiting). Game thread.
void Close();
void Close(const std::string& tag);

// For a drill, game thread: the dialog up now is on the viewport; and the widget of its button of this role (a lone button
// answers both roles), null when none is up.
bool IsShown();
void* ButtonWidget(Role role);

}  // namespace ui::native_dialog
