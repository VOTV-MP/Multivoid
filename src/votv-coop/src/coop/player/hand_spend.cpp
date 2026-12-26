// coop/player/hand_spend.cpp -- see coop/player/hand_spend.h.

#include "coop/player/hand_spend.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "coop/player/hand_item.h"
#include "coop/player/roster_ledger.h"  // PerSlotState

namespace coop::hand_spend {
namespace {

// The drill's red arms (config row hand_spend_drill), read here only, by the rule each turns off.
bool Arm(const char* value) { return coop::config::ResolveEnum(::coop::config_registry::rows::hand_spend_drill) == value; }
bool Unchecked() { static const bool on = Arm("hand_spend_unchecked"); return on; }  // the held class is not checked
bool NoLatch() { static const bool on = Arm("hand_spend_no_latch"); return on; }     // a hold's uses are not kept

// The hold generation of the last item a request spent, and the uses counted of it.
struct Spent { uint32_t gen = 0, uses = 0; };
coop::roster_ledger::PerSlotState<Spent> g_spent;

// The slot's record for its current hold: a hold announced after the last spend starts over.
Spent& Current(uint8_t slot) {
    Spent& sp = g_spent[slot];
    const uint32_t gen = coop::hand_item::HoldGeneration(slot);
    if (gen != sp.gen) {
        sp.gen = gen;
        sp.uses = 0;
    }
    return sp;
}

bool Count(uint8_t slot, uint32_t uses) {
    Spent& sp = Current(slot);
    if (!NoLatch() && sp.uses >= uses) return false;
    ++sp.uses;
    return true;
}

}  // namespace

bool Spend(uint8_t slot, const wchar_t* cls, uint32_t uses) {
    if (!Unchecked() && !coop::hand_item::LastHeldClassIs(slot, cls)) return false;
    return Count(slot, uses);
}

uint32_t Left(uint8_t slot, uint32_t uses) {
    const Spent& sp = Current(slot);
    return sp.uses >= uses ? 0u : uses - sp.uses;
}

uint32_t LeftOf(uint8_t slot, uint32_t gen, uint32_t uses) {
    const Spent& sp = g_spent[slot];
    if (gen != sp.gen) return static_cast<int32_t>(gen - sp.gen) > 0 ? uses : 0u;
    return sp.uses >= uses ? 0u : uses - sp.uses;
}

bool SpendOf(uint8_t slot, uint32_t gen, uint32_t uses) {
    if (!NoLatch() && LeftOf(slot, gen, uses) == 0) return false;
    Spent& sp = g_spent[slot];
    if (gen != sp.gen) sp = Spent{gen, 0};
    ++sp.uses;
    return true;
}

bool SpendA(uint8_t slot, const wchar_t* base, UsesOf usesOf, bool& unread) {
    unread = false;
    if (!Unchecked() && !coop::hand_item::LastHeldClassIsA(slot, base)) return false;
    // The unchecked red may spend an empty hand: its uses are then the base class's.
    const std::wstring held = coop::hand_item::LastHeldClass(slot);
    uint32_t uses = 0;
    if (!usesOf(held.empty() ? std::wstring(base) : held, uses)) {
        unread = true;
        return false;
    }
    return Count(slot, uses);
}

}  // namespace coop::hand_spend
