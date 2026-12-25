// coop/dev/opening_drill_guest.cpp -- the guest's side: it walks to the host, then answers the host's words in their
// order: a tap on a named box's or burger's copy, then what it holds of the births. A check that fails here goes to the
// host, which says the verdict.

#include "opening_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <algorithm>
#include <array>

namespace coop::dev::opening_drill::detail {

namespace {

namespace E = ue_wrap::engine;
namespace KD = coop::prop_act_kit::dev;

constexpr float kReachCm = 150.f;
constexpr int kWalkDeadlineS = 180;
constexpr size_t kIds = 8;
constexpr int kStepLoose = 2, kStepTwice = 3, kStepPlain = 4, kStepFirstBurger = 5, kStepLastBurger = 6;

enum class St { Join, Walk, Idle, CopyWait, Tap, ReplyWait, HoldWait };

St g_st = St::Join;
uint64_t g_since = 0;
int g_step = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
std::array<uint32_t, kIds> g_ids{};   // as the host names them: 0 the box or burger, 1.. the births
uint32_t g_bornCount = 0;
ue_wrap::CachedObjRef g_copy;
ue_wrap::FVector g_copyAt{};          // where the copy stood before the tap
bool g_wasHeld = false;               // the copy was in the hand at some point of the step
std::vector<void*> g_before;          // the items before the tap
uint32_t g_replies = 0, g_granted = 0, g_awards = 0;
int32_t g_count = 0;
Presser g_presser;

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

void Arrive(bool arrived) {
    g_walk.reset();
    const bool watch = AwardWatchLive();
    Send(Word::Arrived, (arrived ? 1u : 0u) | (watch ? 2u : 0u));
    Go(St::Idle);
}

void Answer(Word word, uint32_t arg) {
    switch (word) {
    case Word::IdLow:
    case Word::IdHigh: {
        const size_t i = (arg >> 16) & 0xFFu;
        if (i >= kIds) return;
        const uint32_t half = arg & 0xFFFFu;
        g_ids[i] = word == Word::IdLow ? half : (g_ids[i] & 0xFFFFu) | (half << 16);
        return;
    }
    case Word::Press:
        g_step = static_cast<int>(arg);
        g_copy.Reset();
        g_wasHeld = false;
        return Go(St::CopyWait);
    case Word::Born:
        g_bornCount = arg < kIds ? arg : static_cast<uint32_t>(kIds - 1);
        return Go(St::HoldWait);
    default: return;
    }
}

int32_t OwnCount() {
    Advancement a;
    if (!ReadAdvancement(a)) Invalid(Miss::AdvanceRead);
    return a.progress;
}

// The named copy arrived and stands: what the step is read against is taken, and the tap starts.
void CopyWait() {
    if (!g_copy.Get()) {
        if (void* const a = coop::element::LivePropActor(g_ids[0])) g_copy.Set(a);
    }
    void* const copy = g_copy.Get();
    if (!copy || (g_step == kStepLoose && !E::IsActorRootBodyAtRest(copy))) {
        if (Late()) Invalid(copy ? Miss::NeverRested : Miss::NeverCopied);
        return;
    }
    if (IsBurgerStep(g_step) && !AwardWatchLive()) return Invalid(Miss::AchievementWatch);
    if (IsBurgerStep(g_step)) g_count = OwnCount();
    g_awards = AwardCalls();
    g_replies = KD::Read().replies;
    g_granted = KD::Read().granted;
    Items(g_before);
    E::TryGetActorLocation(copy, g_copyAt);
    const Tap tap = g_step == kStepLoose ? Tap::Alt : g_step == kStepTwice ? Tap::AltTwice : Tap::Plain;
    g_presser.Start(copy, g_ids[0], tap);
    Go(St::Tap);
}

// The tap is made: what it did on this machine within its own tick is judged.
void AfterTap() {
    if (!g_presser.Tick()) return;
    const Tapped& r = g_presser.Result();
    g_wasHeld = r.held;
    if (!r.born.empty()) return Failed(Fail::BornAlone);
    if (!r.entries) return Invalid(Miss::NotEntered);
    if (g_step == kStepTwice && r.entries < 2) return Invalid(Miss::SecondNotEntered);
    if (g_step == kStepPlain) {
        if (r.asks) return Failed(Fail::PlainAsked);
        void* const copy = g_copy.Get();
        if (!copy) return Failed(Fail::PlainOpened);
        Send(Word::NoAsk, static_cast<uint32_t>(g_step));
        LetGo();
        WatchTarget(nullptr);
        return Go(St::Idle);
    }
    if (r.asks > 1) return Failed(Fail::TwoAsks);
    if (!r.asks || !r.pending) return Invalid(Miss::AskNotPending);
    Go(St::ReplyWait);
}

void ReplyWait() {
    if (Holds(g_copy.Raw())) g_wasHeld = true;
    const KD::Seen seen = KD::Read();
    if (seen.replies <= g_replies || seen.lastEid != g_ids[0]) {
        if (Late()) Invalid(Miss::NoAnswer);
        return;
    }
    if (seen.granted <= g_granted) return Failed(Fail::Refused);
    const uint32_t awards = AwardCalls() - g_awards;
    const bool copyThere = g_copy.Get() != nullptr;
    Fact("step %d on the guest: answered, achievement-calls=%u copy-there=%d", g_step, awards, copyThere ? 1 : 0);
    if (g_step == kStepLastBurger) {
        std::vector<void*> born;
        BornNear(g_before, &g_copyAt, born);
        if (!awards) return Failed(Fail::NoAward);
        if (awards > 1) return Failed(Fail::AwardTwice);
        if (!copyThere) return Failed(Fail::BurgerGone);
        if (!born.empty()) return Failed(Fail::BurgerFood);
        if (OwnCount() != g_count) return Failed(Fail::GuestCountMoved);
        Send(Word::Replied, static_cast<uint32_t>(g_step));
        LetGo();
        WatchTarget(nullptr);
        return Go(St::Idle);
    }
    if (awards) return Failed(Fail::GuestAwardAgain);
    Send(Word::Replied, static_cast<uint32_t>(g_step));
    Go(St::Idle);
}

// The births are named: they are all held, the copy has ended, nothing else was born here, and the hand is empty.
void HoldWait() {
    if (Holds(g_copy.Raw())) g_wasHeld = true;
    std::vector<void*> named;
    for (uint32_t i = 1; i <= g_bornCount; ++i)
        if (void* const a = coop::element::LivePropActor(g_ids[i])) named.push_back(a);
    if (named.size() != g_bornCount || g_copy.Get()) {
        if (Late()) Invalid(Miss::NeverHeldItems);
        return;
    }
    std::vector<void*> born;
    BornNear(g_before, &g_copyAt, born);
    std::sort(named.begin(), named.end());
    const bool alone = !std::includes(named.begin(), named.end(), born.begin(), born.end());
    Fact("step %d on the guest: holds %zu of %u, born beside them=%d, copy gone, hand-empty=%d, was-held=%d", g_step,
         named.size(), g_bornCount, alone ? 1 : 0, HandEmpty() ? 1 : 0, g_wasHeld ? 1 : 0);
    if (alone) return Failed(Fail::BornAlone);
    if (!g_wasHeld) return Invalid(Miss::NotHeld);
    if (!HandEmpty()) return Failed(Fail::HandNotEmpty);
    if (g_step == kStepFirstBurger && OwnCount() != g_count) return Failed(Fail::GuestCountMoved);
    Send(Word::Held, static_cast<uint32_t>(g_step));
    WatchTarget(nullptr);
    Go(St::Idle);
}

}  // namespace

void GuestTick(coop::net::Session&) {
    switch (g_st) {
    case St::Join: {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::Active() || !Me()) return;
        if (!g_since) g_since = Now();
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        ue_wrap::FVector at{};
        if (!host || !host->valid() || !host->TryGetLocation(at)) {
            if (Late()) Arrive(false);
            return;
        }
        g_walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS);
        if (!g_walk) return Arrive(false);
        return Go(St::Walk);
    }
    case St::Walk: {
        const int state = g_walk->state.load();
        if (state == 1) return Arrive(true);
        if (state == 2) return Arrive(false);
        if (!Late(kWalkBoundMs)) return;
        coop::director::CancelBackgroundWalk(*g_walk);
        return Arrive(false);
    }
    case St::Idle: {
        Word word{};
        uint32_t arg = 0;
        while (g_st == St::Idle && NextWord(word, arg)) Answer(word, arg);
        return;
    }
    case St::CopyWait: return CopyWait();
    case St::Tap: return AfterTap();
    case St::ReplyWait: return ReplyWait();
    case St::HoldWait: return HoldWait();
    }
}

void GuestReset() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_st = St::Join;
    g_since = 0;
    g_step = 0;
    g_ids.fill(0);
    g_bornCount = 0;
    g_copy.Reset();
    g_copyAt = ue_wrap::FVector{};
    g_wasHeld = false;
    g_before.clear();
    g_replies = g_granted = g_awards = 0;
    g_count = 0;
    g_presser.Reset();
}

}  // namespace coop::dev::opening_drill::detail
