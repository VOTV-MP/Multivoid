// coop/interactables/atv_host_judge.cpp -- see coop/interactables/atv_host_judge.h.

#include "coop/interactables/atv_host_judge.h"

#include "coop/items/item_contents.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/atv_sync.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace coop::atv_host_judge {
namespace {

namespace A = ue_wrap::atv;
namespace H = coop::atv_host_sync;
namespace N = coop::net;
namespace op = coop::net::atv_host_op;
namespace DE = coop::atv_drill_events;
namespace why = coop::net::atv_host_reason;
using Payload = N::AtvHostPayload;
using Clock = std::chrono::steady_clock;

// The ATV drill's red arms: each is read here only, by the rule it turns off (config row atv_gate_drill).
bool Arm(const char* value) { return coop::config::ResolveEnum(::coop::config_registry::rows::atv_gate_drill) == value; }
bool JudgeOff() { static const bool on = Arm("atv_judge_off"); return on; }       // every request is judged ok
bool DupOff() { static const bool on = Arm("atv_dup_module"); return on; }        // a duplicate fit is allowed
bool RefundOff() { static const bool on = Arm("atv_refund_off"); return on; }     // a refused fit is not refunded
bool ParkOff() { static const bool on = Arm("atv_park_off"); return on; }         // a request is judged before its world is ready
bool SpawnOff() { static const bool on = Arm("battery_spawn_off"); return on; }   // an accepted unscrew spawns no battery
bool BatteryRefundOff() { static const bool on = Arm("battery_refund_off"); return on; }   // a refused battery fit is not refunded
bool BatteryJudgeOff() { static const bool on = Arm("battery_judge_off"); return on; }   // a battery fit is not judged against the hand

constexpr float kMax = 100.f;      // a full tank, full health
constexpr float kRefundLiftCm = 120.f;   // a refund spawns this far above the ATV, or above the sender's pawn when the ATV is gone
constexpr float kReachCm = 800.f;  // a sender's puppet from its ATV, when it is not seated in it
// A sender's item acts are served at {4, 4} a second (the chipper's pour and the cremator lever's bound), from a queue of 8.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t kMaxPending = 8;
constexpr int kMaxModules = 16;
constexpr const wchar_t* kToolboxClass = L"prop_toolbox_C";
constexpr const wchar_t* kCanClass = L"prop_gascan_C";
constexpr const wchar_t* kBatteryClass = L"prop_atvcarbattery_C";
constexpr const wchar_t* kUpgradeClass = L"prop_atvUpgrade_C";
constexpr uint32_t kModuleUses = 1;     // a module is consumed by its fit

struct Slot {
    N::IntentQueue<Payload> queue;
    // The head waits for an event: the slot's world-ready edge (OnSlotReady), its hand state applied (OnHandApplied), or a
    // state of the host's own (OnStatePublished, the drill's fixture). Tick serves no parked slot; an event ends the park.
    bool parked = false;
    bool waitSaid = false;   // a park, said once a streak
    bool parkedForWorld = false;   // [dev] the park was for the slot's world, which the drill's event says once
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

N::RefusalTally g_refusals{"atv_host"};
std::wstring g_holdKey;   // [dev] see Execute
uint32_t g_holdSeq = 0;

constexpr uint8_t kReasons = 11;   // atv_host_reason::kOk .. kFull
struct Counts {
    uint32_t accepted[8] = {};   // by request op
    uint32_t refused[kReasons] = {};   // by atv_host_reason
    uint32_t parked = 0, noKey = 0, refunded = 0, unreadUses = 0;
};
Counts g_n;

const char* ReasonName(uint8_t r) {
    static const char* const kNames[kReasons] = {"ok",   "not_ready", "gone",       "reach",      "no_item",   "rate",
                                                 "duplicate", "not_held", "not_syncer", "malformed", "full"};
    return r < kReasons ? kNames[r] : "unknown";
}

// ---- the answer ----

// The verdict to the request's sender alone, with the host copy's state as it is now (none for an ATV the host does not
// hold: the answer then says so in its flags). MTA answers every failed vehicle request to its sender (CGame.cpp:3042,
// :3098, :3358).
void Answer(N::Session& s, uint8_t slot, const Payload& req, uint8_t reason, void* atv) {
    Payload a{};
    const std::wstring key = N::StringFromWireKey(req.key);
    H::Vitals v;
    const bool carries = atv && reason != why::kGone && H::ReadVitals(atv, v);
    if (carries) {
        H::FillState(key, v, op::kAnswer, a);
        H::DropBatteryForJoinRed(a);  // the red: an answer is a joiner's first state as often as the replay is
    } else {
        a.flags = N::kAtvHostNoState;
    }
    a.key = req.key;
    a.op = op::kAnswer;
    a.reqId = req.reqId;
    a.module = reason;
    s.SendReliableToSlot(slot, N::ReliableKind::AtvHostState, &a, sizeof(a));
    if (reason != why::kOk) {
        ++g_n.refused[reason < kReasons ? reason : kReasons - 1];
        UE_LOGI("atv_host: slot %u's op %u on '%ls' refused -- %s", static_cast<unsigned>(slot),
                static_cast<unsigned>(req.op), key.c_str(), ReasonName(reason));
        DE::Note(DE::kRefused, req.op, reason, slot);
    }
}

// ---- the judge ----

bool InReach(uint8_t slot, void* atv) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    void* body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{}, by{};
    if (!body || !ue_wrap::engine::TryGetActorLocation(atv, at) || !ue_wrap::engine::TryGetActorLocation(body, by))
        return false;
    const float dx = at.X - by.X, dy = at.Y - by.Y, dz = at.Z - by.Z;
    return dx * dx + dy * dy + dz * dz <= kReachCm * kReachCm;
}

// The spawn place of a refund: 120 cm above the ATV, or, when the ATV is gone, 120 cm above the sender's pawn (its puppet's
// actor, read as InReach reads it), so the prop never appears inside the pawn's capsule.
bool RefundPlace(uint8_t slot, void* atv, ue_wrap::FVector& at) {
    void* body = atv;
    if (!atv) {
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
        body = rp && rp->valid() ? rp->GetActor() : nullptr;
    }
    if (!body || !ue_wrap::engine::TryGetActorLocation(body, at)) return false;
    at.Z += kRefundLiftCm;
    return true;
}

// A fit the host would not make is given back: the module's prop at `at`, as the take-off hands one over.
void Refund(uint8_t slot, const Payload& p, const ue_wrap::FVector& at) {
    if (RefundOff()) {
        DE::Note(DE::kRefund, 0);
        return;
    }
    void* cls = ue_wrap::phys_mods::ClassForByte(p.module);
    if (!cls || !ue_wrap::engine::SpawnActor(cls, at)) {
        UE_LOGW("atv_host: slot %u's op %u: the module %u did not spawn -- the refused fit is not refunded",
                static_cast<unsigned>(slot), static_cast<unsigned>(p.op), static_cast<unsigned>(p.module));
        DE::Note(DE::kRefund, 0);
        return;
    }
    ++g_n.refunded;
    DE::Note(DE::kRefund, 1);
}

// [dev] The drill's record of a battery prop the host spawned (kind 0 the unscrew's, 1 a refund), at the charge it was given.
void NoteBatterySpawned(int32_t kind, void* actor, float charge) {
    DE::Note(DE::kBatterySpawned, kind, ue_wrap::reflection::InternalIndexOf(actor), 0, A::ClampCharge(charge));
}

// A battery fit the host would not make is given back: a battery prop at the request's charge (the client's copy consumed
// a real battery of that charge) at `at`, the module's refund place, with the always-spawn collision handling. The charge
// is bounded as the accepted fit bounds it.
void RefundBattery(uint8_t slot, const Payload& p, const ue_wrap::FVector& at) {
    if (BatteryRefundOff()) return;
    void* const born = A::SpawnBattery(at, {}, {1.f, 1.f, 1.f}, 1, p.amount);
    if (!born) {
        UE_LOGW("atv_host: slot %u's op %u: the refunded battery did not spawn", static_cast<unsigned>(slot),
                static_cast<unsigned>(p.op));
        return;
    }
    ++g_n.refunded;
    NoteBatterySpawned(1, born, p.amount);
}

// The prop a request's hand judge spent, given back after any refusal that follows it: at the ATV's refund place, or at
// the sender's pawn when the ATV is gone.
void RefundHeld(uint8_t slot, const Payload& p, void* atv) {
    ue_wrap::FVector at{};
    if (!RefundPlace(slot, atv, at)) {
        UE_LOGW("atv_host: slot %u's op %u: no place to give the spent prop back -- it is lost", static_cast<unsigned>(slot),
                static_cast<unsigned>(p.op));
        return;
    }
    if (p.op == op::kBatteryIn) RefundBattery(slot, p, at);
    else Refund(slot, p, at);
}

// The hand judge of the two ops that consume a held prop (a module's fit, a battery's): kOk when the prop was the sender's
// to spend and is now counted spent, kNoItem when its hand held none, kMalformed for a module byte that is no ATV upgrade.
// It runs ahead of every other refusal of the request, because the client's copy has consumed the prop by the time it asks.
uint8_t SpendHeld(uint8_t slot, const Payload& p) {
    if (p.op == op::kBatteryIn)
        return JudgeOff() || BatteryJudgeOff() || coop::hand_spend::Spend(slot, kBatteryClass, 1) ? why::kOk : why::kNoItem;
    // The module's byte is bound to the item the sender held: the class the game gives that byte (physModToActor) is the
    // class its hand last announced, and an ATV upgrade's. A module's value is read from no hand state (the announce
    // carries a class, a name and an item), so the class is the binding; a byte of another class is no fit of this item.
    void* const cls = ue_wrap::phys_mods::ClassForByte(p.module);
    void* const base = ue_wrap::object_index::ClassByName(kUpgradeClass);
    if (!cls || !base || !ue_wrap::prop::WalksToBase(cls, base)) return why::kMalformed;
    const std::wstring held = ue_wrap::reflection::ToString(ue_wrap::reflection::NameOf(cls));
    return JudgeOff() || coop::hand_spend::Spend(slot, held.c_str(), kModuleUses) ? why::kOk : why::kNoItem;
}

bool WellFormed(const Payload& p) {
    switch (p.op) {
    case op::kRefuel: return p.reqId != 0 && std::isfinite(p.amount) && p.amount > 0.f && p.amount <= kMax;
    // A battery's charge may stand just past full (the game's solar charge does not clamp it): every use of it is ClampCharge's.
    case op::kBatteryIn: return p.reqId != 0 && std::isfinite(p.amount) && p.amount >= 0.f;
    case op::kRepair:
    case op::kFit:
    case op::kTakeoff:
    case op::kBatteryOut:
    case op::kSync: return p.reqId != 0;
    default: return false;
    }
}

// An applied request: the host copy is as the verb's own body would leave it, the change published (the sender's gate
// holds its copy of it until the answer), the sender answered with the result.
void Applied(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv,
             const H::Vitals& before, const char* what) {
    H::PublishIfChanged(key, atv, before);
    if (DE::On()) {
        H::Vitals after;
        if (H::ReadVitals(atv, after))
            DE::Note(DE::kAccepted, p.op, slot, static_cast<int32_t>(H::CurrentStateSeq(key)), after.fuel, after.health, after.count, 0, after.battery);
    }
    ++g_n.accepted[p.op < 8 ? p.op : 0];
    UE_LOGI("atv_host: slot %u %s '%ls' on the host", static_cast<unsigned>(slot), what, key.c_str());
    Answer(s, slot, p, why::kOk, atv);
}

// A refuel held for the count of the can in the hand: not a verdict, so nothing is answered until the count arrives or the wait ends.
constexpr uint8_t kHeldForCount = 255;
uint64_t g_resumeSince = 0;   // while a held refuel is judged again: when it first waited
N::Served Execute(N::Session& s, const Payload& p, uint8_t slot);
void ResumeRefuel(uint8_t slot, const coop::item_contents::PourAsk& ask, coop::item_contents::Resume why);

// Fuelling: fuelUp's own body is fuel += the gain, and the empty mark cleared when the tank rose.
uint8_t Refuel(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv, const H::Vitals& v) {
    if (!JudgeOff() && !coop::hand_item::SenderHasGasCan(slot)) return why::kNoItem;
    // The client's copy ran the pour as the game wrote it, so the amount is the fuel its own can gave. A carried can is the
    // host's own copy of a prop, and bounds it; a can in the hand is paid from the host's count of its key, below. The judge's
    // red arm (atv_judge_off) skips the can's checks as it skips the can.
    float add = p.amount;
    float content = 0.f;
    if (!JudgeOff() && coop::hand_item::CarriedGasCanContent(slot, content)) {
        if (!(content > 0.f)) return why::kNoItem;
        add = std::fmin(add, content);
    }
    const float room = kMax - v.fuel;
    if (!(room > 0.f)) return why::kFull;
    float taken = std::fmin(add, room);
    const bool held = !JudgeOff() && coop::hand_item::HeldClassIsA(slot, kCanClass) && !coop::item_contents::ReportsTrusted();
    float before = 0.f;
    if (held) {
        float paid = 0.f;
        coop::item_contents::PeekHeld(slot, before);
        if (!coop::item_contents::SpendUpToHeld(slot, taken, p.amount, paid)) {
            coop::item_contents::PourAsk ask;
            ask.target = key;
            ask.amount = p.amount;
            ask.reqId = p.reqId;
            ask.sinceMs = g_resumeSince;
            coop::item_contents::HoldPour(slot, ask, &ResumeRefuel);
            return kHeldForCount;
        }
        if (!(paid > 0.f)) return why::kNoItem;
        taken = paid;
    }
    bool wrote = false;
    {
        H::ApplyScope applying;
        wrote = A::SetFuel(atv, v.fuel + taken);
        if (wrote) A::SetEmpty(atv, false);
    }
    if (!wrote) {
        if (held) coop::item_contents::RestoreHeld(slot, before);
        return why::kNotReady;
    }
    if (!held && !JudgeOff()) coop::hand_item::SpendCarriedGasCan(slot, taken);
    Applied(s, slot, p, key, atv, v, "refuelled");
    return why::kOk;
}

// The uses a repair item's class gives: its `fixes` default (prop_toolbox_C's, or a subclass's own).
bool FixesOf(const std::wstring& cls, uint32_t& uses) {
    int32_t fixes = 0;
    if (!ue_wrap::prop_use::ReadClassFixes(cls.c_str(), fixes) || fixes <= 0) return false;
    uses = static_cast<uint32_t>(fixes);
    return true;
}

// Repairing: toolboxFix's own body is health := 100 and the broken mark cleared, then the game's updHealth.
uint8_t Repair(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv, const H::Vitals& v) {
    // The toolbox spends itself in the verb, so the hand may be empty again by now: the last class held counts, by the
    // uses its own class gives (the toolbox's ten, the duct tape's one: prop_ducttape_C is a toolbox with its own `fixes`).
    // The drill's red (held_class_exact) spends the plain toolbox alone. Item classes are hard imports of the game's list_props
    // datatable (SoftObjectPathsCount 0, each item class and its default object imported), loaded at boot on every peer, so the
    // host lists a held toolbox kind.
    if (!JudgeOff()) {
        bool unread = false;
        uint32_t toolboxUses = 0;
        const bool spent = coop::hand_item::HeldClassExactForDrill()
                               ? FixesOf(kToolboxClass, toolboxUses) && coop::hand_spend::Spend(slot, kToolboxClass, toolboxUses)
                               : coop::hand_spend::SpendA(slot, kToolboxClass, &FixesOf, unread);
        if (unread) {
            ++g_n.unreadUses;
            g_refusals.Note(slot, "a repair whose held class's uses do not read", Clock::now());
        }
        if (!spent) return why::kNoItem;
    }
    if (!(std::floor(v.health) < kMax)) return why::kFull;
    {
        H::ApplyScope applying;
        A::SetHealth(atv, kMax);
        A::SetBroken(atv, false);
        A::CallUpdHealth(atv);
    }
    Applied(s, slot, p, key, atv, v, "repaired");
    return why::kOk;
}

// A module fitted. The hand judge has passed (SpendHeld); a refusal here is refunded by Execute.
uint8_t Fit(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv, const H::Vitals& v) {
    uint8_t mods[kMaxModules + 1] = {};
    std::copy(v.modules, v.modules + v.count, mods);
    if ((!DupOff() && std::find(mods, mods + v.count, p.module) != mods + v.count) || v.count >= kMaxModules)
        return why::kDuplicate;
    mods[v.count] = p.module;
    {
        H::ApplyScope applying;
        A::WriteModules(atv, mods, v.count + 1);
    }
    Applied(s, slot, p, key, atv, v, "fitted a module on");
    return why::kOk;
}

// A battery fitted: the playerUsedOn branch's own body is battery := the held battery's charge, the battery prop spent,
// then the game's updBattery; refused while one is fitted ("Battery is equipped"). The client's copy ran it with its own
// battery, so the charge is the one its battery held. The host holds no number for that battery (the hand lane carries a
// class, a name and an item; a held prop has no record on the host), so the claim is kept and clamped to the field's range:
// #89's refuel bounds the client's amount by the tank the same way, and MTA takes a vehicle's damage state from its driver's
// claim alone (CGame.cpp:2417, Packet_VehicleDamageSync). The hand judge has passed (SpendHeld, before every refusal);
// kFull is refused here and refunded by Execute with every other refusal after it.
uint8_t BatteryIn(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv, const H::Vitals& v) {
    if (v.battery >= 0.f) return why::kFull;
    {
        H::ApplyScope applying;
        A::SetBattery(atv, A::ClampCharge(p.amount));
        A::CallUpdBattery(atv);
    }
    Applied(s, slot, p, key, atv, v, "fitted a battery into");
    return why::kOk;
}

// A battery unscrewed: unscrewPanel's battery branch spawns the battery prop at the panel with the copy's charge, then is
// battery := -1 and updBattery. The client's copy ran it and destroyed its own prop at the end of that body, so the prop that
// exists is the host's: spawned here at the host copy's charge, at the point the game's own unscrew uses, and crossing to
// every peer as any host spawn does. The spawn comes first: one that fails refuses the request and changes nothing.
uint8_t BatteryOut(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv, const H::Vitals& v) {
    if (v.battery < 0.f) return why::kNotHeld;
    if (!SpawnOff()) {
        ue_wrap::FVector at{}, scale{1.f, 1.f, 1.f};
        ue_wrap::FRotator rot{};
        void* const born = A::GetUnscrewSpawnTransform(atv, at, rot, scale) ? A::SpawnBattery(at, rot, scale, 0, v.battery) : nullptr;
        if (!born) {
            UE_LOGW("atv_host: the unscrewed battery of '%ls' did not spawn -- the unscrew is refused", key.c_str());
            return why::kNotReady;
        }
        NoteBatterySpawned(0, born, v.battery);
    }
    {
        H::ApplyScope applying;
        A::SetBattery(atv, ue_wrap::atv::kNoBattery);
        A::CallUpdBattery(atv);
    }
    Applied(s, slot, p, key, atv, v, "unscrewed the battery of");
    return why::kOk;
}

uint8_t Takeoff(N::Session& s, uint8_t slot, const Payload& p, const std::wstring& key, void* atv,
                const H::Vitals& v) {
    uint8_t mods[kMaxModules] = {};
    int n = 0;
    bool held = false;
    for (int i = 0; i < v.count; ++i) {
        if (!held && v.modules[i] == p.module) {
            held = true;
            continue;
        }
        mods[n++] = v.modules[i];
    }
    if (!held) return why::kNotHeld;
    {
        H::ApplyScope applying;
        A::WriteModules(atv, mods, n);
    }
    Applied(s, slot, p, key, atv, v, "took a module off");
    return why::kOk;
}

// One head of a sender's queue: Wait leaves it where it is, with no token spent, parked until an event of the host's own
// lets it be judged (the slot's world-ready edge, its hand state applied); Done answers it, whatever the verdict.
N::Served Execute(N::Session& s, const Payload& p, uint8_t slot) {
    const std::wstring key = N::StringFromWireKey(p.key);
    Slot& sl = g_slots[slot];
    // [dev] The drill's fixture: a request for this ATV waits until the host has published a state of its own since it was
    // set (OnStatePublished ends the park).
    if (!g_holdKey.empty() && key == g_holdKey) {
        if (H::CurrentStateSeq(key) == g_holdSeq) {
            sl.parked = true;
            return N::Served::Wait;
        }
        g_holdKey.clear();
    }
    const bool handJudged = p.op == op::kRefuel || p.op == op::kRepair || p.op == op::kFit || p.op == op::kBatteryIn;
    const bool ready = s.IsSlotWorldReady(slot);
    if ((!ready && !ParkOff()) || (handJudged && coop::hand_item::HandStateOwed(slot))) {
        sl.parked = true;
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            ++g_n.parked;
            if (!ready) {
                sl.parkedForWorld = true;
                DE::Note(DE::kPark, slot, 0);
            }
            UE_LOGI("atv_host: slot %u's op %u on '%ls' waits: %s", static_cast<unsigned>(slot),
                    static_cast<unsigned>(p.op), key.c_str(),
                    ready ? "its hand state is still owed" : "its world is not ready on the host");
        }
        return N::Served::Wait;
    }
    sl.waitSaid = false;
    if (sl.parkedForWorld || !ready) DE::Note(DE::kPark, slot, ready ? 1 : 2);
    sl.parkedForWorld = false;
    coop::atv_sync::TableView t;
    void* atv = coop::atv_sync::ReadTable(key, t) ? t.actor : nullptr;
    uint8_t verdict = why::kOk;
    H::Vitals v;
    // A sync asks for the host's state, nothing of this sender's body or reach: it is answered, and nothing is applied.
    const bool sync = p.op == op::kSync;
    const bool formed = WellFormed(p);
    // A fit or a battery consumes a prop the sender's copy has already spent, so the hand judge runs ahead of every
    // refusal below, and a refusal after a passed judge gives the prop back (RefundHeld).
    const bool consumes = formed && (p.op == op::kFit || p.op == op::kBatteryIn);
    const uint8_t handVerdict = consumes ? SpendHeld(slot, p) : why::kOk;
    const bool spent = consumes && handVerdict == why::kOk;
    if (!atv) verdict = why::kGone;
    else if (!formed) verdict = why::kMalformed;
    else if (!sync && coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive) verdict = why::kNotReady;
    else if (!sync && t.occupantSlot != slot && !JudgeOff() && !InReach(slot, atv)) verdict = why::kReach;
    else if (!H::ReadVitals(atv, v)) verdict = why::kNotReady;
    else verdict = handVerdict;
    if (verdict == why::kOk) {
        switch (p.op) {
        case op::kRefuel:
            verdict = Refuel(s, slot, p, key, atv, v);
            if (verdict == kHeldForCount) return N::Served::Done;   // answered when the count arrives or the wait ends
            break;
        case op::kRepair: verdict = Repair(s, slot, p, key, atv, v); break;
        case op::kFit: verdict = Fit(s, slot, p, key, atv, v); break;
        case op::kBatteryIn: verdict = BatteryIn(s, slot, p, key, atv, v); break;
        case op::kBatteryOut: verdict = BatteryOut(s, slot, p, key, atv, v); break;
        case op::kSync:
            ++g_n.accepted[op::kSync];
            Answer(s, slot, p, why::kOk, atv);
            return N::Served::Done;
        default: verdict = Takeoff(s, slot, p, key, atv, v); break;
        }
        if (verdict == why::kOk) return N::Served::Done;   // Applied() answered
    }
    if (spent) RefundHeld(slot, p, atv);
    Answer(s, slot, p, verdict, atv);
    return N::Served::Done;
}

// A held refuel's count arrived (Retry: judged again from the top, under the time it first waited), or never did (Refuse: the
// asker is answered `no_item` with the host's state, which sets its copy back; the can is given back by the ledger).
void ResumeRefuel(uint8_t slot, const coop::item_contents::PourAsk& ask, coop::item_contents::Resume why) {
    N::Session* const s = H::LiveSession();
    if (!s || s->role() != N::Role::Host) return;
    Payload p{};
    N::WireKeyFromString(ask.target, p.key);
    p.op = op::kRefuel;
    p.amount = ask.amount;
    p.reqId = ask.reqId;
    coop::atv_sync::TableView t;
    void* const atv = coop::atv_sync::ReadTable(ask.target, t) ? t.actor : nullptr;
    if (why == coop::item_contents::Resume::Refuse) {
        Answer(*s, slot, p, why::kNoItem, atv);
        return;
    }
    g_resumeSince = ask.sinceMs;
    if (Execute(*s, p, slot) == N::Served::Wait) {
        coop::item_contents::PourAsk again = ask;
        coop::item_contents::HoldPour(slot, again, &ResumeRefuel);
    }
    g_resumeSince = 0;
}

// The hand lane applied a hold state for `slot`: a request parked for the hand state it was owed is judged again.
void OnHandApplied(uint8_t slot) {
    if (slot >= 1 && slot < N::kMaxPeers) g_slots[slot].parked = false;
}

}  // namespace

void OnRequest(int senderSlot, const Payload& p) {
    N::Session* s = H::LiveSession();
    if (!s || s->role() != N::Role::Host || senderSlot < 1 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint8_t slot = static_cast<uint8_t>(senderSlot);
    const std::wstring key = N::StringFromWireKey(p.key);
    if (key.empty()) {
        ++g_n.noKey;
        g_refusals.Note(slot, "a request with no readable key", Clock::now());
        return;
    }
    Payload copy = p;
    if (g_slots[slot].queue.Push(std::move(copy), kMaxPending)) return;
    // Past the queue the sender is answered at once, its gate's request closing: only a sender that ignores the client's own
    // cap of 8 open requests gets here (atv_host_sync::Ask). One whose world is not ready on the host would be answered into
    // the pre-world gate, which drops it; its own leave clears its gate. An ATV the host does not hold is `gone`.
    if (!s->IsSlotWorldReady(slot)) return;
    coop::atv_sync::TableView t;
    void* const atv = coop::atv_sync::ReadTable(key, t) ? t.actor : nullptr;
    Answer(*s, slot, p, atv ? why::kRate : why::kGone, atv);
}

void Tick(N::Session& s) {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        if (sl.parked || sl.queue.empty()) continue;   // a parked head waits for its event, not for a look each frame
        sl.queue.Serve(kBudget, N::NowMs, [&](const Payload& p) { return Execute(s, p, slot); });
    }
    g_refusals.Flush(Clock::now());
}

void Install() {
    static bool subscribed = false;
    if (subscribed) return;
    subscribed = true;
    if (!coop::hand_item::SubscribeHandApplied(&OnHandApplied))
        UE_LOGE("atv_host: the hand lane's subscriber table is full -- a request parked for its hand state is not released");
}

void OnSlotReady(int slot) {
    if (slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    g_slots[slot].parked = false;
}

void OnStatePublished(const std::wstring& key) {
    if (g_holdKey.empty() || key != g_holdKey) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) g_slots[slot].parked = false;
}

void HoldRequestsForDrill(const std::wstring& key) {
    g_holdKey = key;
    g_holdSeq = H::CurrentStateSeq(key);
}

void OnDisconnect() {
    uint32_t accepted = 0, refused = 0;
    for (uint32_t n : g_n.accepted) accepted += n;
    for (uint32_t n : g_n.refused) refused += n;
    if (accepted || refused || g_n.parked || g_n.noKey || g_n.unreadUses)
        UE_LOGI("atv_host: session end -- host requests accepted=%u (refuel %u repair %u fit %u takeoff %u battery in %u "
                "battery out %u) refused=%u parked=%u refunded=%u; no key=%u; unread uses=%u", accepted, g_n.accepted[op::kRefuel],
                g_n.accepted[op::kRepair], g_n.accepted[op::kFit], g_n.accepted[op::kTakeoff],
                g_n.accepted[op::kBatteryIn], g_n.accepted[op::kBatteryOut], refused, g_n.parked, g_n.refunded, g_n.noKey, g_n.unreadUses);
    g_n = Counts{};
    g_refusals.Clear();
    g_holdKey.clear();
}

}  // namespace coop::atv_host_judge
