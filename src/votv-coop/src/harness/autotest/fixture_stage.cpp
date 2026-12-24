// harness/autotest/fixture_stage.cpp -- see harness/autotest/fixture_stage.h.

#include "fixture_stage.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_hold.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/world_load_episode.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"   // GetAttachParentActor
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <sstream>

namespace harness::autotest::fixture_stage {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;

constexpr float kFixtureAheadCm = 120.f;   // the fixture stands this far in front of the player, on level ground
constexpr float kFixtureClearCm = 60.f;    // the line to the fixture's spot runs this far past it: no wall within its reach
constexpr float kFixtureAboveFloorCm = 20.f;   // its spawn point above the floor the trace found (the body's centre is about 90)
constexpr float kFloorSearchCm = 300.f;    // the floor trace runs this far below the body's centre

const char* g_tag = "fixture";
const char* g_arm = "";

// The body of the player in `slot`, on the game thread: the host's own player, or a client's puppet once it stands (spawned
// and given its first pose, before which its position is the spawn placeholder).
bool BodyOf(int slot, void*& body, ue_wrap::FVector& at) {
    body = nullptr;
    if (slot == 0) body = coop::players::Registry::Get().Local();
    else if (coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot)))
        body = rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
    return body && ue_wrap::engine::TryGetActorLocation(body, at);
}

// The nearest point of the prop's colliding bounds to `from` (the box clamped), and its distance. False without bounds.
bool NearestSurface(void* prop, const ue_wrap::FVector& from, ue_wrap::FVector& nearest, float& dist) {
    ue_wrap::FVector o{}, e{};
    if (!ue_wrap::engine::GetActorBounds(prop, true, o, e)) return false;
    auto clampTo = [](float v, float c, float h) { return v < c - h ? c - h : v > c + h ? c + h : v; };
    nearest = {clampTo(from.X, o.X, e.X), clampTo(from.Y, o.Y, e.Y), clampTo(from.Z, o.Z, e.Z)};
    const float dx = nearest.X - from.X, dy = nearest.Y - from.Y, dz = nearest.Z - from.Z;
    dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    return true;
}

}  // namespace

void Begin(const char* tag, const char* arm) {
    g_tag = tag;
    g_arm = arm;
}

void Verdict(RV::Outcome outcome, const char* fmt, ...) {
    char reason[448] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(reason, sizeof(reason), fmt, args);
    va_end(args);
    for (char* c = reason; *c; ++c)
        if (*c == '\n' || *c == '\r') *c = ' ';
    RV::Say(g_tag, outcome, "%s: %s", g_arm, reason);
    if (outcome != RV::Outcome::Pass) PS::Mark("abort", reason);
}

bool Aborted() {
    std::string s;
    return PS::Peek("abort", s);
}

bool WaitText(const char* name, std::string& out, int seconds) {
    return Wait(name, seconds, [&] { return PS::Peek(name, out); });
}

bool HostWorldUp() {
    return Wait("the host's player", 240, [] {
               void* pawn = nullptr;
               OnGameThread([&] { pawn = coop::players::Registry::Get().Local(); });
               return pawn != nullptr;
           }) &&
           Wait("the host's world settled", 120, [] {
               bool settled = false;
               OnGameThread([&] {
                   settled = coop::host_world_settle::Settled() && ue_wrap::object_index::IsSeeded() &&
                             ue_wrap::object_index::Backlog() == 0;
               });
               return settled;
           });
}

bool HostPuppetUp() {
    return Wait("the announced world", 480, [] {
               bool ready = false;
               OnGameThread([&] { ready = coop::net_pump::HasAnnouncedWorldReady(); });
               return ready;
           }) &&
           Wait("the host's puppet", 60, [] {
               bool have = false;
               OnGameThread([&] {
                   coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(0);
                   have = p && p->valid();
               });
               return have;
           }) &&
           Wait("the reconcile window over", kStepSec, [] {
               bool over = false;
               OnGameThread([&] { over = !coop::world_load_episode::InReconcileWindow(); });
               return over;
           });
}

std::string Encode(const Target& t) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%.1f %.1f %.1f %ls %ls", t.at.X, t.at.Y, t.at.Z, t.cls.c_str(), t.key.c_str());
    return buf;
}

bool Decode(const std::string& s, Target& t) {
    std::istringstream in(s);
    std::string cls, key;
    if (!(in >> t.at.X >> t.at.Y >> t.at.Z >> cls >> key)) return false;
    t.cls.assign(cls.begin(), cls.end());
    t.key.assign(key.begin(), key.end());
    return true;
}

void* FindProp(const Target& t) {
    for (void* p : R::FindObjectsByClass(t.cls.c_str()))
        if (R::IsLive(p) && ue_wrap::prop::GetInteractableKeyString(p) == t.key) return p;
    return nullptr;
}

bool StillThere(const Target& t) {
    bool there = false;
    OnGameThread([&] { there = FindProp(t) != nullptr; });
    return there;
}

bool SpawnInFront(int slot, const wchar_t* classPath, Target& t) {
    if (!Wait("the player's body with a pose", 240, [slot] {
            bool up = false;
            OnGameThread([&] {
                void* b = nullptr;
                ue_wrap::FVector l{};
                up = BodyOf(slot, b, l);
            });
            return up;
        }))
        return false;
    void* fixture = nullptr;
    ue_wrap::FVector at{}, me{};
    float yaw = 0.f;
    const char* why = "";
    OnGameThread([&] {
        void* body = nullptr;
        if (!BodyOf(slot, body, me)) {
            why = "the player's body went away";
            return;
        }
        const ue_wrap::FVector f = ue_wrap::engine::GetActorForwardVector(body);
        const uint8_t types[2] = {0, 1};   // WorldStatic, WorldDynamic: the set LineBlockedStatDyn traces
        ue_wrap::trace::Hit wall, floor;
        const float reach = kFixtureAheadCm + kFixtureClearCm;
        const ue_wrap::FVector past = {me.X + f.X * reach, me.Y + f.Y * reach, me.Z};
        const ue_wrap::FVector above = {me.X + f.X * kFixtureAheadCm, me.Y + f.Y * kFixtureAheadCm, me.Z};
        const bool wallRan = ue_wrap::trace::LineHitForObjects(body, me, past, types, 2, nullptr, 0, &wall);
        const bool floorRan = ue_wrap::trace::LineHitForObjects(body, above, {above.X, above.Y, above.Z - kFloorSearchCm}, types, 2,
                                                                nullptr, 0, &floor);
        UE_LOGI("%hs: HOST traces for the fixture from the body at %.0f,%.0f,%.0f facing %.2f,%.2f: wall ran=%d blocked=%d "
                "by %p (%ls); floor ran=%d blocked=%d at z %.0f", g_tag, me.X, me.Y, me.Z, f.X, f.Y, wallRan ? 1 : 0,
                wall.blocked ? 1 : 0, wall.actor, wall.actor ? R::ClassNameOf(wall.actor).c_str() : L"nothing",
                floorRan ? 1 : 0, floor.blocked ? 1 : 0, floor.point.Z);
        if (!wallRan || !floorRan) { why = "a trace did not run"; return; }
        if (wall.blocked) { why = "a wall stands between the body and the fixture's spot"; return; }
        if (!floor.blocked) { why = "no floor under the fixture's spot"; return; }
        at = {above.X, above.Y, floor.point.Z + kFixtureAboveFloorCm};
        yaw = std::atan2(-f.Y, -f.X) * 57.29578f;   // facing the body
        void* cls = ue_wrap::asset_load::LoadObjectByPath(classPath);
        if (!cls) { why = "the fixture's class did not load"; return; }
        fixture = ue_wrap::engine::SpawnActor(cls, at);
        if (!fixture) { why = "SpawnActor returned null"; return; }
        ue_wrap::engine::SetActorRotation(fixture, ue_wrap::FRotator{0.f, yaw, 0.f});
    });
    if (!fixture) {
        UE_LOGW("%hs: HOST could not spawn the fixture: %s (body at %.0f,%.0f,%.0f, spot %.0f,%.0f,%.0f)", g_tag, why, me.X,
                me.Y, me.Z, at.X, at.Y, at.Z);
        Verdict(RV::Outcome::Invalid, "the fixture could not be spawned in front of slot %d: %s", slot, why);
        return false;
    }
    std::wstring key;
    if (!Wait("the fixture's key", 60, [&] {
            OnGameThread([&] { key = ue_wrap::prop::GetInteractableKeyString(fixture); });
            return !key.empty() && key != L"None";
        }))
        return false;
    OnGameThread([&] {
        ue_wrap::engine::TryGetActorLocation(fixture, t.at);
        t.cls = R::ClassNameOf(fixture);
        t.key = key;
    });
    UE_LOGI("%hs: HOST spawns the fixture '%ls' key '%ls' at %.0f,%.0f,%.0f (it settled at %.0f,%.0f,%.0f), %.0f cm in front "
            "of slot %d, facing it (yaw %.0f)", g_tag, t.cls.c_str(), t.key.c_str(), at.X, at.Y, at.Z, t.at.X, t.at.Y, t.at.Z,
            kFixtureAheadCm, slot, yaw);
    return true;
}

bool AimAt(const Target& t) {
    coop::director::AimFan fan;
    bool aimed = false, failed = false;
    const char* why = "";
    int polls = 0;
    if (!Wait("the player's own trace takes the prop", kStepSec, [&] {
            OnGameThread([&] {
                void* me = coop::players::Registry::Get().Local();
                void* prop = FindProp(t);
                ue_wrap::FVector at{};
                float d = 0;
                // The camera is turned toward the prop's nearest surface point: the trace is only as long as the player's arm.
                if (!me || !prop || !NearestSurface(prop, ue_wrap::engine::GetCameraLocation(), at, d)) {
                    failed = true;
                    why = "the player or the prop is gone";
                    return;
                }
                // The trace's actor is the prop or a part attached to it.
                void* hit = ue_wrap::engine::ReadMainPlayerHitActor(me);
                void* hitParent = nullptr;
                if (hit && hit != prop) ue_wrap::engine::GetAttachParentActor(hit, hitParent);
                if (polls++ % 30 == 0)
                    UE_LOGI("%hs: aim pose %d: the player's trace hits %p (%ls), the prop is %p, the surface point is %.0f cm "
                            "from the camera", g_tag, fan.Poses(), hit, hit ? R::ClassNameOf(hit).c_str() : L"nothing", prop, d);
                const auto st = fan.Tick(me, at, hit == prop || (hit && hitParent == prop));
                if (st == coop::director::AimFan::State::Failed) {
                    failed = true;
                    why = "the player's trace never took the prop through the whole aim fan";
                    return;
                }
                aimed = st == coop::director::AimFan::State::Aimed;
            });
            return aimed || failed;
        }))
        return false;
    if (failed) {
        Verdict(RV::Outcome::Invalid, "the aim at '%ls' did not take (%s)", t.cls.c_str(), why);
        return false;
    }
    return true;
}

bool HostTakes(Target& t) {
    std::unique_ptr<coop::director::AimedGrab> grab;
    auto state = coop::director::GrabState::Working;
    if (!Wait("the host's hand takes the prop", 60, [&] {
            OnGameThread([&] {
                void* me = coop::players::Registry::Get().Local();
                void* prop = FindProp(t);
                if (!grab && me && prop) grab = std::make_unique<coop::director::AimedGrab>(me, prop);
                if (grab) state = grab->Tick();
            });
            return state != coop::director::GrabState::Working;
        }))
        return false;
    if (state == coop::director::GrabState::Failed) {
        Verdict(RV::Outcome::Invalid, "the host could not take '%ls' into its hand: %s", t.cls.c_str(), grab->Why());
        return false;
    }
    OnGameThread([&] {
        if (void* prop = FindProp(t)) ue_wrap::engine::TryGetActorLocation(prop, t.at);
    });
    return true;
}

bool HostHolds(const Target& t) {
    bool holds = false;
    OnGameThread([&] {
        void* prop = FindProp(t);
        holds = prop && coop::prop_hold::HostHolds(prop);
    });
    return holds;
}

}  // namespace harness::autotest::fixture_stage
