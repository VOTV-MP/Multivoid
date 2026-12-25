// coop/dev/drill_creature_stage.cpp -- see drill_creature_stage.h.

#include "drill_creature_stage.h"

#include "drill_turns.h"  // the two-peer turns (src-local)

#include "harness/session_runtime.h"

#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns: the element, in the spawn's call
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_hold.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/set_clock.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hit_intent.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/int_objects.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <cmath>
#include <vector>

namespace coop::dev::drill_stage {
namespace {

namespace TU = coop::dev::drill_turns;
namespace PS = harness::autotest::peer_signal;
namespace PL = coop::players;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DH = coop::dev::drill_hold;
namespace EL = coop::element;
using ue_wrap::FVector;

constexpr wchar_t kGuardMember[] = L"startInvinc";
constexpr float kStruckAboveCm = 40.f;

int g_invinc = -1;  // what startInvinc held before the guard

// Turns this player's view to the mirror and strikes it once, as mainPlayer_C::attack calls it. The view goes first,
// for the host judges the swing by the aim the pose stream carries. The point struck is above the actor's origin: a
// real swing's trace never ends on the origin, and some of what a creature shows is placed there.
bool StruckPoint(void* creature, FVector& out) {
    if (!creature || !E::TryGetActorLocation(creature, out)) return false;
    out.Z += kStruckAboveCm;
    return true;
}

// `away` looks from the struck point exactly the other way: the host refuses that swing.
std::string Swing(const std::wstring& cls, bool away) {
    ue_wrap::CachedObjRef mirror;
    if (!TU::Poll("the creature's mirror", 30, [&] {
            if (void* const m = MirrorOf(cls)) mirror.Set(m);
            return mirror.Get() != nullptr;
        }))
        return "INVALID no mirror of the creature";
    const auto face = [&] {
        void* const m = mirror.Get();
        void* const me = PL::Registry::Get().Local();
        void* const ctrl = me ? E::GetController(me) : nullptr;
        FVector at{};
        if (!ctrl || !StruckPoint(m, at)) return;
        const FVector eye = E::GetCameraLocation();
        E::SetControlRotation(ctrl, away ? coop::director::LookAt(at, eye) : coop::director::LookAt(eye, at));
    };
    TU::OnGT(face);
    if (!Frames(30)) return "INVALID no frames were counted";
    bool struck = false;
    TU::OnGT([&] {
        face();
        void* const m = mirror.Get();
        ue_wrap::weapon_catalog::Swing sw;
        FVector at{};
        if (ue_wrap::weapon_catalog::Lookup(kAxeItem, sw) && sw.canSwing && StruckPoint(m, at))
            struck = ue_wrap::int_objects::InvokeAddDamage(m, PL::Registry::Get().Local(), sw.maxDamage, at, FVector{});
    });
    return struck ? "ok" : "INVALID the swing did not run";
}

}  // namespace

void* Puppet() {
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// Frames, not time, so that the engine ticked between two readings.
bool Frames(int n) {
    const uint64_t from = coop::dev::frame_gaps::Serial();
    return TU::Poll("the next frames", 5, [&] { return coop::dev::frame_gaps::Serial() >= from + n; });
}

bool GuestReady() {
    return PL::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* MirrorOf(const std::wstring& cls) {
    std::vector<EL::Npc*> mirrors;
    EL::NpcMirrors().Snapshot(mirrors);
    void* const me = PL::Registry::Get().Local();
    FVector mine{}, at{};
    if (!me || !E::TryGetActorLocation(me, mine)) return nullptr;
    void* nearest = nullptr;
    float best = 0.f;
    for (EL::Npc* n : mirrors) {
        void* const actor = n ? n->LiveActor() : nullptr;
        if (!actor || R::ClassNameOf(actor) != cls || !E::TryGetActorLocation(actor, at)) continue;
        const float d = (at.X - mine.X) * (at.X - mine.X) + (at.Y - mine.Y) * (at.Y - mine.Y);
        if (!nearest || d < best) {
            nearest = actor;
            best = d;
        }
    }
    return nearest;
}

bool GuardSelf(bool on) {
    void* const me = PL::Registry::Get().Local();
    if (on) return DH::Hold(me, kGuardMember, g_invinc, 0, TU::Tag());
    DH::Put(me, kGuardMember, g_invinc, TU::Tag());
    return true;
}

std::string GuestCommand(const std::string& command) {
    const std::string kSwing = "swing ", kBackswing = "backswing ";
    if (command == "guard" || command == "unguard") {
        bool ok = false;
        TU::OnGT([&] { ok = GuardSelf(command == "guard"); });
        return ok ? "ok" : "INVALID startInvinc would not hold";
    }
    if (command == "axe") {
        bool took = false;
        TU::OnGT([&] { took = coop::dev::drill_hand::TakeIntoHandNow(kAxeItem, L"prop_axe_C"); });
        return took ? "ok" : "INVALID the axe could not be taken";
    }
    if (command.compare(0, kSwing.size(), kSwing) == 0)
        return Swing(std::wstring(command.begin() + kSwing.size(), command.end()), false);
    if (command.compare(0, kBackswing.size(), kBackswing) == 0)
        return Swing(std::wstring(command.begin() + kBackswing.size(), command.end()), true);
    return {};
}

bool HostUp() {
    if (TU::Poll("the host's player and a settled world", 600, [] {
            return PL::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return true;
    TU::Invalid("the host's world never settled");
    return false;
}

bool GuestAlive() {
    if (TU::Poll("the guest alive in the world", 900, [] {
            return harness::session_runtime::Session().IsSlotWorldReady(1) &&
                   PL::Registry::Get().LifeOf(1) == PL::PuppetLife::Alive && Puppet();
        }))
        return PS::Await(TU::HelloName().c_str(), 300);
    TU::Invalid("the guest never stood in the world");
    return false;
}

// A coloured wisp that lands under a high sun fades out and destroys itself.
bool Night() {
    const auto low = [] {
        float height = 1.f;
        return ue_wrap::daynightcycle::ReadSunHeight(height) && height <= 0.35f;
    };
    bool already = false;
    TU::OnGT([&] { already = low(); });
    if (already) return true;
    for (const float part : {0.f, 0.95f, 0.05f, 0.5f, 0.25f, 0.75f}) {
        bool wrote = false;
        TU::OnGT([&] { wrote = coop::dev::set_clock::ApplyTimeFraction(part); });
        if (wrote && TU::Poll("the sun to stand low", 3, low)) return true;
    }
    TU::Invalid("no time of day tried gives a low sun");
    return false;
}

// At the body's own height, as creature_hit_drill does: a new game's players stand metres above the nearest NavMesh,
// and a creature under their floor neither sees nor reaches them.
bool PlaceAhead(void* of, float cm, FVector& out, float turn) {
    void* const me = PL::Registry::Get().Local();
    FVector at{};
    ue_wrap::FRotator rot{};
    if (!of || !me || !E::TryGetActorLocation(of, at) || !E::TryGetActorRotation(of, rot)) return false;
    const float yaw = (rot.Yaw + turn) * 0.0174533f;
    out = {at.X + cm * std::cos(yaw), at.Y + cm * std::sin(yaw), at.Z};
    FVector ground{};
    if (E::ProjectToNav(me, out, {300.f, 300.f, 150.f}, &ground)) out = {ground.X, ground.Y, ground.Z + 100.f};
    return true;
}

bool StandAt(const wchar_t* cls, const wchar_t* path, const FVector& want, void*& actor, void (*spawned)(void*),
             void (*beforeFinish)(void*)) {
    ue_wrap::asset_load::LoadObjectByPath(path);
    actor = coop::dev::spawn_npc::SpawnAt(cls, want, beforeFinish);
    if (!actor) return false;
    if (spawned) spawned(actor);
    coop::npc_world_enum::DrainPendingExSpawns();
    return EL::Registry::Get().EidForActor(actor) != EL::kInvalidId;
}

bool Strike(const wchar_t* cls, const char* what) {
    static bool s_axe = false;
    if (!s_axe) {
        if (!TU::Asked("axe", 90)) return false;
        s_axe = true;
        if (!TU::Poll("the host to see the guest's axe", 60,
                      [] { return coop::hand_item::HeldItem(1) == kAxeItem; })) {
            TU::Invalid("the host never saw the axe in the guest's hand");
            return false;
        }
    }
    const std::wstring name(cls);
    const std::string command = "swing " + std::string(name.begin(), name.end());
    uint32_t before = 0;
    TU::OnGT([&] { before = coop::hit_intent::AppliedCount(); });
    // The creature walks, so a swing may find it out of reach: the guest turns and swings again.
    for (int attempt = 0; attempt < 30; ++attempt) {
        if (!TU::Asked(command, 90)) return false;
        if (TU::Poll("the host to apply the hit", 1, [&] { return coop::hit_intent::AppliedCount() > before; }))
            return true;
    }
    TU::Invalid("no swing of the guest's was applied to the %s", what);
    return false;
}

}  // namespace coop::dev::drill_stage
