// coop/content_policy/offer_prompt.h -- the offer window's model: what is on offer, whether the window is open and the
// player's answer going back. The policy (offer.h) writes it, and the window (ui/content_offer_dialog) reads it, draws
// it and posts the click back through PostAnswer, so the policy never names a UI header.
//
// Threading: Arm and Merge on the game thread; IsOpen, Read, Clear and PostAnswer on the render thread (IsOpen also on
// the game thread, where the policy reads it). One mutex holds the snapshot and is taken for a copy only, never across a
// draw, so a fault inside a frame cannot leave it locked for the game thread.

#pragma once

#include "coop/content_policy/offer.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::content_policy::offer_prompt {

// What the game thread hands the window: the offered kinds, the host it was armed for and the arming token of the window
// (the counter moves on at each Arm).
struct Snapshot {
    bool                present[kKindCount] = {};
    offer::Entry        entry[kKindCount];
    std::string         hostKey;
    std::string         nick;
    uint64_t            token = 0;
};

// Opens the window for `hostKey` / `nick` with the offered kinds as they stand now. Replaces a window already up. `token`
// is the arming counter's value (it moves on at each Arm): a click is submitted with the token of the window it was made in.
void Arm(uint64_t token, const std::string& hostKey, const std::string& nick, const offer::Entry* entries, size_t count);

// A kind that first showed up while the window is open: added, the others kept.
void Merge(const offer::Entry* entries, size_t count);

bool IsOpen();

// False while the window is closed; else a copy of the model, taken under the mutex.
bool Read(Snapshot& out);

// Drops the window without an answer: the session ended, or the overlay's re-fault guard. Lock-free.
void Clear();

// The click, from the render thread: closes the window, then hands `choices` to offer::SubmitAnswer with the snapshot
// the window was drawn from.
void PostAnswer(const Snapshot& snap, const server_memory::Answer (&choices)[kKindCount], bool remember);

}  // namespace coop::content_policy::offer_prompt
