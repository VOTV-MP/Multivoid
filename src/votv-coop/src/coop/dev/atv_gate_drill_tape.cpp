// coop/dev/atv_gate_drill_tape.cpp -- the tape arm of the ATV drill (atv_gate_drill=tape_repair): step 2t, a client repairs the
// ATV with a roll of duct tape in its hand. The duct tape is a prop_toolbox_C subclass with one use of its own (its class's
// `fixes`), so the game runs the toolbox's repair for it, and the host's judge must take it as a toolbox (hand_spend::SpendA)
// metered by the tape's one use: step 2f, a second repair on that roll, is refused. The host lists the tape's class first,
// since its judge reads the client's held class by a class this host has loaded and a host never loads a name a client
// sends. Step 2's events decide 2t and the answer's reason 2f (atv_gate_drill_steps.cpp); the red is the host's
// held_class_exact row, which makes the judge ask the plain toolbox alone: the host refuses 2t as no_item.

#include "atv_gate_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"

namespace coop::dev::atv_gate_drill::detail {

bool TapeArm() { return coop::config::ResolveEnum(::coop::config_registry::rows::atv_gate_drill) == "tape_repair"; }

bool PreludeTape(Ctx& c, std::string& why) {
    // Step 2's own seed: the ATV damaged, so the repair has something to mend.
    if (!SeedHost(c.key, 20.f, 50.f, why)) return false;
    return WaitUntil("the host lists the duct tape's class", 20, [] {
        bool listed = false;
        OnGt([&] { listed = coop::dev::drill_hand::ClassListed(coop::dev::drill_hand::kTapeCls, coop::dev::drill_hand::kTapePath); });
        return listed;
    });
}

bool ActTape(Ctx& c, std::string& why) { return UseDuctTape(c.key, why); }

}  // namespace coop::dev::atv_gate_drill::detail
