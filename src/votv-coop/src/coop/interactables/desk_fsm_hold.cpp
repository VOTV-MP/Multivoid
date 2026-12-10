// coop/interactables/desk_fsm_hold.cpp -- the host's desk FSM-hold, the dead-client record it reads, and the end of a
// fallen player's claims.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/desk_input_sync.h"  // PingActiveSlot, the desk FSM-hold
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"   // AddLifeListener, AddPoseListener: a client pinger dead, a client's fall
#include "coop/player/remote_player.h"  // IsRagdollDisplayed: a client pinger knocked down

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"           // the host's own fall: the ragdollMode watch
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerRagdollState: the host pinger knocked down
#include "ue_wrap/facts/function_row.h"

#include <chrono>

namespace coop::device_occupancy {
namespace {

namespace sg = ue_wrap::script_gate;

// The knock-down itself, which every fall and every death of the local player runs (kill() calls it with death set).
UE_FACT_FN(kRowRagdollMode, "device_occupancy", L"mainPlayer_C", L"ragdollMode", Declared);
constexpr int kTagRagdollMode = 0x44434652;  // 'DCFR'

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

// The falls the host has been told of and has not yet ended the claims of. A fall is announced, never polled: a client's
// ragdoll by the rising edge of the pose stream's ragdoll bit (g_ragBit holds the bit each slot's last pose carried), its
// death by the life edge above, the host's own by the ragdollMode watch below. The listeners only record, and only on the
// host, the one role that reads them; the reconcile's tick ends the claims. The bit is repeated by every pose, so a
// dropped pose delays the edge and never loses it. A claim granted AFTER the edge is no fall's: a stale pose still
// showing the fall to a player who has stood and claimed again raises no edge, and a claim sent before the fall that lands
// after it is released by its own sender (the faller's tick drops the interface driver and tells each lane the claim is
// to end; the release follows the claim on the reliable stream). A lane that still owes the host an answer keeps its
// driver until that answer or its own bound.
bool g_ragBit[coop::players::kMaxPeers] = {};
bool g_fell[coop::players::kMaxPeers] = {};

bool OnHost() {
    coop::net::Session* const s = ActiveSession();
    return s && s->role() == coop::net::Role::Host;
}

// The host's own player ran ragdollMode and lies in its ragdoll or is dead (the call can be refused by canRagdoll or be a
// no-op on a body already down, so the state is read once the body has run): the announcement of the host's fall.
void OnRagdollModePost(const sg::Call& c) {
    if (!OnHost() || !coop::players::Registry::Get().IsLocal(c.object)) return;
    bool ragdoll = false, dead = false;
    if (!ue_wrap::engine::ReadMainPlayerRagdollState(c.object, ragdoll, dead) || !(ragdoll || dead)) return;
    const uint8_t slot = LocalSlot();
    if (slot < coop::players::kMaxPeers) g_fell[slot] = true;
}

void OnPuppetLife(uint8_t slot, bool alive) {
    if (slot >= coop::players::kMaxPeers || !OnHost()) return;
    g_deadSlot[slot] = !alive;
    if (!alive) g_fell[slot] = true;
    UE_LOGI("device_occupancy: slot %u %s (the pose stream's life edge)", static_cast<unsigned>(slot), alive ? "revived" : "died");
}

void OnPuppetPose(uint8_t slot, const coop::net::PoseSnapshot& pose) {
    if (slot >= coop::players::kMaxPeers || !OnHost()) return;
    const bool bit = (pose.stateBits & coop::net::kStateBitRagdoll) != 0;
    if (bit && !g_ragBit[slot]) g_fell[slot] = true;
    g_ragBit[slot] = bit;
}

// HOST: the player of `slot` lies in its ragdoll or is dead. Read at the decision, inside the reconcile poll, which
// stays a poll: the ping attribution it runs on (PingActiveSlot) is itself polled off the desk machine's flag, so a
// faint that lands before that attribution does must still be seen, which an edge cannot give. What is read is state
// the announcements already wrote: a client's from its puppet, whose display the pose stream's ragdoll bit drives
// (RemotePlayer::IsRagdollDisplayed), and from the death edge recorded above; the host's from its own flags.
// ragdollMode announces the host's fall (OnRagdollModePost), and no watchable function announces its stand-up: the
// Blueprint dump of mainPlayer_C clears isRagdoll inside its ExecuteUbergraph, so a flag fed by that watch would stay
// down after a recovery.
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
    if (s->role() != coop::net::Role::Host) return;
    // The falls the listeners recorded: every physical claim of the fallen slot ends, each tick the edge is taken, so no
    // fall waits on the 250 ms pass below. Taken while unconnected too: a solo host's own fall is spent here, never
    // kept to end a claim of a later joiner.
    static const bool s_knockdownOff =
        coop::config::ResolveFlag(coop::config_registry::rows::occupancy_knockdown_off);
    for (uint8_t slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (!g_fell[slot]) continue;
        g_fell[slot] = false;
        if (!s_knockdownOff) claim_table::EndKnockedDown(s, slot);
    }
    if (!s->connected()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextFsmHoldPoll) return;
    g_nextFsmHoldPoll = now + std::chrono::milliseconds(250);
    ++g_reconcilePasses;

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
}

bool Active() { return g_deskFsmHold; }

void Clear() { g_deskFsmHold = false; }

void ForgetSlot(int slot) {
    if (slot < 0 || slot >= coop::players::kMaxPeers) return;
    g_deadSlot[slot] = false;
    g_ragBit[slot] = false;
    g_fell[slot] = false;
}

void ForgetAllDead() {
    for (bool& dead : g_deadSlot) dead = false;
    for (bool& bit : g_ragBit) bit = false;
    for (bool& fell : g_fell) fell = false;
}

void ResetOnDisconnect() {
    g_deskFsmHold = false;
    g_saidRefusalSlot = 0xFF;
    g_nextFsmHoldPoll = {};
    for (bool& fell : g_fell) fell = false;
}

void InstallListeners() {
    coop::puppet_events::AddLifeListener(&OnPuppetLife);
    coop::puppet_events::AddPoseListener(&OnPuppetPose);
    if (!sg::WatchName(kRowRagdollMode, kTagRagdollMode, nullptr, OnRagdollModePost))
        UE_LOGW("device_occupancy: the ragdollMode watch did not register -- the host's own fall ends none of its claims");
}

}  // namespace desk_fsm_hold

bool KnockedDown(uint8_t slot) { return PlayerDown(slot); }

uint32_t ReconcilePasses() { return g_reconcilePasses; }

}  // namespace coop::device_occupancy
