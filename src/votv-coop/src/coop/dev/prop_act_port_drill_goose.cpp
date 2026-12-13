// coop/dev/prop_act_port_drill_goose.cpp -- the goose's arm of the ported families' drill (coop/dev/prop_act_port_drill): a
// client's break of a goose plush runs on the host, whose Rufus reach the witness. See coop/props/prop_act_goose.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"

#include "ue_wrap/core/reflection.h"

#include <cstdint>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R = ue_wrap::reflection;

constexpr uint8_t kGoose = static_cast<uint8_t>(coop::net::PropActFamily::Goose);

// The Rufus standing in this peer's world: the host's own births, a client's NPC mirrors of them. Read at the host's seeds and its
// run, and by the witness at the host's word; not on a timed path.
int32_t Rufus() {
    int32_t n = 0;
    for (void* o : R::FindObjectsByClass(L"rufus_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

// The asker runs its copy's own `broken`, as a throw or a blast does: its gate cancels it and asks the host, which breaks its copy.
// The break is judged by what it leaves: the host's Rufus count rises at its run, and the witness's mirrors come to the host's count.
const Step kVerbs[] = {
    {.what = "goose break", .cls = L"prop_goose_C", .family = kGoose, .commit = false, .press = Press::Call, .action = 0,
     .fn = L"broken", .hold = nullptr, .holdCls = nullptr, .state = false, .leftCount = &Rufus},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("goose", Kind::Verbs, kVerbs)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
