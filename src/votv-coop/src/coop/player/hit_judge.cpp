// coop/player/hit_judge.cpp -- see coop/player/hit_judge.h.

#include "coop/player/hit_judge.h"

#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/core/log.h"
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

constexpr uint8_t kVisibilityChannel = 0;   // TraceTypeQuery1: the channel mainPlayer_C::attack traces (mainPlayer.cpp:15217)

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Why a piece's swing was "not on target", said once per slot and cause: what blocked first and how far from the claimed point.
void SayRefusedPiece(int slot, const ue_wrap::trace::Hit& first, const FVector& hitLoc) {
    constexpr int kSlots = 8;
    static bool said[kSlots][3] = {};
    const int cause = !first.blocked ? 0 : (first.actor ? 1 : 2);
    if (slot < 0 || slot >= kSlots || said[slot][cause]) return;
    said[slot][cause] = true;
    if (!first.blocked) {
        UE_LOGI("hit_judge: slot %d's piece swing: the line to the claimed point blocked nothing", slot);
        return;
    }
    const std::wstring cls = first.actor ? ue_wrap::reflection::ClassNameOf(first.actor) : std::wstring();
    UE_LOGI("hit_judge: slot %d's piece swing: the first blocker is '%ls', %.0f cm from the claimed point", slot,
            first.actor ? cls.c_str() : L"(no actor)", static_cast<double>(Dist(first.point, hitLoc)));
}

}  // namespace

float FacingCosine(const FVector& aim, const FVector& eye, const FVector& hitLoc) {
    const float dx = hitLoc.X - eye.X, dy = hitLoc.Y - eye.Y, dz = hitLoc.Z - eye.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len <= kFacingMinCm) return 1.f;
    return (aim.X * dx + aim.Y * dy + aim.Z * dz) / len;
}

bool SlotAlive(int slot, const char*& why) {
    // Alive: the health the puppet's pose stream last carried is above 0 (Registry::LifeOf). MTA refuses a dead shooter
    // on its server's own death state
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CBulletsyncPacket.cpp:165).
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(static_cast<uint8_t>(slot));
    if (life == coop::players::PuppetLife::None) {
        why = "puppet unreadable";
        return false;
    }
    if (life == coop::players::PuppetLife::Dead) {
        why = "dead";
        return false;
    }
    why = nullptr;
    return true;
}

// One trace of the slot's puppet from `from` to `to` over the object types given, a block within kBlockedSlackCm of `to` and
// `target` blocking not counting. Players are Pawns and so stand outside the {WorldStatic, WorldDynamic} set: a body between
// the eye and the point is not cover. The puppet is the trace's world context and is ignored as its own actor. A slot with no
// puppet, or a puppet with no body, has no actor to trace for or to ignore: its sight is unreadable.
static bool Sight(int slot, const FVector& from, const FVector& to, void* target, const uint8_t* types, int nTypes,
                  const char*& why) {
    const coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* puppet = rp ? rp->GetActor() : nullptr;
    if (!puppet) {
        why = "sight unreadable";
        return false;
    }
    ue_wrap::trace::Hit blocker;
    if (!ue_wrap::trace::LineHitForObjects(puppet, from, to, types, nTypes, nullptr, 0, &blocker)) {
        why = "sight unreadable";
        return false;
    }
    // A block within kBlockedSlackCm of the point still reaches it: a hit point at a creature's feet sits in the floor.
    // Written so that a NaN blocks.
    // A hit whose actor does not read (a component with no owner) is a block: only a named `target` is exempt.
    if (blocker.blocked && (!target || blocker.actor != target) &&
        !(Dist(from, blocker.point) >= Dist(from, to) - kBlockedSlackCm)) {
        why = "no sight";
        return false;
    }
    why = nullptr;
    return true;
}


bool LineOfSight(int slot, const FVector& from, const FVector& to, void* target, const char*& why) {
    const uint8_t types[2] = {0, 1};   // WorldStatic, WorldDynamic
    return Sight(slot, from, to, target, types, 2, why);
}

bool StaticSight(int slot, const FVector& from, const FVector& to, const char*& why) {
    const uint8_t types[1] = {0};   // WorldStatic: a prop or a held item between the eye and the muzzle is no cover
    return Sight(slot, from, to, nullptr, types, 1, why);
}

// The slot is named for symmetry with its siblings; the target's own place is all this reads.
bool TargetNear(int /*slot*/, void* target, const FVector& hitLoc, float radiusCm, const char*& why) {
    FVector at{};
    if (!E::TryGetActorLocation(target, at)) {
        why = "target unreadable";
        return false;
    }
    if (!(Dist(hitLoc, at) <= radiusCm)) {
        why = "not on target";
        return false;
    }
    why = nullptr;
    return true;
}

bool NearOrigin(int slot, const FVector& /*eye*/, const FVector& hitLoc, void* target, const char*& why) {
    return TargetNear(slot, target, hitLoc, kTargetRadiusCm, why);
}

bool NearBody(int /*slot*/, const FVector& /*eye*/, const FVector& hitLoc, void* target, const char*& why) {
    FVector centre{}, half{};
    if (!E::GetActorBounds(target, /*onlyColliding=*/true, centre, half) ||
        (half.X == 0.f && half.Y == 0.f && half.Z == 0.f)) {
        why = "target unreadable";
        return false;
    }
    // How far the point stands outside the box on each axis; a NaN stays one, so it fails below.
    float dx = std::fabs(hitLoc.X - centre.X) - half.X;
    float dy = std::fabs(hitLoc.Y - centre.Y) - half.Y;
    float dz = std::fabs(hitLoc.Z - centre.Z) - half.Z;
    if (dx < 0.f) dx = 0.f;
    if (dy < 0.f) dy = 0.f;
    if (dz < 0.f) dz = 0.f;
    if (!(std::sqrt(dx * dx + dy * dy + dz * dz) <= kTargetRadiusCm)) {
        why = "not on target";
        return false;
    }
    why = nullptr;
    return true;
}

bool OnPiece(int slot, const FVector& eye, const FVector& hitLoc, void* target, const char*& why) {
    const coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* puppet = rp ? rp->GetActor() : nullptr;
    if (!puppet || !target) {
        why = "sight unreadable";
        return false;
    }
    // The line is the swing's own, carried kPieceBeyondCm past the point so that a point on the face is inside the trace.
    const float dx = hitLoc.X - eye.X, dy = hitLoc.Y - eye.Y, dz = hitLoc.Z - eye.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > kFacingMinCm)) {   // a NaN, or a point on the eye, has no line
        why = "not on target";
        return false;
    }
    const float k = kPieceBeyondCm / len;
    const FVector end{hitLoc.X + dx * k, hitLoc.Y + dy * k, hitLoc.Z + dz * k};
    // The swing's own trace skips the swinger and what it holds: the puppet's hand item is a replica in the line.
    void* ignore[2] = {puppet, nullptr};
    int32_t nIgnore = 1;
    if (void* const held = coop::hand_item::MirrorActorForSlot(static_cast<uint8_t>(slot))) ignore[nIgnore++] = held;
    ue_wrap::trace::Hit first;
    if (!ue_wrap::trace::LineHitChannel(puppet, eye, end, kVisibilityChannel, ignore, nIgnore, &first)) {
        why = "sight unreadable";
        return false;
    }
    // Written so that a NaN fails.
    if (!first.blocked || first.actor != target || !(Dist(first.point, hitLoc) <= kPieceOnCm)) {
        SayRefusedPiece(slot, first, hitLoc);
        why = "not on target";
        return false;
    }
    why = nullptr;
    return true;
}

bool SwingReady(int slot, ue_wrap::weapon_catalog::Swing& out, const char*& why) {
    if (!ue_wrap::weapon_catalog::Lookup(coop::hand_item::HeldItem(static_cast<uint8_t>(slot)), out)) {
        why = "weapon table unreadable";
        return false;
    }
    if (!out.canSwing) {
        why = "no swinging item";
        return false;
    }
    if (!(out.length > 0.f)) {
        why = "no reach data";
        return false;
    }
    return SlotAlive(slot, why);
}

bool JudgeHit(int slot, const FVector& eye, const FVector& aim, const FVector& hitLoc, void* target,
              OnTargetFn onTarget, float claimedDamage, float& outDamage, const char*& outReason) {
    outDamage = 0.f;
    ue_wrap::weapon_catalog::Swing swing;
    const char* why = nullptr;
    if (!SwingReady(slot, swing, why)) {
        outReason = why;
        return false;
    }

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

    if (!LineOfSight(slot, eye, hitLoc, target, why)) {
        outReason = why;
        return false;
    }
    if (!onTarget || !onTarget(slot, eye, hitLoc, target, why)) {
        outReason = onTarget ? why : "target unreadable";
        return false;
    }

    // A claim that is not a positive number is no swing's damage: a negative one would heal what it strikes.
    if (!std::isfinite(claimedDamage) || claimedDamage <= 0.f) {
        outReason = "bad damage";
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
