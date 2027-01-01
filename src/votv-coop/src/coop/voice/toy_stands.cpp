// coop/voice/toy_stands.cpp -- see coop/voice/toy_stands.h.

#include "coop/voice/toy_stands.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/voice/toy_voice_table.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

namespace coop::voice::toy::stands {
namespace {

struct Stand { void* toy = nullptr; ue_wrap::FVector at{}; };
Stand g_stands[coop::net::kMaxPeers];  // by slot

}  // namespace

void Clear() {
    for (Stand& stand : g_stands) stand = {};
}

void Find(const Table& copy) {
    Clear();
    // A visited map lies far below the world: a toy and a listener on two sides of that floor are not together.
    const bool visiting = coop::level_visit::CurrentLevel() != nullptr;
    for (const auto& [eid, e] : copy.Rows()) {
        const uint8_t slot = e.mode == Mode::Playing ? e.speaker : e.mode == Mode::Streaming ? e.streamer : kNobody;
        if (slot >= coop::net::kMaxPeers) continue;
        void* const toy = coop::element::LivePropActor(eid);
        ue_wrap::FVector at{};
        if (!toy || !ue_wrap::engine::TryGetActorLocation(toy, at)) continue;
        if ((at.Z < coop::level_visit::kVisitFloorZ) == visiting) g_stands[slot] = {toy, at};
    }
}

void* ActorOf(int slot) { return slot >= 0 && slot < coop::net::kMaxPeers ? g_stands[slot].toy : nullptr; }

bool PlaceOf(int slot, ue_wrap::FVector& at) {
    if (!ActorOf(slot)) return false;
    at = g_stands[slot].at;
    return true;
}

}  // namespace coop::voice::toy::stands
