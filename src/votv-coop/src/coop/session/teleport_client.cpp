#include "coop/session/teleport_client.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <cmath>
#include <string>

namespace coop::teleport_client {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;

namespace {

std::atomic<coop::net::Session*> g_session{nullptr};
uint64_t g_ordersApplied = 0;   // host orders this peer applied (game thread); a drill reads where a move landed

// Cached teleportWObackrooms UFunction. VOTV's own player constraints silently revert a
// large-distance K2_TeleportTo or SetActorLocation -- the actor snaps back near the save spawn,
// so a client asked to move a long way appears to jump on the spot. teleportWObackrooms is the
// function the game's own graph uses for in-game teleports (backrooms exit, door teleports) and
// is not subject to them; K2_TeleportTo and SetActorLocation stay as fallbacks for the case where
// it cannot be resolved.
void* g_teleportWObackroomsFn = nullptr;  // mainPlayer_C::teleportWObackrooms UFunction*

// Resolve mainPlayer_C::teleportWObackrooms once. Its signature is
//   void teleportWObackrooms(FTransform NewTransform, bool useRotation, bool trueRotation);
// We pass useRotation=false (we set actor/controller rotation separately, avoiding an
// FRotator->FQuat conversion in the parameter frame). The function pointer is class-level (the
// same UFunction* for all instances), cached forever.
void* ResolveTeleportFn(void* anyMainPlayer) {
    if (g_teleportWObackroomsFn) return g_teleportWObackroomsFn;
    if (!anyMainPlayer) return nullptr;
    void* cls = R::ClassOf(anyMainPlayer);
    if (!cls) return nullptr;
    g_teleportWObackroomsFn = R::FindFunction(cls, L"teleportWObackrooms");
    if (!g_teleportWObackroomsFn) {
        UE_LOGW("teleport_client: teleportWObackrooms UFunction not found on mainPlayer_C -- "
                "will fall back to K2_TeleportTo");
    }
    return g_teleportWObackroomsFn;
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

bool ApplyLocally(const ApplyArgs& args) {
    // The game's own teleport does not unsit the player, so a passenger seat is given up first: the player would move away
    // from the sit box it is attached to.
    coop::atv_passenger::Leave("a teleport");
    void* local = coop::players::Registry::Get().Local();
    if (!local) {
        UE_LOGW("teleport_client: no local mainPlayer_C found (not in gameplay?)");
        return false;
    }
    const ue_wrap::FVector  loc{args.locX, args.locY, args.locZ};
    const ue_wrap::FRotator rot{args.rotPitch, args.rotYaw, args.rotRoll};

    // Primary path: VOTV's own teleportWObackrooms. Translation only in the
    // FTransform (identity rotation + unit scale defaults from MakeTransform).
    // useRotation=false -> the BP graph keeps whatever rotation the player /
    // controller already had; we set the target rotation explicitly below.
    void* fn = ResolveTeleportFn(local);
    bool moved = false;
    if (fn) {
        const ue_wrap::FTransform xform = ue_wrap::MakeTransform(loc);
        ue_wrap::ParamFrame f(fn);
        f.SetRaw(L"NewTransform", &xform, sizeof(xform));
        f.Set<bool>(L"useRotation", false);
        f.Set<bool>(L"trueRotation", false);
        moved = ue_wrap::Call(local, f);
        if (!moved) {
            UE_LOGW("teleport_client: teleportWObackrooms call failed -- falling back");
        }
    }
    // Fallback path: K2_TeleportTo (large-distance-aware but can be reverted
    // by VOTV constraints), then SetActorLocation as last resort.
    if (!moved) {
        if (E::TeleportTo(local, loc, rot)) {
            moved = true;
        } else {
            UE_LOGW("teleport_client: TeleportTo failed too -- using SetActorLocation");
            moved = E::SetActorLocation(local, loc);
        }
    }
    // Always update the actor + controller rotation. Without the controller's ControlRotation the
    // camera stays aimed in the old direction after the body moves.
    E::SetActorRotation(local, rot);
    if (void* ctrl = ue_wrap::world_identity::LocalController()) {
        E::SetControlRotation(ctrl, rot);
    }
    UE_LOGI("teleport_client: applied (local=%p path=%s loc=(%.0f,%.0f,%.0f) rot=(p=%.1f y=%.1f r=%.1f))",
            local, fn ? (moved ? "teleportWObackrooms" : "fallback") : "fallback-noFn",
            args.locX, args.locY, args.locZ, args.rotPitch, args.rotYaw, args.rotRoll);
    return moved;
}

const char* PoseRefusal(const ApplyArgs& args) {
    // NaN and Inf are rejected before the engine call: K2_TeleportTo with a NaN location asserts inside
    // FSweepData::ClampSweepParameters. An extreme finite coordinate still asserts inside the teleport math, so the
    // location is held to kMaxCoord like every other world-position payload. Rotations are angles, normalised
    // inside K2_TeleportTo.
    const float vals[6] = {args.locX, args.locY, args.locZ, args.rotPitch, args.rotYaw, args.rotRoll};
    for (const float v : vals)
        if (!std::isfinite(v)) return "non-finite";
    if (std::fabs(args.locX) > coop::net::kMaxCoord || std::fabs(args.locY) > coop::net::kMaxCoord ||
        std::fabs(args.locZ) > coop::net::kMaxCoord)
        return "out of bounds";
    return nullptr;
}

bool ApplyHostOrder(const ApplyArgs& args) {
    // The /cremate drill's two client arms. They sit here and not in ApplyLocally, which a join's placement and the
    // death revive also call: a knob there would drop or kill those too.
    if (coop::config::ResolveFlag(coop::config_registry::rows::cremate_drop_order)) {
        UE_LOGW("teleport_client: DRILL -- the host's order is NOT applied (dev.cremate_drop_order)");
        return false;
    }
    if (coop::config::ResolveFlag(coop::config_registry::rows::cremate_transit_die)) {
        // The game's own lethal hit, as the cremator's fire delivers it (cremator_hit.cpp): a raw write of Health 0 is
        // not a death -- the game never ran its death and the pose stream never carried a zero health.
        void* local = coop::players::Registry::Get().Local();
        const bool hit = local && ue_wrap::engine::InvokeAddDamage(local, nullptr, 9999.f, ue_wrap::FVector{});
        UE_LOGW("teleport_client: DRILL -- cremate_transit_die: the lethal hit %s, the move not applied",
                hit ? "ran" : "did NOT run");
        return false;
    }
    const bool applied = ApplyLocally(args);
    if (applied) ++g_ordersApplied;
    return applied;
}

uint64_t HostOrdersApplied() { return g_ordersApplied; }

// The host's own seat table, as /tp and /tphere decide it: a client's claim is never read. The one table a player's seat
// lives in is the ATV lane's (the witch car is indexed there too; a kerfur rides an ATV, it is no player's seat): the
// driver's seat, or one of the three passenger seats.
bool SubjectSeated(int slot) {
    if (slot < 0 || slot >= 0xFF) return false;
    const uint8_t who = static_cast<uint8_t>(slot);
    return coop::atv_sync::ActorSeatedBy(who) != nullptr || coop::atv_seat_table::PassengerAnywhere(who);
}

bool PoseOfSlot(int slot, coop::net::TeleportClientPayload& out) {
    UE_ASSERT_GAME_THREAD("teleport_client::PoseOfSlot");
    ue_wrap::FVector loc{};
    ue_wrap::FRotator rot{};
    if (slot == 0) {
        void* local = coop::players::Registry::Get().Local();
        if (!local) {
            UE_LOGW("teleport_client: no local mainPlayer_C to snapshot");
            return false;
        }
        if (!E::TryGetActorLocation(local, loc) || !E::TryGetActorRotation(local, rot)) {
            UE_LOGW("teleport_client: the host's location or rotation could not be read -- nothing to send");
            return false;
        }
    } else {
        // A client's pose is its puppet's, which the client streamed: the movement ledger only
        // measures it, and nothing here checks a zone. /tp lands its caller on a pose the other
        // player claimed (a client's, or the host's own, wherever the host stands), a trust
        // grant; a guest's /tphere asks the host's level about the claim first
        // (coop/player/firm_ground), and a claim on real ground is still believed. The moved
        // player owes the ledger the distance. MTA's server clears that with SetTeleported
        // (CStaticFunctionDefinitions.cpp:1303-1311, consumed in CPlayerPuresyncPacket.cpp:150-165,
        // both under reference/mtasa-blue/Server/mods/deathmatch/logic); nothing consumes the
        // debt while the ledger is measure-only, and the first consumer that refuses on it must
        // exempt this move.
        if (slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return false;
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        // Before its first pose a puppet stands at its spawn placeholder, which says nothing of where the peer is.
        if (!rp || !rp->valid() || !rp->HasPose() || !rp->TryGetLocation(loc) ||
            !E::TryGetActorRotation(rp->GetActor(), rot))
            return false;
    }
    out.locX = loc.X; out.locY = loc.Y; out.locZ = loc.Z;
    out.rotPitch = rot.Pitch; out.rotYaw = rot.Yaw; out.rotRoll = rot.Roll;
    return true;
}

namespace {

void SnapshotAndSend(coop::net::Session* s) {
    coop::net::TeleportClientPayload p{};
    if (!PoseOfSlot(0, p)) return;
    const bool sent = s->SendReliable(coop::net::ReliableKind::TeleportClient, &p, sizeof(p));
    if (!sent) UE_LOGW("teleport_client: broadcast failed (channel busy or not connected)");
    else       UE_LOGI("teleport_client: sent host pose to all clients (loc=(%.0f,%.0f,%.0f))",
                       p.locX, p.locY, p.locZ);
}

}  // namespace

bool OrderToPose(coop::net::Session& session, int slot, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot) {
    coop::net::TeleportClientPayload p{};
    p.locX = at.X; p.locY = at.Y; p.locZ = at.Z;
    p.rotPitch = rot.Pitch; p.rotYaw = rot.Yaw; p.rotRoll = rot.Roll;
    return session.SendReliableToSlot(slot, coop::net::ReliableKind::TeleportClient, &p, sizeof(p));
}

void TeleportClientsToHost() {
    // Sender-gates to Role::Host only -- on a client this is a no-op (per scope:
    // "teleport clients to the host when the host triggers it"). The snapshot runs
    // on the game thread; the client applies on receive.
    if (!coop::cheats::world_cheats::On()) {
        coop::cheats::world_cheats::Refuse("bringing everyone to the host");
        return;
    }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) {
        UE_LOGI("teleport_client: ignored -- this action is host-only (local role is not Host)");
        return;
    }
    GT::Post([s] { SnapshotAndSend(s); });
}

MoveResult MoveSlotTo(int slot, uint32_t generation, const coop::net::TeleportClientPayload& p) {
    UE_ASSERT_GAME_THREAD("teleport_client::MoveSlotTo");
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) {
        UE_LOGI("teleport_client: move ignored -- host-only (local role is not Host)");
        return MoveResult::Refused;
    }
    if (slot == 0) {
        const ApplyArgs args{p.locX, p.locY, p.locZ, p.rotPitch, p.rotYaw, p.rotRoll};
        if (const char* why = PoseRefusal(args)) {
            UE_LOGW("teleport_client: the host's own move refused -- the pose is %s", why);
            return MoveResult::Refused;
        }
        if (SubjectSeated(0)) return MoveResult::Seated;
        return ApplyLocally(args) ? MoveResult::Moved : MoveResult::Refused;
    }
    if (slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) {
        UE_LOGW("teleport_client: move rejected -- slot %d out of range", slot);
        return MoveResult::Refused;
    }
    // The generation and the seat are read on the thread that sends, with nothing between the read and the send: a
    // successor admitted into the slot is never moved, and a seated player is never pulled out of the ATV.
    if (generation == 0 || s->peerGenerationForSlot(slot) != generation) {
        UE_LOGW("teleport_client: move refused -- slot %d no longer holds that player", slot);
        return MoveResult::Gone;
    }
    if (SubjectSeated(slot)) return MoveResult::Seated;
    // Single-target reliable from the host; a client's copy is refused at the host's receive
    // edge (client_authorship.h). Only this peer moves.
    if (!OrderToPose(*s, slot, ue_wrap::FVector{p.locX, p.locY, p.locZ},
                     ue_wrap::FRotator{p.rotPitch, p.rotYaw, p.rotRoll})) {
        UE_LOGW("teleport_client: per-slot send to slot %d failed (not connected?)", slot);
        return MoveResult::SendFailed;
    }
    UE_LOGI("teleport_client: sent pose to slot %d (loc=(%.0f,%.0f,%.0f))", slot, p.locX, p.locY, p.locZ);
    return MoveResult::Moved;
}

}  // namespace coop::teleport_client
