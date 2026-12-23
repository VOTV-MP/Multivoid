// coop/cheats/cheat_rights.cpp -- see coop/cheats/cheat_rights.h.

#include "coop/cheats/cheat_rights.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/permissions/model.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/world/game_mode.h"

#include <atomic>

namespace coop::cheats::rights {
namespace {

namespace G  = coop::permissions::grants;
namespace PH = coop::permissions::host;

// Whether the running world's mode is Sandbox, as the last Moved() read it. The mode, not the game's cheat gate, which
// also answers for a flying player.
std::atomic<bool> g_sandbox{false};
std::atomic<bool> g_rowMoved{true};
std::atomic<bool> g_on{false};   // net.cheats as the last Moved() read it
std::atomic<coop::net::Session*> g_session{nullptr};
uint32_t g_moves = 0;   // the passes on which Moved() answered true (game thread)

void OnRowChanged() { g_rowMoved.store(true, std::memory_order_release); }

// The setting as the table reads it. A value that is no token, or a file that cannot be read, is "no".
G::CheatRow Row() {
    std::string token;
    if (coop::config::ResolveFailClosed(coop::config_registry::rows::net_allow_player_cheats, token) !=
        coop::config::FailClosedRead::Value)
        return G::CheatRow::No;
    return G::CheatRowOfToken(token);
}

// What the host said about this player, as the permission model answers for him, groups and wildcards included. The
// model gives the caller's default only when nothing is set, so two defaults that disagree mean unset. A broken store
// refuses whatever the default, so it reads as denied.
G::OwnAnswer OwnAnswerOf(const std::string& id) {
    const char* const node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    const bool orNo = PH::Allows(id, node, false, false);
    const bool orYes = PH::Allows(id, node, true, false);
    if (orNo != orYes) return G::OwnAnswer::Unset;
    return orNo ? G::OwnAnswer::Allowed : G::OwnAnswer::Denied;
}

// The entry the Players page writes: it holds everywhere. One bound to a context is a hand edit of the file.
G::OwnAnswer PageEntryOf(const std::string& id) {
    const coop::permissions::Holder* const user = PH::Live().FindUser(id);
    if (!user) return G::OwnAnswer::Unset;
    const char* const node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    const int64_t now = PH::NowSeconds();
    for (const coop::permissions::Node& n : user->nodes.Nodes()) {
        if (n.key != node || !n.contexts.Empty() || !coop::permissions::Applies(n, now)) continue;
        return n.value ? G::OwnAnswer::Allowed : G::OwnAnswer::Denied;
    }
    return G::OwnAnswer::Unset;
}

G::CheatRights Decide(const std::string& id, bool owner, bool askNode) {
    const bool on = world_cheats::On();
    const bool sandbox = g_sandbox.load(std::memory_order_acquire);
    // The host is answered before any entry is read: neither the setting nor a group's deny binds him.
    if (owner) return G::DecideCheatRights(on, true, G::OwnAnswer::Unset, G::CheatRow::No, sandbox);
    if (id.empty()) return {};
    const G::OwnAnswer own = askNode ? OwnAnswerOf(id) : G::OwnAnswer::Unset;
    return G::DecideCheatRights(on, false, own, Row(), sandbox);
}

G::CheatRights OfSender(const coop::net::Session& s, uint8_t slot) {
    // The dev red arm: the player's own entry is not asked when the host judges what he sends.
    static const bool nodeCheckOff = coop::config::ResolveFlag(coop::config_registry::rows::cheat_node_check_off);
    return Decide(s.ProvedGuidForSlotWithToken(slot, coop::roster_ledger::Get(slot).bornGeneration), false,
                  !nodeCheckOff);
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

bool ReadPlayerRight(int slot, PlayerRight& out) {
    const coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host || slot < 1 || slot >= coop::net::kMaxPeers)
        return false;
    const std::string id = s->ProvedGuidForSlotWithToken(slot, coop::roster_ledger::Get(slot).bornGeneration);
    if (id.empty()) return false;
    const G::CheatRow row = Row();
    const bool sandbox = g_sandbox.load(std::memory_order_acquire);
    out.entry = PageEntryOf(id);
    const bool on = world_cheats::On();
    out.ofEntry = G::DecideCheatRights(on, false, out.entry, row, sandbox);
    out.inForce = G::DecideCheatRights(on, false, OwnAnswerOf(id), row, sandbox);
    return true;
}

G::CheatRights RightsOfId(const std::string& id, bool owner) { return Decide(id, owner, true); }

bool DefaultFor(std::string_view node, const std::string& id, bool declared) {
    // Both nodes would take the other answer for some cheat right, any other keeps its own.
    if (DefaultUnderCheats(node, false, declared) == DefaultUnderCheats(node, true, declared)) return declared;
    return DefaultUnderCheats(node, RightsOfId(id, false).cheats, declared);
}

bool SenderMayCheat(const coop::net::Session& s, uint8_t slot) { return OfSender(s, slot).cheats; }

bool SenderMayUseMenu(const coop::net::Session& s, uint8_t slot) { return OfSender(s, slot).sandboxMenu; }

bool Moved() {
    // Subscribed before the first read of the setting, so no change is missed; latched, as this runs every tick.
    static const bool subscribed = [] {
        coop::config::Subscribe(coop::config_registry::rows::net_allow_player_cheats, &OnRowChanged);
        return true;
    }();
    (void)subscribed;
    // Nothing announces the mode: a world's boot writes the byte, so it is compared on each pass.
    const bool sandbox = ue_wrap::game_mode::ReadLocal() == ue_wrap::game_mode::kSandbox;
    const bool modeMoved = g_sandbox.exchange(sandbox, std::memory_order_acq_rel) != sandbox;
    const bool rowMoved = g_rowMoved.exchange(false, std::memory_order_acq_rel);
    const bool on = world_cheats::On();
    const bool onMoved = g_on.exchange(on, std::memory_order_acq_rel) != on;
    if (modeMoved || rowMoved || onMoved) ++g_moves;
    return modeMoved || rowMoved || onMoved;
}

uint32_t Moves() { return g_moves; }

}  // namespace coop::cheats::rights
