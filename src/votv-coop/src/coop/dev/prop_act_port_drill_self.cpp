// coop/dev/prop_act_port_drill_self.cpp -- the Self family's arms of the ported families' drill (coop/dev/prop_act_port_drill):
// the car keys' alarm, an eaten banana's leftover, and the forged arm (an ask naming another player). See coop/props/prop_act_self.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstring>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace PAR = coop::prop_act_request;
constexpr uint8_t kSelf = static_cast<uint8_t>(coop::net::PropActFamily::Self);

void* GamemodeCar() {
    void* const cls = ue_wrap::object_index::ClassByName(L"mainGamemode_C");
    void* gm = nullptr;
    if (cls)
        ue_wrap::object_index::ForEachInstance(
            cls, [](void* ctx, void* o, int32_t) { if (!*static_cast<void**>(ctx) && R::IsLive(o)) *static_cast<void**>(ctx) = o; }, &gm);
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"car") : -1;
    void* const car = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(gm) + off) : nullptr;
    return car && R::IsLive(car) ? car : nullptr;
}

bool CarKeys(void*, uint32_t) { return CallNoArgs(GamemodeCar(), L"alarm"); }
bool HandEat(void*, uint32_t) { return CallNoArgs(coop::hand_item::LocalHandActor(), L"eaten"); }

// The forged arm: a leftover ask of the hand's banana naming `other` (the witness's player, as the host named it) instead of this one's.
bool AskForged(void*, uint32_t other) {
    void* const hand = coop::hand_item::LocalHandActor();
    if (!other || !hand) return false;
    PAR::Pending p;
    p.eid = other;
    p.row = PAR::kFamily;
    p.target.Set(hand);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = 2;   // the leftover
    p.verb[1] = 1;   // a banana, from the hand
    const bool ok = PAR::Ask(p, coop::net::PropActFamily::Self);
    if (ok) coop::prop_act_kit::dev::NoteAsked();
    return ok;
}

// The husks banana leftovers are born as (the row banana_p is this class): what an eaten banana leaves is counted in the world.
int32_t HuskCount() {
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_bananaHusk_C");
    int32_t n = 0;
    if (cls)
        ue_wrap::object_index::ForEachInstance(
            cls, [](void* ctx, void* o, int32_t) { if (R::IsLive(o)) ++*static_cast<int32_t*>(ctx); }, &n);
    return n;
}

const Step kVerbs[] = {
    // A WORLD banana eaten through the game's own eat (the Use family's replay and commit): the host's commit ends the banana
    // before the leftover's ask is served, and the leftover is the host's birth, on the host and on the witness's world.
    {.what = "eaten world banana's husk", .cls = L"prop_food_banana_C", .family = kSelf, .commit = false, .press = Press::Action,
     .action = 4, .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .ownPlayer = true, .askFollows = true,
     .leftCount = &HuskCount},
    // The keys' own use (the game's alarm) is a held item's: the asker holds them, as the judge asks of the hand.
    {"car keys", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"carkeys", L"prop_carKeys_C", false, &CarKeys},
    {"eaten banana's husk", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"banana", L"prop_food_banana_C", false, &HandEat},
};
const Step kForged[] = {
    {"forged leftover", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"banana", L"prop_food_banana_C", false, &AskForged},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("self", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("forged", Kind::Forged, kForged)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
