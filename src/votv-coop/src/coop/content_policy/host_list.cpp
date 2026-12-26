// coop/content_policy/host_list.cpp -- see coop/content_policy/host_list.h.

#include "coop/content_policy/host_list.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/slot_count.h"
#include "ue_wrap/core/log.h"

#include <cstdint>

namespace coop::content_policy::host_list {
namespace {

static_assert(coop::players::kMaxPeers <= 32, "one bit a slot");

AllAnnouncedFn g_all[kKindCount] = {};
uint32_t       g_owed = 0;   // the slots still to be told, one bit each

bool AllKindsAnnounced() {
    for (const AllAnnouncedFn all : g_all)
        if (all && !all()) return false;
    return true;
}

}  // namespace

void Register(Kind kind, AllAnnouncedFn allAnnounced) { g_all[static_cast<size_t>(kind)] = allAnnounced; }

void Owe(int slot) {
    if (slot > 0 && slot < static_cast<int>(coop::players::kMaxPeers)) g_owed |= 1u << slot;
}

bool Owes(int slot) {
    return slot > 0 && slot < static_cast<int>(coop::players::kMaxPeers) && (g_owed & (1u << slot)) != 0;
}

void Tick(coop::net::Session& session) {
    if (g_owed == 0 || !AllKindsAnnounced()) return;
    for (int slot = 1; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        if (!(g_owed & (1u << slot))) continue;
        if (!session.SendReliableToSlot(slot, coop::net::ReliableKind::ContentListEnd, nullptr, 0)) continue;
        g_owed &= ~(1u << slot);
        UE_LOGI("content_policy: slot %d told that every file this host offers is announced", slot);
    }
}

void OnPeerLeft(int slot) {
    if (slot > 0 && slot < static_cast<int>(coop::players::kMaxPeers)) g_owed &= ~(1u << slot);
}

void OnDisconnect() { g_owed = 0; }

}  // namespace coop::content_policy::host_list
