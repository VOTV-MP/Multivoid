// coop/dev/npc_rest_drill.cpp -- see coop/dev/npc_rest_drill.h.

#include "coop/dev/npc_rest_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/creatures/npc_pose_rest.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/net/npc_pose_bytes.h"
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
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::npc_rest_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace PR = coop::npc_pose_rest;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;

constexpr const char* kTag      = "npc-rest";
constexpr int         kStepSec  = 120;    // a bound on the other peer's step: INVALID only
constexpr int         kJudgeSec = 5;      // the time the copy is given to follow the step, then it is judged
constexpr int         kSettleMs = 3000;   // the stopped creature's last blends run out
constexpr int         kCountMs  = 10000;
constexpr float       kStepCm   = 300.f;  // the one move, under the drive's snap
constexpr float       kNearCm   = 10.f;
constexpr int         kMany     = 20;     // the kerfurs that stand; the first is the one judged and moved
constexpr float       kApartCm  = 200.f;

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("npc-rest-drill: a game-thread task faulted -- what it was to read stays unread");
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
    OnGT([&] {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), at)) return;
        for (int i = 0; i < kMany; ++i) {   // five to a row, away from the first
            void* const actor = coop::dev::spawn_npc::SpawnAt(
                L"kerfurOmega_C", {at.X + 250.f + kApartCm * static_cast<float>(i / 5), at.Y - kApartCm * static_cast<float>(i % 5), at.Z + 20.f});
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
    ::Sleep(kSettleMs);
    PR::Counts before, after;
    uint64_t bytes = 0;
    OnGT([&] { before = PR::CountsOf(eid); bytes = coop::net::npc_pose_bytes::Built(); });
    ::Sleep(kCountMs);
    ue_wrap::FVector to{};
    bool moved = false;
    OnGT([&] {
        after = PR::CountsOf(eid);
        bytes = coop::net::npc_pose_bytes::Built() - bytes;
        moved = PlaceOf(eid, to) && E::SetActorLocation(actors[0], {to.X, to.Y + kStepCm, to.Z}) && PlaceOf(eid, to);
    });
    const uint32_t offered = after.offered - before.offered, due = after.due - before.due;
    UE_LOGI("npc-rest-drill: HOST kerfur eid=%u stood still: %u of %u poses due", eid, due, offered);
    UE_LOGI("npc-rest-drill: HOST MEASURE %d kerfurs standing: the creature stream took %llu B/s to each guest", kMany,
            static_cast<unsigned long long>(bytes * 1000 / kCountMs));
    if (!moved || offered < 100) {
        RV::Say(kTag, RV::Outcome::Invalid, "the kerfur was not moved (%d) or its poses were not offered (%u)", moved ? 1 : 0, offered);
        return;
    }
    char text[128];
    std::snprintf(text, sizeof(text), "%u %.1f %.1f %.1f", eid, to.X, to.Y, to.Z);
    PS::Mark("stepped", text);
    std::string word;
    if (!PS::AwaitText("followed", word, kStepSec)) return;
    const bool quiet = due * 3 < offered, followed = word == "ok";
    RV::Say(kTag, quiet && followed ? RV::Outcome::Pass : RV::Outcome::Fail,
            "a kerfur standing still: %u of %u poses due; the client's copy %s its step", due, offered,
            followed ? "followed" : "did not follow");
}

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
        }))
        return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("stepped", text, 2 * kStepSec)) return;
    unsigned eid = 0;
    ue_wrap::FVector to{};
    if (std::sscanf(text.c_str(), "%u %f %f %f", &eid, &to.X, &to.Y, &to.Z) != 4) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's step did not read");
        return;
    }
    const bool followed = WaitGT("the copy at the host's place", kJudgeSec, [&] {
        ue_wrap::FVector at{};
        return PlaceOf(eid, at) && Near(at, to);
    }, true);
    ue_wrap::FVector at{};
    OnGT([&] { PlaceOf(eid, at); });
    UE_LOGI("npc-rest-drill: CLIENT copy eid=%u at (%.0f,%.0f,%.0f), the host's at (%.0f,%.0f,%.0f)", eid, at.X, at.Y, at.Z,
            to.X, to.Y, to.Z);
    PS::Mark("followed", followed ? "ok" : "-");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::npc_rest_drill
