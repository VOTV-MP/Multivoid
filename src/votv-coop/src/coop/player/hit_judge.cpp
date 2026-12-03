// coop/player/hit_judge.cpp -- see coop/player/hit_judge.h.

#include "coop/player/hit_judge.h"

#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/weapon_catalog.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::hit_judge {
namespace {

namespace E = ue_wrap::engine;
using ue_wrap::FVector;

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// A fun gun's shot (prop_funGun_C and its children, the hitscan ones through its fireBulletPrimary) is a line of 100 m
// from the holder's view that deals the gun's own `damage`; a gun has no list_weapons row. The cap is read from the
// host's copy of the slot's hand item.
constexpr float kGunRangeCm = 10000.f;
bool GunSwing(int slot, ue_wrap::weapon_catalog::Swing& swing) {
    if (!coop::hand_item::HeldClassIsA(static_cast<uint8_t>(slot), L"prop_funGun_C")) return false;
    void* const gun = coop::hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot));
    const int32_t off = gun ? ue_wrap::reflection::FindPropertyOffset(ue_wrap::reflection::ClassOf(gun), L"damage") : -1;
    swing.canSwing = off >= 0;
    swing.length = kGunRangeCm;
    swing.maxDamage = off >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(gun) + off) : 0.f;
    return true;
}

}  // namespace

float FacingCosine(const FVector& aim, const FVector& eye, const FVector& hitLoc) {
    const float dx = hitLoc.X - eye.X, dy = hitLoc.Y - eye.Y, dz = hitLoc.Z - eye.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= kFacingMinCm) return 1.f;
    return (aim.X * dx + aim.Y * dy + aim.Z * dz) / len;
}

bool JudgeHit(int slot, const FVector& eye, const FVector& aim, const FVector& hitLoc, void* target,
              float claimedDamage, float& outDamage, const char*& outReason) {
    outDamage = 0.f;
    ue_wrap::weapon_catalog::Swing swing;
    if (!GunSwing(slot, swing) && !ue_wrap::weapon_catalog::Lookup(coop::hand_item::HeldItem(static_cast<uint8_t>(slot)), swing)) {
        outReason = "weapon table unreadable";
        return false;
    }
    if (!swing.canSwing) {
        outReason = "no swinging item";
        return false;
    }
    if (!(swing.length > 0.f)) {
        outReason = "no reach data";
        return false;
    }

    // Players are Pawns and so stand outside the {WorldStatic, WorldDynamic} set: a body between the eye and the point
    // is not cover. The puppet is the trace's world context and is ignored as its own actor.
    // Alive: the health the puppet's pose stream last carried is above 0 (Registry::LifeOf). MTA refuses a dead shooter
    // on its server's own death state
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CBulletsyncPacket.cpp:165).
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot));
    if (life == coop::players::PuppetLife::None) {
        outReason = "puppet unreadable";
        return false;
    }
    if (life == coop::players::PuppetLife::Dead) {
        outReason = "dead";
        return false;
    }
    void* puppet = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot))->GetActor();

    // Written so that a NaN fails.
    if (!(Dist(eye, hitLoc) <= swing.length + kReachSlackCm)) {
        outReason = "out of reach";
        return false;
    }
    // Source's melee refuses a struck target the swinger is not "sort of facing" by its aim vector
    // (reference/source-sdk-2013/src/game/shared/hl2mp/weapon_hl2mpbasebasebludgeon.cpp:298, :310-331); the host holds
    // the aim the puppet streamed and the claimed point, and bounds the one against the other in 3-D. Always on, with
    // the aim captured at the intent's arrival beside the eye.
    if (!(FacingCosine(aim, eye, hitLoc) >= kFacingCosine)) {
        outReason = "not facing";
        return false;
    }

    const uint8_t types[2] = {0, 1};   // WorldStatic, WorldDynamic
    ue_wrap::trace::Hit blocker;
    if (!ue_wrap::trace::LineHitForObjects(puppet, eye, hitLoc, types, 2, nullptr, 0, &blocker)) {
        outReason = "sight unreadable";
        return false;
    }
    // A block within kBlockedSlackCm of the point still reaches it: a hit point at a creature's feet sits in the floor.
    // Written so that a NaN blocks.
    if (blocker.blocked && blocker.actor != target &&
        !(Dist(eye, blocker.point) >= Dist(eye, hitLoc) - kBlockedSlackCm)) {
        outReason = "no sight";
        return false;
    }

    FVector at{};
    if (!E::TryGetActorLocation(target, at)) {
        outReason = "target unreadable";
        return false;
    }
    if (!(Dist(hitLoc, at) <= kTargetRadiusCm)) {
        outReason = "not on target";
        return false;
    }

    // A ceiling, not a recomputation: the host does not read the struck material (that needs a trace against the
    // creature's mesh, and the host's row holds the multipliers), so it bounds the claim by the item's most (damage
    // times its largest multiplier). Both precedents compute the damage on the authority: Source from the server's
    // weapon data (weapon_hl2mpbasebasebludgeon.cpp:149-165), MTA's bulletsync damage being only a backup
    // (CClientPlayer.cpp:260 fBackupDamage).
    outDamage = claimedDamage < swing.maxDamage ? claimedDamage : swing.maxDamage;
    outReason = nullptr;
    return true;
}

}  // namespace coop::hit_judge
