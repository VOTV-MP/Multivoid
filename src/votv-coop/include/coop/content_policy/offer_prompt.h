// coop/content_policy/offer_prompt.h -- the offer window's model: what is on offer, whether the window is open and the
// player's answer going back. The policy (offer.h) writes it, and the window (ui/content_offer_dialog) hears of each change
// through the change listener, reads it, shows it and posts the click back through PostAnswer, so the policy never names a UI
// header.
//
// Threading: everything runs on the game thread: Arm from the policy, Clear at the
// session's end, Read and PostAnswer from the dialog; IsOpen is an atomic read, any thread. One mutex holds the snapshot and is
// taken for a copy only. The change listener is told after the mutex is released, on the game thread: at once when the caller
// is on it, posted to it otherwise.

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
    uint32_t            upTo = 0;          // the mark of the lists shown (offer::Mark): a yes covers what they counted
    bool                reopened = false;  // the button's window: its left button is Back and answers nothing
};

// Opens the window for `hostKey` / `nick` with the offered kinds as they stand now. Replaces a window already up. `token`
// is the arming counter's value (it moves on at each Arm): a click is submitted with the token of the window it was made in.
// `reopened`: the Players page's button opened it (offer::Reopen). `upTo`: the mark of the lists the entries carry.
void Arm(uint64_t token, const std::string& hostKey, const std::string& nick, const offer::Entry* entries, size_t count,
         bool reopened = false, uint32_t upTo = 0);

bool IsOpen();

// Where the window's Remember box starts.
inline bool RememberStarts(const Snapshot& snap) {
    bool keptYes[kKindCount] = {};
    for (size_t i = 0; i < kKindCount; ++i) keptYes[i] = snap.present[i] && snap.entry[i].keptYes;
    return answer_rule::RememberStarts(keptYes, kKindCount);
}

// False while the window is closed; else a copy of the model, taken under the mutex.
bool Read(Snapshot& out);

// Drops the window without an answer: the session ended. Lock-free.
void Clear();

// One listener, told after Arm and Clear that the model changed: the window shown follows it (IsOpen and Read say how).
// Null removes it.
using ChangeListener = void (*)();
void SetChangeListener(ChangeListener listener);

// [dev] A drill's seam, game thread: told what PostAnswer was called with, before the answer goes to the policy. Null removes it.
using AnswerObserver = void (*)(const Snapshot& snap, const answer_rule::Click& click);
void SetAnswerObserver(AnswerObserver observer);

// The click, from the dialog: closes the window, then hands `click` to offer::SubmitAnswer with the snapshot the window was
// built from. The listener is not told: the dialog that answered is already shut.
void PostAnswer(const Snapshot& snap, const answer_rule::Click& click);

// Back on a reopened window: closes it with no answer (offer::LeaveReopened). The listener is not told, as above.
void Leave(const Snapshot& snap);

}  // namespace coop::content_policy::offer_prompt
