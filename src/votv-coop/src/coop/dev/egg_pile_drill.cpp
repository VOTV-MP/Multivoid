// coop/dev/egg_pile_drill.cpp -- see coop/dev/egg_pile_drill.h.

#include "coop/dev/egg_pile_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/world_actor.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_egg_pile.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // GetActorRootPhysicsVelocity
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::egg_pile_drill {
namespace {

namespace CR = ue_wrap::class_resolve;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace EP = coop::prop_act_egg_pile;
namespace HC = coop::hand_carry;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowPileRan, "egg_pile_drill", nullptr, L"ExecuteUbergraph_wolfgangEggs", AnyClass);
constexpr int kTagPileRan = 0x45474744;  // 'EGGD'

constexpr const char* kVerdict = "eggpile";
constexpr const char* kHead = "[EGG-DRILL] ";
constexpr int kGuest = 1, kSecond = 2;
constexpr uint64_t kJoinMs = 600000;
constexpr uint64_t kBoundMs = 120000;
constexpr uint64_t kRestMs = 3000;
constexpr uint64_t kSettleMs = 1000;   // GUEST: from the answer to the look at the hand, and from the cheese to its use
constexpr float kPileCm = 250.f;       // the pile from the guest, toward the host
constexpr float kFoodLeft = 1.f;       // any food takes the nest below 0, so the pile bears an egg
constexpr double kAimed = 0.95;        // the cosine a throw at the guest has at least
constexpr wchar_t kPile[] = L"wolfgangEggs_C", kNest[] = L"eggyWolfgang_C", kEgg[] = L"prop_wgegg_C";
constexpr wchar_t kFoodRow[] = L"cheese", kFoodClass[] = L"prop_food_cheese_C";
namespace PN = ue_wrap::profile::name;
constexpr FVector kHostStand{PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ};  // the KPP gate
constexpr float kAtStandCm = 1000.f;      // the host counts as at the gate within this

enum class Step : uint8_t { Join, Lay, Copies, Feed, Egg, Done };
Step g_step = Step::Join;
uint64_t g_stepMs = 0;

// HOST
ue_wrap::CachedObjRef g_nest, g_pile, g_egg;
std::vector<void*> g_before;   // the eggs that stood before the feed, compared and never read
FVector g_from{}, g_launch{};   // where the egg was born and how it was thrown
bool g_launchRead = false, g_watched = false;
unsigned int g_eid = 0;
bool g_saidAgain = false;
bool g_secondLate = false;     // the second guest was not in yet when the pile was laid: it got the pile by its join

// GUEST
enum class Hand : uint8_t { Empty, Taken, Fed, Said };
Hand g_hand = Hand::Empty;
uint64_t g_handMs = 0;
EP::DevCounts g_base;
bool g_ready = false, g_toldPile = false;

const std::string& Mode() {
    static const std::string m = coop::config::ResolveEnum(::coop::config_registry::rows::egg_pile_drill);
    return m;
}

uint64_t Now() { return ::GetTickCount64(); }
void Next(Step s) { g_step = s; g_stepMs = Now(); }
void* Me() { return coop::players::Registry::Get().Local(); }

void* GuestBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

std::vector<void*> Eggs() {
    std::vector<void*> out;
    if (void* const cls = ue_wrap::object_index::ClassByName(kEgg))
        ue_wrap::object_index::ForEachInstanceOfKind(
            cls,
            [](void* ctx, void* obj, int32_t) {
                if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                    static_cast<std::vector<void*>*>(ctx)->push_back(obj);
            },
            &out);
    return out;
}

void PutAway() {
    for (ue_wrap::CachedObjRef* r : {&g_egg, &g_pile, &g_nest}) {
        if (void* const a = r->Get()) E::DestroyActor(a);
        r->Reset();
    }
}

void End(RV::Outcome o, const std::string& why) {
    PutAway();
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void* Stand(const wchar_t* name, const FVector& at) {
    void* const cls = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate).cls;
    return cls ? E::SpawnActor(cls, at) : nullptr;
}

// The way from `from` to `to` on the level; zero when it has none.
FVector Way(const FVector& from, const FVector& to) {
    const float dx = to.X - from.X, dy = to.Y - from.Y, len = std::sqrt(dx * dx + dy * dy);
    return len > 1.f ? FVector{dx / len, dy / len, 0.f} : FVector{};
}

void OnPileRan(const sg::Call& c);

void Lay(coop::net::Session& s) {
    if (!g_watched) g_watched = sg::WatchName(kRowPileRan, kTagPileRan, nullptr, &OnPileRan);
    if (!g_watched) return End(RV::Outcome::Invalid, "the pile's graph could not be watched");
    FVector guest{}, host{};
    void* const body = GuestBody();
    if (!body || !E::TryGetActorLocation(body, guest) || !E::TryGetActorLocation(Me(), host)) return;
    const FVector way = Way(guest, host);
    const FVector at{guest.X + way.X * kPileCm, guest.Y + way.Y * kPileCm, guest.Z};
    void* const nest = Stand(kNest, at);
    void* const pile = nest ? Stand(kPile, at) : nullptr;
    if (nest) g_nest.Set(nest);
    if (pile) g_pile.Set(pile);
    const int32_t off = pile ? R::FindPropertyOffset(R::ClassOf(pile), L"eggermaster") : -1;
    float* const food = EP::FoodOf(nest);
    if (!food || off < 0) return End(RV::Outcome::Invalid, "the nest and its pile could not be stood");
    E::SetActorTickEnabled(nest, false);   // at 0 it would open and bear its Wolfgang
    *food = kFoodLeft;
    *reinterpret_cast<void**>(static_cast<char*>(pile) + off) = nest;
    for (void* egg : Eggs()) g_before.push_back(egg);
    g_secondLate = !s.IsSlotWorldReady(kSecond);
    const unsigned int eid = coop::world_actor_sync::HostEnroll(pile);
    if (!eid) return End(RV::Outcome::Fail, "the host's egg pile has no id: no guest has it");
    g_eid = eid;
    DC::Say(std::string(kHead) + "pile " + std::to_string(eid));
    Next(Step::Copies);
}

// The guest's word after its feed, and the nest's food behind it.
void Feed() {
    std::string said;
    if (!DC::SeenRestOf(std::string(kHead) + "g1 fed ", &said)) return;
    const float* const food = EP::FoodOf(g_nest.Get());
    if (!food) return End(RV::Outcome::Invalid, "the nest was gone");
    if (*food >= kFoodLeft)
        return End(RV::Outcome::Fail, "the guest used its cheese on the pile (" + said + ") and the nest got no food");
    if (said != "spent") return End(RV::Outcome::Fail, "the pile ate the guest's cheese and it is still in the hand");
    Next(Step::Egg);
}

// The cosine between the egg's launch and the straight line from the egg to `to`.
double Toward(const FVector& vel, float speed, const FVector& from, const FVector& to) {
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z, len = std::sqrt(dx * dx + dy * dy + dz * dz);
    return len > 1.f ? static_cast<double>((vel.X * dx + vel.Y * dy + vel.Z * dz) / (len * speed)) : 0.0;
}

// The pile's graph has run, a feed or the throw a second after it: the egg it bore is read here, before physics moves it.
void OnPileRan(const sg::Call& c) {
    if (g_step == Step::Done || g_egg.Get() || !c.object || c.object != g_pile.Get()) return;
    ue_wrap::object_index::DrainAll();   // the egg was born in this very body
    for (void* o : Eggs()) {
        if (std::find(g_before.begin(), g_before.end(), o) != g_before.end()) continue;
        FVector spin{};
        g_egg.Set(o);
        g_launchRead = E::TryGetActorLocation(o, g_from) && E::GetActorRootPhysicsVelocity(o, g_launch, spin);
        return;
    }
}

void Egg() {
    FVector guest{}, host{};
    if (!g_egg.Get()) return;
    if (!g_launchRead || !E::TryGetActorLocation(GuestBody(), guest) || !E::TryGetActorLocation(Me(), host))
        return End(RV::Outcome::Invalid, "the egg's launch or a player's place did not read");
    const float ox = host.X - kHostStand.X, oy = host.Y - kHostStand.Y, oz = host.Z - kHostStand.Z;
    if (ox * ox + oy * oy + oz * oz > kAtStandCm * kAtStandCm)
        return End(RV::Outcome::Invalid, "the host is not at the gate");
    const float speed = std::sqrt(g_launch.X * g_launch.X + g_launch.Y * g_launch.Y + g_launch.Z * g_launch.Z);
    if (speed < 1.f) return End(RV::Outcome::Invalid, "the egg was born and not thrown");
    const double atGuest = Toward(g_launch, speed, g_from, guest), atHost = Toward(g_launch, speed, g_from, host);
    const float* const food = EP::FoodOf(g_nest.Get());
    UE_LOGI("%shost: the egg at (%.0f,%.0f,%.0f) thrown (%.0f,%.0f,%.0f), guest 1 at (%.0f,%.0f,%.0f), the host at (%.0f,%.0f,%.0f)", kHead, g_from.X,
            g_from.Y, g_from.Z, g_launch.X, g_launch.Y, g_launch.Z, guest.X, guest.Y, guest.Z, host.X, host.Y,
            host.Z);
    char b[240];
    std::snprintf(b, sizeof(b), "the egg was thrown %s (cosine %.2f to guest 1, %.2f to the host); the nest's food %.0f to %.0f%s",
                  atGuest > kAimed ? "at the guest who fed the pile" : "away from the guest who fed the pile", atGuest, atHost,
                  static_cast<double>(kFoodLeft), food ? static_cast<double>(*food) : 0.0,
                  Mode() != "three" ? "" : g_secondLate ? "; guest 2 got the pile as it joined" : "; guest 2 has the pile");
    End(atGuest > kAimed ? RV::Outcome::Pass : RV::Outcome::Fail, b);
}

void HostTick(coop::net::Session& s) {
    const uint64_t in = Now() - g_stepMs;
    if (in > (g_step == Step::Join || g_step == Step::Copies ? kJoinMs : kBoundMs)) {
        static constexpr const char* kWaits[] = {"guest 1 never got ready", "the pile was never laid",
                                                 "a guest never said it has the pile", "guest 1 never said how its feed went",
                                                 "the pile bore no egg"};
        return End(RV::Outcome::Invalid, kWaits[static_cast<int>(g_step)]);
    }
    switch (g_step) {
    case Step::Join:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(kGuest) || !GuestBody() ||
            !DC::SeenHas(std::string(kHead) + "ready 1"))
            return;
        // The game's own teleport: after the engine's raw one its clip check takes the player into a backrooms map.
        if (!coop::teleport_client::ApplyLocally({kHostStand.X, kHostStand.Y, kHostStand.Z, 0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "the host could not go to its stand");
        return Next(Step::Lay);
    case Step::Lay:
        if (in >= kRestMs) Lay(s);
        return;
    case Step::Copies:
        // A line said before a guest came in never reaches it: the pile's id is said again once the second one listens.
        if (!g_saidAgain && Mode() == "three" && DC::SeenHas(std::string(kHead) + "ready 2")) {
            g_saidAgain = true;
            DC::Say(std::string(kHead) + "pile " + std::to_string(g_eid));
        }
        if (!DC::SeenHas(std::string(kHead) + "g1 has the pile") ||
            (Mode() == "three" && !DC::SeenHas(std::string(kHead) + "g2 has the pile")))
            return;
        DC::Say(std::string(kHead) + "feed");
        return Next(Step::Feed);
    case Step::Feed:
        return Feed();
    case Step::Egg:
        return Egg();
    default:
        return;
    }
}

// GUEST: this machine's copy of the pile the host named; null while it has none.
void* Copy() {
    std::string eid;
    if (!DC::SeenRestOf(std::string(kHead) + "pile ", &eid)) return nullptr;
    coop::element::WorldActor* const el = coop::element::WaMirrors().Get(
        static_cast<coop::element::ElementId>(std::strtoul(eid.c_str(), nullptr, 10)));
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && R::NameEquals(R::NameOf(R::ClassOf(actor)), kPile) ? actor : nullptr;
}

void Said(const char* how) {
    g_hand = Hand::Said;
    DC::Say(std::string(kHead) + "g1 fed " + how);
}

void FeedCopy() {
    const uint64_t in = Now() - g_handMs;
    void* const held = HC::LocalHeld();
    switch (g_hand) {
    case Hand::Empty:
        if (!coop::dev::drill_hand::TakeIntoHandNow(kFoodRow, kFoodClass)) return;
        g_hand = Hand::Taken;
        g_handMs = Now();
        return;
    case Hand::Taken: {
        void* const pile = Copy();
        if (in < kSettleMs || !held || !pile) return;
        g_base = EP::Dev();
        if (!ue_wrap::prop_use::CallPlayerUsedOn(pile, Me(), nullptr, {}, nullptr, held,
                                                 ue_wrap::fname_utils::StringToFName(kFoodRow)))
            return;
        if (EP::Dev().asked == g_base.asked) return Said("unasked");
        g_hand = Hand::Fed;
        return;
    }
    case Hand::Fed:
        if (EP::Dev().answered == g_base.answered) { g_handMs = Now(); return; }
        if (in < kSettleMs) return;
        return Said(!EP::Dev().ate ? "refused" : held ? "kept" : "spent");
    default:
        return;
    }
}

void GuestTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    const int me = coop::players::Registry::Get().LocalPeerId();
    if (me != kGuest && me != kSecond) return;
    if (!g_ready) {
        g_ready = true;
        DC::Say(std::string(kHead) + "ready " + std::to_string(me));
    }
    if (!g_toldPile) {
        if (!Copy()) return;
        g_toldPile = true;
        DC::Say(std::string(kHead) + "g" + std::to_string(me) + " has the pile");
    }
    if (me == kGuest && g_hand != Hand::Said && DC::SeenHas(std::string(kHead) + "feed")) FeedCopy();
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == "off" || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = Now();
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else GuestTick();
}

void OnDisconnect() {
    PutAway();
    g_before.clear();
    g_step = Step::Join;
    g_stepMs = 0;
    g_hand = Hand::Empty;
    g_handMs = 0;
    g_eid = 0;
    g_launchRead = false;
    g_saidAgain = g_secondLate = g_ready = g_toldPile = false;
}

}  // namespace coop::dev::egg_pile_drill
