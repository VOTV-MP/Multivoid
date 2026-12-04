// coop/props/vending_sync_client.cpp -- the client's half of the vending lane (see coop/props/vending_sync.h): its coin, buy and
// change are cancelled and asked of the host, a coin stays in hand until the host answers, and the host's states are written
// onto the copies, or held for a copy not bound yet.

#include "coop/props/vending_sync.h"

#include "vending_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_save_data.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::vending_sync {
namespace detail {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;

constexpr size_t kMaxHeld = 64, kMaxPending = 8;

bool KeepOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::vending_keep_off);
    return s;
}

struct Pending {
    uint32_t eid;
    ue_wrap::CachedObjRef coin;
};
std::vector<Pending> g_pending;                                // the coins asked, until the host answers
std::unordered_map<uint32_t, N::VendingStatePayload> g_held;   // the newest state of a copy not bound yet
uint32_t g_dropSaid = 0, g_mismatchSaid = 0;

bool Ask(void* m, uint8_t op, const std::wstring& name, uint32_t& eidOut) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(m);
    if (eid == EL::kInvalidId) return false;
    N::VendingAskPayload p{};
    p.eid = eidOut = static_cast<uint32_t>(eid);
    p.op = op;
    for (size_t i = 0; i < name.size() && i + 1 < sizeof(p.name); ++i) p.name[i] = static_cast<char>(name[i]);
    const bool ok = g_session->SendReliable(N::ReliableKind::VendingAsk, &p, sizeof(p));
    if (ok && ++g_counts.asked <= 6)
        UE_LOGI("vending_sync: CLIENT %s%ls at vending machine eid %u -- asked of the host",
                op == kOpCoin ? "a coin " : op == kOpBuy ? "a buy of " : "change", name.c_str(), p.eid);
    return ok;
}

// The host's balance and stock on this machine's copy, its item boxes redrawn. False when the copy is not here.
bool TakeState(const N::VendingStatePayload& p) {
    void* const m = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    int32_t* const b = IsVending(m) ? Balance(m) : nullptr;
    Arr<int32_t>* const a = b ? Amounts(m) : nullptr;
    if (!a) return false;
    if (!a->data || a->num != p.count) {
        // The state stays held; the fresh copy's own array sizes are said so the rig shows what it came up with.
        if (++g_mismatchSaid <= 3)
            UE_LOGW("vending_sync: CLIENT eid %u's copy has %d stock entries (%d allocated), the host's state %d -- held", p.eid,
                    a->num, a->max, static_cast<int>(p.count));
        return false;
    }
    *b = p.balance;
    for (int32_t i = 0; i < a->num; ++i) a->data[i] = p.amounts[i];
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"genNameBoxes"));
    if (f.valid()) ue_wrap::Call(m, f);
    // A record of this machine the record lane parked (it lands at most 8 a frame) is older than this state and would land on it: it goes.
    coop::prop_save_data::DropParkedFor(ue_wrap::prop::GetKeyString(m));
    ++g_counts.applied;
    g_counts.lastBalance = p.balance;
    if (g_counts.applied <= 6)
        UE_LOGI("vending_sync: CLIENT vending machine eid %u: the host's balance %d and stock taken", p.eid, p.balance);
    return true;
}

// A grant that finds no coin to spend is counted and said: the host took a coin this peer cannot show it spent.
void NoteGrantWithoutCoin(uint32_t eid, const char* why) {
    if (++g_counts.grantsNoCoin <= 6) UE_LOGW("vending_sync: CLIENT the host's grant for eid %u finds no coin to spend (%s)", eid, why);
}

// The asked coin for `eid`, ended: destroyed where it is when the host took it, else left in hand.
void EndPending(uint32_t eid, bool spend) {
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->eid != eid) continue;
        void* const coin = it->coin.Get();
        if (spend && coin) {
            E::DestroyActor(coin);
            ++g_counts.coinsSpent;
        } else if (spend) {
            NoteGrantWithoutCoin(eid, "its asked coin is gone");
        }
        g_pending.erase(it);
        return;
    }
    if (spend) NoteGrantWithoutCoin(eid, "no coin of this peer is asked at it");
}

void Hold(const N::VendingStatePayload& p) {
    if (g_held.find(p.eid) == g_held.end() && g_held.size() >= kMaxHeld) {
        if (++g_dropSaid <= 3)
            UE_LOGW("vending_sync: CLIENT %zu states are held for copies not bound -- eid %u's is dropped", kMaxHeld, p.eid);
        return;
    }
    g_held[p.eid] = p;
}

}  // namespace

// A coin put in is asked of the host and stays in hand until it answers. The same coin asked twice while the first ask is open
// is one ask.
sg::Verdict OnUsedPre(const sg::Call& c) {
    if (c.tag != kTagUsed || !IsClient() || !g_session->connected() || !IsVending(c.object) || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset sName{L"holdPropName"}, sObject{L"holdObject"};
    const int32_t on = sName.Of(c.function);
    const int32_t oo = sObject.Of(c.function);
    if (on < 0 || oo < 0) return sg::Verdict::Run;
    const std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + on));
    if (name.rfind(L"pmoney_", 0) != 0) return sg::Verdict::Run;   // the game's "Not a coin", here
    void* const coin = *reinterpret_cast<void* const*>(c.locals + oo);
    if (!coin || !R::IsLive(coin)) return sg::Verdict::Run;
    for (const Pending& p : g_pending)
        if (p.coin.Get() == coin) return sg::Verdict::Cancel;
    uint32_t eid = 0;
    if (g_pending.size() >= kMaxPending || !Ask(c.object, kOpCoin, name, eid)) return sg::Verdict::Cancel;
    g_pending.push_back({eid, {}});
    g_pending.back().coin.Set(coin);
    if (KeepOff()) E::DestroyActor(coin);   // red: the coin goes at the ask, as before the grant
    return sg::Verdict::Cancel;
}

// A buy or change is always asked of the host, which judges it and shows the asker the game's own hint.
sg::Verdict OnActionPre(const sg::Call& c) {
    if (c.tag != kTagAction || !IsClient() || !g_session->connected() || !IsVending(c.object) || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset sAction{L"action"};
    const int32_t oa = sAction.Of(c.function);
    if (oa < 0) return sg::Verdict::Run;
    const uint8_t action = c.locals[oa];
    uint32_t eid = 0;
    if (action == kActionChange) {
        Ask(c.object, kOpChange, L"", eid);
        return sg::Verdict::Cancel;
    }
    if (action != kActionBuy) return sg::Verdict::Run;
    const R::FName* const item = LookAtItem(c.object);
    if (!LookAtButtons(c.object).Get() || !item || item->ComparisonIndex == 0) return sg::Verdict::Run;   // the game returns silently
    Ask(c.object, kOpBuy, R::ToString(*item), eid);
    return sg::Verdict::Cancel;
}

// The restock is the host's.
sg::Verdict OnStockPre(const sg::Call& c) {
    if (c.tag != kTagStock || !IsClient()) return sg::Verdict::Run;
    ++g_counts.stocksRefused;
    return sg::Verdict::Cancel;
}

}  // namespace detail

void OnState(const coop::net::VendingStatePayload& p) {
    using namespace detail;
    if (!IsClient()) return;
    if (p.granted == coop::net::kVendingRefused) {
        EndPending(p.eid, false);
        ++g_counts.refusalsHeard;
        UE_LOGI("vending_sync: CLIENT the host refused the coin at eid %u -- it stays in hand", p.eid);
        return;
    }
    if (p.granted == coop::net::kVendingGranted) EndPending(p.eid, true);
    if (TakeState(p)) g_held.erase(p.eid);
    else Hold(p);
    if (p.granted == coop::net::kVendingGranted) {
        ++g_counts.grantsApplied;
        g_counts.lastGrantBalance = p.balance;
    }
}

void OnBound(uint32_t eid, void* actor) {
    using namespace detail;
    if (!IsClient() || !actor || g_held.empty()) return;
    const auto it = g_held.find(eid);
    if (it == g_held.end()) return;
    const coop::net::VendingStatePayload held = it->second;
    if (TakeState(held)) g_held.erase(eid);
}

void OnClientWorldReady() {
    detail::g_held.clear();
    detail::g_pending.clear();
    detail::g_dropSaid = detail::g_mismatchSaid = 0;
}

}  // namespace coop::vending_sync
