// coop/props/prop_verb_chest_hive.cpp -- the prop verb lane's first family: the treasure chest and the bee box.
//
// 0.9.0n prop_treasureChest_C: its sphere's begin overlap with a prop_treasureKey_C destroys the key, sets `hasKey` and
// runs upd; actionOptionIndex action 4 opens it (`opened`, its sound and lid timeline, the `Open` event) when it has the
// key and is shut, action 7 clears `hasGold`, runs upd and adds 5000 points with a hint. upd shows the gold and the key.
// prop_beebox_C: its tick, while it has bees, runs pollinate, which may fertilise a growing plant near it and half the
// time adds one to `honey`; past 100 `full` is set. playerUsedOn with bees in the hand (`bhive`, no bees yet) takes them
// and sets `hasBees`; with an empty jar (`cleanjar`) and `full`, it destroys the jar, puts a honey jar in the player's
// inventory, empties `full` and `honey` and spawns a wasp swarm. upd paints it full or not and ticks it while it has bees.
//
// The chest's open and gold are one-phase: the host runs them. The hive's bees and honey hand an item across, so they are
// two-phase (the core's Grant): the asker's copy runs its own playerUsedOn for the grant, and its answer says whether the
// bees or the jar left its hand.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_record_claims.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/actors/miner.h"  // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstdint>
#include <cwchar>
#include <string>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace RF = coop::requester_feedback;
namespace M  = ue_wrap::miner;
namespace E  = ue_wrap::engine;

UE_FACT_FN(kRowChestAction, "prop_verb_sync", L"prop_treasureChest_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowChestKey, "prop_verb_sync", L"prop_treasureChest_C",
           L"BndEvt__prop_treasureChest_Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowHiveRoll, "prop_verb_sync", L"prop_beebox_C", L"pollinate", Declared);
UE_FACT_FN(kRowHiveUse, "prop_verb_sync", L"prop_beebox_C", L"playerUsedOn", Declared);
constexpr int kTagChestAction = 0x50565301, kTagChestKey = 0x50565302, kTagHiveRoll = 0x50565303,
              kTagHiveUse = 0x50565304;  // 'PVS'

constexpr const wchar_t* kChest = L"prop_treasureChest_C";
constexpr const wchar_t* kHive = L"prop_beebox_C";
constexpr const wchar_t* kClasses[] = {kChest, kHive, nullptr};
constexpr const wchar_t* kBeesHold = L"bhive";
constexpr const wchar_t* kJarHold = L"cleanjar";
constexpr uint8_t kKindChest = 1, kKindHive = 2;
constexpr uint8_t kOpOpen = 1, kOpGold = 2, kOpBees = 3, kOpHoney = 4;
constexpr uint8_t kOpBeesIn = 5, kOpBeesNot = 6, kOpHoneyTaken = 7, kOpHoneyReturned = 8;
constexpr uint8_t kGrantBees = 1, kGrantHoney = 2;
constexpr uint8_t kActOpen = 4, kActGold = 7;
constexpr uint8_t kChestKey = 1, kChestOpen = 2, kChestGold = 4;
constexpr uint8_t kHiveBees = 1, kHiveFull = 2;
constexpr int32_t kGoldPoints = 5000;
// The honey a client is told, in steps of ten: a roll each tick would be a message each tick, and a client's copy shows
// only full or not (its own rolls are refused).
constexpr int32_t kHoneyStep = 10;

bool g_installed = false;
bool g_settled = false;

R::BoolOffset s_hasKey(L"hasKey"), s_opened(L"opened"), s_hasGold(L"hasGold"), s_hasBees(L"hasBees"), s_full(L"full");
R::InstanceOffset s_honey(L"honey");

bool ReadFlag(void* o, R::BoolOffset& f) {
    int32_t off = -1;
    uint8_t mask = 0;
    return o && f.Of(o, off, mask) && (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
}
void WriteFlag(void* o, R::BoolOffset& f, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(o) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}
int32_t* Honey(void* o) {
    const int32_t off = o ? s_honey.Of(o) : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(o) + off) : nullptr;
}

bool CallNamed(void* o, const wchar_t* fn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), fn));
    return f.valid() && ue_wrap::Call(o, f);
}
bool RunAction(void* o, uint8_t action, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(o, f);
}
bool RunUsedOn(void* o, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    return ue_wrap::Call(o, f);
}

void* PlayerOf(const sg::Call& c) {
    static R::ParamOffset s_player(L"player");
    const int32_t off = c.function && c.locals ? s_player.Of(c.function) : -1;
    return off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr;
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kChest) ? kKindChest : IsKind(prop, kHive) ? kKindHive : 0; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    if (IsKind(prop, kChest)) {
        p.flags = static_cast<uint8_t>((ReadFlag(prop, s_hasKey) ? kChestKey : 0) | (ReadFlag(prop, s_opened) ? kChestOpen : 0) |
                                       (ReadFlag(prop, s_hasGold) ? kChestGold : 0));
        p.value = 0;
        return true;
    }
    if (IsKind(prop, kHive)) {
        const int32_t* const h = Honey(prop);
        if (!h) return false;
        p.flags = static_cast<uint8_t>((ReadFlag(prop, s_hasBees) ? kHiveBees : 0) | (ReadFlag(prop, s_full) ? kHiveFull : 0));
        p.value = *h - *h % kHoneyStep;
        return true;
    }
    return false;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the lid's Open is its look either way*/) {
    if (p.kind == kKindChest) {
        WriteFlag(prop, s_hasKey, (p.flags & kChestKey) != 0);
        WriteFlag(prop, s_hasGold, (p.flags & kChestGold) != 0);
        if ((p.flags & kChestOpen) && !ReadFlag(prop, s_opened)) CallNamed(prop, L"Open");  // the lid, its sound and state
        CallNamed(prop, L"upd");
    } else {
        WriteFlag(prop, s_hasBees, (p.flags & kHiveBees) != 0);
        WriteFlag(prop, s_full, (p.flags & kHiveFull) != 0);
        if (int32_t* const h = Honey(prop)) *h = p.value;
        CallNamed(prop, L"upd");
    }
}

bool OwnsKind(uint8_t kind) { return kind == kKindChest || kind == kKindHive; }
// A chest's three flags and no value; a hive's two flags, a grant of its two, and its honey (a roll past 100 stops at it).
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.kind == kKindChest) return p.flags <= 7 && p.granted == 0 && p.value == 0;
    return p.flags <= 3 && p.granted <= kGrantHoney && p.value >= 0 && p.value <= 1000;
}

bool OwnsVerb(uint8_t op) { return op >= kOpOpen && op <= kOpHoney; }
bool OwnsAnswer(uint8_t op) { return op >= kOpBeesIn && op <= kOpHoneyReturned; }
uint8_t AnswerDone(uint8_t grant) { return grant == kGrantBees ? kOpBeesIn : grant == kGrantHoney ? kOpHoneyTaken : 0; }
uint8_t AnswerNot(uint8_t grant) { return grant == kGrantBees ? kOpBeesNot : grant == kGrantHoney ? kOpHoneyReturned : 0; }

// HOST: an ask of the chest or the hive, its sender in reach of it. Its verbs take no argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint8_t op = p.op;
    if (p.arg[0] || p.arg[1] || p.arg[2]) { Refuse(s, slot, eid, Why::BadOp, prop); return true; }
    const bool chest = IsKind(prop, kChest);
    if (op == kOpOpen || op == kOpGold) {
        if (!chest) { Refuse(s, slot, eid, Why::BadOp, prop); return true; }
        if (op == kOpOpen) {
            if (!ReadFlag(prop, s_hasKey) || ReadFlag(prop, s_opened)) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }
            if (!RF::Ready()) return false;  // the asker's feedback needs its seams
            {
                RF::Scope scope(slot, 0);
                RunAction(prop, kActOpen, BodyOf(slot));
            }
        } else {
            if (!ReadFlag(prop, s_hasGold)) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }
            if (!RF::Ready()) return false;
            WriteFlag(prop, s_hasGold, false);
            CallNamed(prop, L"upd");
            ue_wrap::economy::AddPoints(kGoldPoints);  // the shared balance: the host's
            RF::Scope scope(slot, 0);                  // the hint is the asker's
            ue_wrap::votv_lib::AddHint(L"+5000 points", 0, prop);
        }
        ++CountsRef().ran;
        UE_LOGI("prop_verb: HOST slot %u's %hs of chest eid %u ran", static_cast<unsigned>(slot), op == kOpOpen ? "open" : "gold", eid);
        Changed(prop);
        return true;
    }
    if (chest) { Refuse(s, slot, eid, Why::BadOp, prop); return true; }
    if (op == kOpBees) {
        if (ReadFlag(prop, s_hasBees)) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }
        if (_wcsicmp(HeldItem(s, slot).c_str(), kBeesHold) != 0) { Refuse(s, slot, eid, Why::NoItem, prop); return true; }
        Grant(s, slot, prop, kGrantBees, HeldClass(slot));
        return true;
    }
    if (!ReadFlag(prop, s_full)) { Refuse(s, slot, eid, Why::NotNow, prop); return true; }
    if (_wcsicmp(HeldItem(s, slot).c_str(), kJarHold) != 0) { Refuse(s, slot, eid, Why::NoItem, prop); return true; }
    Grant(s, slot, prop, kGrantHoney, HeldClass(slot));
    return true;
}

// HOST: a collection angers the hive: its own body sends a wasp swarm for a minute, a world actor the host mirrors (the
// collecting client's own swarm is refused there, as every client's is).
void SendSwarm(void* hive) {
    void* const cls = ue_wrap::object_index::ClassByName(L"waspSwarm_C");
    ue_wrap::FVector at{};
    void* const swarm = cls && E::TryGetActorLocation(hive, at) ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!swarm) return;
    if (float* const life = FloatAt(swarm, L"lifespan")) *life = 60.f;
    E::FinishDeferredSpawn(swarm, at, ue_wrap::FRotator{});
}

// HOST: a holder's "done" to a grant: the item it handed over is spent, then the hive changes.
void Answer(N::Session& s, uint8_t slot, void* prop, uint8_t op, const std::wstring& heldClass) {
    const uint32_t eid = EidOf(prop);
    coop::hand_item::ApplyOwedNow(s, slot);
    if (heldClass.empty() || !coop::hand_spend::Spend(slot, heldClass.c_str(), 1)) {
        Refuse(s, slot, eid, Why::NoItem, prop);
        return;
    }
    if (op == kOpBeesIn) {
        WriteFlag(prop, s_hasBees, true);
    } else {
        WriteFlag(prop, s_full, false);
        if (int32_t* const h = Honey(prop)) *h = 0;
        SendSwarm(prop);
    }
    CallNamed(prop, L"upd");
    ++CountsRef().confirmed;
    UE_LOGI("prop_verb: HOST slot %u %hs hive eid %u", static_cast<unsigned>(slot), op == kOpBeesIn ? "put bees in" : "took the honey of", eid);
    Changed(prop);
}

// CLIENT: a grant: the copy's own playerUsedOn runs for this player, and the answer says whether the item left its hand.
uint8_t RunGrant(void* prop, uint8_t grant) {
    void* const player = coop::players::Registry::Get().Local();
    std::wstring name;
    void* held = nullptr;
    ue_wrap::CachedObjRef ref;
    if (player && M::ReadHold(player, name, held) && held) ref.Set(held);
    bool ran = false;
    {
        ApplyScope applying(prop);
        if (grant == kGrantBees) WriteFlag(prop, s_hasBees, false);  // the body takes bees only into an empty hive
        if (grant == kGrantHoney) WriteFlag(prop, s_full, true);     // and gives honey only from a full one
        ran = player && RunUsedOn(prop, player);
    }
    const bool gone = ran && ref.Raw() && !ref.Alive();
    UE_LOGI("prop_verb: CLIENT the host granted %hs on hive eid %u -- the item is %hs (ran=%d)",
            grant == kGrantBees ? "the bees" : "the honey", EidOf(prop), gone ? "gone" : "still in the hand", ran ? 1 : 0);
    return gone ? AnswerDone(grant) : AnswerNot(grant);
}

// ---- the watches ----

// The chest's open and gold. CLIENT: asked of the host while the copy says they would run; HOST: its own, or a client's it
// ran, told to every client.
sg::Verdict OnChestActionPre(const sg::Call& c) {
    if (!IsClient() || !c.object || c.object == Applying()) return sg::Verdict::Run;
    const uint8_t action = ActionOf(c);
    if (action == kActOpen && ReadFlag(c.object, s_hasKey) && !ReadFlag(c.object, s_opened))
        return AskOrRun(c.object, kOpOpen) ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (action == kActGold && ReadFlag(c.object, s_hasGold))
        return AskOrRun(c.object, kOpGold) ? sg::Verdict::Cancel : sg::Verdict::Run;
    return sg::Verdict::Run;
}
void OnChestActionPost(const sg::Call& c) {
    if (IsHost() && c.object) Changed(c.object);
}

// The key's touch: the host's alone.
sg::Verdict OnChestKeyPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}
void OnChestKeyPost(const sg::Call& c) {
    if (IsHost() && c.object) Changed(c.object);
}

// The hive's honey rolls: the host's alone.
sg::Verdict OnHiveRollPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}
void OnHiveRollPost(const sg::Call& c) {
    if (IsHost() && c.object) Changed(c.object);
}

// The hive's use. CLIENT: bees in or honey out is asked; any other use runs. HOST: its own player's use of a hive reserved
// for a client is refused (the client's answer would duplicate it).
sg::Verdict OnHiveUsePre(const sg::Call& c) {
    if (!c.object || c.object == Applying()) return sg::Verdict::Run;
    if (IsHost()) {
        if (!Reserved(EidOf(c.object))) return sg::Verdict::Run;
        LocalDeny();
        return sg::Verdict::Cancel;
    }
    if (!IsClient()) return sg::Verdict::Run;
    std::wstring name;
    void* held = nullptr;
    void* const player = PlayerOf(c);
    if (!player || !M::ReadHold(player, name, held)) return sg::Verdict::Run;
    if (_wcsicmp(name.c_str(), kBeesHold) == 0 && !ReadFlag(c.object, s_hasBees))
        return AskOrRun(c.object, kOpBees) ? sg::Verdict::Cancel : sg::Verdict::Run;
    if (_wcsicmp(name.c_str(), kJarHold) == 0 && ReadFlag(c.object, s_full))
        return AskOrRun(c.object, kOpHoney) ? sg::Verdict::Cancel : sg::Verdict::Run;
    return sg::Verdict::Run;
}
void OnHiveUsePost(const sg::Call& c) {
    if (IsHost() && c.object) Changed(c.object);
}

void Install() {
    if (g_installed) return;
    g_installed = true;
    const bool a = sg::WatchName(kRowChestAction, kTagChestAction, &OnChestActionPre, &OnChestActionPost);
    const bool k = sg::WatchName(kRowChestKey, kTagChestKey, &OnChestKeyPre, &OnChestKeyPost);
    const bool r = sg::WatchName(kRowHiveRoll, kTagHiveRoll, &OnHiveRollPre, &OnHiveRollPost);
    const bool u = sg::WatchName(kRowHiveUse, kTagHiveUse, &OnHiveUsePre, &OnHiveUsePost);
    if (!a || !k || !r || !u)
        UE_LOGE("prop_verb: a chest or hive watch was refused (action=%d key=%d roll=%d use=%d)", a ? 1 : 0, k ? 1 : 0, r ? 1 : 0,
                u ? 1 : 0);
}

bool Settle() {
    if (g_settled) return true;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowChestAction, kTagChestAction) || !sg::NameWatchSettled(kRowChestKey, kTagChestKey) ||
        !sg::NameWatchSettled(kRowHiveRoll, kTagHiveRoll) || !sg::NameWatchSettled(kRowHiveUse, kTagHiveUse))
        return false;
    g_settled = true;
    const bool a = sg::NameWatchLive(kRowChestAction, kTagChestAction), k = sg::NameWatchLive(kRowChestKey, kTagChestKey);
    const bool r = sg::NameWatchLive(kRowHiveRoll, kTagHiveRoll), u = sg::NameWatchLive(kRowHiveUse, kTagHiveUse);
    if (a && k && r && u) UE_LOGI("prop_verb: the watches on the treasure chest and the bee box are live");
    else UE_LOGE("prop_verb: a chest or hive watch is dead (action=%d key=%d roll=%d use=%d) -- its verbs are each machine's own",
                 a ? 1 : 0, k ? 1 : 0, r ? 1 : 0, u ? 1 : 0);
    return true;
}

// The fields the family owns of each class's save record, so a client's record intent never writes them on the host: the
// chest's own record level (1) holds hasGold, hasKey and opened at bools[1][0..2]; the hive's holds hasBees at bools[1][0]
// and honey at ints[1][0] (`full` is not saved). Read off each class's getData by flipping each field on a live prop.
void DeclareFields() {
    using ue_wrap::save_record::RecordGroup;
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kChest, {{RecordGroup::Bools, 1, 0, 3}});
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kHive, {{RecordGroup::Bools, 1, 0, 1}, {RecordGroup::Ints, 1, 0, 1}});
}

}  // namespace

const Family kChestHive{.name = L"the treasure chest and the bee box",
                        .classes = kClasses,
                        .kindOf = &KindOf,
                        .ownsKind = &OwnsKind,
                        .read = &Read,
                        .write = &Write,
                        .valid = &Valid,
                        .judge = &Judge,
                        .answer = &Answer,
                        .runGrant = &RunGrant,
                        .answerDone = &AnswerDone,
                        .answerNot = &AnswerNot,
                        .ownsVerb = &OwnsVerb,
                        .ownsAnswer = &OwnsAnswer,
                        .install = &Install,
                        .settle = &Settle,
                        .declareFields = &DeclareFields};

}  // namespace coop::prop_verb_sync::internal
