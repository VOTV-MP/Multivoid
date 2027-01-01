// coop/dev/furfur_drill_client.cpp -- a guest's side of the Furfur drill: it says when its world is ready, then carries
// out the host's newest order and answers it once.

#include "furfur_drill_detail.h"

#include "coop/creatures/furfur_copy.h"
#include "coop/creatures/furfur_dream.h"
#include "coop/creatures/furfur_toilet.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/death_revive.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/world/daynightcycle.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::furfur_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace F = ue_wrap::furfur;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// An order comes behind the state it speaks of, on the one ordered lane: a guest told no showing by then is told none.
// One it was told that it has not drawn this long after says nothing of the lane.
constexpr int kSettleTicks = 600;
// A look's and a copy's answers: 1 as wanted, 0 the wrong player's eyes, and these.
constexpr uint32_t kToldNone = 2, kCannotJudge = 3;

struct Guest {
    bool hello = false;
    uint32_t read = 0;  // markers of the tag read
    bool have = false, answered = false;
    Word order{};
    int phase = 0, ticks = 0;
    ue_wrap::CachedObjRef target;
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    ToiletWatch watch;
    uint32_t vanishes0 = 0;
    int dreamers0 = 0, bones0 = 0;
} g;

void Answer(coop::net::Session& s, uint32_t value) {
    g.answered = true;
    DM::Send(s, DM::Tag::kFurfur, AnswerWord(g.order.cmd, g.order.slot, g.order.seq, value));
    Fact("answered order %u with %u", static_cast<unsigned>(g.order.cmd), value);
}

// The shown Furfur of the order, looked for every tenth tick until there is one.
void* Target() {
    void* f = g.target.Get();
    if ((!f || F::IsHidden(f)) && g.ticks % 10 == 0) {
        f = FindShown();
        g.target.Set(f);
    }
    return f && !F::IsHidden(f) ? f : nullptr;
}

float Apart(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void CannotJudge(coop::net::Session& s, const char* why) {
    Fact("the copy cannot be judged: %s", why);
    Answer(s, kCannotJudge);
}

// The order's shown copy, answering for it when there is none to be had: told none, or told and never drawn.
void* ShownCopy(coop::net::Session& s) {
    const bool told = coop::furfur_copy::DevRead().shows > 0;
    void* const f = told ? Target() : nullptr;
    if (f || g.answered) return f;
    if (!told) Answer(s, kToldNone);
    else if (g.ticks > kSettleTicks) CannotJudge(s, "it was told it shows, and no copy is drawn");
    return nullptr;
}

// Walk near, face, then judge whose the copy's eyes are.
void NearLook(coop::net::Session& s) {
    if (g.phase == 0) {
        void* const f = ShownCopy(s);
        if (!f) return;
        g.walk = WalkNear(f);
        g.phase = 1;
        g.ticks = 0;
        return;
    }
    if (g.phase == 1) {
        const int state = g.walk ? g.walk->state.load() : 2;
        if (state == 0) return;
        if (state == 2) Fact("the walk near it failed: looking from here");
        g.phase = 2;
        g.ticks = 0;
        return;
    }
    void* const f = ShownCopy(s);
    if (!f) return;
    Face(f);
    if (g.answered || !Rendered(f)) return;
    coop::RemotePlayer* const one = coop::players::Registry::Get().Puppet(1);
    void* const body = one ? one->GetActor() : nullptr;
    ue_wrap::FVector at{}, puppet{};
    if (!body || !F::AnimLookAt(f, at) || !E::TryGetActorLocation(body, puppet)) return;
    const ue_wrap::FVector own = E::GetCameraLocation();
    if (Apart(own, puppet) < 300.f) {
        if (g.ticks > kSettleTicks) CannotJudge(s, "this player stands on guest 1");
        return;
    }
    const float onOne = Apart(at, puppet), onOwn = Apart(at, own);
    if (onOne < 200.f) Answer(s, 1);
    else if (onOwn < 200.f) Answer(s, 0);
    else if (g.ticks > kSettleTicks) CannotJudge(s, "its eyes are on neither player");
}

void Kill(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    bool ragdoll = false, dead = false, invinc = true;
    const bool read = E::ReadMainPlayerRagdollState(me, ragdoll, dead);
    if (g.phase == 0) {
        if (!coop::net_pump::IsWorldSettled() || coop::death_revive::ArmReadyAfterPawnMs() < 0 ||
            !E::ReadMainPlayerStartInvinc(me, invinc) || invinc)
            return;
        E::InvokeMainPlayerKill(me);
        g.phase = 1;
        return;
    }
    if (g.phase == 1 && read && dead) g.phase = 2;
    else if (g.phase == 2 && read && !dead && !ragdoll) Answer(s, 1);
}

void Skull(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g.phase == 0) {
        g.phase = 1;
        Fact("a wend skull in this hand (ok=%d)",
             coop::dev::drill_hand::TakeIntoHandNow(L"animalhead_0", L"prop_wendSkull_C") ? 1 : 0);
        return;
    }
    // A frame on: the hand took it.
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(me), L"simulateDrop");
    ue_wrap::ParamFrame fr(fn);
    const bool ran = fn && fr.valid() && fr.Set<bool>(L"dontCollect", true) && ue_wrap::Call(me, fr);
    Answer(s, ran ? 1 : 0);
}

void Use(coop::net::Session& s) {
    namespace V = ue_wrap::vitals;
    if (g.phase == 0) {
        int32_t hour = -1, minute = -1, day = -1;
        if (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day) || hour != 3 || minute != 33) return;
        void* const me = coop::players::Registry::Get().Local();
        void* const toilet = FirstToilet();
        void* const cls = me && toilet ? R::ClassOf(toilet) : nullptr;
        void* const fn = cls ? R::FindDispatchFunctionCached(cls, L"actionOptionIndex") : nullptr;
        ue_wrap::ParamFrame fr(fn);
        // Not asleep on its feet and able to: what the game's use of a toilet needs to reach its 03:33 branch.
        if (!fn || !fr.valid() || !V::Write(V::Field::Pooped, 0.f) || !V::Write(V::Field::Sleep, 50.f) ||
            !fr.Set<void*>(L"player", me) || !fr.Set<uint8_t>(L"action", 0) || !ue_wrap::Call(toilet, fr))
            return;
        Fact("used the toilet at 3:33");
        g.phase = 1;
        return;
    }
    if (g.watch.count >= 1) Answer(s, 1);
}

void Report(coop::net::Session& s) {
    const auto told = coop::furfur_copy::DevRead();
    const int bones = CountBones() - g.bones0;
    if (g.phase == 0) {
        if (told.vanishes > g.vanishes0 && bones >= 2) {
            g.phase = 1;
            g.ticks = 0;
        }
        return;
    }
    if (g.ticks < 30) return;
    const auto clamp = [](int n) { return static_cast<uint32_t>((std::max)(0, (std::min)(n, 3))); };
    Answer(s, clamp(CountDreamers() - g.dreamers0) | (clamp(bones) << 2) | (clamp(g.watch.count) << 4) |
                  (clamp(told.slot) << 6));
}

void Run(coop::net::Session& s) {
    ++g.ticks;
    if (g.watch.on && g.ticks % 5 == 0) g.watch.Look();
    // A faced or turned-from Furfur is held after the answer: the host's next legs rest on it.
    if (g.order.cmd == Cmd::Face) {
        if (void* const f = Target()) {
            Face(f);
            if (!g.answered && Rendered(f)) Answer(s, 1);
        }
        return;
    }
    if (g.order.cmd == Cmd::NearLook) {
        NearLook(s);
        return;
    }
    if (g.order.cmd == Cmd::Away) {
        void* const f = g.target.Get();
        if (f) TurnAway(f);
        if (!g.answered && g.ticks > 5 && (!f || !Rendered(f))) Answer(s, 1);
        return;
    }
    if (g.answered) return;
    switch (g.order.cmd) {
    case Cmd::Base:
        g.vanishes0 = coop::furfur_copy::DevRead().vanishes;
        g.dreamers0 = CountDreamers();
        g.bones0 = CountBones();
        Answer(s, 1);
        break;
    case Cmd::Dream:
        if (g.ticks > 10) Answer(s, coop::furfur_dream::TakeDream() ? 1 : 0);
        break;
    case Cmd::Copy:
        if (ShownCopy(s)) Answer(s, 1);
        break;
    case Cmd::Kill:
        Kill(s);
        break;
    case Cmd::Skull:
        Skull(s);
        break;
    case Cmd::Watch: {
        ue_wrap::FVector at{};
        void* const toilet = FirstToilet();
        const bool ok = toilet && E::TryGetActorLocation(toilet, at);
        g.watch = ToiletWatch{};
        g.watch.at = at;
        g.watch.on = ok;
        Answer(s, ok ? 1 : 0);
        break;
    }
    case Cmd::Count:
        Answer(s, static_cast<uint32_t>((std::min)(g.watch.count, 3)));
        break;
    case Cmd::Use:
        Use(s);
        break;
    case Cmd::Report:
        Report(s);
        break;
    case Cmd::Ask:
        if (void* const toilet = FirstToilet()) {
            coop::furfur_toilet::Ask(toilet);
            Answer(s, 1);
        }
        break;
    default:
        break;
    }
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    const int me = coop::players::Registry::Get().LocalPeerId();
    if (!g.hello) {
        g.hello = DM::Send(s, DM::Tag::kFurfur, AnswerWord(Cmd::Hello, me, 0, 1));
        return;
    }
    for (const uint32_t n = DM::Count(DM::Tag::kFurfur); g.read < n; ++g.read) {
        const Word w = ReadWord(DM::TokenAt(DM::Tag::kFurfur, g.read));
        if (w.answer || w.slot != me) continue;
        if (g.walk) coop::director::CancelBackgroundWalk(*g.walk);
        g.walk.reset();
        g.order = w;
        g.have = true;
        g.answered = false;
        g.phase = 0;
        g.ticks = 0;
    }
    if (g.have && g.order.cmd != Cmd::End) Run(s);
}

}  // namespace coop::dev::furfur_drill::detail
