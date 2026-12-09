// coop/interactables/desk_fsm_hold.cpp -- the host's desk FSM-hold and the dead-client record it reads.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/desk_input_sync.h"  // PingActiveSlot, the desk FSM-hold
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"   // AddLifeListener: a client pinger dead
#include "coop/player/remote_player.h"  // IsRagdollDisplayed: a client pinger knocked down

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerRagdollState: the host pinger knocked down

#include <chrono>

namespace coop::device_occupancy {
namespace {

// The desk FSM-hold (host-authored). While a peer's ping state machine runs, the desk is
// functionally that peer's even after it physically dismounts (the machine keeps consuming
// the committed dots for tens of seconds), so the host keeps a real busy-table entry for
// the pinger, and every existing surface then does the work: the local immediate deny and
// force-exit, the arbitration's held-by deny, the dish aim's holder gate (a non-holder's aim
// never ships, so the presser's dots cannot be stomped mid-machine). The hold flag marks the
// entry as machine-authored: a physical grant of the desk clears it (the entry now belongs
// to the sitting player); a physical release mid-machine is re-asserted by the reconciler
// on the next tick. A pinger knocked down (a faint, a KO, a death) holds nothing for the rest of
// that run: its ragdoll left the desk as any exit does, and the machine runs on for the next player.
bool g_deskFsmHold = false;
uint8_t g_pingerDownSlot = 0xFF;  // the pinger latched down for the current ping run; cleared when no ping runs or another slot pings
std::chrono::steady_clock::time_point g_nextFsmHoldPoll{};
std::chrono::steady_clock::time_point g_downSince[coop::net::kMaxPeers] = {};
uint32_t g_reconcilePasses = 0;  // passes the host's reconcile has run (a drill's no-change point)
// The refusal of the hold the log has been told of in this ping run (cooldown has its marker's own notice): said once,
// not at every 250 ms pass. Cleared when no ping holds the desk.
uint8_t g_saidRefusalSlot = 0xFF;
uint8_t g_saidRefusal = 0;

// The clients that lie dead, recorded by the pose stream's death edge (puppet_events: a listener only records). The
// ragdoll bit leaves a death out (`isRagdoll && !dead`), so a client dying mid-ping is read from here. Cleared when
// its slot leaves, so the next occupant of the slot starts alive. Written by the life edge: a first pose raises one only
// when dead (a join mid-death), so a revive is the only other writer.
bool g_deadSlot[coop::players::kMaxPeers] = {};
void OnPuppetLife(uint8_t slot, bool alive) {
    if (slot >= coop::players::kMaxPeers) return;
    g_deadSlot[slot] = !alive;
    UE_LOGI("device_occupancy: slot %u %s (the pose stream's life edge)", static_cast<unsigned>(slot), alive ? "revived" : "died");
}

// HOST: the player of `slot` lies in its ragdoll or is dead. Read at the decision, inside the reconcile poll, which
// stays a poll: the ping attribution it runs on (PingActiveSlot) is itself polled off the desk machine's flag, so a
// faint that lands before that attribution does must still be seen, which an edge cannot give. What is read is state
// the announcements already wrote: a client's from its puppet, whose display the pose stream's ragdoll bit drives
// (RemotePlayer::IsRagdollDisplayed), and from the death edge recorded above; the host's from its own flags.
// ragdollMode announces the host's fall, and no watchable function announces its stand-up: the Blueprint dump of
// mainPlayer_C clears isRagdoll inside its ExecuteUbergraph, so a flag fed by that watch would stay down after a
// recovery.
bool PlayerDown(uint8_t slot) {
    if (slot == LocalSlot()) {
        void* local = coop::players::Registry::Get().Local();
        bool ragdoll = false, dead = false;
        return local && ue_wrap::engine::ReadMainPlayerRagdollState(local, ragdoll, dead) && (ragdoll || dead);
    }
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return (slot < coop::players::kMaxPeers && g_deadSlot[slot]) || (rp && rp->valid() && rp->IsRagdollDisplayed());
}

}  // namespace

namespace desk_fsm_hold {

void ReconcileDeskFsmHold(coop::net::Session* s) {
    if (s->role() != coop::net::Role::Host || !s->connected()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextFsmHoldPoll) return;
    g_nextFsmHoldPoll = now + std::chrono::milliseconds(250);
    ++g_reconcilePasses;

    for (uint8_t slot = 0; slot < coop::net::kMaxPeers; ++slot) {
        if (PlayerDown(slot)) {
            if (g_downSince[slot] == std::chrono::steady_clock::time_point{}) g_downSince[slot] = now;
        } else {
            g_downSince[slot] = std::chrono::steady_clock::time_point{};
        }
    }

    // The drill's red: a knocked-down pinger keeps the desk, as before the lane.
    static const bool s_pingerDownOff =
        coop::config::ResolveFlag(coop::config_registry::rows::occupancy_pinger_down_off);
    uint8_t pinger = coop::desk_input_sync::PingActiveSlot();
    if (pinger == 0xFF || pinger != g_pingerDownSlot) g_pingerDownSlot = 0xFF;
    if (pinger != 0xFF && g_pingerDownSlot == 0xFF && !s_pingerDownOff && PlayerDown(pinger)) {
        g_pingerDownSlot = pinger;
        UE_LOGI("device_occupancy: pinging slot %u is knocked down -- its ping holds the desk no longer",
                static_cast<unsigned>(pinger));
    }
    if (g_pingerDownSlot != 0xFF) pinger = 0xFF;  // the branch below frees a machine-held entry
    if (pinger == 0xFF) g_saidRefusalSlot = 0xFF;
    if (pinger != 0xFF) {
        // Held by someone else (or already by the pinger): a physical holder won a race window; leave it (never
        // force-exit a sitting player from here).
        if (claim_table::Holder(kDeskClaim) == 0xFF) {
            const claim_table::GrantResult g =
                claim_table::Grant(s, kDeskClaim, pinger, claim_table::GrantCause::FsmHold);
            if (g.granted) {
                g_deskFsmHold = true;
                UE_LOGI("device_occupancy: desk FSM-hold asserted for pinging slot %u",
                        static_cast<unsigned>(pinger));
            } else if (g.refusal == coop::net::claim_refusal::kCooldown &&
                       claim_table::TakeCooldownNotice(s, kDeskClaim, pinger)) {
                // The host ended this pinger's desk a moment ago; the reconcile asks again when the cooldown is over.
                UE_LOGI("device_occupancy: desk FSM-hold for pinging slot %u skipped -- the host ended its claim "
                        "a moment ago", static_cast<unsigned>(pinger));
            } else if (g.refusal != coop::net::claim_refusal::kNone && g.refusal != coop::net::claim_refusal::kCooldown &&
                       (g_saidRefusalSlot != pinger || g_saidRefusal != g.refusal)) {
                g_saidRefusalSlot = pinger;
                g_saidRefusal = g.refusal;
                UE_LOGI("device_occupancy: desk FSM-hold for pinging slot %u refused -- %s (said once for this ping)",
                        static_cast<unsigned>(pinger), claim_table::RefusalName(g.refusal));
            }
        }
    } else if (g_deskFsmHold) {
        // The ping ended (or its setter left) while our machine entry stands: release it. A
        // physical grant in between cleared the hold flag, so a sitting player's claim is never
        // torn down here.
        const uint8_t held = claim_table::Holder(kDeskClaim);
        claim_table::End(s, kDeskClaim, claim_table::EndWhy::FsmEnd);
        g_deskFsmHold = false;
        if (held != 0xFF) {
            UE_LOGI("device_occupancy: desk FSM-hold released (ping ended, slot %u)",
                    static_cast<unsigned>(held));
        }
    }

    // Physical claims whose holder is knocked down or dead must not stay locked even if the client
    // failed to clear activeInterface or send a release.
    claim_table::EndKnockedDown(s, g_downSince);
}

bool Active() { return g_deskFsmHold; }

void Clear() { g_deskFsmHold = false; }

void ForgetSlot(int slot) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_deadSlot[slot] = false;
    if (slot >= 0 && slot < coop::net::kMaxPeers) g_downSince[slot] = {};
}

void ForgetAllDead() {
    for (bool& dead : g_deadSlot) dead = false;
    for (auto& t : g_downSince) t = {};
}

void ResetOnDisconnect() {
    g_deskFsmHold = false;
    g_saidRefusalSlot = 0xFF;
    g_nextFsmHoldPoll = {};
    for (auto& t : g_downSince) t = {};
}

void InstallLifeListener() {
    coop::puppet_events::AddLifeListener(&OnPuppetLife);
}

}  // namespace desk_fsm_hold

bool KnockedDown(uint8_t slot) { return PlayerDown(slot); }

uint32_t ReconcilePasses() { return g_reconcilePasses; }

}  // namespace coop::device_occupancy