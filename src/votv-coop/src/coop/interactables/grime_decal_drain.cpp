// coop/interactables/grime_decal_drain.cpp -- see coop/interactables/grime_decal_drain.h.

#include "coop/interactables/grime_decal_drain.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/interactables/grime_sync.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <bitset>
#include <unordered_map>
#include <vector>

namespace coop::grime_decal_drain {
namespace {

namespace N = coop::net;

// Rows per net-pump tick: prop_snapshot's pace (coop/props/prop_snapshot), so a join's grime never costs a frame its stall.
// Divergence from MTA, which sends a joiner's whole list as one CEntityAddPacket (CGame.cpp:1438): a join's thousand rows would
// cost a frame, and our reliable datagram carries 228 bytes.
constexpr size_t kRowsPerTick = 100;
// How long a drain waits for a scan pass before it says so (it keeps waiting).
constexpr uint64_t kPassWaitMs = 10000;

enum class State : uint8_t { Off, Draining, Live };

struct Slot {
    State state = State::Off;
    std::bitset<coop::element::kHostRangeSize> bound;   // 4 KiB: one bit per host-range element id
    std::vector<uint16_t> queue;                        // the element ids still to send as rows
    size_t   head = 0;
    uint32_t stamp = 0;     // the scan pass sequence number at the reset edge: a pass that began after it must complete
    uint32_t rows = 0;      // the rows sent in this drain
    uint64_t edgeMs = 0;
    bool     waitSaid = false;
    bool     holdSaid = false;                       // the dev hold stopped this drain (grime_drain_hold)
    std::unordered_map<uint16_t, float> edgeValue;   // the dev red arm's: each element's value at the reset edge
};

coop::net::Session* g_session = nullptr;
Slot g_slots[N::kMaxPeers];
bool g_released = false;        // the join drill let the held drain run
uint32_t g_drainsDone = 0;

// The dev rows of the join drill, each a one-condition mutation at its seam, resolved once.
bool DrainHold() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_drain_hold);
    return s;
}
bool StaleValue() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_drain_stale_value);
    return s;
}
bool BitOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_bit_off);
    return s;
}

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

// One slot's drain: up to kRowsPerTick rows, and when the queue is empty and a scan pass that began after the reset edge has
// completed, the drain-done and LIVE. The rows go outside SnapshotSendScope, so the join gate keeps them in FIFO order behind the
// replayed and live spill words already queued for the slot.
void DrainSlot(int slot) {
    Slot& sl = g_slots[slot];
    if (!g_session->IsSlotWorldReady(slot)) return Drop(slot, "it is not world-ready");
    if (DrainHold() && !g_released) {   // the queue is filled; the rows wait for the drill
        if (!sl.holdSaid) {
            sl.holdSaid = true;
            UE_LOGI("grime: slot %d's drain is held after filling its queue (grime_drain_hold)", slot);
        }
        return;
    }
    size_t n = 0;
    while (n < kRowsPerTick && sl.head < sl.queue.size()) {
        const uint16_t eid = sl.queue[sl.head++];
        if (sl.bound.test(eid)) continue;
        N::DecalBindPayload bind{};
        if (!coop::grime_decal_host::FillBind(eid, bind)) continue;
        if (StaleValue()) {   // the red: the value of the reset edge, whatever the element holds as the row is sent
            const auto edge = sl.edgeValue.find(eid);
            if (edge != sl.edgeValue.end()) bind.value = edge->second;
        }
        if (!g_session->SendReliableToSlot(slot, N::ReliableKind::DecalBind, &bind, sizeof(bind)))
            return Drop(slot, "a row was refused");
        if (!BitOff()) sl.bound.set(eid);   // the red: a row sets no bit, so no later change of the decal is sent
        ++sl.rows;
        ++n;
    }
    if (sl.head < sl.queue.size()) return;
    sl.queue.clear();
    sl.head = 0;
    if (coop::grime_sync::CompletedPassBegin() <= sl.stamp) {
        if (!sl.waitSaid && N::NowMs() - sl.edgeMs > kPassWaitMs) {
            sl.waitSaid = true;
            UE_LOGW("grime: slot %d's drain waits on a scan pass that began after its reset edge; none completed in %llu ms",
                    slot, static_cast<unsigned long long>(kPassWaitMs));
        }
        return;
    }
    const size_t unminted = coop::grime_decal_host::Unminted();
    N::DecalDrainDonePayload done{static_cast<uint16_t>(std::min<uint32_t>(sl.rows, 0xFFFF)),
                                  static_cast<uint16_t>(std::min<size_t>(unminted, 0xFFFF))};
    if (!g_session->SendReliableToSlot(slot, N::ReliableKind::DecalDrainDone, &done, sizeof(done)))
        return Drop(slot, "the drain-done was refused");
    UE_LOGI("grime: drain-done slot=%d rows=%u unminted=%u", slot, static_cast<unsigned>(done.rows), static_cast<unsigned>(done.unminted));
    ++g_drainsDone;
    sl.state = State::Live;
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnResetEdge(int slot) {
    if (!g_session || !SlotOk(slot)) return;
    Slot& sl = g_slots[slot];
    sl = Slot{};
    sl.state = State::Draining;
    sl.stamp = coop::grime_sync::PassBeginSeq();
    sl.edgeMs = N::NowMs();
    coop::grime_decal_host::AnnouncedIds(sl.queue);
    if (StaleValue())
        for (const uint16_t eid : sl.queue) {
            float v = 0.f;
            if (coop::grime_decal_host::ValueOf(eid, v)) sl.edgeValue[eid] = v;
        }
    UE_LOGI("grime: slot %d reset edge -- %zu decal element(s) queued for its drain", slot, sl.queue.size());
}

void OnPeerLeft(int slot) {
    if (SlotOk(slot)) g_slots[slot] = Slot{};
}

void OnWorldChange() {
    for (Slot& sl : g_slots) sl = Slot{};
    g_released = false;
}

void OnMint(uint16_t eid) {
    if (!g_session || !EidOk(eid)) return;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.state == State::Off) continue;
        if (!g_session->IsSlotWorldReady(slot)) Drop(slot, "it is not world-ready");
        else if (sl.state == State::Draining) sl.queue.push_back(eid);   // a draining slot never gets a live bind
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

bool HoldingDrain() {
    for (const Slot& sl : g_slots)
        if (sl.state == State::Draining && sl.holdSaid) return true;
    return false;
}

void ReleaseHold() {
    g_released = true;
    UE_LOGI("grime: the drain hold is released");
}

uint32_t DrainsDone() { return g_drainsDone; }

void Tick() {
    if (!g_session) return;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (g_slots[slot].state == State::Draining) DrainSlot(slot);
}

}  // namespace coop::grime_decal_drain
