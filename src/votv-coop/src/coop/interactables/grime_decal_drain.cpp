// coop/interactables/grime_decal_drain.cpp -- see coop/interactables/grime_decal_drain.h.

#include "coop/interactables/grime_decal_drain.h"

#include "coop/element/element.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"

#include <bitset>

namespace coop::grime_decal_drain {
namespace {

namespace N = coop::net;

enum class State : uint8_t { Off, Live };

struct Slot {
    State state = State::Off;
    std::bitset<coop::element::kHostRangeSize> bound;   // 4 KiB: one bit per host-range element id
};

coop::net::Session* g_session = nullptr;
Slot g_slots[N::kMaxPeers];

bool SlotOk(int slot) { return slot >= 1 && slot < static_cast<int>(N::kMaxPeers); }
bool EidOk(uint16_t eid) { return eid < coop::element::kHostRangeSize; }

// A slot a send to was refused (it left, or its connection is not up) holds nothing and is sent nothing until its next edge.
void Drop(int slot, const char* why) {
    g_slots[slot] = Slot{};
    UE_LOGW("grime: slot %d holds no decal binds now -- %s", slot, why);
}

bool SendBind(int slot, uint16_t eid) {
    N::DecalBindPayload bind{};
    if (!coop::grime_decal_host::FillBind(eid, bind)) return true;   // ended since: nothing to tell
    if (!g_session->SendReliableToSlot(slot, N::ReliableKind::DecalBind, &bind, sizeof(bind))) return false;
    g_slots[slot].bound.set(eid);
    return true;
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnWorldChange() {
    for (Slot& sl : g_slots) sl = Slot{};
}

void OnMint(uint16_t eid) {
    if (!g_session || !EidOk(eid)) return;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        if (g_slots[slot].state != State::Live) continue;
        if (!g_session->IsSlotWorldReady(slot)) Drop(slot, "it is not world-ready");
        else if (!SendBind(slot, eid)) Drop(slot, "a bind was refused");
    }
}

void OnFreed(uint16_t eid) {
    if (!EidOk(eid)) return;
    for (Slot& sl : g_slots) sl.bound.reset(eid);
}

void SendChange(const N::GrimeChange& change) {
    if (!g_session || !EidOk(change.eid)) return;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (!sl.bound.test(change.eid)) continue;
        if (!g_session->SendReliableToSlot(slot, N::ReliableKind::GrimeState, &change, sizeof(change))) {
            Drop(slot, "a change was refused");
            continue;
        }
        if (change.op == N::grime_op::kEnd) sl.bound.reset(change.eid);
    }
}

void SendTo(int slot, const N::GrimeChange& change) {
    if (!g_session || !SlotOk(slot) || !EidOk(change.eid) || !g_slots[slot].bound.test(change.eid)) return;
    if (!g_session->SendReliableToSlot(slot, N::ReliableKind::GrimeState, &change, sizeof(change)))
        Drop(slot, "an answer was refused");
}

bool Holds(int slot, uint16_t eid) { return g_session && SlotOk(slot) && EidOk(eid) && g_slots[slot].bound.test(eid); }

}  // namespace coop::grime_decal_drain
