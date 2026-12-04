
// coop/props/prop_act_churn.cpp -- the butter churn's crank, pour and take (families 15 and 16 of prop_act's registry); see
// coop/props/prop_act_churn.h.
//
// 0.9.0n prop_butterchurn_C::playerUsedOn: with the player's `holding_name` `milk_n` and `milkPercent` at 0, the held carton is
// destroyed and `milkPercent` set to 100 (above 0, a hint and nothing). actionOptionIndex: action 4 adds 4 to `speed`, turns its
// tick on and starts its `sound`; action 7, with `hasButter`, makes the butter, puts it in the player's inventory
// (mainPlayer_C::putObjectInventory2, whose out `return` says whether it fit) and clears `hasButter` and `milkPercent` whatever that
// returned. Its ReceiveTick eases `speed_lerp` to `speed`, decays `speed`, and with milk in and no butter yet takes
// `dt * speed_lerp * 0.4` off `milkPercent`, the butter made when it runs out; at a `speed` of 0 it turns its tick off. The crank
// needs nothing of the asker's hand: the host runs it (HostRun, an EVENT state: every crank is told, none is a level). The pour
// and the take read and fill the asker's hand and inventory, a puppet's on the host, so the asker's copy replays them (AtCommit)
// and the host judges, reserves, spends the carton through the hand lane and writes the level at the commit, as the bee box does.
// The client's word at the commit is MTA's vehicle notify (CGame.cpp:3373-3448); hand_spend.h says where the spend departs.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_churn.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/actors/miner.h"   // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

#include <wchar.h>

namespace coop::prop_act_churn {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace M  = ue_wrap::miner;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowAction, "prop_act_churn", L"prop_butterchurn_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUsedOn, "prop_act_churn", L"prop_butterchurn_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowTick, "prop_act_churn", L"prop_butterchurn_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowPocket, "prop_act_churn", L"mainPlayer_C", L"putObjectInventory2", Declared);
constexpr int kTagCrank = 0x50434301, kTagTake = 0x50434302, kTagPour = 0x50434303, kTagTick = 0x50434304,
              kTagPocket = 0x50434305;   // "PCC" 1..5

constexpr const wchar_t* kChurn = L"prop_butterchurn_C";
constexpr const wchar_t* kClasses[] = {kChurn, nullptr};
constexpr const wchar_t* kCartonHold = L"milk_n";
constexpr const wchar_t* kCartonClass = L"prop_snack_milk_C";
constexpr uint8_t kActChurn = 4, kActTake = 7;   // the game's interaction actions
constexpr uint8_t kOpCrank = 1;                  // the crank family's op, in verb[0]
constexpr uint8_t kOpPour = 1, kOpTake = 2;      // the pour and take family's, in verb[0]
constexpr float kPourMilk = 100.f;               // the milk a carton pours
constexpr float kMilkStep = 10.f;                // the milk the change test tells apart: the level is told at the pour, the take, each
                                                 // crank and the butter edge, and carries the exact milk
constexpr uint8_t kLevelLen = 5;                 // the level's bytes: the milk as a float, then hasButter
constexpr const char* kCrankDead = "a client's crank of a butter churn runs on its own copy only, unasked, and the copies diverge";
constexpr const char* kTakeDead = "a client's take of a churn's butter runs on its own copy only, unasked: two players could each take it";
constexpr const char* kPourDead = "a client's pour into a butter churn runs on its own copy only, unasked, and the copies diverge";
constexpr const char* kTickDead = "a client's churn copy turns its milk to butter itself and diverges from the host's";
constexpr const char* kPocketDead = "a granted take cannot tell whether its butter fit the client's inventory";

R::BoolOffset s_hasButter(L"hasButter");
R::InstanceOffset s_milk(L"milkPercent");

Counts g_counts;
void* g_applying = nullptr;   // CLIENT: the churn the host's crank event runs on: its own press asks nothing

// The developer knobs and the drill's reds (off).
bool TickSendOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_tick_send_off);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_gate_off);
    return s;
}
bool GrantTwiceOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_grant_twice);
    return s;
}
bool PourNoHandOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_pour_nohand);
    return s;
}
bool PocketRefuseOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_pocket_refuse);
    return s;
}

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// ---- the churn's fields ----

float* MilkOf(void* churn) {
    const int32_t off = churn ? s_milk.Of(churn) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(churn) + off) : nullptr;
}

bool ReadButter(void* churn, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!churn || !s_hasButter.Of(churn, off, mask)) return false;
    out = (*(static_cast<const uint8_t*>(churn) + off) & mask) != 0;
    return true;
}

void WriteButter(void* churn, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!churn || !s_hasButter.Of(churn, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(churn) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

void* ParamObject(const sg::Call& c, R::ParamOffset& po) {
    const int32_t off = c.locals ? po.Of(c.function) : -1;
    void* p = nullptr;
    if (off >= 0) std::memcpy(&p, c.locals + off, sizeof(p));
    return p;
}

// The churn's own action body, `action` pressed by `player` (null for the host's run of a client's crank: the body reads no player
// for it).
bool RunAction(void* churn, uint8_t action, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(churn, f);
}

// The pour, `player`'s own hand: the body reads the player's `holding_name` and `holding_actor` alone.
bool RunUsedOn(void* churn, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    return ue_wrap::Call(churn, f);
}

// The verb is one op byte and nothing else.
uint8_t OpOf(const char (&verb)[N::kPropActVerbBytes], uint8_t lo, uint8_t hi) {
    for (size_t i = 1; i < sizeof(verb); ++i)
        if (verb[i] != 0) return 0;
    const uint8_t op = static_cast<uint8_t>(verb[0]);
    return op >= lo && op <= hi ? op : 0;
}

// ---- the crank: an event ----

// The crank's state is one byte, the action the copy runs.
bool ReadCrank(void*, uint8_t* buf, uint8_t& len) {
    buf[0] = kActChurn;
    len = 1;
    return true;
}

// CLIENT: the host's crank on this copy is the BP's own action 4, so its crank turns and its sound plays. A copy that is not live to
// the write never takes the event (the engine drops it).
bool WriteCrank(void* churn, const uint8_t* buf, uint8_t len, bool /*join: an event is never a joiner's*/) {
    if (len != 1 || buf[0] != kActChurn) return false;
    g_applying = churn;
    const bool ran = RunAction(churn, kActChurn, nullptr);
    g_applying = nullptr;
    if (ran) ++g_counts.cranksSeen;
    return ran;
}

bool ValidCrank(const uint8_t* buf, uint8_t len) { return len == 1 && buf[0] == kActChurn; }

// CLIENT: the press of the crank is cancelled and asked of the host. The host's own crank, and the one its event runs here, run.
sg::Verdict PreCrank(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Client || !c.object || c.object == g_applying || ActionOf(c) != kActChurn) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    if (GateOff()) {
        ++g_counts.gateRan;
        return sg::Verdict::Run;
    }
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(kOpCrank);
    if (RQ::Ask(p, N::PropActFamily::ChurnCrank)) ++g_counts.askedCrank;
    return sg::Verdict::Cancel;
}

// HOST: a crank ran on the host's copy, whoever pressed (the host's own, or the one it ran for a client): every client hears it, and
// the level with it, so the milk the spinning churn has used is told in the steps its signature tells apart.
void PostCrank(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || s->role() != N::Role::Host || !c.object || ActionOf(c) != kActChurn) return;
    coop::prop_act_state::Changed(c.object, kCrankKind);
    coop::prop_act_state::Changed(c.object);
}

std::optional<Tally> JudgeCrank(N::Session&, uint8_t, const N::PropActRequestPayload& req, void*) {
    if (!OpOf(req.verb, kOpCrank, kOpCrank)) return Tally::FitFamilyArg;
    return std::nullopt;
}

// The crank on the host's copy, as the asker's press would have run it; its end is watched (PostCrank), which tells every peer.
bool ApplyCrank(N::Session&, uint8_t slot, const N::PropActRequestPayload&, void* churn) {
    if (!RunAction(churn, kActChurn, nullptr)) return false;
    ++g_counts.cranked;
    UE_LOGI("prop_act_churn: HOST slot %u's crank of a churn ran", static_cast<unsigned>(slot));
    return true;
}

// ---- the level: the milk and the butter ----

void EncodeLevel(float milk, bool butter, uint8_t* buf) {
    std::memcpy(buf, &milk, sizeof(milk));
    buf[sizeof(milk)] = butter ? 1 : 0;
}

float MilkIn(const uint8_t* buf) {
    float milk = 0.f;
    std::memcpy(&milk, buf, sizeof(milk));
    return milk;
}

bool ReadLevel(void* churn, uint8_t* buf, uint8_t& len) {
    bool butter = false;
    const float* const milk = MilkOf(churn);
    if (!milk || !ReadButter(churn, butter)) return false;
    // A churn left to spin down never reads past its edge, but a read is bounded to what the receiver accepts.
    const float v = *milk > 0.f ? (*milk < 100.f ? *milk : 100.f) : 0.f;
    EncodeLevel(v, butter, buf);
    len = kLevelLen;
    return true;
}

// CLIENT: the host's level onto this copy: its milk and its butter, the fields the host's own tick moves. The speed is visual.
bool WriteLevel(void* churn, const uint8_t* buf, uint8_t len, bool /*join: the same either way*/) {
    float* const milk = MilkOf(churn);
    if (len != kLevelLen || !milk) return false;
    *milk = MilkIn(buf);
    WriteButter(churn, buf[sizeof(float)] != 0);
    return true;
}

bool ValidLevel(const uint8_t* buf, uint8_t len) {
    const float milk = len == kLevelLen ? MilkIn(buf) : -1.f;
    return len == kLevelLen && buf[sizeof(float)] <= 1 && std::isfinite(milk) && milk >= 0.f && milk <= 100.f;
}

// The milk counts in steps of ten (the pour is 100 and the butter edge 0), the butter exactly.
uint64_t SignatureOfLevel(const uint8_t* buf, uint8_t) {
    return (static_cast<uint64_t>(buf[sizeof(float)]) << 32) | static_cast<uint32_t>(MilkIn(buf) / kMilkStep);
}

// The churn's tick runs only while it turns, and the one change of the level it makes is inside it (the butter edge, and the milk's
// fall): the add is in the ubergraph, with no function of its own (prop_butterchurn.cpp:261-284), so this ReceiveTick POST is the
// arc's EXCEPTIONS row. The BP has no churning flag; the gate is its own `hasButter`, the first read: with the butter made the tick
// changes neither field, so a churn that holds it costs one bool.
// HOST: the butter edge is told. CLIENT: the copy's own tick runs for its crank and sound, and keeps the host's milk and butter,
// written back after (as MTA rewrites a locked health each frame, CClientPed.cpp:2796).
struct TickMemo {
    void* churn = nullptr;
    float milk = 0.f;
};
TickMemo g_tick;

sg::Verdict PreTick(const sg::Call& c) {
    g_tick.churn = nullptr;
    bool butter = false;
    if (!c.object || !ReadButter(c.object, butter) || butter) return sg::Verdict::Run;
    const float* const milk = MilkOf(c.object);
    if (N::Session* const s = RQ::internal::LinkedSession(); milk && s) g_tick = TickMemo{c.object, *milk};
    return sg::Verdict::Run;
}

void PostTick(const sg::Call& c) {
    if (!c.object || c.object != g_tick.churn) return;
    const TickMemo before = g_tick;
    g_tick.churn = nullptr;
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s) return;
    if (s->role() == N::Role::Client) {
        if (float* const milk = MilkOf(c.object)) *milk = before.milk;
        WriteButter(c.object, false);
        return;
    }
    bool butter = false;
    if (!ReadButter(c.object, butter) || !butter || TickSendOff()) return;
    ++g_counts.tickSent;
    coop::prop_act_state::Changed(c.object);
}

// ---- the pour and the take ----

// What the judge found for a slot, kept from its grant to the commit that applies it: the op the commit applies.
struct Judged {
    bool valid = false;
    uint8_t op = 0;
};
Judged g_judged[N::kMaxPeers];

// CLIENT: the pour's carton, kept from its replay to the commit word; the take's butter prop, which the pocket's input names, and
// whether the pocket took it (-1: the pocket never answered, 0: it did not fit, 1: it did).
ue_wrap::CachedObjRef g_heldRef;
bool g_takeRunning = false;
ue_wrap::CachedObjRef g_takeActor;
int g_takeResult = -1;
bool g_takePocketed = false;

// CLIENT: the take on the copy is asked of the host, which judges and reserves; the host's own take of a churn reserved for a client
// is cancelled for the round trip, whose commit would duplicate it. The copy's own body does nothing without butter.
sg::Verdict PreTake(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || !c.object || ActionOf(c) != kActTake) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    bool butter = false;
    if (!ReadButter(c.object, butter) || !butter) return sg::Verdict::Run;
    if (GateOff()) {
        ++g_counts.gateRan;
        return sg::Verdict::Run;
    }
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(kOpTake);
    if (RQ::Ask(p, N::PropActFamily::ChurnPour)) ++g_counts.askedTake;
    return sg::Verdict::Cancel;
}

// CLIENT: a carton poured on the churn is asked, whatever the copy holds, so a copy with milk in is answered by the host and not by
// the game's hint. HOST: its own pour on a churn reserved for a client is cancelled the same way.
sg::Verdict PrePour(const sg::Call& c) {
    static R::ParamOffset sPlayer{L"player"};
    N::Session* const s = RQ::internal::LinkedSession();
    if (!s || !c.object) return sg::Verdict::Run;
    if (s->role() == N::Role::Host) return RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    void* const player = ParamObject(c, sPlayer);
    std::wstring name;
    void* held = nullptr;
    if (!player || !coop::players::Registry::Get().IsLocal(player) || !M::ReadHold(player, name, held) ||
        _wcsicmp(name.c_str(), kCartonHold) != 0)
        return sg::Verdict::Run;
    if (GateOff()) {
        ++g_counts.gateRan;
        return sg::Verdict::Run;
    }
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(kOpPour);
    // The hold goes on the one ordered lane ahead of the ask, so the host's record of the hand is the item asked about. A hold that is not
    // the hand's view actor is asked on its name all the same, never run on this copy.
    if (held && coop::hand_item::IsLocalHandViewActor(held)) coop::hand_item::AnnounceHeldNow(*s, player, held);
    if (RQ::Ask(p, N::PropActFamily::ChurnPour)) ++g_counts.askedPour;
    return sg::Verdict::Cancel;
}

// HOST: the host player's own take or pour ran on its copy: every client hears the level.
void PostTake(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object && ActionOf(c) == kActTake) coop::prop_act_state::Changed(c.object);
}

void PostPour(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

// CLIENT: a granted take runs the copy's own action 7; the butter it makes goes through putObjectInventory2, whose input and answer
// are read here (and the knob can refuse it, as a full inventory would).
sg::Verdict PrePocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset s_pin(L"InputPin");
    const int32_t off = s_pin.Of(c.function);
    void* const pin = off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr;
    g_takeActor.Set(pin);
    return PocketRefuseOn() ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void PostPocket(const sg::Call& c) {
    if (!g_takeRunning || !c.locals) return;
    static R::ParamOffset s_ret(L"return");
    const int32_t off = s_ret.Of(c.function);
    if (off < 0) return;
    const uint8_t* const out = sg::OutParamPtr(c, off);
    g_takeResult = (out ? *out : c.locals[off]) != 0 ? 1 : 0;
}

// CLIENT, a granted pour: the copy's own playerUsedOn runs under prop_act's latch, the carton destroyed and the milk set on the copy.
bool RunPour(void* churn, void* local) {
    g_heldRef.Reset();
    std::wstring name;
    void* held = nullptr;
    // The hold may have changed in the round trip: only the carton replays.
    if (!M::ReadHold(local, name, held) || !held || _wcsicmp(name.c_str(), kCartonHold) != 0) return false;
    g_heldRef.Set(held);   // read before the call: the body destroys the item
    const bool ran = RunUsedOn(churn, local);
    if (!ran) g_heldRef.Reset();
    return ran;
}

// CLIENT, a granted take: the copy's own action 7 runs under the latch, its butter pocketed into this player's own inventory. A
// butter that did not fit is destroyed: the host keeps the churn's.
bool RunTake(void* churn, void* local) {
    g_takeRunning = true;
    g_takeActor.Set(nullptr);
    g_takeResult = -1;
    WriteButter(churn, true);
    const bool ran = RunAction(churn, kActTake, local);
    g_takeRunning = false;
    g_takePocketed = ran && g_takeResult == 1;
    if (g_takePocketed) {
        ++g_counts.pocketed;
    } else {
        ++g_counts.pocketFailed;
        if (void* const butter = g_takeActor.Get()) E::DestroyActor(butter);
    }
    UE_LOGI("prop_act_churn: CLIENT the host granted the take -- %s (ran=%d)", g_takePocketed ? "pocketed" : "not pocketed, returned",
            ran ? 1 : 0);
    g_takeActor.Set(nullptr);
    return ran;
}

bool RunVerb(void* churn, void* local, const PF::Verb& verb) {
    g_takePocketed = false;
    const uint8_t op = OpOf(verb, kOpPour, kOpTake);
    if (op == kOpPour) return RunPour(churn, local);
    if (op == kOpTake) return RunTake(churn, local);
    return false;
}

// 1 when the game's verb did what the asker's copy was asked for: the carton gone, or the butter in the inventory.
uint8_t CommitWord(void*, const PF::Verb& verb) {
    const uint8_t op = OpOf(verb, kOpPour, kOpTake);
    if (op == kOpTake) return g_takePocketed ? 1 : 0;
    const uint8_t word = g_heldRef.Raw() && !g_heldRef.Alive() ? 1 : 0;
    g_heldRef.Reset();
    return word;
}

// HOST: the pour needs the carton the asker's hand lane holds and a churn with neither milk nor butter; the take needs butter.
// The reservation of the churn for the asker is prop_act's (a second ask of it waits, and is judged again once the commit ends it).
std::optional<Tally> JudgePour(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* churn) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    const uint8_t op = OpOf(req.verb, kOpPour, kOpTake);
    if (!op) return Tally::FitFamilyArg;
    bool butter = false;
    const float* const milk = MilkOf(churn);
    if (!milk || !ReadButter(churn, butter)) return Tally::FitFamilyUnread;
    if (op == kOpPour) {
        if (!PourNoHandOn()) {
            coop::hand_item::ApplyOwedNow(session, slot);
            if (_wcsicmp(coop::hand_item::HeldItem(slot).c_str(), kCartonHold) != 0) return Tally::FitFamilyHand;
        }
        if (*milk > 0.f || butter) return Tally::FitFamilyRule;
    } else if (!butter && !GrantTwiceOn()) {
        return Tally::FitFamilyRule;
    }
    g_judged[slot] = Judged{true, op};
    return std::nullopt;
}

// A commit of 1 on a churn the host's own tick or hand changed inside the round trip: the asker's copy is put back to the host's
// level and the term that refused is returned.
std::optional<Tally> FailedApply(uint8_t slot, void* churn, const char* what, Tally term) {
    coop::prop_act_state::SendStateTo(slot, churn);
    UE_LOGI("prop_act_churn: slot %u's %s found its churn changed -- not applied, the asker's copy is put back",
            static_cast<unsigned>(slot), what);
    return term;
}

std::optional<Tally> ApplyAtCommit(uint8_t slot, void* churn) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const uint8_t op = g_judged[slot].op;
    const char* const what = op == kOpPour ? "pour" : "take";
    bool butter = false;
    float* const milk = MilkOf(churn);
    if (!milk || !ReadButter(churn, butter)) return FailedApply(slot, churn, what, Tally::FitFamilyUnread);
    if (op == kOpPour) {
        if (*milk > 0.f || butter) return FailedApply(slot, churn, what, Tally::FitFamilyRule);
        if (!PourNoHandOn() && !coop::hand_spend::Spend(slot, kCartonClass, 1)) return FailedApply(slot, churn, what, Tally::FitFamilyHand);
        *milk = kPourMilk;
        ++g_counts.poured;
    } else {
        if (!butter) return FailedApply(slot, churn, what, Tally::FitFamilyRule);
        WriteButter(churn, false);
        *milk = 0.f;
        ++g_counts.taken;
    }
    UE_LOGI("prop_act_churn: HOST slot %u %s a churn", static_cast<unsigned>(slot), op == kOpPour ? "poured milk into" : "took the butter of");
    coop::prop_act_state::Changed(churn);
    return std::nullopt;
}

// The asker's replay ran the body on its copy and the commit was 0: its copy is put back to the host's level.
void Aborted(uint8_t slot, void* churn) {
    if (!InRoster(slot) || !churn) return;
    if (g_judged[slot].op == kOpTake) ++g_counts.returned;
    else ++g_counts.notPoured;
    coop::prop_act_state::SendStateTo(slot, churn);
    UE_LOGI("prop_act_churn: HOST slot %u's %s did not run on its copy -- the reservation is released, the copy put back",
            static_cast<unsigned>(slot), g_judged[slot].op == kOpTake ? "take" : "pour");
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}

void OnPeerGone(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}

void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_heldRef.Reset();
    g_takeActor.Set(nullptr);
    g_takeRunning = false;
    g_takeResult = -1;
    g_takePocketed = false;
    g_tick.churn = nullptr;
    g_applying = nullptr;
    g_counts = Counts{};
}

// ---- the registry's entries ----

const PF::WatchDef kCrankWatches[] = {{kRowAction, kTagCrank, &PreCrank, "crank", kCrankDead, &PostCrank}};

const PF::WatchDef kPourWatches[] = {
    {kRowAction, kTagTake, &PreTake, "take", kTakeDead, &PostTake},
    {kRowUsedOn, kTagPour, &PrePour, "pour", kPourDead, &PostPour},
    {kRowTick, kTagTick, &PreTick, "tick", kTickDead, &PostTick},
    {kRowPocket, kTagPocket, &PrePocket, "pocket", kPocketDead, &PostPocket},
};

const PF::Family kCrankFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::ChurnCrank),
    .name = "butter churn crank",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kCrankWatches,
    .watchCount = sizeof(kCrankWatches) / sizeof(kCrankWatches[0]),
    .judge = &JudgeCrank,
    .serveBudget = {8.0f, 8.0f},   // a hand cranks fast: an honest sender's asks are a burst a second, and the bucket bounds a forger
    .queueDepth = 8,
    .applyHostRun = &ApplyCrank,
    .ignoresReservation = true,    // a crank touches none of a pour's or a take's fields
    .stateKind = kCrankKind,
    .stateClasses = kClasses,
    .read = &ReadCrank,
    .write = &WriteCrank,
    .valid = &ValidCrank,
    .event = true,
};
const PF::Registrar kRegisterCrank(kCrankFamily);

const PF::Family kPourFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::ChurnPour),
    .name = "butter churn pour and take",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kPourWatches,
    .watchCount = sizeof(kPourWatches) / sizeof(kPourWatches[0]),
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &JudgePour,
    .applyAtCommit = &ApplyAtCommit,
    .aborted = &Aborted,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .stateKind = kLevelKind,
    .stateClasses = kClasses,
    .read = &ReadLevel,
    .write = &WriteLevel,
    .valid = &ValidLevel,
    .signature = &SignatureOfLevel,
};
const PF::Registrar kRegisterPour(kPourFamily);

}  // namespace

Counts Read() { return g_counts; }

namespace dev {

bool SeedMilk(void* churn, float milk) {
    uint8_t bytes[kLevelLen];
    EncodeLevel(milk, false, bytes);
    return churn && coop::prop_act_state::dev::Seed(churn, bytes, kLevelLen);
}

}  // namespace dev

}  // namespace coop::prop_act_churn
