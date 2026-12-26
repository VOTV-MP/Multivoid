// coop/world/balance_sync.cpp -- see coop/world/balance_sync.h.

#include "coop/world/balance_sync.h"

#include "coop/dev/state_events_drill.h"  // [dev] the drill's red arm
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"

#include <atomic>
#include <cstdint>

namespace coop::balance_sync {
namespace {

namespace E  = ue_wrap::economy;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

// lib_C::addPoints is the only writer of saveSlot.points in a world, and writes it inside its own body;
// saveSlot::reset_points runs in the menu's reset window alone.
constexpr int kPointsTag = 0x42414C4E;  // 'BALN'
UE_FACT_FN(kRowAddPoints, "balance_sync", L"lib_C", L"addPoints", Declared);
bool g_watched = false;
bool g_watchRefusedSaid = false;
bool g_listening = false;

bool g_due = false;  // game thread: the host's balance may have moved and no peer has been told

void OnPointsPost(const sg::Call&) {
    namespace Drill = coop::dev::state_events_drill;
    if (!Drill::Withholds(Drill::Lane::Balance)) g_due = true;
}

// A world begun with a save brings the save's points, which no addPoints wrote.
void OnGameplayWorld() noexcept { g_due = true; }

void Watch() {
    if (!g_listening) g_listening = ue_wrap::world_identity::AddGameplayListener(&OnGameplayWorld);
    if (g_watched) return;
    g_watched = sg::WatchName(kRowAddPoints, kPointsTag, nullptr, &OnPointsPost);
    if (g_watched || g_watchRefusedSaid) return;
    g_watchRefusedSaid = true;
    UE_LOGE("balance_sync: the watch on lib_C::addPoints was refused -- this host tells nobody its balance");
}

// Client mirror: the latest host balance to apply, RETRIED each tick until the saveSlot
// resolves -- a connect-edge BalanceSync can arrive before the client's gamemode/saveSlot
// is loaded (the WritePoints would otherwise silently fail + the mirror never lands).
// Atomic because ApplyFromHost runs off the event_feed dispatch while Tick applies on the
// game thread. Latest-wins (a newer BalanceSync overwrites a not-yet-applied pending).
std::atomic<int32_t> g_pendingTotal{0};
std::atomic<bool>    g_havePending{false};

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    Watch();
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    if (s->role() == coop::net::Role::Host) {
        // HOST: tell the balance once addPoints has run or a world has begun.
        if (!g_due) return;
        int32_t points = 0;
        if (!E::ReadPoints(&points)) return;  // not resolved yet (booting / at menu): stays due
        coop::net::BalancePayload p{points};
        // Stays due while no peer accepted the broadcast into its stream or backlog.
        if (!s->SendReliable(coop::net::ReliableKind::BalanceSync, &p, sizeof(p))) return;
        g_due = false;
        UE_LOGI("balance_sync: host Points -> %d, broadcast BalanceSync to all", points);
    } else {
        // CLIENT: retry the latest pending mirror until WritePoints succeeds (the
        // saveSlot may not have resolved when the connect-edge BalanceSync arrived).
        if (!g_havePending.load(std::memory_order_acquire)) return;
        const int32_t total = g_pendingTotal.load(std::memory_order_acquire);
        if (E::WritePoints(total)) {
            // WritePoints is side-effect-free, so the on-screen credit number would stay frozen:
            // text_points is push-updated only by the blueprint's addPoints -> SetText. Re-run that
            // repaint with a zero add so the mirrored value actually shows.
            E::RefreshPointsHud();
            g_havePending.store(false, std::memory_order_release);
            UE_LOGI("balance_sync: mirrored host balance -> Points=%d (HUD repainted)", total);
        }
        // else: saveSlot still resolving -- silently retry next tick.
    }
}

void SendCurrentToSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    int32_t points = 0;
    if (!E::ReadPoints(&points)) {
        UE_LOGW("balance_sync: direct send to slot %d -- Points not resolved yet", slot);
        g_due = true;  // Tick tells every peer once they read
        return;
    }
    coop::net::BalancePayload p{points};
    s->SendReliableToSlot(slot, coop::net::ReliableKind::BalanceSync, &p, sizeof(p));
    UE_LOGI("balance_sync: sent current Points=%d directly to slot %d", points, slot);
}

void ApplyFromHost(int32_t total) {
    // From the host alone: the host's receive edge refuses a client's copy (client_authorship.h).
    // Stash the latest; Tick (game thread) writes it + RETRIES until the saveSlot
    // resolves (a connect-edge BalanceSync can arrive before the gamemode is ready).
    g_pendingTotal.store(total, std::memory_order_release);
    g_havePending.store(true, std::memory_order_release);
}

void OnDisconnect() {
    g_due = false;
    g_havePending.store(false, std::memory_order_release);
}

}  // namespace coop::balance_sync
