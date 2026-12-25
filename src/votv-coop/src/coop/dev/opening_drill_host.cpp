// coop/dev/opening_drill_host.cpp -- the host's steps, each started by an event and judged at its own answer: its own
// plain E and Alt+E on a standing box, then the guest's taps on boxes and burgers. A bound only says what was not
// measured.

#include "opening_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/votv_lib.h"

namespace coop::dev::opening_drill::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr int kGuestSlot = 1;
// The steps: 0 the host's plain E, 1 its Alt+E, then the guest's 2 to 6 (IsBurgerStep says which open a burger).
constexpr int kStepHostPlain = 0, kStepHostAlt = 1, kStepLoose = 2, kStepPlain = 4, kStepFirstBurger = 5,
              kStepLastBurger = 6;

enum class St { WaitGuest, Lay, Rest, HostTap, GuestWait, Name, HeldWait };

St g_st = St::WaitGuest;
uint64_t g_since = 0;             // the wait's start, for its bound
int g_step = kStepHostPlain;
bool g_guestWatch = false;        // the guest's achievement watch is live
uint32_t g_got[kWords] = {}, g_arg[kWords] = {}, g_base = 0;
ue_wrap::FVector g_dir{1.f, 0.f, 0.f};   // from the guest to the host: the host's side of the two
ue_wrap::FVector g_laidAt{};             // where the step's box or burger was laid
ue_wrap::CachedObjRef g_target;
float g_boxHeight = 0.f;                 // cm, read from the first control's standing box
std::vector<void*> g_before;             // the items before the step
std::vector<ue_wrap::CachedObjRef> g_born;
uint32_t g_awardsBefore = 0;
int32_t g_countBefore = 0;
Presser g_presser;

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

bool Answered(Word w) { return g_got[static_cast<size_t>(w)] > g_base; }
void Expect(Word w) { g_base = g_got[static_cast<size_t>(w)]; }

void Drain() {
    Word w{};
    uint32_t a = 0;
    while (NextWord(w, a)) {
        const auto i = static_cast<size_t>(w);
        if (w == Word::Missed) {
            if (a < static_cast<uint32_t>(Miss::Count)) Invalid(static_cast<Miss>(a));
        } else if (w == Word::Failed) {
            if (a < static_cast<uint32_t>(Fail::Count)) Failed(static_cast<Fail>(a));
        } else if (i < kWords) {
            ++g_got[i];
            g_arg[i] = a;
        }
    }
}

bool MyPlace(ue_wrap::FVector& out) { return E::TryGetActorLocation(Me(), out); }

bool GuestPlace(ue_wrap::FVector& out) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuestSlot);
    return rp && rp->valid() && rp->TryGetLocation(out);
}

// The items born near the step's box or burger since it was laid, kept in g_born.
size_t BornCount() {
    std::vector<void*> born;
    BornNear(g_before, &g_laidAt, born);
    g_born.assign(born.size(), ue_wrap::CachedObjRef());
    for (size_t i = 0; i < born.size(); ++i) g_born[i].Set(born[i]);
    return born.size();
}

// The step's box or burger and whatever it made go, so the next step meets one.
void Clear() {
    BornCount();
    Destroy(g_born);
    g_born.clear();
    if (void* const t = g_target.Get()) E::DestroyActor(t);
    g_target.Reset();
    WatchTarget(nullptr);
}

void Next() {
    ++g_step;
    Go(St::Lay);
}

uint32_t Awards() { return AwardCalls() - g_awardsBefore; }

// The host's count before the first burger: it must have room for one opening that completes nothing.
bool ReadyToCount() {
    Advancement a;
    if (!StoryMode()) Invalid(Miss::NotStoryMode);
    else if (!ReadAdvancement(a)) Invalid(Miss::AdvanceRead);
    else if (a.completed) Invalid(Miss::AdvanceDone);
    else if (a.present && a.progress + 1 >= a.target) Invalid(Miss::AdvanceFull);
    else {
        g_countBefore = a.progress;
        return true;
    }
    return false;
}

// Bring the host's count to one short of its target, so the next burger completes it.
bool BringToOneShort() {
    Advancement a;
    Miss no = Miss::None;
    if (!ReadAdvancement(a)) no = Miss::AdvanceRead;
    else if (!a.present) no = Miss::AdvanceAbsent;
    else if (a.completed) no = Miss::AdvanceDone;
    if (no != Miss::None) {
        Invalid(no);
        return false;
    }
    const R::FName burger = ue_wrap::fname_utils::StringToFName(L"burger");
    for (int32_t i = a.progress; i < a.target - 1; ++i) {
        bool finished = false;
        R::FName name{};
        if (!ue_wrap::votv_lib::ProgressAdvancement(burger, true, Me(), finished, name)) break;
    }
    if (!ReadAdvancement(a) || a.completed || a.progress != a.target - 1) {
        Invalid(Miss::AdvanceCall);
        return false;
    }
    g_countBefore = a.progress;
    Fact("the host's burger count is %d of %d", a.progress, a.target);
    return true;
}

void Lay() {
    ue_wrap::FVector me{}, guest{};
    if (!MyPlace(me)) {
        if (Late()) Invalid(Miss::HostBody);
        return;
    }
    const bool host = g_step <= kStepHostAlt;
    if (!host && !GuestPlace(guest)) {
        if (Late()) Invalid(Miss::GuestBody);
        return;
    }
    if (IsBurgerStep(g_step)) {
        // No burger is opened without the watch on both peers.
        if (!AwardWatchLive() || !g_guestWatch) return Invalid(Miss::AchievementWatch);
        if (g_step == kStepFirstBurger ? !ReadyToCount() : !BringToOneShort()) return;
        g_awardsBefore = AwardCalls();
    }
    const ue_wrap::FVector dir = host ? g_dir : FlatDir(me, guest);
    g_laidAt = Beside(host ? me : guest, dir, kAheadCm);
    Items(g_before);
    g_born.clear();
    if (g_step == kStepLoose && !GroundSpot(guest, dir, g_boxHeight, g_laidAt)) return Invalid(Miss::NoSpot);
    if (IsBurgerStep(g_step) && !SeenSpot(guest, dir, g_laidAt)) return Invalid(Miss::NoSpot);
    g_target.Set(IsBurgerStep(g_step) ? SpawnBurger(g_laidAt) : SpawnOrderBox(g_laidAt, g_step != kStepLoose));
    if (!g_target.Get()) return Invalid(Miss::Spawn);
    Go(St::Rest);
}

void Rest() {
    void* const target = g_target.Get();
    if (!target) return Invalid(Miss::Spawn);
    const uint32_t eid = EidOf(target);
    const bool rested = g_step != kStepLoose || E::IsActorRootBodyAtRest(target);
    if (!eid || !rested) {
        if (Late()) Invalid(eid ? Miss::NeverRested : Miss::NoEid);
        return;
    }
    if (g_step == kStepHostPlain && (g_boxHeight = BoxHeight(target)) <= 0.f) return Invalid(Miss::BoxHeight);
    if (g_step <= kStepHostAlt) {
        g_presser.Start(target, 0, g_step == kStepHostAlt ? Tap::Alt : Tap::Plain);
        return Go(St::HostTap);
    }
    SendId(0, eid);
    Expect(g_step == kStepPlain ? Word::NoAsk : Word::Replied);
    Send(Word::Press, static_cast<uint32_t>(g_step));
    Go(St::GuestWait);
}

void HostTapped() {
    if (!g_presser.Tick()) return;
    const Tapped& r = g_presser.Result();
    const bool there = g_target.Get() != nullptr;
    const size_t born = BornCount();
    Fact("step %d on the host: entered=%u box-there=%d items-born=%zu", g_step, r.entries, there ? 1 : 0, born);
    if (!r.entries) return Invalid(Miss::NotEntered);
    if (g_step == kStepHostPlain) {
        if (!there) return Failed(Fail::ControlPlainOpened);
    } else {
        if (there) return Failed(Fail::ControlAltStayed);
        if (born != 2) return Failed(Fail::ControlItems);
    }
    LetGo();
    g_presser.Reset();
    Clear();
    Next();
}

// The guest's ask of this step is answered or, on step 4, its tap sent nothing: the host's side is judged now.
void Judge() {
    const bool there = g_target.Get() != nullptr;
    const size_t born = BornCount();
    Fact("step %d on the host: box-there=%d items-born=%zu achievement-calls=%u", g_step, there ? 1 : 0, born,
         IsBurgerStep(g_step) ? Awards() : 0u);
    if (g_step == kStepPlain) {
        if (!there || born) return Failed(Fail::PlainOpened);
        Clear();
        return Next();
    }
    if (g_step == kStepLastBurger) {
        if (!there) return Failed(Fail::BurgerGone);
        if (born) return Failed(Fail::BurgerFood);
        if (Awards()) return Failed(Fail::HostAward);
        Clear();
        return Passed();
    }
    if (there) return Failed(Fail::HostBoxStayed);
    if (born != (IsBurgerStep(g_step) ? 1u : 2u)) return Failed(Fail::HostItems);
    if (g_step == kStepFirstBurger) {
        Advancement a;
        if (!ReadAdvancement(a)) return Invalid(Miss::AdvanceRead);
        Fact("the host's burger count is %d, it was %d", a.progress, g_countBefore);
        if (a.progress != g_countBefore + 1) return Failed(Fail::CountStill);
        if (Awards()) return Failed(Fail::HostAward);
    }
    Go(St::Name);
}

// The births are named to the guest once each has its element.
void Name() {
    for (const ue_wrap::CachedObjRef& r : g_born) {
        void* const a = r.Get();
        if (!a || !EidOf(a)) {
            if (Late()) Invalid(Miss::BornNoEid);
            return;
        }
    }
    for (size_t i = 0; i < g_born.size(); ++i) SendId(static_cast<uint32_t>(i) + 1, EidOf(g_born[i].Get()));
    Expect(Word::Held);
    Send(Word::Born, static_cast<uint32_t>(g_born.size()));
    Go(St::HeldWait);
}

}  // namespace

void HostTick(coop::net::Session& s) {
    Drain();
    if (Over()) return;
    switch (g_st) {
    case St::WaitGuest: {
        if (!s.IsSlotWorldReady(kGuestSlot)) return;   // the rig's own limits cover a guest that never joins
        if (!g_since) g_since = Now();
        if (!g_got[static_cast<size_t>(Word::Arrived)]) {
            if (Late(kWalkBoundMs)) Invalid(Miss::GuestNeverReady);
            return;
        }
        const uint32_t arg = g_arg[static_cast<size_t>(Word::Arrived)];
        if (!(arg & 1u)) return Invalid(Miss::GuestWalk);
        g_guestWatch = (arg & 2u) != 0;
        ue_wrap::FVector me{}, guest{};
        // A guest who joins beside the host arrives before this machine has made its body.
        if (!MyPlace(me) || !GuestPlace(guest)) {
            if (Late(kWalkBoundMs)) Invalid(Miss::GuestBody);
            return;
        }
        g_dir = FlatDir(guest, me);
        Fact("host starts: the guest's achievement watch live=%d", g_guestWatch ? 1 : 0);
        return Go(St::Lay);
    }
    case St::Lay: return Lay();
    case St::Rest: return Rest();
    case St::HostTap: return HostTapped();
    case St::GuestWait:
        if (!Answered(g_step == kStepPlain ? Word::NoAsk : Word::Replied)) {
            if (Late(3 * kBoundMs)) Invalid(Miss::GuestSilent);
            return;
        }
        return Judge();
    case St::Name: return Name();
    case St::HeldWait:
        if (!Answered(Word::Held)) {
            if (Late(3 * kBoundMs)) Invalid(Miss::GuestSilent);
            return;
        }
        Clear();
        return Next();
    }
}

void HostReset() {
    g_st = St::WaitGuest;
    g_since = 0;
    g_step = kStepHostPlain;
    g_guestWatch = false;
    for (size_t i = 0; i < kWords; ++i) g_got[i] = g_arg[i] = 0;
    g_base = 0;
    g_target.Reset();
    g_boxHeight = 0.f;
    g_before.clear();
    g_born.clear();
    g_awardsBefore = 0;
    g_countBefore = 0;
    g_presser.Reset();
}

}  // namespace coop::dev::opening_drill::detail
