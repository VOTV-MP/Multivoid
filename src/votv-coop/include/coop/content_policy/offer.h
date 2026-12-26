// coop/content_policy/offer.h -- what the host offers this client, and the one window that asks about it.
//
// What is offered is the book of what the host named (coop/content_fetch keeps it and registers it here); nothing is
// counted by the kinds themselves. The window opens by itself once as the player joins: the first time the world is up,
// the join cover has lifted, the host has said that every file it offers is announced and the kept files are known, under
// `ask`, when a kind this host has no answer for has a file named. It lists what the host names then, and a yes to it
// covers those files alone unless it came with Remember. No window opens in play for a file named afterwards: a line of the
// game's hint feed (Kind::Content) names the Players page's button, which shows the window again with what the host names
// now. A file of any kind that no window has listed and no line has told gets one; those named close together share it,
// with their number (Machine). A kind answered No, or yes with Remember, gets none. Minecraft's server resource pack
// is the precedent for the prompt after joining.
//
// THREAD: the game thread (the dialog's click too: SubmitAnswer posts the answer as a game-thread task).

#pragma once

#include "coop/content_policy/answer_rule.h"
#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_memory.h"

#include <cstdint>
#include <string>

namespace coop::content_policy::offer {

// A kind's named files as a window lists them: how many, the size of those not on this PC, how many are on it.
struct Listing {
    uint32_t count = 0;
    uint64_t bytes = 0;
    uint32_t onDisk = 0;
};

// The book of what the host named, kept by the module that fetches the files, which registers it here at boot. A file the
// module refused for good counts in no number below. Game thread.
struct Book {
    uint64_t (*revision)() = nullptr;        // moves whenever one of the answers below may have changed
    bool (*scanned)() = nullptr;             // the kept files are known
    uint32_t (*named)(Kind kind) = nullptr;
    Listing (*list)(Kind kind) = nullptr;    // marks what it counts: an answer to this list covers those files alone
    uint32_t (*mark)() = nullptr;            // the newest naming; a window keeps it with its list
    uint32_t (*pending)(Kind kind) = nullptr;   // named, not allowed to be downloaded, not on this PC
    uint32_t (*untold)(Kind kind) = nullptr;    // of the pending, those no window has listed and no line has told
    void (*tell)(Kind kind) = nullptr;          // a line told them
    // An answer given to the window of `upTo`: yes lets what it listed be downloaded, no lets nothing of the kind.
    void (*answered)(Kind kind, bool yes, uint32_t upTo) = nullptr;
};
void RegisterBook(const Book& book);

// Through the registered book; empty, 0 and nothing before one is registered.
Listing List(Kind kind);
uint32_t Mark();
void Answered(Kind kind, bool yes, uint32_t upTo);

// One offered kind as the window shows it, read when the window is armed.
struct Entry {
    Kind    kind = Kind::Pictures;
    Listing listing;
    server_memory::Answer inForce = server_memory::Answer::Unasked;  // a No starts the tick unticked
    bool keptYes = false;   // a yes to every file is kept (LastingYes): Remember starts ticked
};

// A byte count as the window and the transfer line show it: "640 KB", "8.4 MB". Pure.
std::string BytesText(uint64_t bytes);

// The arming events, and the session's end (everything latched is dropped, an open window closed).
void OnWorldReady();
void OnJoined();
// The host's word that it has announced every file it offers (ContentListEnd). A world change drops it: the host sends
// its rows again, and the word behind them.
void OnListEnd();
void OnWorldChange();
void OnDisconnect();

// Each tick on a client: the window, the line and the button follow the book and the policy when either moved.
void Tick();

// The Players page's Custom content button: the window again, for every kind with a named file, as a REOPENED one: its ticks
// start from the answers in force and leaving it answers nothing. False when there is nothing to show it for.
bool Reopen();

// A reopened window left with Back, from the dialog: no answer. `token` as SubmitAnswer's. Game thread.
void LeaveReopened(uint64_t token);

// What the button shows: whether Reopen() would show the window (a client under `ask` with a file named), and how many of
// the host's named files this PC does not have because the player has not said yes: a kind answered No counts, one a yes
// covers whole does not. 0 while `shown` is false. Game thread.
struct Reopenable {
    bool     shown = false;
    uint32_t pending = 0;
};
Reopenable Button();
bool CanReopen();   // Button().shown

// Told on the game thread, in registration order, the new value when Button() changes. The list only grows, and a function
// registers once: at boot, before a session can start, or on the game thread.
using ReopenableFn = void (*)(Reopenable);
void OnCanReopen(ReopenableFn fn);

// The mode or the client side changed (coop/content_policy/policy): the button is read again and a change told. Game
// thread.
void PolicyMoved();

// The player asked to be asked again (the settings' Forget, or `ask` chosen while connected): the window has its chance
// again, and opens for a kind this host has no answer for. Game thread.
void Recheck();

// The window's click, from the dialog: `click` as answer_rule reads it, `token` the arming token of the window it was made
// in (the one Arm was given) and `upTo` that window's mark. The answer is applied on the game thread, and discarded when a
// different host is connected by then or a newer window was armed since.
void SubmitAnswer(uint64_t token, const std::string& hostKey, const std::string& nick, const answer_rule::Click& click,
                  uint32_t upTo);

// [dev] What the picture drill reads of the window: whether this connection's chance is spent, and how many windows were armed
// and lines said since the process began. Game thread.
// The longest a file waits for its line, from the first of those the line tells.
inline constexpr double kLineLongestMs = 15000.0;

struct Counts {
    bool     chanceSpent = false;
    uint32_t armed = 0;
    uint32_t lines = 0;
    uint32_t modelsTold = 0;   // the models the lines told
    uint32_t gathered = 0;     // the files a line is about to tell
    uint32_t modelsNamed = 0;  // the models the host names now
    uint32_t picturesNamed = 0;  // and the pictures
    uint32_t skinsNamed = 0;     // and the player skins
};
Counts ReadCounts();

bool RunSelftest();

}  // namespace coop::content_policy::offer
