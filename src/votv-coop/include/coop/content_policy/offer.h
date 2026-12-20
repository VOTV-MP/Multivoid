// coop/content_policy/offer.h -- what the host offers this client, and the one window that asks about it.
//
// A kind's provider reports {count, bytes} of what the host offers and this client does not hold; nothing new crosses
// the wire (pictures' provider sums the PictureId rows the host already sends). The window is ONE per session, armed
// by events and never polled: the world-ready announce, the join cover lifting, and a provider's first offer. It opens
// when the last of the three has happened, the policy is `ask`, and a kind is offered that this host has no answer for;
// a kind that first shows up while it is open is merged into it, and one that shows up after the session's answer is a
// passive HUD line, never a second window. The consent is per kind for this host and session: rows that arrive after
// the click ride the same answer. Minecraft's server resource pack is the precedent for the prompt after joining.
//
// THREAD: the game thread (the dialog's click too: SubmitAnswer posts the answer to the next game-thread task), except
// MoreOffered (an atomic read by the HUD).

#pragma once

#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_memory.h"

#include <cstdint>
#include <string>

namespace coop::content_policy::offer {

struct Tally {
    uint32_t count = 0;
    uint64_t bytes = 0;
};
using TallyFn = Tally (*)();

// One offered kind as the window shows it, its numbers read when the window is armed or merged.
struct Entry {
    Kind  kind = Kind::Pictures;
    Tally tally;
};

// A byte count as the window and the HUD line show it: "640 KB", "8.4 MB". Pure.
std::string BytesText(uint64_t bytes);

// One provider per kind, at boot. Its tally is read at the moment the window is armed or merged, never on a paint.
void RegisterProvider(Kind kind, TallyFn tally);

// A provider's first offer for this host: a row of its kind has reached this client.
void NoteOffered(Kind kind);

// The other two arming events, and the session's end (everything latched is dropped, an open window closed).
void OnWorldReady();
void OnJoined();
void OnDisconnect();

// The settings menu's "Custom content from this server...": the window again, for every offered kind. False when there
// is nothing to show it for: not a client under `ask`, or no kind offered yet.
bool Reopen();

// The player asked to be asked again (the settings' Forget, or `ask` chosen while connected): the kinds offered that this host
// has no answer for open the window, even when one was armed or answered before. Game thread.
void Recheck();

// The window's click, from the dialog: `choices` is Yes or No for each kind the window offered and Unasked for
// the rest, `token` the arming token of the window it was made in (the one Arm was given). The answer is applied on the game
// thread, and discarded when a different host is connected by then or a newer window was armed since.
void SubmitAnswer(uint64_t token, const std::string& hostKey, const std::string& nick,
                  const server_memory::Answer (&choices)[kKindCount], bool remember);

// True while a kind was offered after the session's answer: the passive HUD line. Any thread.
bool MoreOffered();

bool RunSelftest();

}  // namespace coop::content_policy::offer
