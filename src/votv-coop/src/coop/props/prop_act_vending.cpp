// coop/props/prop_act_vending.cpp -- the vending machine (family 17 of prop_act's registry); see coop/props/prop_act_vending.h.
// 0.9.0n prop_vending_C (the soda machine derives from it). playerUsedOn(.., holdObject, holdPropName): a `pmoney_` name adds its
// value to `balance`, the held coin is destroyed, else "Not a coin". actionOptionIndex, while `powered` and not `isWorking`: action 4,
// with `lookAtButtons`, takes one off the stock of `lookAtItem` and its price off the balance at once, then a second later spawns the
// item; else "Not enough balance" or "Out of stock". Action 7 spawns the balance back as coins and takes it off after its delay.
// Both machines hold seven items (sn_chips_0..2 and sn_candy_0..3, or sn_soda_0..6: none past ten characters, so a name fits a
// request's verb) restocked to 20 or fewer each (retarget_amounts_default: a stock is an int16). getData puts the balance at
// ints[2][0], the prices at ints[3], the stock at ints[4] and the items at names[2]: the balance and the stock are the state kind's,
// the prices and items the record's behind its gate. The host's copy runs the verb for a client (HostRun) and tells the result where
// the game writes it: the ubergraph's POST but for its tick entry (every 0.03 s, no change), and loadData.
// NOT money-safe (MONEY-AUTHORITY). A coin is a plain prop_C with no hand record, and a prop in a player's hand is its holder's own
// (coop/props/mirror_gate.h:3-4; the same for a gas can in the hand, coop/player/hand_item.h:129-130): the host cannot know which
// coin a client holds, and judges by the hand lane's last announced item (a `pmoney_` one), which a client can state falsely. What
// it fixes is the honest client: its coin stays in hand until the host's answer and is spent on a grant.

#include "coop/props/prop_act_vending.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <wchar.h>

namespace coop::prop_act_vending {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUsed, "prop_act_vending", L"prop_vending_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowAction, "prop_act_vending", L"prop_vending_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStock, "prop_act_vending", L"prop_vending_C", L"timerCheckStock", Declared);
UE_FACT_FN(kRowGraph, "prop_act_vending", L"prop_vending_C", L"ExecuteUbergraph_prop_vending", Declared);
UE_FACT_FN(kRowLoad, "prop_act_vending", L"prop_vending_C", L"loadData", Declared);

constexpr int kTagUsed = 0x56454E31, kTagAction = 0x56454E32, kTagStock = 0x56454E33, kTagGraph = 0x56454E34,
              kTagLoad = 0x56454E35;   // 'VEN1'..'VEN5'
constexpr int32_t kTickEntry = 12363;     // ReceiveTick's entry into the ubergraph, every 0.03 s: no change is made there
constexpr const wchar_t* kClasses[] = {L"prop_vending_C", nullptr};
using internal::kOpCoin;
using internal::kOpBuy;
using internal::kOpChange;
constexpr uint8_t kActionBuy = 4, kActionChange = 7;        // the game's interaction actions
constexpr size_t kMaxName = N::kPropActVerbBytes - 1;       // an item's name: the verb after its op byte
constexpr size_t kMaxPending = 8;
constexpr uint64_t kPendingMaxAgeMs = 20000;   // twice the base's wait for an answer (prop_act_replay.cpp kReplyWaitMs, 10 s)
constexpr uint8_t kHeadLen = 5;             // the state: the balance (int32), the count of stocks, then each stock (int16)
constexpr int32_t kStockMax = 32767;        // the stock's wire type
// The record's addresses of the fields the state kind owns (prop_vending.cpp getData): the balance is ints[2][0], the stock ints[4][0..n).
// The stock's count n is each class's own, read at the install.
constexpr uint8_t kRecordBalanceOuter = 2, kRecordStockOuter = 4;

constexpr const char* kUsedDead = "a client's coin put in a vending machine runs on its own copy only, unasked, and the balances diverge";
constexpr const char* kActionDead = "a client's buy or change at a vending machine runs on its own copy only, unasked, and the stocks diverge";
constexpr const char* kStockDead = "a client's vending machine restocks itself and diverges from the host's stock";
constexpr const char* kGraphDead = "a vending machine's balance and stock change on the host and no client is told";
constexpr const char* kLoadDead = "a vending machine loaded on the host is told to no client";

Counts g_counts;

// The developer knobs, each read once: the drill's red arms.
bool GrantOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::vending_grant_off);
    return s;
}
bool KeepOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::vending_keep_off);
    return s;
}

N::Session* Linked() { return RQ::internal::LinkedSession(); }
bool IsHost() {
    N::Session* const s = Linked();
    return s && s->role() == N::Role::Host;
}
bool IsClient() {
    N::Session* const s = Linked();
    return s && s->role() == N::Role::Client;
}

// ---- the machine's fields ----

template <typename T>
struct Arr {
    T* data;
    int32_t num, max;
};

// A bool property of the machine: the game's bools are bits of a shared byte, so one is read and written under its mask.
struct BoolAt {
    uint8_t* byte = nullptr;
    uint8_t mask = 0;
    bool Get() const { return byte && (*byte & mask) != 0; }
    void Set(bool v) const {
        if (!byte) return;
        *byte = v ? static_cast<uint8_t>(*byte | mask) : static_cast<uint8_t>(*byte & ~mask);
    }
};

template <typename T>
T* At(void* o, R::InstanceOffset& off) {
    const int32_t k = o ? off.Of(o) : -1;
    return k >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + k) : nullptr;
}

// Each at an offset kept per class (reflection::InstanceOffset / BoolOffset), so no call walks the properties. Null (or an empty
// BoolAt) when `m` has none.
int32_t* Balance(void* m) {
    static R::InstanceOffset s{L"balance"};
    return At<int32_t>(m, s);
}
Arr<int32_t>* Amounts(void* m) {
    static R::InstanceOffset s{L"retarget_amounts"};
    return At<Arr<int32_t>>(m, s);
}
Arr<R::FName>* Items(void* m) {
    static R::InstanceOffset s{L"retarget_items"};
    return At<Arr<R::FName>>(m, s);
}
R::FName* LookAtItem(void* m) {
    static R::InstanceOffset s{L"lookAtItem"};
    return At<R::FName>(m, s);
}
BoolAt LookAtButtons(void* m) {
    static R::BoolOffset s{L"lookAtButtons"};
    int32_t off = -1;
    uint8_t mask = 0;
    if (!m || !s.Of(m, off, mask) || off < 0 || !mask) return {};
    return {static_cast<uint8_t*>(m) + off, mask};
}

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(obj);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* Body(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

// The place in the machine's items of the one named `name` (compared as text, so no name is made from the client's word), or -1;
// `item` gets the machine's own FName of it. The game's Array_Find would read retarget_amounts[-1] for an item not in the list.
int32_t ItemByName(void* m, const std::wstring& name, R::FName& item) {
    const Arr<R::FName>* const a = Items(m);
    if (!a || !a->data) return -1;
    for (int32_t i = 0; i < a->num && i < kMaxItems; ++i) {
        if (_wcsicmp(R::ToString(a->data[i]).c_str(), name.c_str()) != 0) continue;
        item = a->data[i];
        return i;
    }
    return -1;
}

// The item a verb names: its text after the op byte, printable, NUL-padded to the end.
bool NameOf(const char (&verb)[N::kPropActVerbBytes], std::wstring& out) {
    out.clear();
    size_t i = 1;
    for (; i < sizeof(verb) && verb[i] != 0; ++i) {
        const unsigned char ch = static_cast<unsigned char>(verb[i]);
        if (ch < 0x20 || ch > 0x7E) return false;
        out.push_back(static_cast<wchar_t>(ch));
    }
    for (size_t k = i; k < sizeof(verb); ++k)
        if (verb[k] != 0) return false;
    return !out.empty();
}

bool ZeroFrom(const char (&verb)[N::kPropActVerbBytes], size_t from) {
    for (size_t i = from; i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    return true;
}

// ---- the state: the balance and the stock ----

void PutI16(uint8_t* p, int32_t v) {
    const uint16_t u = static_cast<uint16_t>(v);
    p[0] = static_cast<uint8_t>(u & 0xFF);
    p[1] = static_cast<uint8_t>(u >> 8);
}
int32_t GetI16(const uint8_t* p) { return static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8))); }

bool g_unreadSaid = false, g_overSaid = false;

bool ReadState(void* m, uint8_t* buf, uint8_t& len) {
    const int32_t* const b = Balance(m);
    const Arr<int32_t>* const a = Amounts(m);
    if (!b || !a || a->num < 0 || (a->num && !a->data)) return false;
    if (a->num > kMaxItems) {   // more items than the state carries: the machine is not told, and the line says so
        if (!g_overSaid) {
            g_overSaid = true;
            UE_LOGW("prop_act_vending: a machine holds %d items, the state carries at most %d -- its state is not told (said once)", a->num,
                    static_cast<int>(kMaxItems));
        }
        return false;
    }
    std::memcpy(buf, b, sizeof(int32_t));
    buf[4] = static_cast<uint8_t>(a->num);
    for (int32_t i = 0; i < a->num; ++i) {
        if (a->data[i] < 0 || a->data[i] > kStockMax) {   // a stock the wire cannot carry: the machine is not told, and the line says so
            if (!g_unreadSaid) {
                g_unreadSaid = true;
                UE_LOGW("prop_act_vending: a machine's stock %d at item %d is outside 0..%d -- its state is not told (said once)",
                        a->data[i], i, kStockMax);
            }
            return false;
        }
        PutI16(buf + kHeadLen + 2 * i, a->data[i]);
    }
    len = static_cast<uint8_t>(kHeadLen + 2 * a->num);
    return true;
}

bool ValidState(const uint8_t* buf, uint8_t len) {
    if (len < kHeadLen || buf[4] > kMaxItems || len != kHeadLen + 2 * buf[4]) return false;
    int32_t balance = 0;
    std::memcpy(&balance, buf, sizeof(balance));
    if (balance < 0) return false;
    for (uint8_t i = 0; i < buf[4]; ++i)
        if (GetI16(buf + kHeadLen + 2 * i) < 0) return false;
    return true;
}

uint32_t g_mismatchSaid = 0;

// CLIENT: the host's balance and stock on this copy, its item boxes redrawn. False while the copy's own stock is not the host's
// size (the state is held and written again at the bind or after the copy's own loadData): the copy is not written in part.
bool WriteState(void* m, const uint8_t* buf, uint8_t len, bool /*join: the same either way, no transition is played*/) {
    if (!ValidState(buf, len)) return false;
    int32_t* const b = Balance(m);
    Arr<int32_t>* const a = Amounts(m);
    if (!b || !a) return false;
    const uint8_t count = buf[4];
    if (!a->data || a->num != count) {
        if (++g_mismatchSaid <= 3)
            UE_LOGW("prop_act_vending: CLIENT eid %u's copy has %d stock entries (%d allocated), the host's state %d -- held", EidOf(m),
                    a->num, a->max, static_cast<int>(count));
        return false;
    }
    int32_t balance = 0;
    std::memcpy(&balance, buf, sizeof(balance));
    *b = balance;
    for (int32_t i = 0; i < a->num; ++i) a->data[i] = GetI16(buf + kHeadLen + 2 * i);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"genNameBoxes"));
    if (f.valid()) ue_wrap::Call(m, f);
    ++g_counts.applied;
    g_counts.lastBalance = balance;
    if (g_counts.applied <= 6)
        UE_LOGI("prop_act_vending: CLIENT vending machine eid %u: the host's balance %d and stock taken", EidOf(m), balance);
    return true;
}

// ---- the host: where the game changes the balance and the stock ----

sg::EntryReader g_entry;

// The ubergraph ended, whoever entered it (a coin, a buy, the change's delayed end, the restock, a dissolve): the tick entry first,
// one int compare. A nested entry (the restock's dissolve, 12862, inside the tick) reaches Changed too, where an unchanged machine
// is deduped against what the clients were told.
void PostGraph(const sg::Call& c) {
    if (!IsHost() || g_entry.Of(c) == kTickEntry || !c.object) return;
    coop::prop_act_state::Changed(c.object);
}

struct LoadRun {
    uint32_t runs = 0;
    int32_t lastBalance = -1;
};
std::unordered_map<void*, LoadRun> g_loads;   // CLIENT: each machine copy's own loadData runs, by actor
uint32_t g_loadsSaid = 0;

// The host tells a loaded machine; a client says what its own loadData restored, apart from any state the host sends, so a copy's
// numbers can be told from the save's and from the host's word.
void PostLoad(const sg::Call& c) {
    if (!c.object) return;
    if (IsHost()) return coop::prop_act_state::Changed(c.object);
    if (!IsClient()) return;
    if (const int32_t* const b = Balance(c.object)) {
        LoadRun& r = g_loads[c.object];   // by machine: two machines' runs are never one count
        ++r.runs;
        r.lastBalance = *b;
        if (++g_loadsSaid <= 6)
            UE_LOGI("prop_act_vending: CLIENT a vending machine's own loadData restored balance %d (this machine's run %u, eid %u)", *b, r.runs,
                    EidOf(c.object));
    }
    // A state held because the copy's stock list was not yet the host's size is written after the copy's own loadData, as the
    // switch's beacon is after its `open` (prop_act_switch.cpp PostBeacon).
    coop::prop_act_state::Retry(c.object);
}

bool RunAction(void* m, void* body, uint8_t action) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"actionOptionIndex"));
    return f.valid() && f.Set<void*>(L"player", body) && f.Set<uint8_t>(L"action", action) && ue_wrap::Call(m, f);
}

// The coin ran on the host's machine as the asker's use, under the name the hand lane holds (read here, never the request's word);
// the answer is a grant only when the balance rose. The machine's own verb says whether the coin was one it knows.
bool RunCoin(uint8_t slot, void* m, void* body) {
    const std::wstring held = coop::hand_item::HeldItem(slot);
    if (_wcsnicmp(held.c_str(), L"pmoney_", 7) != 0) return false;
    const int32_t* const b = Balance(m);
    const int32_t before = b ? *b : 0;
    bool ran = false;
    {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"playerUsedOn"));
        ran = f.valid() && f.Set<void*>(L"player", body) &&
              f.Set<R::FName>(L"holdPropName", ue_wrap::fname_utils::StringToFName(held)) && ue_wrap::Call(m, f);
    }
    const int32_t* const now = Balance(m);
    const int32_t after = now ? *now : before;
    if (after <= before) {
        ++g_counts.noRise;
        ++g_counts.refused;
        UE_LOGW("prop_act_vending: HOST slot %u's coin '%ls' at eid %u refused (%s)", static_cast<unsigned>(slot), held.c_str(), EidOf(m),
                ran ? "the machine's own verb gave no balance for the coin" : "the machine's verb did not run");
        return false;
    }
    ++g_counts.granted;
    if (GrantOff()) {
        ++g_counts.grantsWithheld;
        UE_LOGI("prop_act_vending: HOST grant withheld: slot %u's coin '%ls' raised eid %u's balance to %d", static_cast<unsigned>(slot),
                held.c_str(), EidOf(m), after);
        return false;
    }
    UE_LOGI("prop_act_vending: HOST slot %u's coin '%ls' put balance %d in eid %u -- granted", static_cast<unsigned>(slot), held.c_str(),
            after, EidOf(m));
    return true;
}

std::optional<Tally> Refuse(const char* why, uint8_t slot, uint8_t op, Tally term) {
    ++g_counts.refused;
    if (g_counts.refused <= 6)
        UE_LOGW("prop_act_vending: HOST slot %u's vending ask %u refused (%s)", static_cast<unsigned>(slot), static_cast<unsigned>(op), why);
    return term;
}

// The sender's reach, the machine and the feedback seams are prop_act's. This is the machine's own conditions: the verb's shape, a
// coin by the hand lane's own record of the sender's hand, a buy's item in the machine's list.
std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* m) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (!internal::VerbFits(req.verb)) return Refuse("the verb is none a machine takes", slot, op, Tally::FitFamilyArg);
    if (!Balance(m) || !Amounts(m)) return Tally::FitFamilyUnread;
    if (op == kOpCoin) {
        coop::hand_item::ApplyOwedNow(session, slot);
        if (_wcsnicmp(coop::hand_item::HeldItem(slot).c_str(), L"pmoney_", 7) != 0)
            return Refuse("the hand holds no coin", slot, op, Tally::FitFamilyHand);
        return std::nullopt;
    }
    if (op == kOpBuy) {
        std::wstring name;
        R::FName item{};
        if (!NameOf(req.verb, name) || ItemByName(m, name, item) < 0) return Refuse("no such item here", slot, op, Tally::FitFamilyRule);
    }
    return std::nullopt;
}

// The verb on the host's copy, as the asker's use would have run it, inside the scope prop_act opens for the asker's hints and
// sounds; its end is watched (PostGraph), which tells every peer. A coin is a grant only when the balance rose.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* m) {
    void* const body = Body(slot);
    if (!body) return false;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == kOpCoin) return RunCoin(slot, m, body);
    if (op == kOpBuy) {
        std::wstring name;
        R::FName item{};
        if (!NameOf(req.verb, name) || ItemByName(m, name, item) < 0) return false;
        LookAtButtons(m).Set(true);
        if (R::FName* const it = LookAtItem(m)) *it = item;
    } else if (op != kOpChange) {
        return false;
    }
    const bool ran = RunAction(m, body, op == kOpBuy ? kActionBuy : kActionChange);
    if (ran && ++g_counts.ran <= 6)
        UE_LOGI("prop_act_vending: HOST ran slot %u's vending ask %u at eid %u", static_cast<unsigned>(slot), static_cast<unsigned>(op),
                EidOf(m));
    return ran;
}

// ---- the client: the coin kept until the host answers ----

// The coins asked and not answered yet. The answer finds its coin by the nonce the ask carried (bytes 1..4 of its verb), so a late
// answer of a request whose wait ran out, or an answer for a coin of a world left behind, never ends another coin.
struct PendingCoin {
    uint32_t nonce;
    uint32_t eid;
    ue_wrap::CachedObjRef coin;
    uint64_t atMs;   // when it was asked
};
std::vector<PendingCoin> g_pending;
uint32_t g_nextNonce = 0;
bool g_pendingFullSaid = false, g_pendingAgedSaid = false, g_nameSaid = false;

uint32_t NonceOf(const PF::Verb& verb) {
    uint32_t n = 0;
    std::memcpy(&n, verb + 1, sizeof(n));
    return n;
}

// A grant that finds no coin to spend is counted and said: the host took a coin this peer cannot show it spent.
void NoteGrantWithoutCoin(uint32_t eid, const char* why) {
    if (++g_counts.grantsNoCoin <= 6) UE_LOGW("prop_act_vending: CLIENT the host's grant for eid %u finds no coin to spend (%s)", eid, why);
}

// The ask for `op` at the shared machine `eid`, the item's name or the coin's nonce in the verb after the op byte. False when it was not
// sent (the table of asks is full, or the transport refused it): the use is cancelled all the same, never run on this copy alone.
bool AskVerb(void* machine, EL::ElementId eid, uint8_t op, const std::wstring& name, uint32_t nonce) {
    RQ::Pending p;
    p.eid = static_cast<uint32_t>(eid);
    p.row = RQ::kFamily;
    p.target.Set(machine);
    internal::MakeVerb(op, name, nonce, p.verb);
    if (!RQ::Ask(p, N::PropActFamily::Vending)) return false;
    if (++g_counts.asked <= 6)
        UE_LOGI("prop_act_vending: CLIENT %s%ls at vending machine eid %u -- asked of the host",
                op == kOpCoin ? "a coin " : op == kOpBuy ? "a buy of " : "change", name.c_str(), p.eid);
    return true;
}

// A coin put in is asked of the host and stays in hand until it answers. The same coin asked twice while the first ask is open is one
// ask.
sg::Verdict PreUsed(const sg::Call& c) {
    if (!IsClient() || !c.object || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset sName{L"holdPropName"}, sObject{L"holdObject"};
    const int32_t on = sName.Of(c.function);
    const int32_t oo = sObject.Of(c.function);
    if (on < 0 || oo < 0) return sg::Verdict::Run;
    const std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + on));
    if (name.rfind(L"pmoney_", 0) != 0) return sg::Verdict::Run;   // the game's "Not a coin", here
    void* const coin = *reinterpret_cast<void* const*>(c.locals + oo);
    if (!coin || !R::IsLive(coin)) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    const uint64_t now = N::NowMs();
    for (size_t i = 0; i < g_pending.size();) {   // a coin that is gone can no longer be spent or kept, and one unanswered past the age is freed
        const bool aged = now - g_pending[i].atMs > kPendingMaxAgeMs;
        if (aged && !g_pendingAgedSaid) {
            g_pendingAgedSaid = true;
            UE_LOGW("prop_act_vending: CLIENT a coin asked of the host %llu ms ago is unanswered -- it is freed to be used again, and a late answer "
                    "finds no coin (said once)", static_cast<unsigned long long>(now - g_pending[i].atMs));
        }
        if (aged || !g_pending[i].coin.Alive()) g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    for (const PendingCoin& p : g_pending)
        if (p.coin.Get() == coin) return sg::Verdict::Cancel;
    if (g_pending.size() >= kMaxPending) {
        if (!g_pendingFullSaid) {
            g_pendingFullSaid = true;
            UE_LOGW("prop_act_vending: CLIENT %zu coins are asked and unanswered -- a coin past them stays in hand (said once)", kMaxPending);
        }
        return sg::Verdict::Cancel;
    }
    if (++g_nextNonce == 0) ++g_nextNonce;
    if (!AskVerb(c.object, eid, kOpCoin, name, g_nextNonce)) return sg::Verdict::Cancel;
    g_pending.push_back(PendingCoin{g_nextNonce, static_cast<uint32_t>(eid), {}, now});
    g_pending.back().coin.Set(coin);
    if (KeepOff()) E::DestroyActor(coin);   // red: the coin goes at the ask, as before the grant
    return sg::Verdict::Cancel;
}

// A buy or change is always asked of the host, which judges it and shows the asker the game's own hint.
sg::Verdict PreAction(const sg::Call& c) {
    if (!IsClient() || !c.object || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset sAction{L"action"};
    const int32_t oa = sAction.Of(c.function);
    if (oa < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[oa];
    if (action != kActionBuy && action != kActionChange) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;   // a copy the host does not own is the game's
    if (action == kActionChange) {
        AskVerb(c.object, eid, kOpChange, L"", 0);
        return sg::Verdict::Cancel;
    }
    const R::FName* const item = LookAtItem(c.object);
    if (!LookAtButtons(c.object).Get() || !item || item->ComparisonIndex == 0) return sg::Verdict::Run;   // the game returns silently
    const std::wstring name = R::ToString(*item);
    bool fits = !name.empty() && name.size() <= kMaxName;
    for (const wchar_t ch : name) fits = fits && ch >= 0x20 && ch <= 0x7E;
    if (!fits) {
        if (!g_nameSaid) {
            g_nameSaid = true;
            UE_LOGW("prop_act_vending: CLIENT the item '%ls' has no name a request carries (1..%zu printable characters) -- its buy is "
                    "cancelled (said once)", name.c_str(), kMaxName);
        }
        return sg::Verdict::Cancel;
    }
    AskVerb(c.object, eid, kOpBuy, name, 0);
    return sg::Verdict::Cancel;
}

// The restock is the host's.
sg::Verdict PreStock(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    ++g_counts.stocksRefused;
    return sg::Verdict::Cancel;
}

// CLIENT: the host's answer to an ask of ours. A coin's grant destroys the asked coin wherever it is now, in hand or dropped; a
// refusal leaves it. The state of the verb came ahead of this answer on the same lane, so the copy's balance read here is the host's.
void OnReply(uint32_t eid, const PF::Verb& verb, bool granted) {
    ++g_counts.answered;
    g_counts.lastGranted = granted;
    if (!granted) ++g_counts.refusalsHeard;
    if (static_cast<uint8_t>(verb[0]) != kOpCoin) return;
    const uint32_t nonce = NonceOf(verb);
    void* coin = nullptr;
    bool found = false;
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->nonce != nonce || it->eid != eid) continue;
        coin = it->coin.Get();
        found = true;
        g_pending.erase(it);
        break;
    }
    if (!granted) {
        UE_LOGI("prop_act_vending: CLIENT the host refused the coin at eid %u -- it stays in hand", eid);
        return;
    }
    if (!found) {
        NoteGrantWithoutCoin(eid, "no coin of this peer is asked at it");
    } else if (coin) {
        E::DestroyActor(coin);
        ++g_counts.coinsSpent;
    } else {
        NoteGrantWithoutCoin(eid, "its asked coin is gone");
    }
    ++g_counts.grantsApplied;
    void* const m = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    const int32_t* const b = m ? Balance(m) : nullptr;
    g_counts.lastGrantBalance = b ? *b : -1;
}

// The items a class's default object holds, which is the length of the stock list its record carries (ints[4]); -1 when the class is
// not loaded or its list does not read.
int StockCountOf(const wchar_t* cls) {
    void* const cdo = R::FindClassDefaultObject(cls);
    const Arr<int32_t>* const a = cdo ? Amounts(cdo) : nullptr;
    return a && a->data && a->num > 0 && a->num <= kMaxItems ? a->num : -1;
}

// The prices and items stay the record's behind the gate. The balance and the stock are the state kind's alone: their only carrier
// is the state, so no record writes them anywhere but at the machine that owns them. The stock's count is each class's own, read from
// its default object, so a class is declared the first moment it reads: at the install when it is loaded, else when the object
// index lists it (Tick). A claim is made once per class per process; a class not yet read is said once, loudly, at the install, and
// a descendant is covered by its parent's claim meanwhile.
constexpr const wchar_t* kMachines[] = {L"prop_vending_C", L"prop_vending_soda_C"};
constexpr size_t kMachineCount = sizeof(kMachines) / sizeof(kMachines[0]);
bool g_declared[kMachineCount] = {};
bool g_installed = false;

bool DeclareMachine(size_t i, bool late) {
    using ue_wrap::save_record::RecordGroup;
    const int n = StockCountOf(kMachines[i]);
    if (n < 0) return false;
    g_declared[i] = true;
    UE_LOGI("prop_act_vending: %ls holds %d items%s: the record's balance ints[%u][0] and stock ints[%u][0..%d) are the state kind's",
            kMachines[i], n, late ? " (declared as its class was listed)" : "", static_cast<unsigned>(kRecordBalanceOuter),
            static_cast<unsigned>(kRecordStockOuter), n);
    coop::prop_record_claims::DeclareFieldsOwnedElsewhere(
        kMachines[i], {{RecordGroup::Ints, kRecordBalanceOuter, 0, 1}, {RecordGroup::Ints, kRecordStockOuter, 0, static_cast<uint8_t>(n)}},
        coop::prop_record_claims::KeepScope::EveryPeer);
    return true;
}

void Install() {
    g_installed = true;
    for (size_t i = 0; i < kMachineCount; ++i) {
        if (g_declared[i] || DeclareMachine(i, false)) continue;
        UE_LOGE("prop_act_vending: %ls's default stock list does not read (class not loaded, or empty) -- its balance and stock are not "
                "declared the state kind's until its class is listed: the record carries them as well", kMachines[i]);
    }
    detail::RegisterRecordGate();
}

// The session ended: this session's counts, its pending coins and its once-said lines go.
void OnDisconnect() {
    if (g_counts.asked || g_counts.ran || g_counts.refused || g_counts.applied)
        UE_LOGI("prop_act_vending: session end -- asks %u, run for clients %u, refused %u, applied %u, coins spent %u, restocks refused %u",
                g_counts.asked, g_counts.ran, g_counts.refused, g_counts.applied, g_counts.coinsSpent, g_counts.stocksRefused);
    g_counts = Counts{};
    g_pending.clear();
    g_loads.clear();
    g_loadsSaid = 0;
    g_mismatchSaid = 0;
    g_nextNonce = 0;
    g_unreadSaid = g_overSaid = g_pendingFullSaid = g_pendingAgedSaid = g_nameSaid = false;
    detail::ForgetRecordGate();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowUsed, kTagUsed, &PreUsed, "coin", kUsedDead, nullptr},
    {kRowAction, kTagAction, &PreAction, "buy and change", kActionDead, nullptr},
    {kRowStock, kTagStock, &PreStock, "stock timer", kStockDead, nullptr},
    {kRowGraph, kTagGraph, nullptr, "ubergraph", kGraphDead, &PostGraph},
    {kRowLoad, kTagLoad, nullptr, "load", kLoadDead, &PostLoad},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Vending),
    .name = "vending machine",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .applyHostRun = &ApplyHostRun,
    .onReply = &OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &ReadState,
    .write = &WriteState,
    .valid = &ValidState,
    .install = &Install,
};
const PF::Registrar kRegister(kFamily);

}  // namespace

namespace internal {

void MakeVerb(uint8_t op, const std::wstring& name, uint32_t nonce, char (&verb)[N::kPropActVerbBytes]) {
    std::memset(verb, 0, sizeof(verb));
    verb[0] = static_cast<char>(op);
    if (op == kOpCoin) std::memcpy(verb + 1, &nonce, sizeof(nonce));   // a coin's name is the host's to read, never the ask's
    else if (op == kOpBuy)
        for (size_t i = 0; i < name.size() && i < kMaxName; ++i) verb[1 + i] = static_cast<char>(name[i]);
}

bool VerbFits(const char (&verb)[N::kPropActVerbBytes]) {
    std::wstring name;
    switch (static_cast<uint8_t>(verb[0])) {
    case kOpCoin:   return ZeroFrom(verb, 5);      // the nonce in bytes 1..4 is the asker's own
    case kOpBuy:    return NameOf(verb, name);
    case kOpChange: return ZeroFrom(verb, 1);
    default:        return false;
    }
}

}  // namespace internal

// As the base asks again for a class that had not loaded (prop_act_families.cpp RefreshStateClasses): a second apart, by the object
// index's own answer for the name, which is null until the class lists. A class that lists and whose list does not read yet is asked
// again the next second.
void Tick() {
    static uint64_t s_retryAt = 0;
    if (!g_installed) return;
    bool pending = false;
    for (size_t i = 0; i < kMachineCount; ++i) pending = pending || !g_declared[i];
    const uint64_t now = N::NowMs();
    if (!pending || now < s_retryAt) return;
    s_retryAt = now + 1000;
    for (size_t i = 0; i < kMachineCount; ++i)
        if (!g_declared[i] && ue_wrap::object_index::ClassByName(kMachines[i])) DeclareMachine(i, true);
}

Counts Read() { return g_counts; }

bool LoadOf(void* machine, uint32_t& runs, int32_t& lastBalance) {
    const auto it = g_loads.find(machine);
    if (it == g_loads.end()) return false;
    runs = it->second.runs;
    lastBalance = it->second.lastBalance;
    return true;
}

namespace dev {

bool PublishNow(void* machine) {
    if (!machine || !IsHost()) return false;
    coop::prop_act_state::Changed(machine);
    return true;
}

}  // namespace dev

namespace detail {
Counts& Mutable() { return g_counts; }
}  // namespace detail

}  // namespace coop::prop_act_vending
