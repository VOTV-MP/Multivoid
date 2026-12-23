// coop/dev/prop_act_port_drill_self.cpp -- the Self family's arms of the ported families' drill (coop/dev/prop_act_port_drill):
// the car keys' alarm, an eaten banana's and coffee's leftover, and the forged arm (an ask naming another player). See coop/props/prop_act_self.

#include "prop_act_port_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace PAR = coop::prop_act_request;
namespace E   = ue_wrap::engine;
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

// A rune altar (no prop row spawns one: it is a level actor, born by its class) at `at`, or null.
void* SpawnAltarAt(const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::object_index::ClassByName(L"altar_C");
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    return a && E::FinishDeferredSpawn(a, at, ue_wrap::FRotator{}) ? a : nullptr;
}
constexpr float kAltarAsideCm = 40.f;   // the altar stands this far beside the player it is for, within the knife's reach of it

// HOST: an altar beside the asker's puppet, which stands still until this step's press (the step is the arm's first, with no walk
// before it), so the judge's own test of the altar's bounds against the puppet's place holds.
void SeedAltar(void*) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kAskerSlot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at))
        return Finish(coop::rig_verdict::Outcome::Invalid, "the asker's puppet has no place on the host to stand an altar beside");
    at.X += kAltarAsideCm;
    if (!SpawnAltarAt(at))
        Finish(coop::rig_verdict::Outcome::Invalid, "the host could not spawn an altar_C (its class is not loaded, or the spawn failed)");
}
// ASKER: the knife's check of an altar of its copy's own beside its player: the game's `check` the stab calls, whose watch asks.
bool CheckAltar(void*, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    at.X += kAltarAsideCm;
    return CallNoArgs(SpawnAltarAt(at), L"check");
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

// The empty cups a drunk coffee leaves: plain props of the row `cup`.
int32_t CupCount() {
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_C");
    int32_t n = 0;
    if (cls)
        ue_wrap::object_index::ForEachInstance(
            cls, [](void* ctx, void* o, int32_t) {
                if (R::IsLive(o) && ue_wrap::prop::GetPropNameString(o) == L"cup") ++*static_cast<int32_t*>(ctx);
            }, &n);
    return n;
}

const Step kVerbs[] = {
    // The ritual knife's check, first: the host's altar stands beside the asker where it stands (no walk before this step).
    {"rune altar check", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"ritualKnife", L"prop_ritualKnife_C", false, &CheckAltar,
     &SeedAltar},
    // A WORLD banana eaten through the game's own eat (the Use family's replay and commit): the host's commit ends the banana
    // before the leftover's ask is served, and the leftover is the host's birth, on the host and on the witness's world.
    {.what = "eaten world banana's husk", .cls = L"prop_food_banana_C", .family = kSelf, .commit = false, .press = Press::Action,
     .action = 4, .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .ownPlayer = true, .askFollows = true,
     .leftCount = &HuskCount},
    // The keys' own use (the game's alarm) is a held item's: the asker holds them, as the judge asks of the hand.
    {"car keys", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"carkeys", L"prop_carKeys_C", false, &CarKeys},
    {"eaten banana's husk", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"banana", L"prop_food_banana_C", false, &HandEat},
    // The bunny egg's last bite (its own `eaten`): no prop row spawns this class (the level's egg spawner does), so the hand is
    // written with an egg's row (easteregg_1) and the class the judge asks of the hand.
    {"bunny egg's last bite", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"easteregg_1", L"prop_easteregg_bunnyOwn_C", false,
     &HandEat},
};
// HOST: the coffee keeps its place and its drink: its own tick, off here, spills a cup that tips over.
void SteadyCoffee(void* coffee) {
    if (!E::SetActorTickEnabled(coffee, false))
        Finish(coop::rig_verdict::Outcome::Invalid, "the host could not still the coffee's tick");
}
// ASKER: a coffee is two drinks, the first a bite the food lane carries and the second the eat, whose leftover is asked. A full
// player drinks nothing (the game's own addFood), so this one is made hungry first.
bool DrinkUp(void* coffee, uint32_t) {
    void* const me = coop::players::Registry::Get().Local();
    namespace V = ue_wrap::vitals;
    if (!V::Write(V::Field::Food, 40.f)) return false;
    ue_wrap::FVector at{};
    if (R::IsLive(coffee)) E::TryGetActorLocation(coffee, at);
    for (int i = 0; i < 2; ++i)
        if (!me || !R::IsLive(coffee) || !ue_wrap::prop_use::CallActionOptionIndex(coffee, me, nullptr, at, 4, nullptr)) return false;
    return true;
}
// A coffee drunk from the world by the game's own eat leaves one cup, the host's.
const Step kCoffee[] = {
    {.what = "drunk world coffee's cup", .cls = L"prop_food_coffeeCup_C", .family = kSelf, .commit = false, .press = Press::Custom,
     .action = 0, .fn = nullptr, .hold = nullptr, .holdCls = nullptr, .state = false, .custom = &DrinkUp, .seed = &SteadyCoffee,
     .ownPlayer = true, .askFollows = true, .leftCount = &CupCount},
};
// ... and one drunk from the hand. An arm of its own: the hand keeps the cup it drank, and the director walks no full hand.
const Step kCoffeeHand[] = {
    {.what = "drunk held coffee's cup", .cls = nullptr, .family = kSelf, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = L"cup_c", .holdCls = L"prop_food_coffeeCup_C", .state = false, .custom = &HandEat,
     .leftCount = &CupCount},
};
const Step kForged[] = {
    {"forged leftover", nullptr, kSelf, false, Press::Custom, 0, nullptr, L"banana", L"prop_food_banana_C", false, &AskForged},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("self", Kind::Verbs, kVerbs)),
    ArmRegistrar(MakeArm("coffee", Kind::Verbs, kCoffee)),
    ArmRegistrar(MakeArm("coffeehand", Kind::Verbs, kCoffeeHand)),
    ArmRegistrar(MakeArm("forged", Kind::Forged, kForged)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
