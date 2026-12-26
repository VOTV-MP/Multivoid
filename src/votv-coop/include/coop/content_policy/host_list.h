// coop/content_policy/host_list.h -- the host's word that a joiner has been told of everything it offers (ContentListEnd):
// a client's window waits for it, so that it lists all of the host's files and not the first to arrive.
//
// Each kind of content registers whether it has announced all it offers. A joiner is owed the word from the moment the
// join has sent the last kind's rows, and gets it once every kind says yes. Host, game thread.

#pragma once

#include "coop/content_policy/content_kind.h"

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::content_policy::host_list {

// Whether every file of the kind this host offers has been announced: what it sent the joiner and what it has announced to
// all since are then the whole offer. True on a peer that offers none.
using AllAnnouncedFn = bool (*)();
void Register(Kind kind, AllAnnouncedFn allAnnounced);   // boot

// The join has sent this slot the rows of every kind.
void Owe(int slot);
// [dev] Whether the slot is owed the word still: a drill lets its hold go on it.
bool Owes(int slot);
// Each tick: the owed slots are told once every kind has announced all, and a message that cannot leave is tried again.
void Tick(coop::net::Session& session);
void OnPeerLeft(int slot);
void OnDisconnect();

}  // namespace coop::content_policy::host_list
