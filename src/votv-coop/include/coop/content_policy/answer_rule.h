// coop/content_policy/answer_rule.h -- what a click on the offer window makes of each kind's answer, as pure functions for
// the window, the policy and the selftests. A tick the player did not move keeps the answer in force; on Download a yes
// among them covers what the window lists now. Not now changes nothing of a kind with an answer in force and its tick
// unmoved, whatever Remember says. An unanswered kind has nothing to keep, so the click answers it. A moved tick is an
// answer. An answer is written only while Remember is ticked, and one given without it takes a kept yes back.
// The Remember box moved by the player, on Download: ticked keeps every offered kind's answer; unticked forgets the kept
// yes of each (a kept no stays) and leaves the answers in force as they are.

#pragma once

#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_memory.h"

#include <cstddef>
#include <cstdint>

namespace coop::content_policy::answer_rule {

using server_memory::Answer;

// One kind's answer for one host.
struct Standing {
    Answer session = Answer::Unasked;  // given on this connection
    bool   lasting = false;            // that one covers every file: Remember was ticked
    Answer stored = Answer::Unasked;   // what content_servers.txt keeps
};

constexpr Answer InForce(const Standing& s) { return s.session != Answer::Unasked ? s.session : s.stored; }
// A yes that outlives this window: kept in the file, or given on this connection with Remember.
constexpr bool KeptYes(const Standing& s) {
    return s.session != Answer::Unasked ? s.session == Answer::Yes && s.lasting : s.stored == Answer::Yes;
}

// Where the window starts: a kind's tick, and the Remember box over the kinds offered (`keptYes`: KeptYes of each).
constexpr bool TickStarts(Answer inForce) { return inForce != Answer::No; }
constexpr bool RememberStarts(const bool* keptYes, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (keptYes[i]) return true;
    return false;
}

// What the window reports. `moved`: the control ends elsewhere than it started. A kind not offered has Unasked.
struct Choice {
    Answer answer = Answer::Unasked;
    bool   moved = false;
};
enum class Button : uint8_t { NotNow, Download };
struct Click {
    Button button = Button::NotNow;
    Choice kind[kKindCount] = {};
    bool   remember = false;
    bool   rememberMoved = false;
};

// Allow: the files the window listed may be downloaded. Deny: none of the kind. Keep: as before.
enum class Mark : uint8_t { Keep, Allow, Deny };
struct Applied {
    Standing next;
    Mark     mark = Mark::Keep;
};

constexpr Applied Apply(const Standing& old, const Choice& choice, Button button, bool remember, bool rememberMoved) {
    Applied out{old, Mark::Keep};
    if (choice.answer == Answer::Unasked) return out;
    const Answer inForce = InForce(old);
    const Answer noYes = old.stored == Answer::Yes ? Answer::Unasked : old.stored;  // without Remember: a kept no stays
    if (inForce == Answer::Unasked || choice.moved) {
        out.next = Standing{choice.answer, remember, remember ? choice.answer : noYes};
        out.mark = choice.answer == Answer::Yes ? Mark::Allow : Mark::Deny;
        return out;
    }
    // Not now does not answer a kind whose tick was left over an answer in force.
    if (button == Button::NotNow) return out;
    if (rememberMoved && remember) out.next = Standing{old.session, old.session != Answer::Unasked, inForce};
    if (rememberMoved && !remember)
        out.next = Standing{inForce == Answer::Yes ? Answer::Yes : old.session, false, noYes};
    if (inForce == Answer::Yes) out.mark = Mark::Allow;
    return out;
}

}  // namespace coop::content_policy::answer_rule
