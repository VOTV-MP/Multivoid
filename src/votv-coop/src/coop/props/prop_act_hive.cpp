// coop/props/prop_act_hive.cpp -- the bee box (family 13) of prop_act's registry: bees put in and honey taken, replayed by the
// asker and committed, the host judging, reserving, spending the held item and writing the state.
//
// 0.9.0n prop_beebox_C: its tick, while it has bees, runs pollinate, which may fertilise a growing plant near it and half the time
// adds one to `honey`; past 100 `full` is set. playerUsedOn reads the player's own hand (`holding_name`, `holding_actor`): with no
// bees and `bhive` in the hand it sets `hasBees` and destroys the hand's item; with bees and a `cleanjar` it needs `full`, and
// destroys the jar, puts a honey jar in the player's inventory, empties `full` and `honey` and spawns a wasp swarm. The verb reads
// and fills the ASKER'S hand, which on the host is a puppet's, so the host cannot run it: the asker's copy replays it (the family
// is Apply::AtCommit), and the host judges the ask, reserves the hive, spends the held item through the hand lane at the commit
// and writes the state (host first: nothing of the hive changes on any peer before the host's commit).
// A honey take angers the hive: the host's commit sends a wasp swarm for a minute, a world actor every peer mirrors; the
// asker's replay undoes the swarm its own body sends. The host's own take's swarm is caught at its spawn (npc_world_enum).
// The hive's state (bees, full, honey) is the family's state kind 2: every peer's copy takes it from the host.
// Prior art for the shape: Ghezra/Multivoid's prop verb lane (#311), adopted into prop_act.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/actors/miner.h"   // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <wchar.h>

namespace coop::prop_act_hive {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace M  = ue_wrap::miner;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUse, "prop_act_hive", L"prop_beebox_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowRoll, "prop_act_hive", L"prop_beebox_C", L"pollinate", Declared);
constexpr int kTagUse = 0x50484901, kTagRoll = 0x50484902;   // "PHI" 1 and 2

constexpr const wchar_t* kHive = L"prop_beebox_C";
constexpr const wchar_t* kClasses[] = {kHive, nullptr};
constexpr const wchar_t* kBeesHold = L"bhive";
constexpr const wchar_t* kJarHold = L"cleanjar";
constexpr uint8_t kOpBees = 3, kOpHoney = 4;   // the request's op, in verb[0]
constexpr uint8_t kStateBees = 1, kStateFull = 2;
constexpr int32_t kHoneyMax = 1000;
// The honey the change test tells apart: a roll each tick would be a message each tick, and a client's copy shows only full or
// not (its own rolls are refused). The join snapshot and every commit and flag edge carry the exact value.
constexpr int32_t kHoneyStep = 10;
constexpr const char* kDead = "a client's bees or honey of a bee box runs on its own copy only, unasked, and the copies diverge";
constexpr const char* kRollDead = "a bee box's copy on a client rolls honey itself and diverges from the host's";

R::BoolOffset s_hasBees(L"hasBees"), s_full(L"full");
R::InstanceOffset s_honey(L"honey");

bool FlagOf(void* o, R::BoolOffset& f, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !f.Of(o, off, mask)) return false;
    on = (*(static_cast<const uint8_t*>(o) + off) & mask) != 0;
    return true;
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
bool RunUsedOn(void* o, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(o), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    return ue_wrap::Call(o, f);
}

bool CommitOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_commit_off);
    return s;
}

// [dev] the hive arm's red: the host's honey commit sends no swarm.
bool SwarmOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_hive_swarm_off);
    return s;
}

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

// What the judge found for a slot, kept from its grant to the commit that spends it: the op, and the class the hand lane held the
// item under. The commit applies from these and never reads the hand again, which the replay has emptied by then.
struct Judged {
    bool valid = false;
    uint8_t op = 0;
    std::wstring cls;
};
Judged g_judged[N::kMaxPeers];

// CLIENT: the hand's item of the one replay under prop_act's latch, kept from the replay to its commit word.
ue_wrap::CachedObjRef g_heldRef;

// ---- the state ----

// The state is five bytes: the flags byte (bees, full) and the honey as a little-endian int32.
constexpr uint8_t kStateLen = 5;

int32_t HoneyOf(const uint8_t* buf) {
    int32_t v = 0;
    std::memcpy(&v, buf + 1, sizeof(v));
    return v;
}

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    bool bees = false, full = false;
    const int32_t* const h = Honey(prop);
    if (!h || !FlagOf(prop, s_hasBees, bees) || !FlagOf(prop, s_full, full)) return false;
    buf[0] = static_cast<uint8_t>((bees ? kStateBees : 0) | (full ? kStateFull : 0));
    std::memcpy(buf + 1, h, sizeof(int32_t));
    len = kStateLen;
    return true;
}

// CLIENT: the host's state onto this copy: its bees, its `full` as the host holds it (never derived again from the honey, whose
// check clamps) and its honey, then the BP's own repaint (upd). The honey's own check writes, so it is not run.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool /*join: the same either way*/) {
    if (len != kStateLen) return false;
    WriteFlag(prop, s_hasBees, (buf[0] & kStateBees) != 0);
    WriteFlag(prop, s_full, (buf[0] & kStateFull) != 0);
    if (int32_t* const h = Honey(prop)) *h = HoneyOf(buf);
    CallNamed(prop, L"upd");
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    return len == kStateLen && buf[0] <= (kStateBees | kStateFull) && HoneyOf(buf) >= 0 && HoneyOf(buf) <= kHoneyMax;
}

uint64_t Signature(const uint8_t* buf, uint8_t /*len*/) {
    const int32_t honey = HoneyOf(buf);
    return (static_cast<uint64_t>(buf[0]) << 32) | static_cast<uint32_t>(honey - honey % kHoneyStep);
}

// ---- the client's half ----

uint8_t OpOf(const char (&verb)[N::kPropActVerbBytes]) {
    for (size_t i = 1; i < sizeof(verb); ++i)
        if (verb[i] != 0) return 0;
    return static_cast<uint8_t>(verb[0]) == kOpBees || static_cast<uint8_t>(verb[0]) == kOpHoney ? static_cast<uint8_t>(verb[0]) : 0;
}

void* ParamObject(const sg::Call& c, R::ParamOffset& po) {
    const int32_t off = c.locals ? po.Of(c.function) : -1;
    void* p = nullptr;
    if (off >= 0) std::memcpy(&p, c.locals + off, sizeof(p));
    return p;
}

// The use: the host's own player's use of a hive reserved for a client is cancelled for the round trip; a client's bees or honey is
// asked, anything else the game's own (its hint, nothing).
sg::Verdict PreUse(const sg::Call& c) {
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
    if (!player || !coop::players::Registry::Get().IsLocal(player) || !M::ReadHold(player, name, held)) return sg::Verdict::Run;
    bool bees = false, full = false;
    if (!FlagOf(c.object, s_hasBees, bees) || !FlagOf(c.object, s_full, full)) return sg::Verdict::Run;
    uint8_t op = 0;
    if (_wcsicmp(name.c_str(), kBeesHold) == 0 && !bees) op = kOpBees;
    else if (_wcsicmp(name.c_str(), kJarHold) == 0 && bees && full) op = kOpHoney;
    if (op == 0) return sg::Verdict::Run;
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    p.verb[0] = static_cast<char>(op);
    // The hold goes on the one ordered lane ahead of the ask, so the host's record of the hand is the item asked about.  A hold that is not the
    // hand's view actor is asked on its name all the same, never run on this copy.
    if (held && coop::hand_item::IsLocalHandViewActor(held)) coop::hand_item::AnnounceHeldNow(*s, player, held);
    RQ::Ask(p, N::PropActFamily::Hive);
    return sg::Verdict::Cancel;
}

// The honey rolls are the host's alone.
sg::Verdict PreRoll(const sg::Call&) {
    N::Session* const s = RQ::internal::LinkedSession();
    return s && s->role() == N::Role::Client ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// HOST: the body ran, whoever's: the state is told when it moved (a roll's honey in steps of ten).
void PostChanged(const sg::Call& c) {
    N::Session* const s = RQ::internal::LinkedSession();
    if (s && s->role() == N::Role::Host && c.object) coop::prop_act_state::Changed(c.object);
}

std::vector<void*> LiveSwarms() {
    std::vector<void*> out;
    for (void* w : R::FindObjectsByClass(L"waspSwarm_C"))
        if (w && R::IsLive(w) && !R::NameStartsWith(R::NameOf(w), L"Default__")) out.push_back(w);
    return out;
}

// The grant's replay: the copy's own playerUsedOn for this player, its guards forced to the host's judged state under the latch.
bool RunVerb(void* hive, void* local, const PF::Verb& verb) {
    g_heldRef.Reset();
    const uint8_t op = OpOf(verb);
    std::wstring name;
    void* held = nullptr;
    // The hold may have changed in the round trip: only the asked item replays.
    if (!op || !M::ReadHold(local, name, held) || !held || _wcsicmp(name.c_str(), op == kOpBees ? kBeesHold : kJarHold) != 0)
        return false;
    g_heldRef.Set(held);   // read before the call: the body destroys the item
    if (op == kOpBees) {
        WriteFlag(hive, s_hasBees, false);   // the body takes bees only into an empty hive
    } else {
        WriteFlag(hive, s_hasBees, true);    // and gives honey only from a full one with bees
        WriteFlag(hive, s_full, true);
    }
    // The honey's body sends a wasp swarm: the host's commit sends the one every peer mirrors, so the replay's own is undone.
    std::vector<void*> before;
    if (op == kOpHoney) before = LiveSwarms();
    const bool ran = RunUsedOn(hive, local);
    if (!ran) g_heldRef.Reset();
    if (op == kOpHoney)
        for (void* w : LiveSwarms())
            if (std::find(before.begin(), before.end(), w) == before.end() && ue_wrap::engine::DestroyActor(w))
                UE_LOGI("prop_act: the honey's replay sent its own wasp swarm here: undone, the host's is mirrored");
    return ran;
}

// 1 when the game's verb destroyed the held item.
uint8_t CommitWord(void*, const PF::Verb&) {
    const uint8_t word = g_heldRef.Raw() && !g_heldRef.Alive() ? 1 : 0;
    g_heldRef.Reset();
    return word;
}

// ---- the host's half ----

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* hive) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    const uint8_t op = OpOf(req.verb);
    if (!op) return Tally::FitFamilyArg;
    bool bees = false, full = false;
    if (!FlagOf(hive, s_hasBees, bees) || !FlagOf(hive, s_full, full)) return Tally::FitFamilyUnread;
    if (op == kOpBees ? bees : !(bees && full)) return Tally::FitFamilyRule;
    // The hand evidence: the hold the sender announced ahead of this ask, the owed state applied first. The spend is the commit's.
    coop::hand_item::ApplyOwedNow(session, slot);
    const std::wstring cls = coop::hand_item::HeldClass(slot);
    if (cls.empty() || _wcsicmp(coop::hand_item::HeldItem(slot).c_str(), op == kOpBees ? kBeesHold : kJarHold) != 0)
        return Tally::FitFamilyHand;
    g_judged[slot] = Judged{true, op, cls};
    return std::nullopt;
}

// A commit of 1 on a hive the host's own tick changed inside the round trip: the asker's copy is put back to the host's state and
// the term that refused is returned. The asker's spent item stays spent; the host's state is the truth.
std::optional<Tally> FailedApply(uint8_t slot, void* hive, const char* what, Tally term) {
    coop::prop_act_state::SendStateTo(slot, hive);
    UE_LOGI("prop_act: slot %u's %s found its bee box changed -- not applied, the asker's copy is put back", static_cast<unsigned>(slot),
            what);
    return term;
}

// HOST: a honey take angers the hive: a wasp swarm at it for a minute (its `lifespan`), as the game's own take sends one.
void SendSwarm(void* hive) {
    void* const cls = ue_wrap::object_index::ClassByName(L"waspSwarm_C");
    ue_wrap::FVector at{};
    void* const swarm =
        cls && ue_wrap::engine::TryGetActorLocation(hive, at) ? ue_wrap::engine::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    if (!swarm) return;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(swarm), L"lifespan");
    if (off >= 0) *reinterpret_cast<float*>(static_cast<char*>(swarm) + off) = 60.f;
    ue_wrap::engine::FinishDeferredSpawn(swarm, at, ue_wrap::FRotator{});
}

std::optional<Tally> ApplyAtCommit(uint8_t slot, void* hive) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    if (CommitOff()) {
        UE_LOGW("prop_act: prop_act_commit_off -- slot %u's bee box is not written at its commit", static_cast<unsigned>(slot));
        return std::nullopt;
    }
    const char* const what = j.op == kOpBees ? "bees" : "honey";
    bool bees = false, full = false;
    if (!FlagOf(hive, s_hasBees, bees) || !FlagOf(hive, s_full, full)) return FailedApply(slot, hive, what, Tally::FitFamilyUnread);
    if (j.op == kOpBees ? bees : !(bees && full)) return FailedApply(slot, hive, what, Tally::FitFamilyRule);
    if (!coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return FailedApply(slot, hive, what, Tally::FitFamilyHand);
    if (j.op == kOpBees) {
        WriteFlag(hive, s_hasBees, true);
    } else {
        WriteFlag(hive, s_full, false);
        if (int32_t* const h = Honey(hive)) *h = 0;
        if (!SwarmOff()) SendSwarm(hive);
    }
    CallNamed(hive, L"upd");
    UE_LOGI("prop_act: slot %u %s a bee box", static_cast<unsigned>(slot), j.op == kOpBees ? "put bees in" : "took the honey of");
    coop::prop_act_state::Changed(hive);
    return std::nullopt;
}

// The asker's replay ran the body on its copy and the commit was 0: its copy is put back to the host's state.
void Aborted(uint8_t slot, void* hive) {
    if (InRoster(slot) && hive) coop::prop_act_state::SendStateTo(slot, hive);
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
}

// The fields the hive's state owns of its save record, on every peer: its own record level (1) holds hasBees at bools[1][0] and
// honey at ints[1][0] (`full` is not saved). The state kind is the only writer of them.
void Install() {
    using ue_wrap::save_record::RecordGroup;
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(kHive, {{RecordGroup::Bools, 1, 0, 1}, {RecordGroup::Ints, 1, 0, 1}},
                                                          coop::prop_record_claims::KeepScope::EveryPeer);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {{kRowUse, kTagUse, &PreUse, "bees or honey", kDead, &PostChanged},
                                 {kRowRoll, kTagRoll, &PreRoll, "honey roll", kRollDead, &PostChanged}};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Hive),
    .name = "bee box",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kWatches,
    .watchCount = 2,
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &Judge,
    .applyAtCommit = &ApplyAtCommit,
    .aborted = &Aborted,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .stateKind = 2,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
    .install = &Install,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_hive
