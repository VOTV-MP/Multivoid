// coop/world/spill_word_match.h -- which decal each host word of a mark or a replay is, on a client. See coop/world/spill_sync.h.
//
// The host's words are a multiset: the game lays identical twin marks (a falling body leaves three at one place) and each is a
// word, while the game's own save keeps one decal for every identical set (Save Primitives adds with AddUnique), so a joiner's
// world holds one where the host holds three. A word is therefore matched to a decal one to one: the k-th word at a place
// finds a decal there that no earlier word is matched to, or is made. A word that finds one is left alone (the save gave it,
// or this player's own blood stayed where it fell and the host's copy of it comes back); a word that does not is made, and
// is then matched to what it made. A matched decal is held by identity, so one that ends (a clean, a wipe) leaves no count
// behind and the list never outgrows the decals the host named.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::spill_sync {

constexpr float kSameSpotCm = 0.001f;   // a decal of the class this near is the one a word names: a copy, and the save's own, lie
                                        // at the host's floats, and a bottle's pours land a millimetre apart

// A word finds its decal: a live decal of `className` at `at` that no word is matched to is now matched to this one. False when
// there is none, and the word is to be made. Game thread.
bool ClaimUnmatched(const std::wstring& className, const ue_wrap::FVector& at);

// A word made `decal`: it is matched to it, so a later word at the place does not find it. Game thread.
void ClaimMade(void* decal);

// DEV-DRILL ONLY: how many words of `className` this process has made (a host word with no decal to match). Only ever rises, so
// a drill takes its event as a count past the one it read first. Game thread.
uint32_t WordsMade(const wchar_t* className);

// DEV-DRILL ONLY (the spill_word_trace row): says, once each, the decals a traced word was matched to that have ended since.
void SayEndedMatches();

// Forgets every match: a world change or the end of the session.
void ResetMatches();

}  // namespace coop::spill_sync
