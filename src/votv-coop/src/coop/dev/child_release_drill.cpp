// coop/dev/child_release_drill.cpp -- see coop/dev/child_release_drill.h.

#include "coop/dev/child_release_drill.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_child_release.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/swinger.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::child_release_drill {
namespace {

namespace CR = coop::prop_child_release;
namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SW = ue_wrap::swinger;

constexpr uint64_t kBoundMs = 60000;   // a step that ends on no event is INVALID after this: past a let-go door's coast and wait
constexpr float kAheadCm = 110.f;      // the microwave stands this far ahead of the host, within its hand's reach
constexpr int kTurns = 4;              // a door no aim finds: the microwave is turned a quarter and the aim tried again
// The client's words; the host's marker is the microwave's element id.
enum Word : uint32_t { kParked = 1, kInHand, kWentStill, kWentBound, kWentParent, kNoWait, kNoPhysics };

enum class St { Start, Named, Grab, Held, Judge, Done };
St g_st = St::Start;
uint64_t g_at = 0;
uint32_t g_markBase = 0;
uint32_t g_eid = 0;
bool g_enabled = false;
int g_turn = 0;
ue_wrap::CachedObjRef g_body, g_door;   // this peer's microwave and its door
std::unique_ptr<coop::director::AimedGrab> g_grab;
CR::dev::View g_before;                 // CLIENT: the counts while the door was still in the hand
bool g_waited = false;                  // CLIENT: the let-go door was seen waiting

uint64_t Now() { return ::GetTickCount64(); }
uint32_t Markers() { return DM::Count(DM::Tag::kChildRelease) - g_markBase; }

void Go(St s) {
    g_st = s;
    g_at = Now();
}

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::child_release_drill);
    return on;
}

void Verdict(RV::Outcome o, const char* why) {
    g_grab.reset();
    if (void* const body = g_body.Get(); body && coop::roster::LocalIsHost()) coop::prop_drive_host::Release(body);
    RV::Say("child_release", o, "%s", why);
    Go(St::Done);
}

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Verdict(RV::Outcome::Invalid, why);
}

// The door jointed to `body` that the container lane indexes, so its pose has a name on every peer.
void* DoorOf(void* body) {
    std::vector<std::pair<std::wstring, void*>> lids;
    coop::interactable_sync::ContainerLids(lids);
    for (const auto& lid : lids)
        if (lid.second && R::IsLive(lid.second) && E::ParentActorOf(lid.second) == body) return lid.second;
    return nullptr;
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    void* const body = g_body.Get();
    void* const door = g_door.Get();
    if (g_st != St::Start && g_st != St::Done) {
        if (!me || !body || (g_st != St::Named && !door)) return Verdict(RV::Outcome::Invalid, "the host's microwave left its world");
        // Every tick, as a hook feeds what it ties: the drag's own claim ends with the drag, and the stream must not.
        if (g_eid) coop::prop_drive_host::Claim(body, "child release drill");
    }
    switch (g_st) {
    case St::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) return;
        ue_wrap::FVector at{};
        if (!me || !SW::EnsureResolved() || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector f = E::GetActorForwardVector(me);
        g_body.Set(coop::dev::coffee_drill::detail::SpawnProp(L"prop_microwave_C",
                                                              {at.X + f.X * kAheadCm, at.Y + f.Y * kAheadCm, at.Z}, nullptr));
        if (!g_body.Get()) return Verdict(RV::Outcome::Invalid, "the microwave did not spawn");
        Go(St::Named);
        return;
    }
    case St::Named: {
        const coop::element::ElementId e = coop::element::Registry::Get().EidForActor(body);
        void* const found = DoorOf(body);
        if (e == coop::element::kInvalidId || !found) return Late("the microwave took no element id or its door no lane key");
        if (!SW::CallOpen(found, /*damage=*/false)) return Verdict(RV::Outcome::Invalid, "the door did not open");
        g_door.Set(found);
        g_eid = static_cast<uint32_t>(e);
        DM::Send(s, DM::Tag::kChildRelease, g_eid);
        UE_LOGI("[CHILD-RELEASE] the host stood microwave eid %u and opened its door", g_eid);
        Go(St::Grab);
        return;
    }
    case St::Grab: {
        if (Markers() < 1) return Late("the client never held the microwave under the stream");
        if (!g_grab) g_grab = std::make_unique<coop::director::AimedGrab>(me, door);
        const coop::director::GrabState gs = g_grab->Tick();
        if (gs == coop::director::GrabState::Working) return;
        if (gs == coop::director::GrabState::Grabbed) return Go(St::Held);
        ue_wrap::FRotator rot{};
        if (!g_grab->NoAim() || ++g_turn >= kTurns || !E::TryGetActorRotation(body, rot))
            return Verdict(RV::Outcome::Invalid, g_grab->Why());
        rot.Yaw += 360.f / kTurns;
        E::SetActorRotation(body, rot);
        g_grab.reset();
        return;
    }
    case St::Held:
        if (coop::director::Grabbing(me) != door) return Verdict(RV::Outcome::Invalid, "the host's hand lost the door by itself");
        if (Markers() < 2) return Late("the client never saw the door in the host's hand");
        coop::director::CallOnPlayer(me, L"dropGrabObject");
        UE_LOGI("[CHILD-RELEASE] the host let the door go");
        Go(St::Judge);
        return;
    case St::Judge:
        if (Markers() < 3) return Late("the client did not say what let its door go");
        switch (DM::Last(DM::Tag::kChildRelease)) {
        case kWentStill: return Verdict(RV::Outcome::Pass, "the client's door went once the microwave stood still");
        case kWentBound: return Verdict(RV::Outcome::Fail, "the client's door was held to the bound beside a microwave that stood still");
        case kNoPhysics: return Verdict(RV::Outcome::Fail, "the client's door went and has no physics");
        case kWentParent: return Verdict(RV::Outcome::Invalid, "the microwave's stream ended first");
        default: return Verdict(RV::Outcome::Invalid, "the client's door had nothing to wait for");
        }
    default:
        return;
    }
}

void Answer(coop::net::Session& s, uint32_t word) {
    DM::Send(s, DM::Tag::kChildRelease, word);
    Go(St::Done);
}

// The host's bounds cover every wait of the client's.
void ClientTick(coop::net::Session& s) {
    void* const door = g_door.Get();
    if (g_st != St::Start && g_st != St::Named && g_st != St::Done && !door)
        return Verdict(RV::Outcome::Invalid, "the client's door left its world");
    switch (g_st) {
    case St::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
            Markers() == 0)
            return;
        g_eid = DM::Last(DM::Tag::kChildRelease);
        Go(St::Named);
        return;
    case St::Named: {
        void* const body = coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid));
        void* const found = body && coop::prop_drive_stream::IsParked(body) ? DoorOf(body) : nullptr;
        if (!found) return;
        g_body.Set(body);
        g_door.Set(found);
        DM::Send(s, DM::Tag::kChildRelease, kParked);
        UE_LOGI("[CHILD-RELEASE] the client holds the microwave under the stream");
        Go(St::Grab);
        return;
    }
    case St::Grab:
        if (!coop::prop_drive_host::InAHand(door)) return;
        g_before = CR::dev::Read(door);
        DM::Send(s, DM::Tag::kChildRelease, kInHand);
        Go(St::Held);
        return;
    case St::Held: {
        const CR::dev::View v = CR::dev::Read(door);
        if (v.waiting) {
            g_waited = true;
            return;
        }
        if (coop::prop_drive_host::InAHand(door)) return;
        if (!g_waited && v.afterStill == g_before.afterStill && v.atBound == g_before.atBound) return Answer(s, kNoWait);
        const bool simulates = E::IsComponentSimulatingPhysics(ue_wrap::prop::GetStaticMesh(door));
        UE_LOGI("[CHILD-RELEASE] the client's door went: still +%u, bound +%u, parent +%u, simulating %d",
                v.afterStill - g_before.afterStill, v.atBound - g_before.atBound, v.afterParent - g_before.afterParent,
                simulates ? 1 : 0);
        if (v.atBound != g_before.atBound) return Answer(s, kWentBound);
        if (v.afterStill == g_before.afterStill) return Answer(s, kWentParent);
        return Answer(s, simulates ? kWentStill : kNoPhysics);
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kChildRelease);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_st = St::Start;
    g_eid = 0;
    g_turn = 0;
    g_waited = false;
    g_before = {};
    g_grab.reset();
    g_body.Reset();
    g_door.Reset();
}

}  // namespace coop::dev::child_release_drill
