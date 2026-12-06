// coop/world/bury/bury_wire.cpp -- see coop/world/bury/bury_wire.h.

#include "coop/world/bury/bury_wire.h"

#include "coop/interactables/grime_decal_wire.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/throw_bounds.h"
#include "coop/props/prop_record_wire.h"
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

bool RotationOk(const float (&v)[3]) {
    for (float c : v)
        if (!std::isfinite(c) || std::fabs(c) > kMaxYaw) return false;
    return true;
}

// A shovel throw's velocity: finite, and within the game's own formula at its ceilings (throw_bounds).
bool VelocityOk(const float (&v)[3]) {
    for (const float c : v)
        if (!std::isfinite(c)) return false;
    const double mag = std::sqrt(static_cast<double>(v[0]) * v[0] + static_cast<double>(v[1]) * v[1] + static_cast<double>(v[2]) * v[2]);
    return mag <= static_cast<double>(coop::net::throw_bounds::kMaxShovelThrowCmS);
}

// A hole's fields shared by a HoleBorn and a dig: the class and matType indices, padding and place. The refusal or null.
const char* HoleFieldsRefusal(uint8_t cls, uint8_t matType, uint16_t pad, const float (&place)[3]) {
    if (cls >= N::kBuryHoleClassCount) return "a hole of a class nobody names";
    if (matType >= N::kBuryMatTypeCount) return "a hole of a matType nobody names";
    if (pad != 0) return "a hole with padding set that is not the wire's";
    if (!PlaceOk(place)) return "a hole whose place is not finite or past the world bound";
    return nullptr;
}

// A HoleBorn's rotation and scale: the rotation within a turn either way, each scale component above 0 and within the wire's bound.
const char* HoleShapeRefusal(const float (&rot)[3], const float (&scale)[3]) {
    if (!RotationOk(rot)) return "a hole whose rotation is not finite or past a full turn either way";
    for (const float c : scale)
        if (!std::isfinite(c) || c <= 0.f || c > N::kBuryHoleScaleMax) return "a hole whose scale is not above 0 and within the wire's bound";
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
        if (len != sizeof(N::BuryIdPayload)) return Refuse(slot, "a mound end or pull-out whose length is not its op's");
        N::BuryIdPayload p{};
        std::memcpy(&p, payload, sizeof(p));
        if (p.id == 0) return Refuse(slot, "a mound end or pull-out with no id");
        out.id = p.id;
        return true;
    }
    case N::bury_op::kMoundDrainDone:
    case N::bury_op::kHoleDrainDone: {
        if (len != sizeof(N::BuryDrainDonePayload)) return Refuse(slot, "a drain-done whose length is not its op's");
        N::BuryDrainDonePayload p{};
        std::memcpy(&p, payload, sizeof(p));
        out.rows = p.rows;
        return true;
    }
    case N::bury_op::kHoleBorn:
        if (len != sizeof(N::BuryHoleBornPayload)) return Refuse(slot, "a hole row whose length is not a row's");
        std::memcpy(&out.hole, payload, sizeof(out.hole));
        if (out.hole.id == 0) return Refuse(slot, "a hole row with no id");
        if (const char* why = HoleFieldsRefusal(out.hole.cls, out.hole.matType, out.hole.pad, out.hole.place)) return Refuse(slot, why);
        if (const char* why = HoleShapeRefusal(out.hole.rot, out.hole.scale)) return Refuse(slot, why);
        if (!std::isfinite(out.hole.age) || out.hole.age < 0.f || out.hole.age > kMaxSeconds)
            return Refuse(slot, "a hole row whose age is not finite or outside 0 to a million seconds");
        out.id = out.hole.id;
        return true;
    case N::bury_op::kHoleGone: {
        if (len != sizeof(N::BuryIdPayload)) return Refuse(slot, "a hole end whose length is not its op's");
        N::BuryIdPayload p{};
        std::memcpy(&p, payload, sizeof(p));
        if (p.id == 0) return Refuse(slot, "a hole end with no id");
        out.id = p.id;
        return true;
    }
    default:
        return Refuse(slot, "a mound message of an op nobody knows");
    }
}

bool AdmitAsk(const uint8_t* payload, size_t len, uint8_t slot, bool hostRole, Ask& out) {
    if (!hostRole) return Refuse(slot, "a bury ask received on a client");
    if (slot == 0 || slot >= coop::players::kMaxPeers) return Refuse(slot, "a bury ask that is not from a client's slot");
    if (!payload || len < 1) return Refuse(slot, "a bury ask with no op");
    out = Ask{};
    out.op = payload[0];
    switch (out.op) {
    case N::bury_ask_op::kDig:
        if (len != sizeof(N::BuryDigAskPayload)) return Refuse(slot, "a dig ask whose length is not an ask's");
        std::memcpy(&out.dig, payload, sizeof(out.dig));
        if (out.dig.requestId == 0) return Refuse(slot, "a dig ask with no request id");
        if (const char* why = HoleFieldsRefusal(out.dig.cls, out.dig.matType, out.dig.pad, out.dig.place)) return Refuse(slot, why);
        return true;
    case N::bury_ask_op::kUse:
        if (len != sizeof(N::BuryUseAskPayload)) return Refuse(slot, "a use ask whose length is not an ask's");
        std::memcpy(&out.use, payload, sizeof(out.use));
        if (out.use.requestId == 0) return Refuse(slot, "a use ask with no request id");
        if (out.use.holeId == 0) return Refuse(slot, "a use ask with no hole id");
        return true;
    case N::bury_ask_op::kFill:
        if (len != sizeof(N::BuryFillAskPayload)) return Refuse(slot, "a fill ask whose length is not an ask's");
        std::memcpy(&out.fill, payload, sizeof(out.fill));
        if (out.fill.requestId == 0) return Refuse(slot, "a fill ask with no request id");
        if (out.fill.holeId == 0) return Refuse(slot, "a fill ask with no hole id");
        if (out.fill.ballEid == 0) return Refuse(slot, "a fill ask with no ball eid");
        return true;
    case N::bury_ask_op::kUseCarried:
        if (len != sizeof(N::BuryUseCarriedAskPayload)) return Refuse(slot, "a carried use ask whose length is not an ask's");
        std::memcpy(&out.useCarried, payload, sizeof(out.useCarried));
        if (out.useCarried.requestId == 0) return Refuse(slot, "a carried use ask with no request id");
        if (out.useCarried.holeId == 0) return Refuse(slot, "a carried use ask with no hole id");
        if (out.useCarried.eid == 0) return Refuse(slot, "a carried use ask with no eid");
        return true;
    case N::bury_ask_op::kThrow:
        if (len != sizeof(N::BuryThrowAskPayload)) return Refuse(slot, "a throw ask whose length is not an ask's");
        std::memcpy(&out.throwAsk, payload, sizeof(out.throwAsk));
        if (out.throwAsk.requestId == 0) return Refuse(slot, "a throw ask with no request id");
        if (!PlaceOk(out.throwAsk.place)) return Refuse(slot, "a throw ask whose place is not finite or past the world bound");
        if (!RotationOk(out.throwAsk.rot)) return Refuse(slot, "a throw ask whose rotation is not finite or past a full turn either way");
        if (!VelocityOk(out.throwAsk.vel)) return Refuse(slot, "a throw ask whose velocity is not finite or past the shovel's bound");
        return true;
    default:
        return Refuse(slot, "a bury ask of an op nobody knows");
    }
}

size_t CarryMaxChunks() {
    constexpr size_t kChunk = sizeof(N::BlobChunkPayload::data);
    constexpr size_t kMaxBlob = sizeof(uint16_t) + coop::props::prop_record_wire::kMaxRecordBytes;
    return (kMaxBlob + kChunk - 1) / kChunk;
}

bool AdmitCarryChunk(const uint8_t* payload, size_t len, uint8_t slot, bool hostRole, N::BlobChunkPayload& out) {
    if (!hostRole) return Refuse(slot, "a bury carry chunk received on a client");
    if (slot == 0 || slot >= coop::players::kMaxPeers) return Refuse(slot, "a bury carry chunk that is not from a client's slot");
    if (!payload || len != sizeof(N::BlobChunkPayload)) return Refuse(slot, "a bury carry chunk whose length is not a chunk's");
    std::memcpy(&out, payload, sizeof(out));
    if (out.blobSeq == 0) return Refuse(slot, "a bury carry chunk naming no request");
    if (out.chunks == 0 || out.chunks > CarryMaxChunks()) return Refuse(slot, "a bury carry chunk declaring no chunk or more than a record needs");
    if (out.chunkIdx >= out.chunks) return Refuse(slot, "a bury carry chunk whose index is past its count");
    if (out.chunkLen > sizeof(out.data)) return Refuse(slot, "a bury carry chunk using more than its data");
    return true;
}

bool AdmitAnswer(const uint8_t* payload, size_t len, uint8_t slot, bool hostRole, Answer& out) {
    if (hostRole) return Refuse(slot, "a bury answer received on the host");
    if (slot != 0) return Refuse(slot, "a bury answer that is not the host's");
    if (!payload || len < 1) return Refuse(slot, "a bury answer with no op");
    out = Answer{};
    out.op = payload[0];
    switch (out.op) {
    case N::bury_answer_op::kRefused: {
        if (len != sizeof(N::BuryRefusedPayload)) return Refuse(slot, "a bury refusal whose length is not its op's");
        N::BuryRefusedPayload p{};
        std::memcpy(&p, payload, sizeof(p));
        if (p.requestId == 0) return Refuse(slot, "a bury refusal with no request id");
        if (p.reason == 0 || p.reason >= N::bury_reason::kCount) return Refuse(slot, "a bury refusal of a reason nobody names");
        out.requestId = p.requestId;
        out.reason = p.reason;
        return true;
    }
    case N::bury_answer_op::kConsumed: {
        if (len != sizeof(N::BuryConsumedPayload)) return Refuse(slot, "a bury consumed answer whose length is not its op's");
        N::BuryConsumedPayload p{};
        std::memcpy(&p, payload, sizeof(p));
        if (p.requestId == 0) return Refuse(slot, "a bury consumed answer with no request id");
        out.requestId = p.requestId;
        return true;
    }
    default:
        return Refuse(slot, "a bury answer of an op nobody knows");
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
