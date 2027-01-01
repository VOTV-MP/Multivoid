// coop/dev/drill_marker.cpp -- see coop/dev/drill_marker.h.

#include "coop/dev/drill_marker.h"

#include "coop/interactables/grime_judge.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::dev::drill_marker {
namespace {

constexpr size_t kTags = static_cast<size_t>(Tag::kCount);
// The last kRing tokens are kept per tag, by the absolute index of the marker: 4 KiB a tag.

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_offSaid{false};
std::atomic<bool> g_badTagSaid{false};
std::atomic<uint32_t> g_last[kTags];
std::atomic<uint32_t> g_count[kTags];
std::atomic<uint32_t> g_ring[kTags][kRing];

bool Pack(Tag tag, uint32_t token, coop::net::DevDrillMarkerPayload& p) {
    if (static_cast<size_t>(tag) >= kTags) return false;
    p = coop::net::DevDrillMarkerPayload{};
    p.tag = static_cast<uint16_t>(tag);
    p.token = token;
    return true;
}

}  // namespace

void Enable() { g_enabled.store(true, std::memory_order_release); }

bool Send(coop::net::Session& session, Tag tag, uint32_t token) {
    coop::net::DevDrillMarkerPayload p;
    return Pack(tag, token, p) && session.SendReliable(coop::net::ReliableKind::DevDrillMarker, &p, sizeof(p));
}

bool SendToSlot(coop::net::Session& session, int slot, Tag tag, uint32_t token) {
    coop::net::DevDrillMarkerPayload p;
    return Pack(tag, token, p) && session.SendReliableToSlot(slot, coop::net::ReliableKind::DevDrillMarker, &p, sizeof(p));
}

void OnMarker(int senderSlot, const coop::net::DevDrillMarkerPayload& p) {
    if (!g_enabled.load(std::memory_order_acquire)) {
        if (!g_offSaid.exchange(true))
            UE_LOGW("drill_marker: a marker from slot %d arrived and no drill is on -- dropped (said once)", senderSlot);
        return;
    }
    if (p.tag == 0 || p.tag >= kTags) {
        if (!g_badTagSaid.exchange(true))
            UE_LOGW("drill_marker: a marker from slot %d names tag %u, which no drill owns -- dropped (said once)",
                    senderSlot, static_cast<unsigned>(p.tag));
        return;
    }
    const uint32_t index = g_count[p.tag].load(std::memory_order_relaxed);
    g_ring[p.tag][index % kRing].store(p.token, std::memory_order_release);
    g_last[p.tag].store(p.token, std::memory_order_release);
    g_count[p.tag].fetch_add(1, std::memory_order_acq_rel);
    // The one marker a lane acts on: the grime judge's fence (the marker is behind the asks, so it fences them).
    if (p.tag == static_cast<uint16_t>(Tag::kGrime) && p.token == kGrimeStrokes && senderSlot > 0)
        coop::grime_judge::OnStrokesMarker(static_cast<uint8_t>(senderSlot));
}

uint32_t Last(Tag tag) {
    const size_t i = static_cast<size_t>(tag);
    return i < kTags ? g_last[i].load(std::memory_order_acquire) : 0u;
}

uint32_t Count(Tag tag) {
    const size_t i = static_cast<size_t>(tag);
    return i < kTags ? g_count[i].load(std::memory_order_acquire) : 0u;
}

uint32_t TokenAt(Tag tag, uint32_t index) {
    const size_t i = static_cast<size_t>(tag);
    if (i >= kTags) return 0u;
    const uint32_t count = g_count[i].load(std::memory_order_acquire);
    return index < count && count - index <= kRing ? g_ring[i][index % kRing].load(std::memory_order_acquire) : 0u;
}

bool FindWord(Tag tag, uint8_t word, uint32_t& value) {
    const uint32_t count = Count(tag);
    for (uint32_t i = count > kRing ? count - kRing : 0u; i < count; ++i) {
        const uint32_t token = TokenAt(tag, i);
        if ((token >> 24) != word) continue;
        value = token & 0xFFFFFFu;
        return true;
    }
    return false;
}

}  // namespace coop::dev::drill_marker
