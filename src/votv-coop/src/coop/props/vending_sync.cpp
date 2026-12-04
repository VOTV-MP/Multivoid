// coop/props/vending_sync.cpp -- see coop/props/vending_sync.h. The host's half and the install; the client's is
// vending_sync_client.cpp.
//
// 0.9.0n prop_vending_C. playerUsedOn(.., holdObject, holdPropName): a `pmoney_` name adds its value to `balance`, the held
// coin is destroyed, else "Not a coin". actionOptionIndex, while `powered` and not `isWorking`: action 4, with
// `lookAtButtons`, takes one off the stock of `lookAtItem` and its price off the balance at once, then a second later
// spawns the item; else "Not enough balance" or "Out of stock". Action 7 spawns the balance back as coins and takes it
// off after its delay. timerCheckStock restocks an empty machine. The host reads the balance and stock where the game writes
// them (the ubergraph, loadData); a joiner's machine state comes with its record (the prop record lane), not from this lane.
//
// TRUST LEVEL OF THE COIN. A coin is a plain prop_C with no hand record, and a prop in a player's hand is its holder's own
// (coop/props/mirror_gate.h:3-4; the same rule for a gas can in the hand, coop/player/hand_item.h:129-130): the host
// cannot know which coin a client holds. It judges by the hand lane's last announced item (a `pmoney_` one), which a
// client can state falsely, so this judge is NOT money-safe. What it fixes is the honest client: its coin stays in hand
// until the host's answer and is spent on a grant.

#include "coop/props/vending_sync.h"

#include "vending_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::vending_sync {

namespace detail {
coop::net::Session* g_session = nullptr;
Counts g_counts;
}  // namespace detail

using namespace detail;

namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowUsed, "vending_sync", L"prop_vending_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowAction, "vending_sync", L"prop_vending_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStock, "vending_sync", L"prop_vending_C", L"timerCheckStock", Declared);
UE_FACT_FN(kRowGraph, "vending_sync", L"prop_vending_C", L"ExecuteUbergraph_prop_vending", Declared);
UE_FACT_FN(kRowLoad, "vending_sync", L"prop_vending_C", L"loadData", Declared);
constexpr int32_t kTickEntry = 12363;     // ReceiveTick's entry into the ubergraph, every 0.03 s: skipped first
constexpr const wchar_t* kClasses[] = {L"prop_vending_C", L"prop_vending_soda_C"};
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 300;

bool Flag(const coop::config_registry::FlagRow& row) { return coop::config::ResolveFlag(row); }
bool GrantOff() { static const bool s = Flag(coop::config_registry::rows::vending_grant_off); return s; }
bool BuyStateOff() { static const bool s = Flag(coop::config_registry::rows::vending_buystate_off); return s; }

bool g_watched = false, g_settled = false;
sg::EntryReader g_entry;
uint64_t g_lastAt[N::kMaxPeers] = {};
struct LoadRun {
    uint32_t runs = 0;
    int32_t lastBalance = -1;
};
struct Told {
    int32_t balance = 0;
    std::vector<int32_t> amounts;
};
std::unordered_map<uint32_t, Told> g_told;   // machine eid -> what the clients were last told
std::unordered_map<void*, LoadRun> g_loads;   // CLIENT: each machine copy's own loadData runs, by actor
uint32_t g_loadsSaid = 0;

void* Body(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

// A machine's balance and stock, named to every client when they differ from what they were last told.
void NoteChange(void* m) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(m);
    int32_t balance = 0;
    std::vector<int32_t> amounts;
    if (eid == EL::kInvalidId || !ReadAmounts(m, balance, amounts)) return;
    const uint32_t id = static_cast<uint32_t>(eid);
    auto it = g_told.find(id);
    if (it != g_told.end() && it->second.balance == balance && it->second.amounts == amounts) return;
    if (BuyStateOff()) {
        Told& t = g_told[id];
        t.balance = balance;
        t.amounts = amounts;
        ++g_counts.statesWithheld;
        return;
    }
    // What the clients were told is written only once the send took: a refused send leaves the change owed to the next entry.
    const N::VendingStatePayload p = StateOf(id, balance, amounts, 0);
    if (!g_session->SendReliable(N::ReliableKind::VendingState, &p, sizeof(p))) return;
    Told& t = g_told[id];
    t.balance = balance;
    t.amounts = amounts;
    if (++g_counts.statesSent <= 6)
        UE_LOGI("vending_sync: HOST vending machine eid %u: balance %d, %zu items -- named to every client", id, balance,
                amounts.size());
}

// The tick entry first, one int compare. Any other entry of the ubergraph may have changed the balance or the stock, and a
// nested entry (the restock's dissolve, 12862, inside the tick) reaches NoteChange too, where an unchanged machine is
// deduped against what the clients were told.
void OnGraphPost(const sg::Call& c) {
    if (c.tag != kTagGraph || g_entry.Of(c) == kTickEntry || !IsHost() || !IsVending(c.object)) return;
    NoteChange(c.object);
}

// The host names a loaded machine; a client says what its own loadData restored, apart from any state the host sends, so a copy's
// numbers can be told from the save's and from the host's word.
void OnLoadPost(const sg::Call& c) {
    if (c.tag != kTagLoad || !IsVending(c.object)) return;
    if (IsHost()) return NoteChange(c.object);
    const int32_t* const b = IsClient() ? Balance(c.object) : nullptr;
    if (!b) return;
    LoadRun& r = g_loads[c.object];   // by machine: two machines' runs are never one count
    ++r.runs;
    r.lastBalance = *b;
    if (++g_loadsSaid <= 6)
        UE_LOGI("vending_sync: CLIENT a vending machine's own loadData restored balance %d (this machine's run %u, eid %u)", *b,
                r.runs, static_cast<unsigned>(EL::Registry::Get().EidForActor(c.object)));
}

// The answer to a coin that stays in its asker's hand.
void SendRefused(int slot, uint32_t eid) {
    N::VendingStatePayload p{};
    p.eid = eid;
    p.granted = N::kVendingRefused;
    g_session->SendReliableToSlot(slot, N::ReliableKind::VendingState, &p, sizeof(p));
}

void Refuse(int slot, const N::VendingAskPayload& p, const char* why) {
    ++g_counts.refused;
    if (g_counts.refused <= 6) UE_LOGW("vending_sync: HOST slot %d's vending ask %u at eid %u refused (%s)", slot, p.op, p.eid, why);
    if (p.op == kOpCoin) SendRefused(slot, p.eid);
    RF::Deny(*g_session, static_cast<uint8_t>(slot));
}

// The coin ran on the host's machine as the asker's use, under the name the hand lane holds (the one name made here, after every
// judge); the asker's coin is spent only when the balance rose.
void RunCoin(int slot, const N::VendingAskPayload& p, void* m, void* body, const std::wstring& held) {
    const int32_t* const b = Balance(m);
    const int32_t before = b ? *b : 0;
    bool ran = false;
    {
        RF::Scope feedback(static_cast<uint8_t>(slot), 0);
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"playerUsedOn"));
        ran = f.valid() && f.Set<void*>(L"player", body) &&
              f.Set<R::FName>(L"holdPropName", ue_wrap::fname_utils::StringToFName(held)) && ue_wrap::Call(m, f);
    }
    // The rise is judged by the balance alone: the machine's own verb says whether the coin was one it knows.
    const int32_t* const now = Balance(m);
    const int32_t after = now ? *now : before;
    if (after <= before) {
        ++g_counts.noRise;
        Refuse(slot, p, ran ? "the machine's own verb gave no balance for the coin" : "the machine's verb did not run");
        return;
    }
    int32_t unused = 0;
    std::vector<int32_t> amounts;
    ReadAmounts(m, unused, amounts);
    ++g_counts.granted;
    if (GrantOff()) {
        ++g_counts.grantsWithheld;
        UE_LOGI("vending_sync: HOST grant withheld: slot %d's coin '%ls' raised eid %u's balance to %d", slot, held.c_str(), p.eid,
                after);
        return;
    }
    const N::VendingStatePayload grant = StateOf(p.eid, after, amounts, N::kVendingGranted);
    g_session->SendReliableToSlot(slot, N::ReliableKind::VendingState, &grant, sizeof(grant));
    UE_LOGI("vending_sync: HOST slot %d's coin '%ls' put balance %d in eid %u -- granted", slot, held.c_str(), after, p.eid);
}

void RunAction(int slot, const N::VendingAskPayload& p, void* m, void* body, const R::FName& item) {
    RF::Scope feedback(static_cast<uint8_t>(slot), 0);
    if (p.op == kOpBuy) {
        LookAtButtons(m).Set(true);
        if (R::FName* const it = LookAtItem(m)) *it = item;
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"actionOptionIndex"));
    const bool ran = f.valid() && f.Set<void*>(L"player", body) &&
                     f.Set<uint8_t>(L"action", p.op == kOpBuy ? kActionBuy : kActionChange) && ue_wrap::Call(m, f);
    ++g_counts.taken;
    if (g_counts.taken <= 6) UE_LOGI("vending_sync: HOST ran slot %d's vending ask %u at eid %u (ran=%d)", slot, p.op, p.eid, ran ? 1 : 0);
}

}  // namespace

namespace detail {

bool IsHost() { return g_session && g_session->running() && g_session->role() == coop::net::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == coop::net::Role::Client; }

bool IsVending(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    for (const wchar_t* c : kClasses)
        if (R::NameEquals(R::NameOf(R::ClassOf(obj)), c)) return true;
    return false;
}

namespace {
template <typename T>
T* At(void* o, R::InstanceOffset& off) {
    const int32_t k = o ? off.Of(o) : -1;
    return k >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + k) : nullptr;
}
}  // namespace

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

bool ReadAmounts(void* m, int32_t& balance, std::vector<int32_t>& amounts) {
    const int32_t* const b = Balance(m);
    const Arr<int32_t>* const a = Amounts(m);
    if (!b || !a || a->num < 0 || a->num > N::kVendingMaxItems || (a->num && !a->data)) return false;
    balance = *b;
    amounts.assign(a->data, a->data + a->num);
    return true;
}

// The game's Array_Find would read retarget_amounts[-1] for an item not in the list, so the host asks first. The names are
// compared as text: a name the client sends is never made into an FName.
int32_t ItemByName(void* m, const std::wstring& name, R::FName& item) {
    const Arr<R::FName>* const a = Items(m);
    if (!a || !a->data) return -1;
    for (int32_t i = 0; i < a->num && i < N::kVendingMaxItems; ++i) {
        if (_wcsicmp(R::ToString(a->data[i]).c_str(), name.c_str()) != 0) continue;
        item = a->data[i];
        return i;
    }
    return -1;
}

N::VendingStatePayload StateOf(uint32_t eid, int32_t balance, const std::vector<int32_t>& amounts, uint8_t granted) {
    N::VendingStatePayload p{};
    p.eid = eid;
    p.balance = balance;
    p.count = static_cast<uint8_t>(amounts.size());
    p.granted = granted;
    for (size_t i = 0; i < amounts.size(); ++i) p.amounts[i] = amounts[i];
    return p;
}

}  // namespace detail

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowUsed, kTagUsed, &OnUsedPre, nullptr) || !sg::WatchName(kRowAction, kTagAction, &OnActionPre, nullptr) ||
        !sg::WatchName(kRowStock, kTagStock, &OnStockPre, nullptr) || !sg::WatchName(kRowGraph, kTagGraph, nullptr, &OnGraphPost) ||
        !sg::WatchName(kRowLoad, kTagLoad, nullptr, &OnLoadPost))
        UE_LOGE("vending_sync: a watch on the vending machine's use, action, stock timer, ubergraph or load was refused");
    RegisterRecordGate();
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowUsed, kTagUsed) || !sg::NameWatchSettled(kRowAction, kTagAction) ||
        !sg::NameWatchSettled(kRowStock, kTagStock) || !sg::NameWatchSettled(kRowGraph, kTagGraph) ||
        !sg::NameWatchSettled(kRowLoad, kTagLoad))
        return;
    g_settled = true;
    if (sg::NameWatchLive(kRowUsed, kTagUsed) && sg::NameWatchLive(kRowAction, kTagAction) && sg::NameWatchLive(kRowStock, kTagStock) &&
        sg::NameWatchLive(kRowGraph, kTagGraph) && sg::NameWatchLive(kRowLoad, kTagLoad))
        UE_LOGI("vending_sync: the watches on the vending machine's use, action, stock timer, ubergraph and load are live");
    else
        UE_LOGE("vending_sync: a vending watch is not live -- a machine's balance and stock stay each machine's own");
}


void OnAsk(int senderSlot, const N::VendingAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    void* const m = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    void* const body = Body(senderSlot);
    ue_wrap::FVector at{}, by{};
    const bool reach = IsVending(m) && body && E::TryGetActorLocation(m, at) && E::TryGetActorLocation(body, by) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = ::GetTickCount64();
    const bool soon = g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kGapMs;
    const char* why = !IsVending(m)                       ? "no vending machine"
                      : !reach                            ? "not within reach"
                      : soon                              ? "too soon"
                      : p.op < kOpCoin || p.op > kOpChange ? "an unknown ask"
                      : RF::Refused()                     ? "the feedback seams are refused"
                      : !RF::Ready()                      ? "the feedback seams are not up yet"
                                                          : nullptr;
    // The coin and the item are looked at only once those pass; the item is found in the machine's own list by its text.
    std::wstring held;
    R::FName item{};
    if (!why && p.op == kOpCoin) {
        coop::hand_item::ApplyOwedNow(*g_session, static_cast<uint8_t>(senderSlot));
        held = coop::hand_item::HeldItem(static_cast<uint8_t>(senderSlot));
        if (_wcsnicmp(held.c_str(), L"pmoney_", 7) != 0) why = "the hand holds no coin";
    } else if (!why && p.op == kOpBuy) {
        std::wstring name;
        for (size_t i = 0; i < sizeof(p.name) && p.name[i]; ++i) name.push_back(static_cast<wchar_t>(p.name[i]));
        if (ItemByName(m, name, item) < 0) why = "no such item here";
    }
    if (why) return Refuse(senderSlot, p, why);
    g_lastAt[senderSlot] = now;
    if (p.op == kOpCoin) RunCoin(senderSlot, p, m, body, held);
    else RunAction(senderSlot, p, m, body, item);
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
    if (!IsHost() || !IsVending(machine)) return false;
    NoteChange(machine);
    return true;
}

}  // namespace dev

void OnDisconnect() {
    OnClientWorldReady();
    if (g_counts.asked || g_counts.taken || g_counts.refused || g_counts.statesSent || g_counts.applied)
        UE_LOGI("vending_sync: session end -- asks %u, run for clients %u, refused %u, states %u, applied %u, coins spent %u, "
                "restocks refused %u", g_counts.asked, g_counts.taken, g_counts.refused, g_counts.statesSent, g_counts.applied,
                g_counts.coinsSpent, g_counts.stocksRefused);
    g_counts = Counts{};
    g_told.clear();
    g_loads.clear();
    g_loadsSaid = 0;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::vending_sync
