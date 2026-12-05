// coop/world/bury/bury_wire.cpp -- see coop/world/bury/bury_wire.h.

#include "coop/world/bury/bury_wire.h"

#include "coop/interactables/grime_decal_wire.h"
#include "coop/net/refusal_tally.h"
#include "coop/text/utf8_codec.h"

#include <cmath>
#include <cstring>
#include <string>
#include <utility>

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
    if (r.nameLen > N::kBuryNameMax) return "a mound row whose name length is past the wire's bound";
    for (uint8_t i = r.nameLen; i < N::kBuryNameMax; ++i)
        if (r.name[i] != 0) return "a mound row whose name is not zero past its length";
    if (!NameOf(r, nullptr)) return "a mound row whose name is not well-formed UTF-8 or holds a NUL";
    if ((r.flags & N::kBuryFlagGrab) != 0 && r.propEid == 0) return "a grab mound row with no prop eid";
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

bool NameOf(const N::BuryMoundRowPayload& row, std::wstring* out) {
    if (row.nameLen > N::kBuryNameMax) return false;
    if (std::memchr(row.name, 0, row.nameLen) != nullptr) return false;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(row.name, row.nameLen, &wide)) return false;
    if (out) *out = std::move(wide);
    return true;
}

std::string WireName(const std::wstring& name, size_t* fullBytes) {
    std::string utf8 = coop::text::ToUtf8Exact(name);
    if (fullBytes) *fullBytes = utf8.size();
    if (utf8.size() > N::kBuryNameMax) {
        size_t n = N::kBuryNameMax;
        while (n > 0 && (static_cast<unsigned char>(utf8[n]) & 0xC0) == 0x80) --n;   // back to the start of the character cut
        utf8.resize(n);
    }
    return utf8;
}

uint64_t PlaceHash(uint8_t cls, const float (&place)[3]) {
    uint32_t bits[3];
    std::memcpy(bits, place, sizeof(bits));
    return coop::grime_decal_wire::PlaceKeyHash{}(coop::grime_decal_wire::PlaceKey{cls, bits[0], bits[1], bits[2]});
}

void Flush() { g_refusals.Flush(N::RefusalTally::Clock::now()); }

void Clear() { g_refusals.Clear(); }

}  // namespace coop::bury_wire
