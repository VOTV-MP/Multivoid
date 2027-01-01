// coop/photo/album_state.h -- what the host's judge and the drill's view ask of coop/photo/album_sync, which owns the
// album as this peer last saw it and the pictures that wait. Private to coop/photo.

#pragma once

#include "album_ledger.h"

#include <cstdint>
#include <set>

namespace coop::album_sync::state {

// True once the running world's album is read; a world that changed is forgotten first.
bool Known();

// The running world's album is up, as the last Known() left it. Any thread.
bool Up();
// HOST: the album's empty tail is cut at the next tick at which nobody else is connected and nothing waits.
void CutTailWhenAlone();
// The album is up and no cut of its tail is owed, for the drill's view.
bool TailSettled();

// The numbers whose print this peer knows of.
const std::set<uint32_t>& Printed();

// The pictures that wait to be written.
bool     Waiting(uint32_t number);
uint32_t WaitingEnd();    // one past the highest number that waits; 0 when none
int      WaitingCount();
uint64_t WaitingBytes();
void     Wait(coop::album_ledger::Arrival&& arrival);
bool     NoteWaiting(uint32_t number, coop::album_ledger::Word w, uint32_t from);

// The same counts for the net thread.
int WaitingNow(int slot);
int WaitingNowTotal();

// Applies a word about a written picture; `from` is the connection that said it, 0 for this peer. On the host the word
// goes on to the guests.
void ApplyWord(uint32_t number, coop::album_ledger::Word w, uint32_t from);
// The entry was emptied lately and its bytes are still held.
bool LatelyEmptied(uint32_t number);

// The changes this peer has seen in its album, its own and those written for others.
uint64_t ChangesSeen();

}  // namespace coop::album_sync::state
