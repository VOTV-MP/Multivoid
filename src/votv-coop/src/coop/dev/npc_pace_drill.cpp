// coop/dev/npc_pace_drill.cpp -- see coop/dev/npc_pace_drill.h.

#include "coop/dev/npc_pace_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/creatures/npc_mirror_pace.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::npc_pace_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace PC = coop::npc_mirror_pace;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;

constexpr const char* kTag      = "npc-pace";
constexpr int         kStepSec  = 120;      // a bound on the other peer's step: INVALID only
constexpr int         kPoseSec  = 30;       // a bound on the host's last pose reaching the copy: INVALID only
constexpr uint32_t    kApplyBy  = 300;      // the frames by which the last pose is on a copy: its repeats last 0.3 s at any rate
constexpr uint32_t    kFewest   = 50;       // the fewest frames a walk is judged on
constexpr int         kSettleMs = 1000;     // the walk is on its way before its frames are counted
constexpr int         kCountMs  = 5000;
constexpr int         kWalkSec  = 30;       // a walk's bound; it ends when the client has counted
constexpr float       kStepCm   = 3.f;      // a walk's step, every 15 ms or so
constexpr float       kOffCm    = 15000.f;  // the far walk's distance
constexpr float       kNearCm   = 10.f;
constexpr float       kZoomDeg  = 15.f;     // a zoom that brings the far walk within the near distance
constexpr int         kMany     = 20;       // the kerfurs walked together; the first is the one judged
constexpr float       kApartCm  = 200.f;

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("npc-pace-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`. With `judged`, a miss is the caller's to judge.
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred, bool judged = false) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    }, !judged);
}

uint32_t EidOf(void* actor) {
    std::vector<coop::element::Npc*> all;
    coop::element::NpcMirrors().Snapshot(all);
    for (coop::element::Npc* el : all)
        if (el && el->GetActor() == actor) return static_cast<uint32_t>(el->GetId());
    return 0;
}

bool PlaceOf(uint32_t eid, ue_wrap::FVector& out) {
    coop::element::Npc* const el = coop::element::NpcMirrors().Get(eid);
    void* const actor = el ? el->LiveActor() : nullptr;
    return actor && E::TryGetActorLocation(actor, out);
}

bool Near(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kNearCm * kNearCm;
}

// A kerfur's place in the group, five to a row away from the first's.
ue_wrap::FVector InGroup(const ue_wrap::FVector& first, size_t i) {
    return {first.X + kApartCm * static_cast<float>(i / 5), first.Y + kApartCm * static_cast<float>(i % 5), first.Z};
}

// HOST: walk the kerfurs to and fro from `from`, until the client has counted. False once the client has its verdict,
// and on its silence.
bool WalkUntil(const char* mark, const std::vector<void*>& actors, const ue_wrap::FVector& from) {
    std::string word;
    ue_wrap::FVector at = from;
    float step = kStepCm;
    for (const ULONGLONG until = ::GetTickCount64() + kWalkSec * 1000ull; ::GetTickCount64() < until; ::Sleep(15)) {
        if (std::fabs(at.Y - from.Y) > 300.f) step = at.Y > from.Y ? -kStepCm : kStepCm;
        at.Y += step;
        OnGT([&] { for (size_t i = 0; i < actors.size(); ++i) E::SetActorLocation(actors[i], InGroup(at, i)); });
        if (PS::Peek("judged", word)) return false;
        if (PS::Peek(mark, word)) return true;
    }
    RV::Say(kTag, RV::Outcome::Invalid, "no '%s' from the client while the kerfurs walked", mark);
    return false;
}

void RunHost() {
    if (!WaitGT("the host's world settled and the object index caught up", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    std::vector<void*> actors;
    ue_wrap::FVector home{};
    OnGT([&] {
        if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), home)) return;
        home.X += 400.f;
        for (size_t i = 0; i < kMany; ++i) {
            void* const actor = coop::dev::spawn_npc::SpawnAt(L"kerfurOmega_C", InGroup(home, i));
            void* const movement = actor ? E::GetCharacterMovementComponent(actor) : nullptr;
            if (!movement || !E::SetActorTickEnabled(actor, false) || !E::SetComponentTickEnabled(movement, false)) return;
            actors.push_back(actor);
        }
    });
    if (actors.size() != kMany) {
        RV::Say(kTag, RV::Outcome::Invalid, "only %zu of %d kerfurs could be born and stopped", actors.size(), kMany);
        return;
    }
    uint32_t eid = 0;
    if (!WaitGT("the kerfurs tracked", kStepSec, [&] {
            for (void* a : actors)
                if (EidOf(a) == 0) return false;
            return (eid = EidOf(actors[0])) != 0;
        }))
        return;
    PS::Mark("near", std::to_string(eid));
    if (!WalkUntil("near_counted", actors, home)) return;
    PS::Mark("far", std::to_string(eid));
    if (!WalkUntil("far_counted", actors, {home.X + kOffCm, home.Y, home.Z + 3000.f})) return;
    // The same far walk, looked at through a zoom and then from the copy's own place.
    for (const char* look : {"zoom", "through"}) {
        PS::Mark(look, std::to_string(eid));
        if (!WalkUntil((std::string(look) + "_counted").c_str(), actors, {home.X + kOffCm, home.Y, home.Z + 3000.f})) return;
    }
    ue_wrap::FVector end{};
    bool read = false;
    OnGT([&] { read = PlaceOf(eid, end); });
    if (!read) {
        RV::Say(kTag, RV::Outcome::Invalid, "the kerfur's last place did not read");
        return;
    }
    char text[96];
    std::snprintf(text, sizeof(text), "%.1f %.1f %.1f", end.X, end.Y, end.Z);
    PS::Mark("stopped", text);
    PS::Await("judged", kStepSec);
}

// CLIENT: the host's signal `mark`. False when the host has ended without leaving it, or left nothing within the bound.
bool AwaitHost(const char* mark, std::string& text) {
    bool over = false;
    std::string word;
    return PS::WaitFor(mark, 2 * kStepSec, [&] {
        if (PS::Peek(mark, text)) return true;
        over = PS::Peek("host_over", word);
        return over;
    }) && !over;
}

// CLIENT: the frames the copy was offered and moved on, over kCountMs of the walk `mark` names.
bool CountWalk(const char* mark, const char* done, uint32_t& eid, PC::Counts& out) {
    std::string text;
    if (!AwaitHost(mark, text)) return false;
    eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the kerfurs' copies", kStepSec, [&] {
            std::vector<coop::element::Npc*> all;
            coop::element::NpcMirrors().Snapshot(all);
            ue_wrap::FVector at{};
            return all.size() >= kMany && PlaceOf(eid, at);
        })) return false;
    ::Sleep(kSettleMs);
    OnGT([&] { PC::Watch(eid); });
    ::Sleep(kCountMs);
    OnGT([&] { out = PC::Watched(); PC::Watch(0); });
    size_t copies = 0;
    OnGT([&] {
        std::vector<coop::element::Npc*> all;
        coop::element::NpcMirrors().Snapshot(all);
        copies = all.size();
    });
    UE_LOGI("npc-pace-drill: CLIENT MEASURE %s: %zu copies took %.0f us a frame over %u frames", mark, copies,
            out.offered ? static_cast<double>(out.copiesUs) / out.offered : 0.0, out.offered);
    PS::Mark(done);
    return true;
}

// CLIENT: one walk's verdict, where its counts are in. False when it ends the drill.
bool Judged(const char* walk, const PC::Counts& c, bool held) {
    if (c.offered >= kFewest && held) return true;
    RV::Say(kTag, c.offered < kFewest ? RV::Outcome::Invalid : RV::Outcome::Fail,
            "on the %s walk the copy was moved on %u of %u frames", walk, c.due, c.offered);
    return false;
}

// CLIENT: the player's own view back on every way out.
struct ViewBack {
    ~ViewBack() {
        OnGT([] {
            void* const me = coop::players::Registry::Get().Local();
            void* const pc = E::GetController(me);
            E::SetLockedFov(pc, 0.f);
            E::SetViewTargetWithBlend(pc, me, 0.f);
        });
    }
};

// CLIENT: whether the copy ends at the host's place `to`, decided by its own drive: once the newest pose is its target,
// it has either arrived, or a move a frame skipped never landed.
void JudgeStand(uint32_t eid, const ue_wrap::FVector& to, const char* walks) {
    if (!WaitGT("the host's last pose on the copy", kPoseSec, [&] {
            coop::element::Npc* const el = coop::element::NpcMirrors().Get(eid);
            return el && Near(el->TargetPosition(), to);
        }))
        return;
    OnGT([&] { PC::Watch(eid); });
    bool arrived = false, there = false;
    const bool decided = WaitGT("the copy's frames after the last pose", kStepSec, [&] {
        coop::element::Npc* const el = coop::element::NpcMirrors().Get(eid);
        ue_wrap::FVector at{};
        arrived = el && el->Reached() && PlaceOf(eid, at);
        if (arrived) there = Near(at, to);
        return arrived || PC::Watched().offered >= kApplyBy;
    });
    OnGT([&] { PC::Watch(0); });
    if (!decided) return;
    RV::Say(kTag, there ? RV::Outcome::Pass : RV::Outcome::Fail, "%s, and %s", walks,
            there      ? "the copy stands at the host's last place"
            : arrived  ? "the copy does not stand at the host's last place"
                       : "a skipped move never landed");
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
        }))
        return;
    PS::Mark("client_ready");
    uint32_t eid = 0;
    PC::Counts close, distant, zoomed, through;
    if (!CountWalk("near", "near_counted", eid, close) || !Judged("near", close, close.due == close.offered)) return;
    if (!CountWalk("far", "far_counted", eid, distant) || !Judged("far", distant, distant.due * 3 <= distant.offered))
        return;
    {
        const ViewBack viewBack;
        bool looked = false;
        OnGT([&] { looked = E::SetLockedFov(E::GetController(coop::players::Registry::Get().Local()), kZoomDeg); });
        if (!looked) {
            RV::Say(kTag, RV::Outcome::Invalid, "the view could not be zoomed");
            return;
        }
        if (!CountWalk("zoom", "zoom_counted", eid, zoomed) || !Judged("zoom", zoomed, zoomed.due == zoomed.offered))
            return;
        OnGT([&] {
            void* const pc = E::GetController(coop::players::Registry::Get().Local());
            coop::element::Npc* const el = coop::element::NpcMirrors().Get(eid);
            looked = E::SetLockedFov(pc, 0.f) && el && E::SetViewTargetWithBlend(pc, el->LiveActor(), 0.f);
        });
        if (!looked) {
            RV::Say(kTag, RV::Outcome::Invalid, "the view could not be taken to the copy's place");
            return;
        }
        if (!CountWalk("through", "through_counted", eid, through) ||
            !Judged("through", through, through.due == through.offered))
            return;
    }
    std::string text;
    ue_wrap::FVector to{};
    if (!AwaitHost("stopped", text)) return;
    if (std::sscanf(text.c_str(), "%f %f %f", &to.X, &to.Y, &to.Z) != 3) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's last place did not read");
        return;
    }
    char walks[192];
    std::snprintf(walks, sizeof(walks), "the near copy was moved on %u of %u frames, the far one on %u of %u, on %u of "
                  "%u through a zoom and on %u of %u seen from its place", close.due, close.offered, distant.due,
                  distant.offered, zoomed.due, zoomed.offered, through.due, through.offered);
    JudgeStand(eid, to, walks);
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    // Each peer says when it has ended, however it ended: the other waits out no bound after it.
    if (harness::autotest::IsClientRole()) {
        RunClient();
        PS::Mark("judged");
    } else {
        RunHost();
        PS::Mark("host_over");
    }
    return 0;
}

}  // namespace coop::dev::npc_pace_drill
