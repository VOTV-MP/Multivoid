// coop/dev/atv_gate_drill_tape.cpp -- the tape arm of the ATV drill (atv_gate_drill=tape_repair): step 2t, a client repairs the
// ATV with a roll of duct tape in its hand. The duct tape is a prop_toolbox_C subclass with nothing of its own, so the game runs
// the toolbox's repair for it, and the host's judge must take it as a toolbox (hand_spend::SpendA). The host lists the tape's
// class first, since its judge reads the client's held class by a class this host has loaded and a host never loads a name a
// client sends. Step 2's events decide it (the host's accepted request and the client's answer, atv_gate_drill_steps.cpp); the
// red is the host's held_class_exact row, which makes the judge ask the plain toolbox alone: the host refuses as no_item.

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
        OnGt([&] { listed = coop::dev::drill_hand::ClassListed(kTapeCls, kTapePath); });
        return listed;
    });
}

bool ActTape(Ctx& c, std::string& why) { return UseDuctTape(c.key, why); }

}  // namespace coop::dev::atv_gate_drill::detail
