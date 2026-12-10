// coop/interactables/grime_decal_wire.cpp -- see coop/interactables/grime_decal_wire.h.

#include "coop/interactables/grime_decal_wire.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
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
uint32_t g_roleRefusals[N::grime_op::kAsk + 1] = {};   // per op: a change sent by a role that does not send it

bool Refuse(uint8_t slot, const char* why) {
    g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
    return false;
}

bool RefuseRole(uint8_t op, uint8_t slot, const char* why) {
    ++g_roleRefusals[op];
    return Refuse(slot, why);
}

bool ValueOk(float v) { return std::isfinite(v) && v >= 0.f && v <= N::kGrimeDirtMax; }

// The dev red arm of the role test (grime_role_check_off): a client's change of an op only the host sends is let through to the
// judge, as an ask.
bool RoleCheckOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_role_check_off);
    return s;
}

}  // namespace

bool AdmitChange(const N::GrimeChange& c, uint8_t slot, bool hostRole) {
    if (c.op < N::grime_op::kFall || c.op > N::grime_op::kAsk) return Refuse(slot, "a grime change of an op nobody knows");
    if (c.op == N::grime_op::kAsk) {
        if (!hostRole || slot == 0) return RefuseRole(c.op, slot, "a grime ask that is not a client's to the host");
    } else if ((hostRole || slot != 0) && !(hostRole && RoleCheckOff())) {
        return RefuseRole(c.op, slot, "a grime fall, end or answer that is not the host's to a client");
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

void NormalizeQuat(float q[4]) {
    const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (std::isfinite(len) && len > 0.f) {
        for (int i = 0; i < 4; ++i) q[i] /= len;
    } else {
        q[0] = q[1] = q[2] = 0.f;
        q[3] = 1.f;
    }
    if (q[3] < 0.f)
        for (int i = 0; i < 4; ++i) q[i] = -q[i];
}

void PackQuat(const float in[4], int16_t out[4]) {
    float c[4] = {in[0], in[1], in[2], in[3]};
    NormalizeQuat(c);
    for (int i = 0; i < 4; ++i) out[i] = static_cast<int16_t>(std::lround(c[i] * kQuantOne));
}

void UnpackQuat(const int16_t in[4], float out[4]) {
    for (int i = 0; i < 4; ++i) out[i] = static_cast<float>(in[i]) / kQuantOne;
    NormalizeQuat(out);
}

float QuatAbsDot(const float a[4], const float b[4]) {
    return std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
}

size_t PlaceKeyHash::operator()(const PlaceKey& k) const {
    uint64_t h = 1469598103934665603ull;  // FNV-1a over the four words
    for (uint32_t w : {k.cls, k.x, k.y, k.z}) h = (h ^ w) * 1099511628211ull;
    // A round coordinate's float has its low bits zero, and a word-wise multiply keeps them a function of the words' low bits
    // alone; the table picks its bucket from the low bits, so murmur3's 64-bit finalizer spreads every bit into them.
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 33;
    return static_cast<size_t>(h);
}

uint32_t RoleRefusals(uint8_t op) { return op < sizeof(g_roleRefusals) / sizeof(g_roleRefusals[0]) ? g_roleRefusals[op] : 0u; }

void Flush() { g_refusals.Flush(N::RefusalTally::Clock::now()); }

void Clear() { g_refusals.Clear(); }

}  // namespace coop::grime_decal_wire
