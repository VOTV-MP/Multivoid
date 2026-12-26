// coop/props/prop_act_self.cpp -- the Self family (family 31 of prop_act's registry): a client's verb whose target is its own player, run
// by the host. See coop/props/prop_act_self.h.
//
// 0.9.0n. A bunny egg's last bite (`eaten`) starts the easter bunny's anger, a bunnySpawner_C, if none runs; an eaten banana's
// `eaten` spawns its husk where it was, a food box's the empty box and a coffee's its cup; ATV_C::alarm, the car keys' locator,
// beeps and lights the car on the presser's machine; a ritual knife's stab checks the altar_C beside its player (`check`: four runes of their kinds
// there mint a lambert). Each ran on the machine that did it, so what it made stood there alone. Each names no prop the host could
// judge (the egg and a hand's food are the eater's own, the keys work from anywhere, the altar is the level's), so the ask names
// the asker's own player: the host refuses one that names another, and runs the verb at its own copy of that player (Apply::
// HostRun, inside its feedback scope): its bunny spawner, the leftover at the food (or the eater's feet), its own car's alarm and
// every other peer's (an event cue), the check of its own altar the knife touches at that body, and the held time clock's press on
// its mirror of the asker's clock. Each is a held item's own use, so the asker's hand holds that item (the egg and a hand's food
// were eaten: the hand's last). A leftover naming a world food is judged on the host's own copy of it (live, or the one the host's
// own eat commit ended for that slot; that food, within reach). Ported from Ghezra/Multivoid's prop verb lane.

#include "coop/props/prop_act_self.h"

#include "prop_act_kit.h"  // co-located private header

#include "coop/props/prop_act_port_dev.h"   // the asks it counts

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/player.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_destroyed.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_set>

namespace coop::prop_act_self {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace RU = coop::prop_act_run;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowEggEaten, "prop_act_self", L"prop_easteregg_bunnyOwn_C", L"eaten", Declared);
UE_FACT_FN(kRowBananaEaten, "prop_act_self", L"prop_food_banana_C", L"eaten", Declared);
UE_FACT_FN(kRowFoodBoxEaten, "prop_act_self", L"prop_foodBox_C", L"eaten", Declared);
UE_FACT_FN(kRowCoffeeEaten, "prop_act_self", L"prop_food_coffeeCup_C", L"eaten", Declared);
UE_FACT_FN(kRowCarAlarm, "prop_act_self", L"ATV_C", L"alarm", Declared);
UE_FACT_FN(kRowAltarCheck, "prop_act_self", L"altar_C", L"check", Declared);
UE_FACT_FN(kRowTimeclock, "prop_act_self", L"prop_timeclock_C", L"playerHandUse_RMB", Declared);
constexpr int kTagEgg = 0x504D5301, kTagBanana = 0x504D5302, kTagFoodBox = 0x504D5303, kTagCar = 0x504D5304,
              kTagAltar = 0x504D5305, kTagClock = 0x504D5306, kTagCoffee = 0x504D5307;   // "PMS" 1..7

// The ops (verb[0]). A leftover carries its food (byte 1: 1 a banana, 2 a food box, 3 a coffee) and the world food's element id
// (bytes 2..5, little-endian; 0 for a food eaten from the hand); the others carry nothing.
enum Op : uint8_t { kOpBunny = 1, kOpLeftover, kOpCar, kOpAltar, kOpClock, kOpEnd };
constexpr const char* kOpName[] = {"", "bunny egg's last bite", "eaten food's leftover", "car keys' alarm", "rune altar check",
                                   "time clock's press"};
// The held items whose own use each verb is (the game's bodies, each read from its Blueprint): the egg is eaten, so the hand holds
// it no more by the time its bite is asked.
constexpr const wchar_t* kEgg = L"prop_easteregg_bunnyOwn_C";
constexpr const wchar_t* kKeys = L"prop_carKeys_C";
constexpr const wchar_t* kKnife = L"prop_ritualKnife_C";
constexpr const wchar_t* kTimeclock = L"prop_timeclock_C";
constexpr uint8_t kBanana = 1, kFoodBox = 2, kCoffee = 3;
constexpr const wchar_t* kFoodClass[] = {nullptr, L"prop_food_banana_C", L"prop_foodBox_C", L"prop_food_coffeeCup_C"};
constexpr const wchar_t* kFoodBase = L"prop_food_C";   // each descends from it
constexpr const wchar_t* kLeftoverRow[] = {nullptr, L"banana_p", L"g_foodbox", L"cup"};
constexpr const wchar_t* kSpawner = L"bunnySpawner_C";
constexpr const wchar_t* kAltar = L"altar_C";
constexpr uint32_t kCueCarAlarm = 144;    // the car keys' alarm, as the host sounded it: each copy sounds its own car
constexpr uint64_t kSpawnGapMs = 2000;    // a spawner just minted may not be listed yet: a second egg this soon starts none
constexpr float kFoodReachCm = 400.f;     // a world food the eater ate stood within its use's reach
constexpr float kAltarOverlapCm = 20.f;   // the ritual knife's own overlap sphere around its player (prop_ritualKnife's stab)
constexpr float kAltarLagCm = 60.f;       // the puppet's place trails its client's by the pose stream's lag: reach beyond the 20 cm
constexpr const char* kDead = "a client's own eat, car keys or knife makes its result on that client alone";

// The first live instance of `cls` (its exact class), by the object index; null when none (or the index is not seeded).
void* AnyInstanceOf(const wchar_t* cls) {
    void* const c = ue_wrap::object_index::IsSeeded() ? ue_wrap::object_index::ClassByName(cls) : nullptr;
    void* found = nullptr;
    if (c)
        ue_wrap::object_index::ForEachInstance(
            c,
            [](void* ctx, void* obj, int32_t) {
                void*& out = *static_cast<void**>(ctx);
                if (!out && obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) out = obj;
            },
            &found);
    return found;
}

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool AnyPlayer() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_self_any);
    return s;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

uint64_t g_spawnedAt = 0;                // HOST: when the last bunny spawner started
std::unordered_set<uint32_t> g_leftFor;  // HOST: the world foods whose leftover was made
bool g_refusalSaid[N::kMaxPeers][kOpEnd] = {};   // HOST: per slot and verb, whether its first refusal was said
uint32_t g_handLeft[N::kMaxPeers] = {};  // HOST: per slot, the hold (HoldGeneration + 1) whose hand-food leftover was made; 0 none
bool g_alarmReplay = false;              // the host's car alarm replayed here: no press

// ---- the client's half ----

// CLIENT: the verb asked of the host, naming this client's own player; cancelled here (the red runs it on this copy, unasked).
sg::Verdict AskHost(uint8_t op, const void* arg = nullptr, size_t argLen = 0) {
    if (AskOff()) return sg::Verdict::Run;
    coop::players::Registry& reg = coop::players::Registry::Get();
    const EL::ElementId me = reg.LocalPlayerElementId();
    void* const body = reg.Local();
    bool ok = false;
    if (me != EL::kInvalidId && body) {
        RQ::Pending p;
        p.eid = static_cast<uint32_t>(me);
        p.row = RQ::kFamily;
        p.target.Set(body);
        std::memset(p.verb, 0, sizeof(p.verb));
        p.verb[0] = static_cast<char>(op);
        if (arg && argLen) std::memcpy(p.verb + 1, arg, argLen);
        ok = RQ::Ask(p, N::PropActFamily::Self);
        if (ok) K::dev::NoteAsked();
    }
    UE_LOGI("prop_act_self: CLIENT %s asked of the host (ok=%d)", kOpName[op], ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A bunny egg's last bite starts the bunny's anger on the host, not here.
sg::Verdict PreEgg(const sg::Call&) { return K::IsClient() ? AskHost(kOpBunny) : sg::Verdict::Run; }

// A banana, food box or coffee eaten here (from the world, in a replay of the eat; or from the hand) leaves its leftover on the host.
sg::Verdict PreEaten(const sg::Call& c) {
    if (!K::IsClient()) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    const uint32_t world = PF::SharedTarget(c.object, EL::ElementType::Prop, eid) ? static_cast<uint32_t>(eid) : 0u;
    uint8_t arg[5] = {c.tag == kTagBanana ? kBanana : c.tag == kTagCoffee ? kCoffee : kFoodBox};
    std::memcpy(arg + 1, &world, sizeof(world));
    return AskHost(kOpLeftover, arg, sizeof(arg));
}

// The car's alarm: a client's own press is asked of the host; the host's own goes to every client.
void* GamemodeCar();
void SendAlarmCue(N::Session& s, int skipSlot);
void PostCar(const sg::Call& c) {
    if (g_alarmReplay || !c.object || c.object != GamemodeCar()) return;
    if (K::IsHost()) {
        if (N::Session* const s = K::Linked()) SendAlarmCue(*s, -1);
        return;
    }
    if (K::IsClient()) AskHost(kOpCar);
}

// A rune altar's check is the host's, of its own altar.
sg::Verdict PreAltar(const sg::Call&) { return K::IsClient() ? AskHost(kOpAltar) : sg::Verdict::Run; }

// The held time clock's press slows or speeds the world's time: the host's, run on its mirror of the asker's clock.
sg::Verdict PreClock(const sg::Call&) { return K::IsClient() ? AskHost(kOpClock) : sg::Verdict::Run; }

// ---- the host's half ----

// The live car the gamemode keys (mainGamemode_C::car), or null.
void* GamemodeCar() {
    void* const gm = AnyInstanceOf(L"mainGamemode_C");
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"car") : -1;
    void* const car = off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(gm) + off) : nullptr;
    return car && R::IsLive(car) ? car : nullptr;
}

void SoundCar(void* car) {
    g_alarmReplay = true;
    CC::CallParamlessNamed(car, L"alarm");
    g_alarmReplay = false;
}

// HOST: every world-ready client but `skipSlot` (whose own car beeped already) sounds its car, at the host's.
void SendAlarmCue(N::Session& s, int skipSlot) {
    void* const car = GamemodeCar();
    ue_wrap::FVector at{};
    if (car) E::TryGetActorLocation(car, at);
    N::EventCuePayload q{};
    q.cueId = kCueCarAlarm;
    q.x = at.X;
    q.y = at.Y;
    q.z = at.Z;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (slot != skipSlot && s.IsSlotWorldReady(slot)) s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &q, sizeof(q));
}

// HOST: the rune altar the ritual knife's own test finds for the asking player: a sphere of 20 cm around the player's place that
// touches the altar's colliding bounds (the altar's origin is not its edge), widened by kAltarLagCm since the puppet's place is
// the streamed one and trails its client's. The nearest of the level's few altars, at the ask: the game takes the first of its
// overlap's hits, which is the nearest while the altars stand further apart than the reach (2 x 80 cm).
void* AltarNear(void* body) {
    struct Near {
        ue_wrap::FVector by;
        void* best;
        float bestD;
    } n{{}, nullptr, 0.f};
    void* const cls = ue_wrap::object_index::ClassByName(kAltar);
    if (!body || !cls || !E::TryGetActorLocation(body, n.by)) return nullptr;
    const float reach = kAltarOverlapCm + kAltarLagCm;
    n.bestD = reach * reach;
    ue_wrap::object_index::ForEachInstance(
        cls,
        [](void* ctx, void* a, int32_t) {
            Near& m = *static_cast<Near*>(ctx);
            ue_wrap::FVector origin{}, ext{};
            if (!a || !R::IsLive(a) || !E::GetActorBounds(a, true, origin, ext)) return;
            const float ox = std::fabs(m.by.X - origin.X) - ext.X, oy = std::fabs(m.by.Y - origin.Y) - ext.Y,
                        oz = std::fabs(m.by.Z - origin.Z) - ext.Z;
            const float dx = ox > 0.f ? ox : 0.f, dy = oy > 0.f ? oy : 0.f, dz = oz > 0.f ? oz : 0.f;
            const float d = dx * dx + dy * dy + dz * dz;
            if (d <= m.bestD) {
                m.bestD = d;
                m.best = a;
            }
        },
        &n);
    return n.best;
}

struct Leftover {
    uint8_t food = 0;
    uint32_t world = 0;
};
Leftover LeftoverOf(const N::PropActRequestPayload& req) {
    Leftover l;
    l.food = static_cast<uint8_t>(req.verb[1]);
    std::memcpy(&l.world, req.verb + 2, sizeof(l.world));
    return l;
}

// The world food a leftover names, resolved as the game's own eat finds it: a food of the named kind within the eater's use reach
// of the sender's body, live or, once the eat's commit destroyed it (the commit is taken at its arrival, this ask is queued), the
// one the host's own commit destroyed for this slot (prop_act_destroyed::DestroyedFor). `at` is where it stood. False, `why` saying which
// test it failed.
bool WorldFood(uint8_t slot, const Leftover& l, ue_wrap::FVector& at, const char*& why) {
    void* const food = EL::LiveActorOfType(static_cast<EL::ElementId>(l.world), EL::ElementType::Prop);
    void* const body = RU::BodyOf(slot);
    ue_wrap::FVector by{};
    why = nullptr;
    if (!body || !E::TryGetActorLocation(body, by)) {
        why = "the asker's place is unread";
    } else if (food) {
        if (!K::IsKind(food, kFoodBase) || !K::IsKind(food, kFoodClass[l.food])) why = "it is not that food";
        else if (!E::TryGetActorLocation(food, at)) why = "its place is unread";
    } else {
        std::wstring cls;
        if (!coop::prop_act_destroyed::DestroyedFor(slot, l.world, cls, at)) why = "no live prop has that element id, and none this slot's eat ended";
        else if (!coop::hand_item::ClassNameIsA(cls, kFoodBase) || !coop::hand_item::ClassNameIsA(cls, kFoodClass[l.food]))
            why = "the prop this slot's eat ended was not that food";
    }
    if (!why && (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) > kFoodReachCm * kFoodReachCm)
        why = "it is out of the eater's reach";
    return why == nullptr;
}

// HOST: a verb that is a held item's own use is asked of the asker's hand as the host last applied it (the owed state first).
bool HoldsForVerb(N::Session& session, uint8_t slot, uint8_t op) {
    coop::hand_item::ApplyOwedNow(session, slot);
    switch (op) {
    case kOpBunny: return coop::hand_item::LastHeldClassIsA(slot, kEgg);   // the bite ate it: the hand is empty by this ask
    case kOpCar:   return coop::hand_item::HeldClassIsA(slot, kKeys);
    case kOpAltar: return coop::hand_item::HeldClassIsA(slot, kKnife);
    case kOpClock: {
        void* const mirror = coop::hand_item::MirrorActorForSlot(slot);
        return coop::hand_item::HeldClassIsA(slot, kTimeclock) && mirror && K::IsKind(mirror, kTimeclock);
    }
    default: return true;
    }
}

std::optional<Tally> JudgeAsk(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* player) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, op == kOpLeftover ? 6 : 1)) return Tally::FitFamilyArg;
    // The player the ask names is the sender's own; the red takes any player's.
    const EL::Player* const own = coop::players::Registry::Get().GetPlayerElement(slot);
    if (!AnyPlayer() && (!own || static_cast<uint32_t>(own->GetId()) != req.eid || player != RU::BodyOf(slot))) return Tally::FitFamilyArg;
    if (op == kOpLeftover) {
        const Leftover l = LeftoverOf(req);
        if (l.food < kBanana || l.food > kCoffee) return Tally::FitFamilyArg;
        if (l.world == 0) {
            // The eat emptied the hand in the same call: the hand's last food, and one leftover to each hold.
            coop::hand_item::ApplyOwedNow(session, slot);
            if (!coop::hand_item::LastHeldClassIsA(slot, kFoodClass[l.food])) return Tally::FitFamilyHand;
            if (g_handLeft[slot] == coop::hand_item::HoldGeneration(slot) + 1) return Tally::FitFamilyRule;
        } else {
            if (g_leftFor.count(l.world)) return Tally::FitFamilyRule;   // its leftover was made already
            ue_wrap::FVector at{};
            const char* why = nullptr;
            if (!WorldFood(slot, l, at, why)) {
                UE_LOGI("prop_act_self: HOST slot %u's leftover of eid %u refused: %s", static_cast<unsigned>(slot), l.world, why);
                return Tally::FitFamilyRule;
            }
        }
    } else if (!HoldsForVerb(session, slot, op)) {
        return Tally::FitFamilyHand;
    }
    if (op == kOpCar && !GamemodeCar()) return Tally::FitFamilyRule;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Self), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The judge, with each slot's first refusal of each op said by its term, so a refusal reads off the log.
std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* player) {
    const std::optional<Tally> refused = JudgeAsk(session, slot, req, player);
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (refused && slot < N::kMaxPeers && op < kOpEnd && !g_refusalSaid[slot][op]) {
        g_refusalSaid[slot][op] = true;
        UE_LOGI("prop_act_self: HOST slot %u's %s ask refused: %s (said once per slot and verb)", static_cast<unsigned>(slot),
                kOpName[op], coop::prop_act_host::TallyName(*refused));
    }
    return refused;
}

// The leftover where the world food stands, or at the eater's feet for a hand's food.
bool MakeLeftover(uint8_t slot, const Leftover& l) {
    void* const body = RU::BodyOf(slot);
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return false;
    if (l.world != 0) {
        g_leftFor.insert(l.world);
        ue_wrap::FVector food{};
        const char* why = nullptr;
        if (WorldFood(slot, l, food, why)) at = food;
    } else {
        g_handLeft[slot] = coop::hand_item::HoldGeneration(slot) + 1;   // this hold's leftover is made
    }
    return K::SpawnRow(kLeftoverRow[l.food], at) != nullptr;
}

bool ApplyHostRun(N::Session& s, uint8_t slot, const N::PropActRequestPayload& req, void*) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    bool ok = false;
    switch (op) {
    case kOpBunny: {
        // A spawner already running is the bunny's anger as asked: nothing more to start.
        const uint64_t now = N::NowMs();
        if (AnyInstanceOf(kSpawner) || (g_spawnedAt && now < g_spawnedAt + kSpawnGapMs)) {
            ok = true;
            break;
        }
        void* const cls = ue_wrap::object_index::ClassByName(kSpawner);
        ok = cls && E::SpawnActor(cls, ue_wrap::FVector{});
        if (ok) g_spawnedAt = now;
        break;
    }
    case kOpLeftover: ok = MakeLeftover(slot, LeftoverOf(req)); break;
    case kOpCar:
        // The asker's own car beeped already; the host's sounds and every other peer's.
        SoundCar(GamemodeCar());
        SendAlarmCue(s, slot);
        ok = true;
        break;
    case kOpAltar:
        if (void* const altar = AltarNear(RU::BodyOf(slot))) {
            CC::CallParamlessNamed(altar, L"check");
            ok = true;
        }
        break;
    case kOpClock: {
        // Its own press, on the host's mirror of the asker's clock and as the asker's body.
        void* const clock = coop::hand_item::MirrorActorForSlot(slot);
        ue_wrap::ParamFrame f(clock && R::IsLive(clock) ? R::FindDispatchFunctionCached(R::ClassOf(clock), L"playerHandUse_RMB") : nullptr);
        ok = f.valid() && f.Set<void*>(L"player", RU::BodyOf(slot)) && ue_wrap::Call(clock, f);
        break;
    }
    default: break;
    }
    UE_LOGI("prop_act_self: HOST slot %u's %s ran (ok=%d)", static_cast<unsigned>(slot), op < kOpEnd ? kOpName[op] : "?", ok ? 1 : 0);
    return ok;
}

// A slot that left takes its hold with it: its next occupant's first leftover is its own.
void OnPeerGone(uint8_t slot) {
    if (slot >= N::kMaxPeers) return;
    g_handLeft[slot] = 0;
    std::memset(g_refusalSaid[slot], 0, sizeof(g_refusalSaid[slot]));
}

void OnDisconnect() {
    g_spawnedAt = 0;
    g_leftFor.clear();
    std::memset(g_handLeft, 0, sizeof(g_handLeft));
    std::memset(g_refusalSaid, 0, sizeof(g_refusalSaid));
    g_alarmReplay = false;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowEggEaten, kTagEgg, &PreEgg, "bunny egg's last bite", kDead},
    {kRowBananaEaten, kTagBanana, &PreEaten, "eaten banana's husk", kDead},
    {kRowFoodBoxEaten, kTagFoodBox, &PreEaten, "eaten food box's empty box", kDead},
    {kRowCoffeeEaten, kTagCoffee, &PreEaten, "drunk coffee's cup", kDead},
    {kRowCarAlarm, kTagCar, nullptr, "car keys' alarm", kDead, &PostCar},
    {kRowAltarCheck, kTagAltar, &PreAltar, "rune altar check", kDead},
    {kRowTimeclock, kTagClock, &PreClock, "time clock's press", kDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Self),
    .name = "self",
    .target = EL::ElementType::Player,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .applyHostRun = &ApplyHostRun,
    // The target is the asker's own body, at no distance from itself; the judge's check that the player named is the sender's own
    // is what refuses an ask naming another, wherever that one stands.
    .reachUU = 1.0e7f,
    .ignoresReservation = true,   // a verb on the asker's own player reserves nothing and moves nothing of another's
    .ignoresHold = true,
    .onReply = &K::OnReply,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueCarAlarm) return false;
    void* const car = GamemodeCar();
    if (car && !K::IsHost()) SoundCar(car);
    return true;
}

}  // namespace coop::prop_act_self
