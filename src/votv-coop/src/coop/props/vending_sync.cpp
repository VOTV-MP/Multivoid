// coop/props/vending_sync.cpp -- see coop/props/vending_sync.h.
//
// 0.9.0n prop_vending_C. playerUsedOn(player, hit, lookAtComponent, holdObject, holdPropName): getMoneyFromName maps a
// `pmoney_` name to its value; a coin adds it to `balance`, destroys the held coin and plays the coin slot, else hints
// "Not a coin". actionOptionIndex(player, hit, action, lookAtComponent), while `powered` and not `isWorking`: action 4,
// when `lookAtButtons`, sets `sellItem` to `lookAtItem` and, with stock (`retarget_amounts` at the item's place in
// `retarget_items`) and the balance for its price (`retarget_prices`), takes one off the stock and the price off the
// balance, then a second later spawns the item at `spawn` and redraws the item boxes (genNameBoxes); else hints "Not
// enough balance" or "Out of stock". Action 7, with a balance, spawns it back as the fewest coins at `coin`. The stock
// timer (timerCheckStock) restocks an empty machine. The save keeps the balance, items, stock and prices.

#include "coop/props/vending_sync.h"

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::vending_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

UE_FACT_FN(kRowUsed, "vending_sync", L"prop_vending_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowAction, "vending_sync", L"prop_vending_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowStock, "vending_sync", L"prop_vending_C", L"timerCheckStock", Declared);
constexpr int kTagUsed = 0x56454E31, kTagAction = 0x56454E32, kTagStock = 0x56454E33;   // 'VEN1'..'VEN3'
constexpr const wchar_t* kClasses[] = {L"prop_vending_C", L"prop_vending_soda_C"};
constexpr uint8_t kOpCoin = 1, kOpBuy = 2, kOpChange = 3;
constexpr uint8_t kActionBuy = 4, kActionChange = 7;
constexpr float kReachCm = 400.f;
constexpr uint64_t kGapMs = 300, kSweepMs = 250;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_running = false;   // HOST: the verb it runs for a client
uint64_t g_lastAt[N::kMaxPeers] = {};
bool g_ready[N::kMaxPeers] = {};
uint64_t g_nextSweep = 0;
struct Told {
    int32_t balance = -1;
    std::vector<int32_t> amounts;
};
std::unordered_map<uint32_t, Told> g_told;   // HOST: machine eid -> what the clients were last told
uint32_t g_asked = 0, g_taken = 0, g_refused = 0, g_states = 0, g_applied = 0, g_stocksRefused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsVending(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    for (const wchar_t* c : kClasses)
        if (R::NameEquals(R::NameOf(R::ClassOf(obj)), c)) return true;
    return false;
}

template <typename T>
T* Field(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(o) + off) : nullptr;
}

template <typename T>
struct Arr {
    T* data;
    int32_t num, max;
};

bool ReadAmounts(void* m, int32_t& balance, std::vector<int32_t>& amounts) {
    const int32_t* const b = Field<int32_t>(m, L"balance");
    const Arr<int32_t>* const a = Field<Arr<int32_t>>(m, L"retarget_amounts");
    if (!b || !a || a->num < 0 || a->num > N::kVendingMaxItems || (a->num && !a->data)) return false;
    balance = *b;
    amounts.assign(a->data, a->data + a->num);
    return true;
}

// The place of `item` in the machine's items, or -1.
int32_t ItemIndex(void* m, const R::FName& item) {
    const Arr<R::FName>* const a = Field<Arr<R::FName>>(m, L"retarget_items");
    if (!a || !a->data) return -1;
    for (int32_t i = 0; i < a->num && i < N::kVendingMaxItems; ++i)
        if (a->data[i].ComparisonIndex == item.ComparisonIndex && a->data[i].Number == item.Number) return i;
    return -1;
}

// Whether a buy of `item` would go through on this copy: stock and the balance for its price.
bool BuyWouldGo(void* m, const R::FName& item) {
    const int32_t i = ItemIndex(m, item);
    const int32_t* const b = Field<int32_t>(m, L"balance");
    const Arr<int32_t>* const amt = Field<Arr<int32_t>>(m, L"retarget_amounts");
    const Arr<int32_t>* const pr = Field<Arr<int32_t>>(m, L"retarget_prices");
    if (i < 0 || !b || !amt || !pr || i >= amt->num || i >= pr->num || !amt->data || !pr->data) return false;
    return amt->data[i] > 0 && *b >= pr->data[i];
}

void* Body(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

bool Ask(void* m, uint8_t op, const std::wstring& name) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(m);
    if (eid == EL::kInvalidId) return false;
    N::VendingAskPayload p{};
    p.eid = static_cast<uint32_t>(eid);
    p.op = op;
    for (size_t i = 0; i < name.size() && i + 1 < sizeof(p.name); ++i) p.name[i] = static_cast<char>(name[i]);
    const bool ok = g_session->SendReliable(N::ReliableKind::VendingAsk, &p, sizeof(p));
    if (ok && ++g_asked <= 6)
        UE_LOGI("vending_sync: CLIENT %s%ls at vending machine eid %u -- asked of the host",
                op == kOpCoin ? "a coin " : op == kOpBuy ? "a buy of " : "change", name.c_str(), p.eid);
    return ok;
}

// CLIENT: a coin put in goes to the host, and from this player's hand at once.
sg::Verdict OnUsedPre(const sg::Call& c) {
    if (c.tag != kTagUsed || !IsClient() || !g_session->connected() || !IsVending(c.object) || !c.locals) return sg::Verdict::Run;
    const int32_t on = R::FindPropertyOffset(c.function, L"holdPropName");
    const int32_t oo = R::FindPropertyOffset(c.function, L"holdObject");
    if (on < 0 || oo < 0) return sg::Verdict::Run;
    const std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + on));
    if (name.rfind(L"pmoney_", 0) != 0) return sg::Verdict::Run;   // the game's "Not a coin", here
    if (!Ask(c.object, kOpCoin, name)) return sg::Verdict::Run;
    void* const coin = *reinterpret_cast<void* const*>(c.locals + oo);
    if (coin && R::IsLive(coin)) E::DestroyActor(coin);
    return sg::Verdict::Cancel;
}

// CLIENT: a buy or change that would go through goes to the host; one that would not runs here, for its hint alone.
sg::Verdict OnActionPre(const sg::Call& c) {
    if (c.tag != kTagAction || !IsClient() || !g_session->connected() || !IsVending(c.object) || !c.locals) return sg::Verdict::Run;
    const int32_t oa = R::FindPropertyOffset(c.function, L"action");
    if (oa < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[oa];
    const bool* const powered = Field<bool>(c.object, L"powered");
    const bool* const working = Field<bool>(c.object, L"isWorking");
    if ((action != kActionBuy && action != kActionChange) || !powered || !*powered || (working && *working))
        return sg::Verdict::Run;
    if (action == kActionChange) {
        const int32_t* const b = Field<int32_t>(c.object, L"balance");
        if (!b || *b <= 0) return sg::Verdict::Run;
        return Ask(c.object, kOpChange, L"") ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    const bool* const buttons = Field<bool>(c.object, L"lookAtButtons");
    const R::FName* const item = Field<R::FName>(c.object, L"lookAtItem");
    if (!buttons || !*buttons || !item || !BuyWouldGo(c.object, *item)) return sg::Verdict::Run;
    return Ask(c.object, kOpBuy, R::ToString(*item)) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: the restock is the host's.
sg::Verdict OnStockPre(const sg::Call& c) {
    if (c.tag != kTagStock || !IsClient()) return sg::Verdict::Run;
    ++g_stocksRefused;
    return sg::Verdict::Cancel;
}

N::VendingStatePayload StateOf(uint32_t eid, int32_t balance, const std::vector<int32_t>& amounts) {
    N::VendingStatePayload p{};
    p.eid = eid;
    p.balance = balance;
    p.count = static_cast<uint8_t>(amounts.size());
    for (size_t i = 0; i < amounts.size(); ++i) p.amounts[i] = amounts[i];
    return p;
}

// HOST: each machine's balance and stock, named to every client when they change and to a joiner.
void HostSweep(uint64_t now) {
    const bool on = g_session->connected();
    std::vector<int> joiners;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        const bool ready = on && g_session->IsSlotWorldReady(slot);
        if (ready && !g_ready[slot]) joiners.push_back(slot);
        g_ready[slot] = ready;
    }
    if (!on || (now < g_nextSweep && joiners.empty())) return;
    g_nextSweep = now + kSweepMs;
    for (const wchar_t* cls : kClasses) {
        static void* found[64];
        const int n = ue_wrap::world_instances::Find(cls, found, 64);
        for (int i = 0; i < n; ++i) {
            const EL::ElementId eid = EL::Registry::Get().EidForActor(found[i]);
            int32_t balance = 0;
            std::vector<int32_t> amounts;
            if (eid == EL::kInvalidId || !ReadAmounts(found[i], balance, amounts)) continue;
            const uint32_t id = static_cast<uint32_t>(eid);
            const N::VendingStatePayload p = StateOf(id, balance, amounts);
            for (int slot : joiners) g_session->SendReliableToSlot(slot, N::ReliableKind::VendingState, &p, sizeof(p));
            Told& t = g_told[id];
            if (t.balance == balance && t.amounts == amounts) continue;
            const bool first = t.balance < 0;
            t.balance = balance;
            t.amounts = amounts;
            if (first) continue;   // a machine's first look: a joiner's state, not a change
            if (g_session->SendReliable(N::ReliableKind::VendingState, &p, sizeof(p)) && ++g_states <= 6)
                UE_LOGI("vending_sync: HOST vending machine eid %u: balance %d, %zu items -- named to every client", id,
                        balance, amounts.size());
        }
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowUsed, kTagUsed, &OnUsedPre, nullptr) || !sg::WatchName(kRowAction, kTagAction, &OnActionPre, nullptr) ||
        !sg::WatchName(kRowStock, kTagStock, &OnStockPre, nullptr))
        UE_LOGE("vending_sync: a watch on the vending machine's use, action or stock timer was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowUsed, kTagUsed) && sg::NameWatchSettled(kRowAction, kTagAction) &&
            sg::NameWatchSettled(kRowStock, kTagStock)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowUsed, kTagUsed) && sg::NameWatchLive(kRowAction, kTagAction) &&
                sg::NameWatchLive(kRowStock, kTagStock))
                UE_LOGI("vending_sync: the watches on the vending machine's use, action and stock timer are live");
            else
                UE_LOGE("vending_sync: a vending watch is not live -- a machine's balance and stock stay each machine's own");
        }
    }
    if (IsHost()) HostSweep(::GetTickCount64());
}

void OnAsk(int senderSlot, const N::VendingAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || g_running) return;
    std::wstring name;
    for (size_t i = 0; i < sizeof(p.name) && p.name[i]; ++i) name.push_back(static_cast<wchar_t>(p.name[i]));
    void* const m = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    void* const body = Body(senderSlot);
    ue_wrap::FVector at{}, by{};
    const bool reach = IsVending(m) && body && E::TryGetActorLocation(m, at) && E::TryGetActorLocation(body, by) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = ::GetTickCount64();
    const bool soon = g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kGapMs;
    const R::FName fname = ue_wrap::fname_utils::StringToFName(name);
    const char* why = !IsVending(m)                                        ? "no vending machine"
                      : !reach                                             ? "not within reach"
                      : soon                                               ? "too soon"
                      : p.op == kOpCoin && name.rfind(L"pmoney_", 0) != 0  ? "not a coin"
                      : p.op == kOpBuy && !BuyWouldGo(m, fname)            ? "no stock or balance for it here"
                      : p.op < kOpCoin || p.op > kOpChange                 ? "an unknown ask"
                                                                           : nullptr;
    if (why) {
        if (++g_refused <= 6)
            UE_LOGW("vending_sync: HOST slot %d's vending ask %u ('%ls') at eid %u refused (%s)", senderSlot, p.op,
                    name.c_str(), p.eid, why);
        return;
    }
    g_lastAt[senderSlot] = now;
    bool ran = false;
    g_running = true;
    if (p.op == kOpCoin) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"playerUsedOn"));
        if (f.valid() && f.Set<void*>(L"player", body) && f.Set<R::FName>(L"holdPropName", fname)) ran = ue_wrap::Call(m, f);
    } else {
        if (p.op == kOpBuy) {
            if (bool* const b = Field<bool>(m, L"lookAtButtons")) *b = true;
            if (R::FName* const it = Field<R::FName>(m, L"lookAtItem")) *it = fname;
        }
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"actionOptionIndex"));
        if (f.valid() && f.Set<void*>(L"player", body) &&
            f.Set<uint8_t>(L"action", p.op == kOpBuy ? kActionBuy : kActionChange))
            ran = ue_wrap::Call(m, f);
    }
    g_running = false;
    if (++g_taken <= 6)
        UE_LOGI("vending_sync: HOST ran slot %d's vending ask %u ('%ls') at eid %u (ran=%d)", senderSlot, p.op, name.c_str(),
                p.eid, ran ? 1 : 0);
}

void OnState(const N::VendingStatePayload& p) {
    if (!IsClient()) return;
    void* const m = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (!IsVending(m)) return;
    int32_t* const b = Field<int32_t>(m, L"balance");
    Arr<int32_t>* const a = Field<Arr<int32_t>>(m, L"retarget_amounts");
    if (!b || !a) return;
    *b = p.balance;
    if (a->data && a->num == p.count)
        for (int32_t i = 0; i < a->num; ++i) a->data[i] = p.amounts[i];
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"genNameBoxes"));
    if (f.valid()) ue_wrap::Call(m, f);
    if (++g_applied <= 6)
        UE_LOGI("vending_sync: CLIENT vending machine eid %u: the host's balance %d and stock taken", p.eid, p.balance);
}

void OnDisconnect() {
    if (g_asked || g_taken || g_refused || g_states || g_applied)
        UE_LOGI("vending_sync: session end -- asks %u, run for clients %u, refused %u, states %u, applied %u, restocks "
                "refused %u", g_asked, g_taken, g_refused, g_states, g_applied, g_stocksRefused);
    g_asked = g_taken = g_refused = g_states = g_applied = g_stocksRefused = 0;
    g_told.clear();
    for (uint64_t& t : g_lastAt) t = 0;
    for (bool& r : g_ready) r = false;
}

}  // namespace coop::vending_sync
