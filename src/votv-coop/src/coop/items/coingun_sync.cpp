// coop/items/coingun_sync.cpp -- the sale lane: a client shoots a prop, and the host prices and
// mints. This file is the client half (the gun verb bracket, the sale ask in place of the game's own
// sellObject, the hint it mutes, the awaited asks, the result the seller reads) plus the coin birth
// instrument; the host's receiver is coingun_arbiter.cpp and the pickup is coingun_collect.cpp. See
// coop/items/coingun_sync.h.

#include "coop/items/coingun_sync.h"

#include "coingun_internal.h"   // co-located private header (src tree, not include/)

#include "coop/comms/peer_action_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"       // NowMs: an awaited ask's age
#include "coop/props/prop_key_index.h"  // the key index, for the NoSuchProp diagnosis
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_lines.h"   // the host could not be asked

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/profile.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::coingun_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

}  // namespace

// The collect lane's verb name, declared extern in coingun_internal.h; the name is the handle, never the
// id or the active flag. The shot's is its row's.
const wchar_t* const kVerbNameCollect = L"actionOptionIndex";

UE_FACT_FN(kRowPlayerHandUseLmb, "coingun_sync", nullptr, L"playerHandUse_LMB", AnyClass);
UE_FACT_FN(kRowSellObject, "coingun_sync", L"lib_C", L"sellObject", Declared);
UE_FACT_FN(kRowAddHint, "coingun_sync", nullptr, L"addHint", AnyClass);

namespace {

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

std::atomic<bool> g_installed{false};
std::atomic<bool> g_verbTried{false};
bool g_sellTried = false;   // game thread: the watch on sellObject was asked, once

// Resolved once at Install. The two classes are kept for the process: both are imports of the props
// table, loaded with the boot menu, and a measured same-process rejoin kept each one's class object.
void* g_coinClass     = nullptr;
void* g_gunClass      = nullptr;   // prop_coingun_C, the context gate

constexpr int kTagSell = 0x43475345;   // 'CGSE'
constexpr int kTagHint = 0x43474854;   // 'CGHT'
constexpr size_t kMaxAwaited = 8;      // sales asked and not yet answered
constexpr uint64_t kAnswerBoundMs = 10000;   // an answer past this was lost: the bound of coop/props/prop_act_request.h

// CLIENT, game thread: the sales asked and not yet answered, found by their number. One per prop, so a
// second shot at a prop whose answer is awaited asks nothing.
struct Awaited {
    uint32_t seq = 0;
    ue_wrap::CachedObjRef prop;
    uint64_t atMs = 0;
};
std::vector<Awaited> g_awaited;
uint32_t g_seq = 0;
// Set while the running gun verb had its sellObject cancelled: the one "Cannot sell" hint the verb then
// raises is not this sale's answer. Ends with the verb.
bool g_muteSellHint = false;
uint32_t g_asked = 0, g_answered = 0, g_unanswered = 0, g_muted = 0;
uint8_t g_lastCode = 0;
int32_t g_lastPoints = 0;

}  // namespace

// The reads the collect lane shares, declared in coingun_internal.h.
namespace internal {

coop::net::Session* Session() { return LoadSession(); }

bool IsCoinActor(void* actor) {
    if (!actor) return false;
    if (g_coinClass) return R::ClassOf(actor) == g_coinClass;
    return R::ClassNameOf(actor) == kCoinClassName;   // pre-resolution fallback
}

// Inside this verb? The sale lane's ambient read (the collect lane reads its own bracket). A
// pointer compare first, since every caller passes a literal this module registered, then a
// string compare.
bool InVerb(const sg::Active& av, const wchar_t* name) {
    if (!av.active || !av.name) return false;
    return av.name == name || std::wcscmp(av.name, name) == 0;
}

void*   CoinClass()        { return g_coinClass; }

}  // namespace internal

namespace {

using internal::InVerb;

// Whether this thread is inside the coin gun's own shot: a name watch matches on the verb's name alone, and
// playerHandUse_LMB is declared by every hand-usable tool, so the context's class decides.
bool InGunVerb() {
    const sg::Active av = sg::CurrentThreadCall();
    return InVerb(av, kRowPlayerHandUseLmb.Name()) && av.object && g_gunClass && R::ClassOf(av.object) == g_gunClass;
}

// The gun verb's two edges: what a cancelled sale muted lasts for one verb.
sg::Verdict OnVerbEntry(const sg::Call&) {
    g_muteSellHint = false;
    return sg::Verdict::Run;
}
void OnVerbExit(const sg::Call&) { g_muteSellHint = false; }

// CLIENT: the shot's sale is asked of the host instead of run here.
void AskSale(coop::net::Session& s, void* prop) {
    std::wstring key = prop ? ue_wrap::prop::GetInteractableKeyString(prop) : std::wstring();
    if (key == L"None" || key.size() >= sizeof(coop::net::WireKey::data)) key.clear();
    const coop::element::ElementId eid =
        prop ? coop::element::Registry::Get().EidForActor(prop) : coop::element::kInvalidId;
    coop::net::CoinGunSellPayload p{};
    if (!key.empty()) coop::net::WireKeyFromString(key, p.key);
    p.elementId = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
    if (key.empty() && p.elementId == 0u) {
        // Neither a key nor an element id: no other player's world holds it, so there is no one to ask and the
        // game's own "Cannot sell" is the answer.
        UE_LOGI("coingun[client sale]: the shot's prop is not shared -- it is not sold");
        return;
    }
    g_muteSellHint = true;
    for (const Awaited& a : g_awaited)
        if (a.prop.Is(prop)) return;
    if (g_awaited.size() >= kMaxAwaited) {
        UE_LOGW("coingun[client sale]: %zu sales await the host's answer -- this shot is not asked", g_awaited.size());
        return;
    }
    p.seq = ++g_seq;
    if (!s.SendReliable(coop::net::ReliableKind::CoinGunSell, &p, sizeof(p))) {
        UE_LOGW("coingun[client sale]: CoinGunSell #%u did not send", p.seq);
        coop::prop_act_lines::ShowNotAsked();
        return;
    }
    Awaited a;
    a.seq = p.seq;
    a.prop.Set(prop);
    a.atMs = coop::net::NowMs();
    g_awaited.push_back(a);
    ++g_asked;
    UE_LOGI("coingun[client sale]: asked the host to sell key='%ls' eid=%u (#%u)", key.empty() ? L"None" : key.c_str(),
            p.elementId, p.seq);
}

// lib_C::sellObject, run by the gun's shot on a client: the host prices and sells, so the body is cancelled and
// the gun reads "not sold", on which it mints nothing and destroys nothing. A cancelled body leaves the caller's
// out values as they were, so both are written here.
sg::Verdict OnSellObjectPre(const sg::Call& c) {
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Client || !c.locals || !InGunVerb()) return sg::Verdict::Run;
    // The coinsale drill's red: the shot's sale runs on this machine.
    static const bool s_askOff = coop::config::ResolveFlag(coop::config_registry::rows::coinsale_ask_off);
    if (s_askOff) return sg::Verdict::Run;
    static R::ParamOffset s_object{L"objectToSell"}, s_points{L"points"}, s_sold{L"sold"};
    const int32_t oObject = s_object.Of(c.function), oPoints = s_points.Of(c.function), oSold = s_sold.Of(c.function);
    uint8_t* points = oPoints >= 0 ? sg::OutParamPtr(c, oPoints) : nullptr;
    uint8_t* sold = oSold >= 0 ? sg::OutParamPtr(c, oSold) : nullptr;
    if (points) *reinterpret_cast<int32_t*>(points) = 0;
    if (sold) *sold = 0;
    if (!points || !sold) UE_LOGE("coingun[client sale]: sellObject's out values are not in its frame");
    AskSale(*s, oObject >= 0 ? *reinterpret_cast<void* const*>(c.locals + oObject) : nullptr);
    return sg::Verdict::Cancel;
}

// The gun's own "Cannot sell" after a cancelled sellObject: the one hint its graph raises in that verb.
sg::Verdict OnAddHintPre(const sg::Call& c) {
    if (c.tag != kTagHint || !g_muteSellHint || !c.callerObject || !g_gunClass || R::ClassOf(c.callerObject) != g_gunClass)
        return sg::Verdict::Run;
    g_muteSellHint = false;
    ++g_muted;
    return sg::Verdict::Cancel;
}

// What the game's sell() does for the player who sold, on the seller's machine: the coin slot's sound and, for a
// mint of bronze coins alone worth 100 points or more, the achievement the game gates on exactly that.
void SellersOwnShare(int32_t points, bool allBronze) {
    void* const sound = E::FindSound(L"SoundWave /Game/audio/effects/coinslot.coinslot");
    void* const me = coop::players::Registry::Get().Local();
    if (sound && me) E::PlaySound2D(me, sound, 1.f, 1.f, 0.f, true);
    else UE_LOGW("coingun[client]: the coin slot's sound did not resolve");
    if (points >= 100 && allBronze && !ue_wrap::profile::ProgressAchievement(L"bronzedog"))
        UE_LOGW("coingun[client]: the bronzedog achievement did not progress");
}

// Host helpers.

// The feed's line for a refused sale; its sentences live in the feed (coop/comms/peer_action_feed).
coop::peer_action_feed::Action RefusalAction(coop::net::CoinGunResultCode code) {
    using A = coop::peer_action_feed::Action;
    switch (code) {
        case coop::net::CoinGunResultCode::NoSuchProp:   return A::SellNoSuchProp;
        case coop::net::CoinGunResultCode::AlreadySold:  return A::SellAlreadySold;
        case coop::net::CoinGunResultCode::NoGun:        return A::SellNoGun;
        case coop::net::CoinGunResultCode::NotSellable:  return A::SellNotSellable;
        case coop::net::CoinGunResultCode::HostInternal: return A::SellHostInternal;
        case coop::net::CoinGunResultCode::TooFarAway:   return A::SellTooFarAway;
        case coop::net::CoinGunResultCode::TooFast:      return A::SellTooFast;
        case coop::net::CoinGunResultCode::Held:         return A::SellHeld;
        case coop::net::CoinGunResultCode::Sold:         break;
    }
    return A::SellRefused;
}

}  // namespace

// The coin's birth value.
namespace {

// Per-class offset caches, the negative cached too, so a class that lacks the property costs
// one walk rather than one per actor; a sale mints dozens of coins and every one lands here.
std::mutex g_birthMu;
std::unordered_map<void*, int32_t> g_pointsOffByClass;   // UClass* -> the points offset (-1 = absent)
std::unordered_map<void*, int32_t> g_meshOffByClass;     // UClass* -> the mesh component offset
void* g_getMaterialFn = nullptr;                          // UPrimitiveComponent::GetMaterial
bool  g_getMaterialResolveFailed = false;                 // the negative latched, its warning said once

// The declaring class, resolved once for this file, positive and negative both latched: a native
// class lives as long as the process, and a miss would walk the whole array once per coin.
void* g_primCompCls = nullptr;
bool  g_primCompResolveFailed = false;

void* PrimitiveComponentClass() {
    if (g_primCompCls || g_primCompResolveFailed) return g_primCompCls;
    g_primCompCls = R::FindClass(L"PrimitiveComponent");
    if (!g_primCompCls) {
        g_primCompResolveFailed = true;
        UE_LOGW("coingun: UPrimitiveComponent unresolved -- the mirror park and the birth instrument "
                "are both disabled for this session. Latched: this walk is not repeated per coin.");
    }
    return g_primCompCls;
}

int32_t PointsOffsetFor(void* cls) {
    if (!cls) return -1;
    std::lock_guard<std::mutex> lk(g_birthMu);
    auto it = g_pointsOffByClass.find(cls);
    if (it != g_pointsOffByClass.end()) return it->second;
    const int32_t off = R::FindPropertyOffset(cls, L"points");
    g_pointsOffByClass[cls] = off;
    return off;
}

int32_t MeshOffsetFor(void* cls) {
    if (!cls) return -1;
    std::lock_guard<std::mutex> lk(g_birthMu);
    auto it = g_meshOffByClass.find(cls);
    if (it != g_meshOffByClass.end()) return it->second;
    // By name, and the name is `baocoin`: the ubergraph sets the material on that component on
    // every branch; `Sphere` is the root and the simulating body.
    const int32_t off = R::FindPropertyOffset(cls, L"baocoin");
    g_meshOffByClass[cls] = off;
    return off;
}

}  // namespace

// The class precondition, owned here rather than by the callers' gates: these take a bare
// pointer and resolve `points` by name, so without it a caller could read, and SeedCoinMirror
// write, the points of any class that declares one.
bool IsCoinClass(void* cls) {
    if (!cls) return false;
    return cls == g_coinClass || R::NameEquals(R::NameOf(cls), kCoinClassName);
}

bool IsCoinActor_(void* actor) {
    return actor && IsCoinClass(R::ClassOf(actor));
}

int32_t ReadCoinPoints(void* coin) {
    if (!IsCoinActor_(coin)) return -1;
    // The spelling: the property is declared `Points`, and this asks for `points`; it resolves only
    // because FindPropertyOffset compares case-insensitively. Load-bearing: a case-sensitive
    // resolver would return -1 here and every mirrored coin would fall back to the default colour.
    const int32_t off = PointsOffsetFor(R::ClassOf(coin));
    if (off < 0) return -1;
    return *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(coin) + off);
}

bool SeedCoinMirror(void* coin, int32_t points) {
    if (!IsCoinActor_(coin)) return false;
    const int32_t off = PointsOffsetFor(R::ClassOf(coin));
    if (off < 0) {
        UE_LOGW("coingun[mirror]: cannot resolve baocoin_C::points on this mirror -- it will be born at "
                "the CDO default and paint the wrong colour. (Resolved off the actor's own class, so "
                "this is a real reflection failure, not the Install-latch race.)");
        return false;
    }
    *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(coin) + off) = points;
    return true;
}

void DescribeCoin(void* coin, int32_t& outPoints, std::wstring& outMaterial) {
    outPoints = -1;
    outMaterial.clear();
    if (!IsCoinActor_(coin)) return;
    outPoints = ReadCoinPoints(coin);

    void* cls = R::ClassOf(coin);
    const int32_t meshOff = MeshOffsetFor(cls);
    if (meshOff < 0) return;
    void* mesh = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(coin) + meshOff);
    if (!mesh) return;

    // Declared on UPrimitiveComponent, and FindFunction does not climb, so the declarer is asked.
    // The resolve happens outside the lock (a list read, and idempotent), and the result is read
    // into a local under it, since the pointer is plain storage.
    void* getMatFn = nullptr;
    bool getMatFailed = false;
    {
        std::lock_guard<std::mutex> lk(g_birthMu);
        getMatFn = g_getMaterialFn;
        getMatFailed = g_getMaterialResolveFailed;
    }
    if (!getMatFn && !getMatFailed) {
        void* primCls = PrimitiveComponentClass();
        void* resolved = primCls ? R::FindFunction(primCls, L"GetMaterial") : nullptr;
        std::lock_guard<std::mutex> lk(g_birthMu);
        if (!g_getMaterialFn) {
            g_getMaterialFn = resolved;
            if (!resolved && !g_getMaterialResolveFailed) {
                g_getMaterialResolveFailed = true;
                UE_LOGW("coingun[birth]: UPrimitiveComponent::GetMaterial unresolved -- the birth "
                        "instrument will print mat='<unresolved>' for the rest of this session. "
                        "Latched: this lookup is not repeated per coin.");
            }
        }
        getMatFn = g_getMaterialFn;
    }
    if (!getMatFn) return;

    ue_wrap::ParamFrame f(getMatFn);
    if (!f.valid()) return;
    f.Set<int32_t>(L"ElementIndex", 0);
    if (!ue_wrap::Call(mesh, f)) return;
    void* mat = f.Get<void*>(L"ReturnValue");
    if (!mat) return;
    outMaterial = R::ToString(R::NameOf(mat));
}

void Tick() {
    // The host's key index, periodically: every NoSuchProp refusal is a lookup into it, and the
    // refusal alone cannot say whether the key was wrong or the index not seeded. On the tick rather
    // than the teardown summary, since a killed process never reaches a teardown.
    {
        // Periodic: a one-shot fired on the first connected tick and read the index while the world
        // was still loading, a number that says nothing about the state a sale is judged against.
        static uint64_t sNextMs = 0;
        const uint64_t nowMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        auto* ls = LoadSession();
        if (nowMs >= sNextMs && ls && ls->connected() && ls->role() == coop::net::Role::Host) {
            sNextMs = nowMs + 30000;
            UE_LOGI("coingun[arbiter]: host key index holds %zu keyed prop(s), every live one of this "
                    "world -- a NoSuchProp refusal against a ZERO index is an unseeded index, not a bad key",
                    coop::prop_key_index::Size());
        }
    }
    // The host half: consumed artifacts whose prop has died are erased, the consumption guard's
    // lifetime. One tick in 125, about every 2 s; the map normally holds none or one entry.
    {
        static uint32_t sSweepN = 0;
        if ((sSweepN++ % 125u) == 0u) internal::SweepSoldSet();
    }

    // The client half: an ask with no answer past the bound ends, so its prop can be shot again. A late answer
    // still says its sentence.
    if (g_awaited.empty()) return;
    const uint64_t now = coop::net::NowMs();
    for (auto it = g_awaited.begin(); it != g_awaited.end();) {
        if (now - it->atMs < kAnswerBoundMs) { ++it; continue; }
        ++g_unanswered;
        UE_LOGW("coingun[client sale]: no answer to sale #%u in %llu ms -- its prop can be shot again", it->seq,
                static_cast<unsigned long long>(kAnswerBoundMs));
        it = g_awaited.erase(it);
    }
}


SaleSeen Sales() { return SaleSeen{g_asked, g_answered, g_muted, g_lastCode, g_lastPoints}; }

bool AskSaleOf(void* prop) {
    auto* s = LoadSession();
    if (!prop || !s || !s->connected() || s->role() != coop::net::Role::Client) return false;
    const uint32_t before = g_asked;
    AskSale(*s, prop);
    g_muteSellHint = false;   // no gun verb runs here, so no "Cannot sell" follows
    return g_asked != before;
}

void OnReliableResult(const uint8_t* payload, int len) {
    // From the host alone: the host's receive edge refuses a client's copy (client_authorship.h). With the lane not
    // installed there is nothing to apply.
    if (!LoadSession()) return;
    if (!payload || len < static_cast<int>(sizeof(coop::net::CoinGunResultPayload))) {
        UE_LOGW("coingun[client]: CoinGunResult payload too small (len=%d) -- dropping", len);
        return;
    }
    coop::net::CoinGunResultPayload r{};
    std::memcpy(&r, payload, sizeof(r));
    const auto code = static_cast<coop::net::CoinGunResultCode>(r.code);
    ++g_answered;
    g_lastCode = r.code;
    g_lastPoints = r.points;
    for (auto it = g_awaited.begin(); it != g_awaited.end(); ++it)
        if (it->seq == r.seq) { g_awaited.erase(it); break; }

    // Feedback about the player's own action: a confirmation or a refusal, which no setting hides.
    const auto local = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    if (code == coop::net::CoinGunResultCode::Sold) {
        // The price, not a bare acknowledgement: the price multiplier is per instance and can
        // diverge (a battery by its charge, food by its uses), so the toast the player's own local
        // sell printed can name a different number than the host minted, and saying the host's
        // makes that visible.
        coop::peer_action_feed::AnnounceCount(local, coop::peer_action_feed::Action::SoldFor, r.points);
        SellersOwnShare(r.points, r.allBronze != 0);
        UE_LOGI("coingun[client]: CoinGunResult #%u code=%u points=%d allBronze=%u -- sold", r.seq,
                static_cast<unsigned>(r.code), r.points, static_cast<unsigned>(r.allBronze));
    } else {
        const auto action = RefusalAction(code);
        coop::peer_action_feed::Announce(local, action);
        UE_LOGI("coingun[client]: CoinGunResult #%u code=%u -- refused", r.seq, static_cast<unsigned>(r.code));
    }
}

void OnDisconnect() {
    // The session summary: one grep answers whether this lane did anything at all this run.
    UE_LOGI("coingun[sale]: SESSION SUMMARY -- asked=%u answered=%u unanswered=%u awaiting=%zu", g_asked, g_answered,
            g_unanswered, g_awaited.size());
    internal::OnDisconnectCollect();   // the collect lane dumps its own half

    // Every world-scoped thing goes; the resolved class, function and CDO pointers stay.
    internal::OnDisconnectArbiter();   // the host half clears its own world-scoped state
    g_awaited.clear();
    g_muteSellHint = false;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    // Both lanes must be done before this stops running: the sale lane needs sellObject and the host half's
    // resolves, the collect lane the coin's overlap delegate, so either can resolve first, and gating on one latch
    // alone would strand the other.
    if (g_installed.load(std::memory_order_acquire) && internal::CollectInstalled()) return;
    // The coin and gun classes are one index lookup each, every tick until found: one still loading
    // answers null and is asked for again. The resolves below them are bound to one tick in 125, about
    // every 2 s: the lib_C default object and GameplayStatics are found by walking the whole array, which a
    // miss would pay on every tick at the pump rate.
    if (!g_coinClass) g_coinClass = ue_wrap::object_index::ClassByName(kCoinClassName);
    if (!g_gunClass)  g_gunClass  = ue_wrap::object_index::ClassByName(kGunClassName);
    static uint32_t sResolveN = 0;
    if ((sResolveN++ % 125u) != 0u) return;

    internal::InstallArbiter();   // the HOST half's own resolves, inside this same throttle
    // The name watches are asked once: a refusal is final for this game build.
    if (!g_verbTried.exchange(true, std::memory_order_acq_rel)) {
        if (sg::WatchName(kRowPlayerHandUseLmb, kVerbCoinGunUse, &OnVerbEntry, &OnVerbExit))
            UE_LOGI("coingun[sale]: the verb '%ls' (tag=%d) is registered at the script-body gate",
                    kRowPlayerHandUseLmb.Name(), kVerbCoinGunUse);
        else
            UE_LOGE("coingun[sale]: the gate refused the verb '%ls' -- the gun's shot is not bracketed, and a client's "
                    "sale runs on its own machine", kRowPlayerHandUseLmb.Name());
        if (!sg::WatchName(kRowAddHint, kTagHint, &OnAddHintPre, nullptr))
            UE_LOGE("coingun[sale]: the gate refused the watch on addHint -- the gun says \"Cannot sell\" on an asked sale");
    }

    // The collect lane's install runs after the class resolve above (it reads CoinClass) and
    // outside the early return below, so a sale-lane resolve that never lands cannot keep it from
    // installing.
    internal::InstallCollect();

    if (g_installed.load(std::memory_order_acquire)) return;          // sale lane already done
    if (!g_sellTried) {
        const ue_wrap::facts::Resolved sellObject = ue_wrap::facts::Resolve(kRowSellObject);
        if (sellObject) {
            g_sellTried = true;
            if (sg::Watch(sellObject, kTagSell, &OnSellObjectPre, nullptr))
                UE_LOGI("coingun[sale]: the watch on lib_C::sellObject is registered");
            else
                UE_LOGE("coingun[sale]: the gate refused the watch on lib_C::sellObject -- a client's sale runs on its "
                        "own machine");
        }
    }
    // The gun class too: the verb's gate reads it, and nothing resolves it once this is done.
    if (g_coinClass && g_gunClass && g_sellTried && internal::ArbiterResolved())
        g_installed.store(true, std::memory_order_release);
}

}  // namespace coop::coingun_sync
