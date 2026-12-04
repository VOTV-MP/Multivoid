// coop/props/prop_verb_wasp_nest.cpp -- the prop verb lane's wasp nest (prop_waspnest_C, and its subclasses).
//
// 0.9.0n prop_waspnest_C: a hit (`hitted`) wakes it (`active`), its swarm cloud (`particlesystem`) and buzz (`wasps_cue`)
// on, and its swarms fly out. Each copy woke on the hit its own machine saw. The host's waking is the nest's: its swarms
// cross as world actors (coop/world/world_actor_sync), and the core's sweep names `active` to every client, whose copy
// turns its cloud and buzz on or off with it. No verb: a client's hit wakes the host's nest by its own lanes.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N = coop::net;

constexpr const wchar_t* kNest = L"prop_waspnest_C";
constexpr const wchar_t* kClasses[] = {kNest, nullptr};
constexpr uint8_t kKindNest = 3;
constexpr uint8_t kActive = 1;

uint8_t KindOf(void* prop) { return IsKind(prop, kNest) ? kKindNest : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindNest; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    p.flags = GetBool(prop, L"active") ? kActive : 0;
    p.value = 0;
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the cloud is its look either way*/) {
    const bool on = (p.flags & kActive) != 0;
    if (bool* const b = BoolAt(prop, L"active")) *b = on;
    Sound(prop, L"particlesystem", on);
    Sound(prop, L"wasps_cue", on);
}

bool Valid(const N::PropVerbStatePayload& p) { return p.flags <= kActive && p.granted == 0 && p.value == 0; }

}  // namespace

const Family kWaspNest{.name = L"the wasp nest",
                       .classes = kClasses,
                       .kindOf = &KindOf,
                       .ownsKind = &OwnsKind,
                       .read = &Read,
                       .write = &Write,
                       .valid = &Valid,
                       .swept = true};

}  // namespace coop::prop_verb_sync::internal
