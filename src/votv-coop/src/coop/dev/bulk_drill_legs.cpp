// coop/dev/bulk_drill_legs.cpp -- the streams the bulk drill's legs send, and how a leg reads its handle's end.
// See coop/dev/bulk_drill.h.

#include "bulk_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/bulk/bulk_wire.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <utility>

namespace coop::dev::bulk_drill_detail {
namespace {

constexpr LegSpec kLegs[kLegCount] = {
    {"1B",         B::kTypeDevHigh, 1u,                 kPatXor,  true},
    {"56KiB",      B::kTypeDevHigh, 56u * 1024u,        kPatXor,  true},
    {"56KiB+1",    B::kTypeDevHigh, 56u * 1024u + 1u,   kPatXor,  true},
    {"1MiB-zeros", B::kTypeDevHigh, 1u << 20,           kPatZero, true},
    {"1MiB-xor",   B::kTypeDevHigh, 1u << 20,           kPatXor,  true},
    {"24MiB",      B::kTypeDevLow,  24u << 20,          kPatXor,  true},
    {"refused",    B::kTypeDevLow,  (32u << 20) + 1u,   kPatXor,  false},
    {"direction",  B::kTypeSave,    1024u,              kPatXor,  false},
    {"second-a",   B::kTypeDevHigh, 4u << 20,           kPatXor,  true},
    {"second-b",   B::kTypeDevHigh, 1024u,              kPatXor,  false},
    {"cancel",     B::kTypeDevHigh, 4u << 20,           kPatXor,  false},
    {"after",      B::kTypeDevHigh, 1u << 20,           kPatXor,  true},
    {"stale",      B::kTypeDevHigh, 4u << 20,           kPatXor,  false},
    {"corrupt",    B::kTypeDevHigh, 1u << 20,           kPatXor,  false},
    {"host-skip",  B::kTypeDevHigh, 1024u,              kPatXor,  false},
    {"host-after", B::kTypeDevHigh, 1u,                 kPatXor,  true},
    {"prio-low",   B::kTypeDevLow,  24u << 20,          kPatXor,  true},
    {"prio-high",  B::kTypeDevHigh, 1u << 20,           kPatXor,  true},
    {"disconnect", B::kTypeDevLow,  24u << 20,          kPatXor,  false},
    {"life2-1MiB", B::kTypeDevHigh, 1u << 20,           kPatXor,  true},
    {"cmal-a",     B::kTypeDevHigh, 1024u,              kPatXor,  false},
    {"cmal-b",     B::kTypeDevHigh, 1u,                 kPatXor,  false},
};

Sent g_sent[kLegCount];

const char* StateName(B::SendState s) {
    switch (s) {
    case B::SendState::Unknown:   return "unknown";
    case B::SendState::Queued:    return "queued";
    case B::SendState::Preparing: return "preparing";
    case B::SendState::Sending:   return "sending";
    case B::SendState::Sent:      return "sent";
    case B::SendState::Done:      return "done";
    case B::SendState::Refused:   return "refused";
    case B::SendState::Cancelled: return "cancelled";
    }
    return "?";
}

}  // namespace

const LegSpec& SpecOf(int leg) { return kLegs[leg >= 0 && leg < kLegCount ? leg : 0]; }

void ResetSent() {
    for (Sent& s : g_sent) s = Sent{};
}

const Sent& Of(int leg) { return g_sent[leg >= 0 && leg < kLegCount ? leg : 0]; }

bool Start(int slot, int leg, B::SendOptions opts) {
    const LegSpec& sp = SpecOf(leg);
    auto bytes = std::make_shared<B::Bytes>(sp.bytes);
    Pattern(sp.pattern, static_cast<uint32_t>(leg)).Fill(bytes->data(), bytes->size());
    uint8_t meta[B::kMetaBytes] = {};
    const uint32_t m[2] = {static_cast<uint32_t>(leg), sp.pattern};  // the Dev type's meta: { leg, pattern }
    std::memcpy(meta, m, sizeof(m));
    opts.onEnd = [leg](B::Handle h, const B::SendStatus& st) {
        Sent& s = g_sent[leg];
        if (!(s.h == h)) return;  // a stream of an earlier phase ending late
        s.ended = true;
        s.st = st;
        Note("leg %s: %s (%s), %llu of %llu B on the wire", SpecOf(leg).name, StateName(st.state),
             B::ReasonName(st.reason), static_cast<unsigned long long>(st.sentBytes),
             static_cast<unsigned long long>(st.totalBytes));
    };
    Sent& s = g_sent[leg];
    s = Sent{};
    s.h = B::Send(slot, sp.type, meta, B::BytesPtr(std::move(bytes)), opts);
    if (!s.h.Valid()) {
        Invalid("the bulk sender is not running: leg %s was not sent", sp.name);
        return false;
    }
    s.started = true;
    Note("leg %s: %u B of type %u to slot %d", sp.name, sp.bytes, static_cast<unsigned>(sp.type), slot);
    return true;
}

Prog Judge(int leg, Want want, B::Reason why) {
    const Sent& s = Of(leg);
    if (!s.started || !s.ended) return Prog::Running;
    const B::SendState state = s.st.state;
    if (want == Want::Refused && s.st.id == 0) {  // no Begin went out: the sender refused it itself, the receiver never saw it
        Fail("leg %s was refused locally (%s); the receiver's rule was never exercised", SpecOf(leg).name,
             B::ReasonName(s.st.reason));
        return Prog::Over;
    }
    const bool ok = (want == Want::Done && state == B::SendState::Done) ||
                    (want == Want::Refused && state == B::SendState::Refused && s.st.reason == why) ||
                    (want == Want::Cancelled && state == B::SendState::Cancelled && s.st.reason == why);
    if (ok) return Prog::Ok;
    char wanted[64];
    if (want == Want::Done) std::snprintf(wanted, sizeof(wanted), "done");
    else std::snprintf(wanted, sizeof(wanted), "%s (%s)", want == Want::Refused ? "refused" : "cancelled", B::ReasonName(why));
    Fail("leg %s ended %s (%s); %s was expected", SpecOf(leg).name, StateName(state), B::ReasonName(s.st.reason), wanted);
    return Prog::Over;
}

bool WireOk(int leg) {
    const LegSpec& sp = SpecOf(leg);
    const uint64_t wire = Of(leg).st.totalBytes;
    const bool deflated = leg == kS1MZ;
    if (deflated ? wire < sp.bytes : wire == sp.bytes) return true;
    Fail("leg %s crossed as %llu B on the wire; %s was expected for %u B", sp.name, static_cast<unsigned long long>(wire),
         deflated ? "fewer (deflated zeros)" : "the same (raw)", sp.bytes);
    return false;
}

Prog RunSequence(int slot, const uint8_t* legs, int count, int& at) {
    while (at < count) {
        const int leg = legs[at];
        if (!Of(leg).started) return Start(slot, leg) ? Prog::Running : Prog::Over;
        const Prog p = Judge(leg, Want::Done);
        if (p != Prog::Ok) return p;
        if (!WireOk(leg)) return Prog::Over;
        ++at;
    }
    return Prog::Ok;
}

}  // namespace coop::dev::bulk_drill_detail
