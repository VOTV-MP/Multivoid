// coop/interactables/grime_decal_wire.cpp -- see coop/interactables/grime_decal_wire.h.

#include "coop/interactables/grime_decal_wire.h"

#include "coop/element/registry.h"
#include "coop/net/refusal_tally.h"

#include <cmath>

namespace coop::grime_decal_wire {
namespace {

namespace N = coop::net;

constexpr float kQuantOne = 32767.f;
// A unit quaternion times 32767, rounded per part: its squared norm sits within a little of 32767 squared.
constexpr float kNormLo = 0.9f * kQuantOne * kQuantOne;
constexpr float kNormHi = 1.1f * kQuantOne * kQuantOne;

N::RefusalTally g_refusals{"grime_wire"};

bool Refuse(uint8_t slot, const char* why) {
    g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
    return false;
}

bool ValueOk(float v) { return std::isfinite(v) && v >= 0.f && v <= N::kGrimeDirtMax; }

}  // namespace

bool AdmitChange(const N::GrimeChange& c, uint8_t slot, bool hostRole) {
    if (c.op < N::grime_op::kFall || c.op > N::grime_op::kAsk) return Refuse(slot, "a grime change of an op nobody knows");
    if (c.op == N::grime_op::kAsk) {
        if (!hostRole || slot == 0) return Refuse(slot, "a grime ask that is not a client's to the host");
    } else if (hostRole || slot != 0) {
        return Refuse(slot, "a grime fall, end or answer that is not the host's to a client");
    }
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(c.eid)) return Refuse(slot, "a grime change naming an id outside the host range");
    if (!ValueOk(c.value)) return Refuse(slot, "a grime change whose value is not a dirt the game can hold");
    return true;
}

bool AdmitBind(const N::DecalBindPayload& b, uint8_t slot, bool hostRole) {
    if (hostRole || slot != 0) return Refuse(slot, "a decal bind that is not the host's to a client");
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(b.eid)) return Refuse(slot, "a decal bind naming an id outside the host range");
    if (b.twins == 0) return Refuse(slot, "a decal bind with no twins counted");
    if (!ValueOk(b.value)) return Refuse(slot, "a decal bind whose value is not a dirt the game can hold");
    for (float v : b.loc)
        if (!std::isfinite(v) || std::fabs(v) > N::kMaxCoord) return Refuse(slot, "a decal bind whose location is not finite or past the world bound");
    float norm = 0.f;
    for (int16_t c : b.q) norm += static_cast<float>(c) * static_cast<float>(c);
    if (!(norm >= kNormLo && norm <= kNormHi)) return Refuse(slot, "a decal bind whose orientation is not a unit quaternion");
    return true;
}

bool AdmitDrainDone(uint8_t slot, bool hostRole) {
    if (hostRole || slot != 0) return Refuse(slot, "a decal drain-done that is not the host's to a client");
    return true;
}

void PackQuat(const float in[4], int16_t out[4]) {
    float c[4] = {in[0], in[1], in[2], in[3]};
    const float len = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
    if (std::isfinite(len) && len > 0.f) {
        for (float& v : c) v /= len;
    } else {
        c[0] = c[1] = c[2] = 0.f;
        c[3] = 1.f;
    }
    if (c[3] < 0.f)
        for (float& v : c) v = -v;
    for (int i = 0; i < 4; ++i) out[i] = static_cast<int16_t>(std::lround(c[i] * kQuantOne));
}

void Flush() { g_refusals.Flush(N::RefusalTally::Clock::now()); }

void Clear() { g_refusals.Clear(); }

}  // namespace coop::grime_decal_wire
