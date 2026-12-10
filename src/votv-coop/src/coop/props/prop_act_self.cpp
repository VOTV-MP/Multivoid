// coop/props/prop_act_self.cpp -- the Self family (family 31 of prop_act's registry): a client's verb whose target is its own player, run
// by the host. See coop/props/prop_act_self.h.
//
// 0.9.0n. A bunny egg's last bite (`eaten`) starts the easter bunny's anger, a bunnySpawner_C, if none runs; an eaten banana's
// `eaten` spawns its husk where it was and a food box's the empty box; ATV_C::alarm, the car keys' locator, beeps and lights the
// car on the presser's machine; a ritual knife's stab checks the altar_C beside its player (`check`: four runes of their kinds
// there mint a lambert). Each ran on the machine that did it, so what it made stood there alone. Each names no prop the host could
// judge (the egg and a hand's food are the eater's own, the keys work from anywhere, the altar is the level's), so the ask names
// the asker's own player: the host refuses one that names another, and runs the verb at its own copy of that player (Apply::
// HostRun, inside its feedback scope): its bunny spawner, the leftover at the food (or the eater's feet), its own car's alarm and
// every other peer's (an event cue), the check of its own altar the knife touches at that body. A leftover naming a world food is
// judged on the host's own copy of it (live, that food, within reach). Ported from Ghezra/Multivoid's prop verb lane.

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
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_run.h"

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
UE_FACT_FN(kRowCarAlarm, "prop_act_self", L"ATV_C", L"alarm", Declared);
UE_FACT_FN(kRowAltarCheck, "prop_act_self", L"altar_C", L"check", Declared);
constexpr int kTagEgg = 0x504D5301, kTagBanana = 0x504D5302, kTagFoodBox = 0x504D5303, kTagCar = 0x504D5304,
              kTagAltar = 0x504D5305;   // "PMS" 1..5

// The ops (verb[0]). A leftover carries its food (byte 1: 1 a banana, 2 a food box) and the world food's element id (bytes 2..5,
// little-endian; 0 for a food eaten from the hand); the others carry nothing.
enum Op : uint8_t { kOpBunny = 1, kOpLeftover, kOpCar, kOpAltar, kOpEnd };
constexpr const char* kOpName[] = {"", "bunny egg's last bite", "eaten food's leftover", "car keys' alarm", "rune altar check"};
constexpr uint8_t kBanana = 1, kFoodBox = 2;
constexpr const wchar_t* kFoodClass[] = {nullptr, L"prop_food_banana_C", L"prop_foodBox_C"};
constexpr const wchar_t* kFoodBase = L"prop_food_C";   // both descend from it
constexpr const wchar_t* kLeftoverRow[] = {nullptr, L"banana_p", L"g_foodbox"};
constexpr const wchar_t* kSpawner = L"bunnySpawner_C";
constexpr const wchar_t* kAltar = L"altar_C";
constexpr uint32_t kCueCarAlarm = 144;    // the car keys' alarm, as the host sounded it: each copy sounds its own car
constexpr uint64_t kSpawnGapMs = 2000;    // a spawner just minted may not be listed yet: a second egg this soon starts none
constexpr float kFoodReachCm = 400.f;     // a world food the eater ate stood within its use's reach
constexpr float kAltarOverlapCm = 20.f;   // the ritual knife's own overlap sphere around its player (prop_ritualKnife's stab)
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

// A banana or food box eaten here (from the world, in a replay of the eat; or from the hand) leaves its leftover on the host.
sg::Verdict PreEaten(const sg::Call& c) {
    if (!K::IsClient()) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    const uint32_t world = PF::SharedTarget(c.object, EL::ElementType::Prop, eid) ? static_cast<uint32_t>(eid) : 0u;
    uint8_t arg[5] = {c.tag == kTagBanana ? kBanana : kFoodBox};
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
// touches the altar's colliding bounds (the altar's origin is not its edge), widened by the puppet's capsule radius since the
// puppet's place is the streamed one. The nearest of the level's few altars, at the ask.
void* AltarNear(void* body) {
    struct Near {
        ue_wrap::FVector by;
        void* best;
        float bestD;
    } n{{}, nullptr, 0.f};
    void* const cls = ue_wrap::object_index::ClassByName(kAltar);
    if (!body || !cls || !E::TryGetActorLocation(body, n.by)) return nullptr;
    const float reach = kAltarOverlapCm + E::GetActorCharacterRadius(body);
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

// The world food a leftover names, resolved as the game's own eat finds it: a live food of the named kind within the eater's use
// reach of the sender's body. Null, `why` saying which test it failed.
void* WorldFood(uint8_t slot, const Leftover& l, const char*& why) {
    void* const food = EL::LiveActorOfType(static_cast<EL::ElementId>(l.world), EL::ElementType::Prop);
    void* const body = RU::BodyOf(slot);
    ue_wrap::FVector by{}, at{};
    why = nullptr;
    if (!food) why = "no live prop has that element id";
    else if (!K::IsKind(food, kFoodBase) || !K::IsKind(food, kFoodClass[l.food])) why = "it is not that food";
    else if (!body || !E::TryGetActorLocation(body, by) || !E::TryGetActorLocation(food, at)) why = "a place is unread";
    else if ((at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) > kFoodReachCm * kFoodReachCm)
        why = "it is out of the eater's reach";
    return why ? nullptr : food;
}

std::optional<Tally> Judge(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* player) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, op == kOpLeftover ? 6 : 1)) return Tally::FitFamilyArg;
    // The player the ask names is the sender's own; the red takes any player's.
    const EL::Player* const own = coop::players::Registry::Get().GetPlayerElement(slot);
    if (!AnyPlayer() && (!own || static_cast<uint32_t>(own->GetId()) != req.eid || player != RU::BodyOf(slot))) return Tally::FitFamilyArg;
    if (op == kOpLeftover) {
        const Leftover l = LeftoverOf(req);
        if (l.food != kBanana && l.food != kFoodBox) return Tally::FitFamilyArg;
        if (l.world == 0 && !coop::hand_item::HeldClassIsA(slot, kFoodClass[l.food])) return Tally::FitFamilyHand;
        if (l.world != 0) {
            if (g_leftFor.count(l.world)) return Tally::FitFamilyRule;   // its leftover was made already
            const char* why = nullptr;
            if (!WorldFood(slot, l, why)) {
                UE_LOGI("prop_act_self: HOST slot %u's leftover of eid %u refused: %s", static_cast<unsigned>(slot), l.world, why);
                return Tally::FitFamilyRule;
            }
        }
    }
    if (op == kOpCar && !GamemodeCar()) return Tally::FitFamilyRule;
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Self), slot)) return Tally::FitFamilyBudget;
    return std::nullopt;
}

// The leftover where the world food stands, or at the eater's feet for a hand's food.
bool MakeLeftover(uint8_t slot, const Leftover& l) {
    void* const body = RU::BodyOf(slot);
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return false;
    if (l.world != 0) {
        g_leftFor.insert(l.world);
        const char* why = nullptr;
        if (void* const food = WorldFood(slot, l, why)) E::TryGetActorLocation(food, at);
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
    default: break;
    }
    UE_LOGI("prop_act_self: HOST slot %u's %s ran (ok=%d)", static_cast<unsigned>(slot), op < kOpEnd ? kOpName[op] : "?", ok ? 1 : 0);
    return ok;
}

void OnDisconnect() {
    // The session's asks of the ported families (prop_act_kit counts them, every family's), said once at its end.
    const K::dev::Seen seen = K::dev::Read();
    if (seen.asked) UE_LOGI("prop_act_kit: session end -- %u asks of the ported families, %u answered (%u granted)", seen.asked,
                            seen.replies, seen.granted);
    g_spawnedAt = 0;
    g_leftFor.clear();
    g_alarmReplay = false;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowEggEaten, kTagEgg, &PreEgg, "bunny egg's last bite", kDead},
    {kRowBananaEaten, kTagBanana, &PreEaten, "eaten banana's husk", kDead},
    {kRowFoodBoxEaten, kTagFoodBox, &PreEaten, "eaten food box's empty box", kDead},
    {kRowCarAlarm, kTagCar, nullptr, "car keys' alarm", kDead, &PostCar},
    {kRowAltarCheck, kTagAltar, &PreAltar, "rune altar check", kDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Self),
    .name = "self",
    .target = EL::ElementType::Player,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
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
