// ui/moderation_window.h -- the one question asked before a ban or a mute: the player's name, a reason of one line, the
// question's own choice (for a ban whether their address is refused too, for a mute how long it lasts), then Back or the
// verb. It is a modal over the menu in the dialogs' frame. The verb submits the command line a typed one would (Ban:
// `ban <who> [reason]` with the address, else `banid <who> [reason]`; Mute: `mute <who> <10m|1h|1d|forever> [reason]`), so
// the host's own check decides and its answer goes to the target's `answer`, else to whoever listens to command replies.
// Escape in the box leaves it, then Back; Enter answers nothing. A level travel or the menu going takes the window with its
// surface; the owner closes it with its page and at the session's end. A click in the window is ignored unless its press
// began at least the system's double-click time after the window showed, so a double click on what opened it answers
// nothing. Game thread.

#pragma once

#include "coop/commands/command_sync.h"   // AnswerSink
#include "coop/moderation/moderation.h"

#include <cstdint>
#include <string>

namespace ui::moderation_window {

enum class Kind : uint8_t { Ban, Mute };

struct Target {
    Kind        kind = Kind::Ban;
    std::string who;    // the command's word for the player: their proved id, or "#<n>" for a viewer who knows no ids
    std::string nick;   // UTF-8; empty asks about "this player"
    // Ban alone. None: the address check is off and cannot be ticked, and the window says why.
    coop::moderation::AddressState address = coop::moderation::AddressState::None;
    // Handed to command_sync::Submit with the line: a page that says the outcome in its own words.
    coop::command_sync::AnswerSink answer = nullptr;
};

// Builds the window and shows it over the menu. A no-op while it is open.
void Open(const Target& target);
// Takes it down, `why` named in the log. A no-op while it is closed.
void Close(const char* why);

// [dev] What the Players page drill reads of the open window and drives (coop/dev/pause_players_drill.h). Game thread.
struct DevParts {
    Kind         kind = Kind::Ban;
    void*        backButton = nullptr;
    void*        confirmButton = nullptr;   // Ban or Mute, at the window's right
    void*        reasonBox = nullptr;       // the field's outermost widget, to press
    bool         reasonFocused = false;
    std::string  reason;                    // what the field holds, UTF-8
    bool         addressLive = false;       // the address check takes a click; false for a mute
    std::wstring addressLine;               // the unknown-address line as it reads, empty when the window has none
    void*        spanButton = nullptr;      // the mute's "For how long" value button, null for a ban
    std::wstring spanText;                  // what that button shows
    bool         takesClicks = false;       // a click whose press begins now would answer
    uint32_t     shownMs = 0;               // GetTickCount() right after the window showed
};
bool DevRead(DevParts& out);        // false while the window is closed
unsigned DevIgnoredClicks();        // clicks ignored as too soon after a window appeared, since the process began
void DevDropReason(bool drop);      // the drill's red: the typed reason stays out of the line

}  // namespace ui::moderation_window
