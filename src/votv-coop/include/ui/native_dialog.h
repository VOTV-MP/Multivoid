// ui/native_dialog.h -- the one dialog kit, in the look of the game's "Attention" window (ui_saveSlots_C's canvas_saveMessage):
// a dim scrim, a framed window with a white title band and left-aligned text, and one to three plain buttons that hang below
// its bottom edge: Back, Aside, Confirm, left to right. Drawn from the game's own materials, font and sounds
// (ue_wrap/slate_brush), shown over the menu or the world through ui/native_surface.

// An owner (the end-of-session notice, the game-build check, the install-problem warning) states the dialog as a Spec and
// opens it; the tree is built when the dialog's turn comes and a viewport exists, so Open is safe at boot and from any
// thread. Texts arrive already in the player's language. One dialog is up at a time; the rest wait in the order they were
// opened. A button's click, and Escape / Enter for the button that key answers (Role), close the dialog FIRST and then run
// the handler; a dialog whose answer is consent turns Enter off (Spec::enterAnswers). A click answers only when its burst of
// presses (each within the double-click time of the last) began at least that time after the dialog appeared, so a click
// aimed at what stood there before answers nothing, in whatever order the presses were handled. A check's click is held to
// the same rule.
// A dialog removed by a level travel (or the menu going) is not answered: `onDropped` runs with Dropped::Taken, and an owner
// whose question is owed opens it again. One the kit could not build or show runs it with Dropped::Failed: never reopen it.
// Game thread for everything except Open and IsOpen.

#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace ui::native_dialog {

// Body is the message's own colour (white); Detail is the quiet grey under it.
enum class Tone { Body, Detail };

// Back sits at the left and answers Escape; Confirm sits at the right and answers Enter; Aside sits between them and answers
// a click only, no key. Back and Confirm are the KEYED buttons: when a dialog has exactly one, it answers Escape and Enter
// alike, whatever stands beside it. The buttons are centred.
enum class Role { Back, Confirm, Aside };

// Why a dialog left unanswered: the game took its surface away (a level travel, the menu going), or the kit could not build or
// show it (logged once, naming the tag).
enum class Dropped { Taken, Failed };

struct Line {
    std::string text;      // UTF-8; wrapped to the window's width
    Tone tone = Tone::Body;
    std::string help;      // UTF-8; when not empty a "(?)" follows the line and hovering it shows this as the widget's tooltip
};

// A tick box between the message and the buttons: the game's own checkbox pictures, then the label, then a "(?)" when `help` is
// set. A click flips it and tells `onToggle` the new state; the dialog keeps no other record of it.
struct Check {
    std::string label;     // UTF-8; wraps when the line is too wide
    std::string help;      // UTF-8; as Line::help
    bool on = false;       // the state it opens with
    bool bar = false;      // drawn after the others, in the framed band at the window's bottom (the game's check row)
    std::function<void(bool)> onToggle;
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
    std::vector<Check> checks;         // between the body and the buttons, in this order
    std::vector<Button> buttons;       // one to three
    bool enterAnswers = true;          // false: Enter answers nothing (a lone keyed button included); Escape still answers
    int width = 800;                   // the window's width in Slate units (the Attention window's); its height follows the content
    std::function<void(Dropped)> onDropped;   // the dialog left unanswered; reopen only on Dropped::Taken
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

// For a drill, game thread: the dialog up now is on the viewport; the widget of its button of this role (a lone keyed button
// stands for Back and for Confirm), the widget of its check at this index in Spec::checks, and the window's fill image (its
// rect is the window's: it takes every click inside it, so a button is pressed only by its half outside), null when none is up.
bool IsShown();
// The tag of the dialog up now ("" for none), and the widget of its button at this index of Spec::buttons, for a dialog
// whose buttons share a role.
std::string ShownTag();
void* ButtonWidgetAt(size_t index);
void* ButtonWidget(Role role);
void* CheckWidget(size_t index);
void* WindowWidget();
// For a drill, game thread: whether the check at this index of the dialog up now is ticked; false when there is none.
bool CheckOn(size_t index);

// For a drill, game thread: the texts of the body lines of the dialog up now, in order; empty when none is up.
std::vector<std::string> BodyTexts();

// For a drill, game thread: whether a click would answer now (the dialog is up, the window since its appearance has passed, and
// the last press is older than the double-click time, so the next one begins a burst of its own); and how many clicks on a
// button or a check the rule has ignored, over every dialog since the process began.
bool TakesClicks();
uint32_t ClicksIgnored();

}  // namespace ui::native_dialog
