// coop/props/prop_verb_copper_wire.cpp -- the prop verb lane's copper wire (prop_copperwire_C, and its subclasses).
//
// 0.9.0n prop_copperwire_C: its `uses`, which the host's crafts spend, were the host's alone, so a client looking at it
// read its old count. No verb: the core's sweep names the uses (the low byte its flags, so a change is a change of the
// count) to every client, whose copy writes them.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N = coop::net;

constexpr const wchar_t* kWire = L"prop_copperwire_C";
constexpr const wchar_t* kClasses[] = {kWire, nullptr};
constexpr uint8_t kKindWire = 30;
constexpr int32_t kMaxUses = 0xFFFF;

uint8_t KindOf(void* prop) { return IsKind(prop, kWire) ? kKindWire : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindWire; }

// Its count, the low byte its state.
bool Read(void* prop, N::PropVerbStatePayload& p) {
    const int32_t* const n = IntAt(prop, L"uses");
    if (!n) return false;
    p.value = *n;
    p.flags = static_cast<uint8_t>(p.value & 0xFF);
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: a count is its look either way*/) {
    if (int32_t* const n = IntAt(prop, L"uses")) *n = p.value;
}

bool Valid(const N::PropVerbStatePayload& p) {
    return p.granted == 0 && p.value >= 0 && p.value <= kMaxUses && p.flags == static_cast<uint8_t>(p.value & 0xFF);
}

}  // namespace

const Family kCopperWire{.name = L"the copper wire",
                         .classes = kClasses,
                         .kindOf = &KindOf,
                         .ownsKind = &OwnsKind,
                         .read = &Read,
                         .write = &Write,
                         .valid = &Valid,
                         .swept = true,
                         .flagsOnly = true};

}  // namespace coop::prop_verb_sync::internal
