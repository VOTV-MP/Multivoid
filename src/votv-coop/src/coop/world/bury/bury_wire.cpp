// coop/world/bury/bury_wire.cpp -- see coop/world/bury/bury_wire.h.

#include "coop/world/bury/bury_wire.h"

#include "coop/interactables/grime_decal_wire.h"
#include "coop/net/refusal_tally.h"

#include <cmath>
#include <cstring>

namespace coop::bury_wire {
namespace {

namespace N = coop::net;

N::RefusalTally g_refusals{"bury_wire"};

bool Refuse(uint8_t slot, const char* why) {
    g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
    return false;
}

bool PlaceOk(const float (&v)[3]) {
    for (float c : v)
        if (!std::isfinite(c) || std::fabs(c) > N::kMaxCoord) return false;
    return true;
}

constexpr float kMaxYaw = 360.f;       // degrees, either way
constexpr float kMaxSeconds = 1.0e6f;  // a mound's life and age: 600 s at its birth

// A row's fields, the refusal or null.
const char* RowRefusal(const N::BuryMoundRowPayload& r) {
    if (r.cls >= N::kBuryClassCount) return "a mound row of a class nobody names";
    if ((r.flags & ~N::kBuryFlagsMask) != 0 || r.pad != 0) return "a mound row with a flag or padding set that is not the wire's";
    if (r.id == 0) return "a mound row with no id";
    if (!PlaceOk(r.place)) return "a mound row whose place is not finite or past the world bound";
    if (!std::isfinite(r.yaw) || !std::isfinite(r.time) || !std::isfinite(r.s)) return "a mound row whose yaw, time or age is not finite";
    if (std::fabs(r.yaw) > kMaxYaw) return "a mound row whose yaw is past a full turn either way";
    if (r.time < 0.f || r.time > kMaxSeconds || r.s < 0.f || r.s > kMaxSeconds) return "a mound row whose time or age is outside 0 to a million seconds";
    if (r.nameLen == 0 || r.nameLen > N::kBuryNameMax) return "a mound row whose name length is 0 or past the wire's bound";
    for (uint8_t i = 0; i < N::kBuryNameMax; ++i) {
        const unsigned char c = static_cast<unsigned char>(r.name[i]);
        if (i < r.nameLen ? (c < 0x20 || c > 0x7e) : c != 0) return "a mound row whose name is not printable ASCII or not zero past its length";
    }
    if ((r.flags & N::kBuryFlagGrab) != 0 && r.propEid == 0) return "a grab mound row with no prop eid";
    if ((r.flags & N::kBuryFlagNameHash) != 0 && !NameHashOf(r, nullptr)) return "a mound row whose name hash is not 16 hex digits";
    return nullptr;
}

}  // namespace

bool Admit(const uint8_t* payload, size_t len, uint8_t slot, bool hostRole, Message& out) {
    if (hostRole) return Refuse(slot, "a mound message received on the host");
    if (slot != 0) return Refuse(slot, "a mound message that is not the host's");
    if (!payload || len < 1) return Refuse(slot, "a mound message with no op");
    out = Message{};
    out.op = payload[0];
    switch (out.op) {
    case N::bury_op::kMoundRow:
        if (len != sizeof(N::BuryMoundRowPayload)) return Refuse(slot, "a mound row whose length is not a row's");
        std::memcpy(&out.row, payload, sizeof(out.row));
        if (const char* why = RowRefusal(out.row)) return Refuse(slot, why);
        out.id = out.row.id;
        return true;
    case N::bury_op::kMoundGone:
    case N::bury_op::kMoundPulled: {
        if (len != sizeof(N::BuryMoundIdPayload)) return Refuse(slot, "a mound end or pull-out whose length is not its op's");
        N::BuryMoundIdPayload p{};
        std::memcpy(&p, payload, sizeof(p));
        if (p.id == 0) return Refuse(slot, "a mound end or pull-out with no id");
        out.id = p.id;
        return true;
    }
    case N::bury_op::kMoundDrainDone: {
        if (len != sizeof(N::BuryDrainDonePayload)) return Refuse(slot, "a mound drain-done whose length is not its op's");
        N::BuryDrainDonePayload p{};
        std::memcpy(&p, payload, sizeof(p));
        out.rows = p.rows;
        return true;
    }
    default:
        return Refuse(slot, "a mound message of an op nobody knows");
    }
}

bool NameHashOf(const N::BuryMoundRowPayload& row, uint64_t* out) {
    if (row.nameLen != N::kBuryNameHashLen) return false;
    uint64_t h = 0;
    for (uint8_t i = 0; i < N::kBuryNameHashLen; ++i) {
        const char c = row.name[i];
        const int digit = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (digit < 0) return false;
        h = (h << 4) | static_cast<uint64_t>(digit);
    }
    if (out) *out = h;
    return true;
}

void SetNameHash(N::BuryMoundRowPayload& row, uint64_t hash) {
    static const char kHex[] = "0123456789abcdef";
    for (int i = 0; i < N::kBuryNameHashLen; ++i) row.name[i] = kHex[(hash >> (4 * (N::kBuryNameHashLen - 1 - i))) & 0xF];
    row.nameLen = N::kBuryNameHashLen;
    row.flags = static_cast<uint8_t>(row.flags | N::kBuryFlagNameHash);
}

uint64_t PlaceHash(uint8_t cls, const float (&place)[3]) {
    uint32_t bits[3];
    std::memcpy(bits, place, sizeof(bits));
    return coop::grime_decal_wire::PlaceKeyHash{}(coop::grime_decal_wire::PlaceKey{cls, bits[0], bits[1], bits[2]});
}

void Flush() { g_refusals.Flush(N::RefusalTally::Clock::now()); }

void Clear() { g_refusals.Clear(); }

}  // namespace coop::bury_wire
