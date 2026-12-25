// coop/comms/chat_circle.cpp -- see coop/comms/chat_circle.h.

#include "coop/comms/chat_circle.h"

#include "coop/net/protocol.h"
#include "coop/player/level_visit.h"  // kVisitFloorZ
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_hide.h"
#include "coop/player/remote_player.h"
#include "coop/player/sleep_sync.h"

#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cmath>
#include <cstdio>

namespace coop::chat_circle {
namespace {

constexpr int kSlots = coop::players::kMaxPeers;

constexpr uint32_t Bit(int slot) { return 1u << slot; }

bool Known(const Place& p) {
    return p.known && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

// Both places known.
double Centimetres(const Place& a, const Place& b) {
    const double dx = static_cast<double>(a.x) - b.x;
    const double dy = static_cast<double>(a.y) - b.y;
    const double dz = static_cast<double>(a.z) - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The clock RemotePlayer stamps a pose with: steady-clock milliseconds.
uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void SetKnown(Place& place, const ue_wrap::FVector& at) { place = {true, at.X, at.Y, at.Z}; }

// The host's own body: hidden from the others below the floor of the world, and while it dreams.
Unknown HostPlace(Place& place) {
    ue_wrap::FVector at{};
    void* const actor = coop::players::Registry::Get().Local();
    if (!actor || !ue_wrap::engine::TryGetActorLocation(actor, at)) return Unknown::NoPose;
    if (at.Z < coop::level_visit::kVisitFloorZ ||
        coop::sleep_sync::PeerState(0) == coop::net::SleepPeerState::Dreaming)
        return Unknown::Hidden;
    SetKnown(place, at);
    return Unknown::None;
}

Unknown GuestPlace(uint8_t slot, uint64_t now, Place& place, uint64_t& ageMs) {
    coop::RemotePlayer* const p = coop::players::Registry::Get().Puppet(slot);
    if (coop::puppet_hide::Hidden(slot)) return Unknown::Hidden;
    ue_wrap::FVector at{};
    if (!p || !p->valid() || !p->TryGetStreamedLocation(at) || p->LastPoseMs() == 0) return Unknown::NoPose;
    ageMs = now - p->LastPoseMs();
    if (ageMs > kPoseStaleMs) return Unknown::Stale;
    SetKnown(place, at);
    return Unknown::None;
}

}  // namespace

uint32_t Hears(const Place (&places)[coop::players::kMaxPeers], uint32_t seated, int speaker, uint16_t metres) {
    if (speaker < 0 || speaker >= kSlots) return 0;
    if (metres == 0) return seated | Bit(speaker);
    uint32_t hears = Bit(speaker);
    if (!Known(places[speaker])) return hears;
    const double reach = 100.0 * metres;
    for (int slot = 0; slot < kSlots; ++slot) {
        if ((seated & Bit(slot)) && Known(places[slot]) && Centimetres(places[slot], places[speaker]) <= reach)
            hears |= Bit(slot);
    }
    return hears;
}

bool NobodyNear(uint32_t hears, uint32_t seated, uint32_t plateHidden, int speaker) {
    const uint32_t others = ~Bit(speaker);
    return (seated & others) != 0 && (hears & others & ~plateHidden) == 0;
}

void Gather(uint32_t slots, Around* out) {
    *out = {};
    const uint64_t now = NowMs();
    for (int slot = 0; slot < kSlots; ++slot) {
        if (!(slots & Bit(slot))) continue;
        const uint8_t s = static_cast<uint8_t>(slot);
        out->unknown[slot] = slot == 0 ? HostPlace(out->places[slot])
                                       : GuestPlace(s, now, out->places[slot], out->poseAgeMs[slot]);
        const bool plateShown = slot == 0 ? coop::nameplate::LocalVisible() : coop::nameplate::VisibleForSlot(slot);
        if (!plateShown) out->plateHidden |= Bit(slot);
    }
}

std::string LeftOut(const Around& around, uint32_t seated, uint32_t hears, int speaker) {
    std::string out;
    for (int slot = 0; slot < kSlots; ++slot) {
        if (slot == speaker || !(seated & Bit(slot)) || (hears & Bit(slot))) continue;
        char why[48];
        switch (around.unknown[slot]) {
        case Unknown::Hidden: std::snprintf(why, sizeof(why), "%d:hidden", slot); break;
        case Unknown::NoPose: std::snprintf(why, sizeof(why), "%d:no pose", slot); break;
        case Unknown::Stale:
            std::snprintf(why, sizeof(why), "%d:%llu ms", slot,
                          static_cast<unsigned long long>(around.poseAgeMs[slot]));
            break;
        case Unknown::None:
            if (Known(around.places[slot]) && Known(around.places[speaker]))
                std::snprintf(why, sizeof(why), "%d:%.0f m", slot,
                              Centimetres(around.places[slot], around.places[speaker]) / 100.0);
            else
                std::snprintf(why, sizeof(why), "%d:no speaker", slot);
            break;
        }
        if (!out.empty()) out += ' ';
        out += why;
    }
    return out.empty() ? std::string("nobody") : out;
}

}  // namespace coop::chat_circle
