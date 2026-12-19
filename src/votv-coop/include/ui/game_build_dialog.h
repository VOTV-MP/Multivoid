// ui/game_build_dialog.h -- the popup that names the game build when it is not the one this Multivoid was
// made for (a native dialog, ui/native_dialog, with two answers).
//
// Warn, never forbid: the mod keeps running whatever the answer. "Continue anyway" remembers this build
// (coop::game_build::Acknowledge), so the popup is asked once per game build, not per launch; "Check for an
// update" opens the Multivoid releases page and leaves the popup up. The text is composed when it is opened,
// in the player's language: the boot thread arms the popup before the catalogue is loaded, and the dialog
// shows as soon as a viewport exists. [dev] game_build_dialog_continue answers Continue instead of showing it.
//
// Threading: Arm() from the boot thread; Init() once the catalogue is built (any thread).

#pragma once

namespace ui::game_build_dialog {

// Ask the player when coop::game_build says an answer is owed for the running build. Boot thread, once.
void Arm();

// The interface language is loaded: from here the armed popup may be composed and opened. Any thread, once.
void Init();

// Every variant of the text formats in the l10n grammar, so a variant no run draws (the older build's, while no
// older build is known) is still checked. Un-gated at boot; logs; true when every check passed.
bool RunSelftest();

}  // namespace ui::game_build_dialog
