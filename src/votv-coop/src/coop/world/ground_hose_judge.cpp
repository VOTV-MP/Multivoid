// coop/world/ground_hose_judge.cpp -- the checks a client's hose route passes before the host lays it. See
// coop/world/ground_hose_sync.h.
//
// MTA's server judges a client's change request before it writes the element's data, and what it writes is its own
// (Packet_CustomData, CGame.cpp:2715-2798). Here the datum is a hose, the request is the client's record of it, and what the
// host lays is a record it builds itself from the checked fields -- the points, the faucet key and the sprinkler key -- with
// its own class, key, transform and scale, never the client's.

#include "ground_hose_internal.h"

#include "coop/config/config.h"   // the garden hose drill's red arms
#include "coop/config/config_registry.h"
#include "coop/props/prop_key_index.h"

#include "ue_wrap/actors/ground_hose.h"

#include <array>

namespace coop::ground_hose_sync::detail {
namespace {

namespace H = ue_wrap::ground_hose;

constexpr float kRouteReachCm = 1000.f;   // a route's sender from its last point: the coil finishes where it stands
constexpr float kTakeReachCm = 800.f;     // a removal's sender, or a re-lay's, from the hose's nearest point

// The laying step is groundHose_C's `max`, a default of 50: the hose adds a point once its player has walked that far. A
// point is read at a tick, so a long frame adds the walked path past it, and the last point of a route is added at the
// sprinkler the coil is used on, which the player reaches by arm. Eight steps is the margin over all of them.
constexpr float kLayStepCm = 50.f;
constexpr float kStepMaxCm = 8.f * kLayStepCm;
// A laid hose's first point is the faucet connector's own location: the coil spawns the hose at the connector, and the hose
// takes its actor location as its first point. The slack is for a faucet moved since.
constexpr float kStartSlackCm = 50.f;

float DistSq3(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

float DistSqTo(const ue_wrap::FVector& a, const std::array<float, 3>& b) {
    const float dx = a.X - b[0], dy = a.Y - b[1], dz = a.Z - b[2];
    return dx * dx + dy * dy + dz * dz;
}


// The garden hose drill's red arm no_judge (never set): every check below passes, so what a client forges is laid.
bool Unjudged() {
    static const bool red = coop::config::ResolveEnum(coop::config_registry::rows::ground_hose_red) == "no_judge";
    return red;
}

// The first check a route fails, or kCount. `faucet` and `sprinkler` are the ends of this world the record's keys name.
Refusal Check(const SaveRecord& wire, const std::wstring& key, void* existing, const ue_wrap::FVector& by,
              void* faucet, void* sprinkler) {
    const auto& pts = wire.vectors[0];
    if (DistSqTo(by, pts.back()) > kRouteReachCm * kRouteReachCm) return Refusal::Reach;
    if (!faucet) return Refusal::NoFaucet;
    if (H::FindFaucet(key)) return Refusal::KeyTaken;   // a key that is a faucet's is no hose's
    if (existing) {
        // The host's own player laying it again: that edit stands. A hose already there is re-laid by a sender who is by it.
        if (H::IsLaying(existing)) return Refusal::LayingOnHost;
        SaveRecord have;
        if (!H::Capture(existing, have) || !InTakeReach(by, have)) return Refusal::Reach;
    } else if (coop::prop_key_index::AnotherHolder(key, nullptr) != coop::prop_key_index::Read::Miss) {
        // The game keeps one registry of keys: a new hose may not take another actor's, and an index that cannot say is a no.
        return Refusal::KeyTaken;
    }
    void* held = H::FaucetHose(faucet);
    if (held && held != existing) return Refusal::FaucetTaken;
    if (sprinkler) {
        if (!H::IsSprinkler(sprinkler)) return Refusal::NotSprinkler;
        void* sheld = H::SprinklerHose(sprinkler);
        if (sheld && sheld != existing) return Refusal::SprinklerTaken;
    }
    ue_wrap::FVector connector{};
    if (!H::FaucetConnector(faucet, connector) || DistSqTo(connector, pts.front()) > kStartSlackCm * kStartSlackCm)
        return Refusal::BadStart;
    for (size_t i = 1; i < pts.size(); ++i)
        if (DistSq3(pts[i - 1], pts[i]) > kStepMaxCm * kStepMaxCm) return Refusal::BadStep;
    return Refusal::kCount;
}

}  // namespace

bool InTakeReach(const ue_wrap::FVector& by, const SaveRecord& hoseRec) {
    if (Unjudged()) return true;
    if (hoseRec.vectors.empty()) return false;
    for (const auto& p : hoseRec.vectors[0])
        if (DistSqTo(by, p) <= kTakeReachCm * kTakeReachCm) return true;
    return false;
}

bool JudgeRoute(const SaveRecord& wire, const std::wstring& key, void* existing, const ue_wrap::FVector& by, Route& out,
                Refusal& why) {
    const auto& pts = wire.vectors[0];
    std::wstring fk, sk;
    H::RecordKeys(wire, fk, sk);
    void* faucet = ValidKey(fk) ? H::FindFaucet(fk) : nullptr;
    void* sprinkler = ValidKey(sk) ? coop::prop_key_index::Find(sk) : nullptr;
    const Refusal first = Check(wire, key, existing, by, faucet, sprinkler);
    if (first != Refusal::kCount && !Unjudged()) return why = first, false;

    // What the host lays: its own class, the key, a transform from the first point at unit scale, the points and the two keys
    // (a sprinkler key no sprinkler here holds is no tie, so the record says None). No other group of the client's.
    out.rec = SaveRecord{};
    out.rec.className = L"groundHose_C";
    out.rec.key = key;
    out.rec.xform = {0.f, 0.f, 0.f, 1.f, pts.front()[0], pts.front()[1], pts.front()[2], 1.f, 1.f, 1.f};
    out.rec.vectors = {pts};
    out.rec.names = {{fk, sprinkler ? sk : std::wstring(L"None")}};
    out.faucet = faucet;
    out.sprinkler = sprinkler;
    return true;
}

}  // namespace coop::ground_hose_sync::detail
