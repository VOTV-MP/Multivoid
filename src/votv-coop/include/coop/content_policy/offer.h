// coop/content_policy/offer.h -- what the host offers this client, and the one window that asks about it.
//
// A kind's provider reports {count, bytes} of what the host offers and this client does not hold; nothing new crosses
// the wire (pictures' provider sums the PictureId rows the host already sends). The window is ONE per session, armed
// by events and never polled: the world-ready announce, the join cover lifting, and a provider's first offer. It opens
// when the last of the three has happened, the policy is `ask`, and a kind is offered that this host has no answer for;
// a kind that first shows up while it is open is merged into it, and one that shows up after the session's answer is one
// row of the game's hint feed, never a second window. The consent is per kind for this host and session: rows that arrive after
// the click ride the same answer. Minecraft's server resource pack is the precedent for the prompt after joining.
//
// THREAD: the game thread (the dialog's click too: SubmitAnswer posts the answer to the next game-thread task).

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

// One offered kind as the window shows it, its numbers and the answer in force read when the window is armed or merged.
struct Entry {
    Kind  kind = Kind::Pictures;
    Tally tally;
    server_memory::Answer inForce = server_memory::Answer::Unasked;  // a No starts the tick unticked
};

// A byte count as the window and the transfer line show it: "640 KB", "8.4 MB". Pure.
std::string BytesText(uint64_t bytes);

// A kind's named files as a window lists them: how many, the size of those not on this PC, how many are on it.
struct Listing {
    uint32_t count = 0;
    uint64_t bytes = 0;
    uint32_t onDisk = 0;
};

// The book of what the host named, kept by the module that fetches the files, which registers it here at boot. Game thread.
struct Book {
    Listing (*list)(Kind kind) = nullptr;   // marks what it counts: an answer to this list covers those files alone
    uint32_t (*mark)() = nullptr;           // the newest naming; a window keeps it with its list
    // An answer given to the window of `upTo`: yes lets what it listed be downloaded, no lets nothing of the kind.
    void (*answered)(Kind kind, bool yes, uint32_t upTo) = nullptr;
};
void RegisterBook(const Book& book);

// Through the registered book; empty, 0 and nothing before one is registered.
Listing List(Kind kind);
uint32_t Mark();
void Answered(Kind kind, bool yes, uint32_t upTo);

// One provider per kind, at boot. Its tally is read at the moment the window is armed or merged, never on a paint.
void RegisterProvider(Kind kind, TallyFn tally);

// A provider's first offer for this host: a row of its kind has reached this client.
void NoteOffered(Kind kind);

// The other two arming events, and the session's end (everything latched is dropped, an open window closed).
void OnWorldReady();
void OnJoined();
// The host's word that it has announced every file it offers (ContentListEnd). A world change drops it: the host sends
// its rows again, and the word behind them.
void OnListEnd();
void OnWorldChange();
void OnDisconnect();

// The Players page's Custom content button: the window again, for every offered kind, as a REOPENED one: its ticks start
// from the answers in force and leaving it answers nothing. False when there is nothing to show it for (CanReopen is
// false).
bool Reopen();

// A reopened window left with Back, from the dialog: no answer, and whether the session was answered stays as it was.
// `token` as SubmitAnswer's. Game thread.
void LeaveReopened(uint64_t token);

// Whether Reopen() would show the window: a client under `ask` with a kind offered. Game thread.
bool CanReopen();

// Told on the game thread, in registration order, the new value when CanReopen() changes. The list only grows, and a
// function registers once: at boot, before a session can start, or on the game thread.
using CanReopenFn = void (*)(bool);
void OnCanReopen(CanReopenFn fn);

// The mode or the client side changed (coop/content_policy/policy): CanReopen() is read again and a change told. Game
// thread.
void PolicyMoved();

// The player asked to be asked again (the settings' Forget, or `ask` chosen while connected): the kinds offered that this host
// has no answer for open the window, even when one was armed or answered before. Game thread.
void Recheck();

// The window's click, from the dialog: `choices` is Yes or No for each kind the window offered and Unasked for
// the rest, `token` the arming token of the window it was made in (the one Arm was given) and `upTo` that window's mark. The
// answer is applied on the game thread, and discarded when a different host is connected by then or a newer window was armed
// since.
void SubmitAnswer(uint64_t token, const std::string& hostKey, const std::string& nick,
                  const server_memory::Answer (&choices)[kKindCount], bool remember, uint32_t upTo);

bool RunSelftest();

}  // namespace coop::content_policy::offer
