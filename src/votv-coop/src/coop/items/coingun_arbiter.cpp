// coop/items/coingun_arbiter.cpp -- the host's half of a coin-gun sale: shape, budget, a live asker, resolve,
// authorise, not held by another, guard against replay, the gun in the asker's hand, price from our own copy, mint
// through the game's own verb, watch what was minted, and end what was paid for. The client asks and the server alone
// takes it, as MTA's pickup (reference/mtasa-blue/Server/mods/deathmatch/logic/CPickup.cpp:434-438). The client's half
// (the gun verb bracket, the sale ask and the result the seller reads) is coingun_sync.cpp; the pickup is
// coingun_collect.cpp. Everything here runs on the host, from the trust boundary, on the game thread.

#include "coop/items/coingun_sync.h"

#include "coingun_internal.h"   // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"   // may this sender name it
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"   // a sender's budget of sales
#include "coop/net/net_clock.h"       // NowMs: the budget's clock
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"   // the coin gun in the sender's hand
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"   // PerSlotState: the refusal throttle leaves with its sender
#include "coop/player/remote_player.h"   // the sender's puppet body, its reach
#include "coop/props/named_child.h"   // IsNamedKey: a part of the base computer
#include "coop/props/remote_prop.h"   // the sold prop's end
#include "coop/props/prop_hold.h"       // who holds or has reserved it
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_key_index.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace coop::coingun_sync {

UE_FACT_FN(kRowFinishSpawningActor, "coingun_sync", L"GameplayStatics", L"FinishSpawningActor", Declared);

namespace {

namespace R = ue_wrap::reflection;
namespace I = coop::coingun_sync::internal;

// Resolved by InstallArbiter, driven from the sale lane's own throttled Install (one tick in 125).
void* g_libCdo       = nullptr;   // Default__lib_C -- sellObject's context
void* g_sellObjectFn = nullptr;
void* g_sellFn       = nullptr;   // prop_coingun_C::sell
int32_t g_offPropMesh = -1;       // Aprop_C::StaticMesh, resolved by name

std::atomic<unsigned long long> g_salesRefused{0};
uint32_t g_malformed = 0;

// A sender's budget of sales, our addition: MTA bounds only a join's flood
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:163). The game has no cooldown on the trigger, and a player
// clearing a heap must never meet it. The answers to a sender past it have a budget of their own, so a flood loses its
// replies.
constexpr coop::net::IntentBudget kSaleBudget{20.0f, 10.0f};
constexpr coop::net::IntentBudget kTooFastReplyBudget{4.0f, 2.0f};
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_budget;
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_tooFastReplies;

// The coins born while this host's own `sell` runs: their points, and whether all of them are under 25, the
// value from which a coin is silver or gold. sell() grants its seller the achievement only for a mint of
// bronze alone, and the guest's machine never runs it.
struct Mint {
    int64_t sum = 0;
    bool bronze = true;
};
Mint g_mint;
bool g_mintHookTried = false;
bool g_refusalLifted = false;   // the coinsale drill ended the row's refusal
void* g_finishSpawnFn = nullptr;   // patched and left disarmed; armed while `sell` runs

// FinishSpawningActor, after `sell` wrote the coin's `points`. Reads only: an engine call here corrupts, and
// sell applies an impulse to this very coin after Finish returns.
void OnFinishSpawnPost(void* /*context*/, void* /*sourceObject*/, void* spawned) {
    if (!I::IsCoinActor(spawned)) return;
    const int32_t points = ReadCoinPoints(spawned);
    if (points < 0) return;   // unread: the sum falls short of the price, so the mint is not seen whole
    g_mint.sum += points;
    if (points >= 25) g_mint.bronze = false;
}

// The artifact's name: the save key when the prop has one, the eid otherwise. Both forms carry
// a prefix minted here: a client could send a key that collides with the keyless form for some
// eid and poison the consumption guard for an unrelated prop, so the generator, not the input,
// keeps the namespaces disjoint.
std::wstring ArtifactName(const std::wstring& key, uint32_t eid) {
    if (!key.empty()) return L"k:" + key;
    return L"#" + std::to_wstring(static_cast<unsigned long>(eid));
}

// The consumption guard. The artifact must be consumed, or one CoinGunSell could be replayed to
// mint for the same prop again and again; nothing else stops a repeat. Keyed by the artifact
// name, not the eid (a client's own save-loaded keyed prop has eid 0, so an eid key would
// collapse every such sale onto one entry). Valued by a world-stamped CachedObjRef, so the
// guard compares identity and an entry reads dead once the prop or its world is gone; erased
// by the host's sweep and cleared whole on disconnect.
std::unordered_map<std::wstring, ue_wrap::CachedObjRef> g_sold;

// The gun's reach: its trace is arm(1000), which starts at the player camera manager's location
// (eye height, not the actor root) and runs along the camera forward, so the sender's own body
// is the right thing to measure against; the camera offset is one of the things the pose
// staleness budget absorbs.
constexpr float kGunReachUU = 1000.0f;

// The gun the sale runs on: the host's mirror of the coin gun in the sender's hand. `sell` is that gun's own function, and
// its spawns and sounds take the gun as their world context. Null when no mirror of it can be built.
void* SendersGun(uint8_t slot) {
    void* gun = coop::hand_item::MirrorActorNow(slot);   // a gun drawn and fired in one moment has none yet
    return gun && R::ClassNameOf(gun) == kGunClassName ? gun : nullptr;   // not the mirror of the item before it
}

// A message this host does not act on, said at the first twenty and each fiftieth after: no honest peer sends one.
void Drop(const char* why, int slot) {
    ++g_malformed;
    if (g_malformed <= 20 || g_malformed % 50 == 0)
        UE_LOGW("coingun[host]: a CoinGunSell from slot %d dropped (%s); %u so far", slot, why, g_malformed);
}

// The host's answer. Every ask gets one, sold or refused, with the ask's number: the seller's prop stands
// until it sells, and a silent refusal reads as a shot that did nothing.
void SendResult(coop::net::Session* s, uint8_t slot, uint32_t seq, coop::net::CoinGunResultCode code,
                int32_t points, bool allBronze) {
    if (!s) return;
    coop::net::CoinGunResultPayload r{};
    r.code      = static_cast<uint8_t>(code);
    r.allBronze = allBronze ? 1 : 0;
    r.points    = points;
    r.seq       = seq;
    if (!s->SendReliableToSlot(static_cast<int>(slot), coop::net::ReliableKind::CoinGunResult, &r, sizeof(r)))
        UE_LOGW("coingun[host]: the answer to slot %u's sale #%u did not send", slot, seq);
}

// Refuse, answer and count in one place, so a new refusal path cannot skip the sentence.
// Returns whether to log: every path here is reachable from the trust boundary at any rate, so
// the first five are logged, then every tenth to a hundred, then every hundredth, per code, so
// a flood of one reason cannot hide the first of another.
bool Refuse(coop::net::Session* s, uint8_t slot, uint32_t seq, coop::net::CoinGunResultCode code) {
    g_salesRefused.fetch_add(1, std::memory_order_relaxed);
    SendResult(s, slot, seq, code, 0, false);
    // Per sender as well as per code: a global counter would let one peer's flood silence another's
    // first legitimate refusal.
    constexpr size_t kCodes = static_cast<size_t>(coop::net::CoinGunResultCode::Held) + 1;
    static coop::roster_ledger::PerSlotState<std::array<uint32_t, kCodes>> sSeen;
    const size_t ci = static_cast<size_t>(code) < kCodes ? static_cast<size_t>(code) : 0u;
    const unsigned si = slot < coop::players::kMaxPeers ? slot : 0u;
    const uint32_t n = ++sSeen[static_cast<int>(si)][ci];
    return n <= 5 || (n <= 100 && n % 10 == 0) || n % 100 == 0;
}

}  // namespace

void OnReliable(const uint8_t* payload, int len, uint8_t senderSlot) {
    auto* s = I::Session();
    if (!s || s->role() != coop::net::Role::Host) {
        UE_LOGW("coingun[host]: CoinGunSell received off the HOST -- dropping");
        return;
    }
    if (senderSlot >= coop::players::kMaxPeers) { Drop("a slot outside the table", senderSlot); return; }
    if (!payload || len != static_cast<int>(sizeof(coop::net::CoinGunSellPayload))) {
        Drop("a payload that is not a sale's size", senderSlot);
        return;
    }
    coop::net::CoinGunSellPayload p{};
    std::memcpy(&p, payload, sizeof(p));
    if (p.key.len > sizeof(p.key.data)) { Drop("a key length the wire does not carry", senderSlot); return; }

    // The budget, before anything is looked up.
    if (!g_budget[senderSlot].Take(kSaleBudget, coop::net::NowMs())) {
        if (!g_tooFastReplies[senderSlot].Take(kTooFastReplyBudget, coop::net::NowMs()))
            g_salesRefused.fetch_add(1, std::memory_order_relaxed);   // counted, not answered
        else if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::TooFast))
            UE_LOGW("coingun[host]: REFUSED slot=%u sale #%u -- REASON=too-fast", senderSlot, p.seq);
        return;
    }
    // A slot whose world is not up cannot be answered (the pre-world gate), and sells nothing.
    if (!s->IsSlotWorldReady(senderSlot)) { Drop("a sender whose world is not ready", senderSlot); return; }
    // A dead player sells nothing: it has no body to measure the gun's reach from, so the answer is that one.
    if (coop::players::Registry::Get().LifeOf(senderSlot) == coop::players::PuppetLife::Dead) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::TooFarAway))
            UE_LOGW("coingun[host]: REFUSED slot=%u sale #%u -- REASON=the-asker-is-dead", senderSlot, p.seq);
        return;
    }

    // The artifact's name off the wire. WireKey's contract says the bytes beyond `len` are zero,
    // and nothing on the wire enforces it: stop at the first NUL.
    std::wstring keyStr;
    for (uint8_t i = 0; i < p.key.len; ++i) {
        const char ch = p.key.data[i];
        if (ch == '\0') break;
        keyStr.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
    }
    const std::wstring artifact = ArtifactName(keyStr, p.elementId);

    // The eid range. Either band is accepted, as the PropDestroy receiver does: a sale references
    // an existing shared entity rather than allocating one, and the keyless families can carry an
    // eid allocated by the peer that first expressed them. An id in neither band never reaches the
    // resolver.
    if (p.elementId != 0u && p.elementId != coop::element::kInvalidId &&
        !coop::element::Registry::IsAllowedHostAllocatedEid(p.elementId) &&
        !coop::element::Registry::IsAllowedPeerAllocatedEid(p.elementId)) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NoSuchProp);
        if (logIt)
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=eid-out-of-range "
                    "(0x%08x is in neither the host nor the peer allocation band). Nothing that names "
                    "an id we could not have issued gets as far as the resolver.",
                    senderSlot, artifact.c_str(), p.elementId);
        return;
    }

    // Resolve the artifact against our own world, key first: a client mints no Element row for its
    // own save-loaded keyed prop, so the eid it sends is 0 for exactly the props a player shoots,
    // and the key is the identity that survives; the eid stays as the keyless fallback. Index only,
    // no walk: the key index holds every live keyed prop of this world, so a key it does not hold
    // names no prop here (or the index could not answer yet, a refusal all the same).
    void* prop = nullptr;
    const wchar_t* how = L"key";
    if (!keyStr.empty()) prop = coop::prop_key_index::Find(keyStr);
    if (!prop && p.elementId != 0u) {
        // The keyless fallback, for a prop whose Key reads None: an O(1) registry lookup. Reachable
        // through the gun: its gate is an interface check, not class descent, and the keyless pile
        // families implement that interface; they die one statement later at the asProp cast.
        prop = coop::element::LivePropActor(static_cast<coop::element::ElementId>(p.elementId));
        how  = L"eid";
    }
    if (!prop) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NoSuchProp);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' (key='%ls' eid=%u) -- "
                "REASON=no-such-prop. NEITHER name resolves to a live prop in our world: the key "
                "index holds every live keyed prop, so the key names none here (one already sold "
                "or destroyed, or a key that never existed), or the index could not answer yet.",
                senderSlot, artifact.c_str(), keyStr.empty() ? L"None" : keyStr.c_str(),
                p.elementId);
        return;
    }

    // The authorisation gate, the first question about the actor, before every remaining question
    // about the artifact. The shared
    // IntentTarget owns the question: the same producer-derived reach, the measured-bounds
    // expansion, the staleness budget, and a fail-closed answer when the sender has no live puppet.
    // Authorize rather than Resolve, since identity was answered by key above.
    {
        const auto tok = coop::element::IntentTarget::ForClientIntent(*s, senderSlot, kGunReachUU);
        const coop::element::IntentSubject sub = tok.Authorize(prop);
        if (!sub) {
            const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::TooFarAway);
            if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=too-far-away "
                    "(verdict=%s dist=%.0f allowed=%.0f; 'no-body' with -1 for both means the sender "
                    "has no puppet here that took a pose, so there is no body to measure a reach from, "
                    "and 'no-target' that the prop's place cannot be read; we refuse rather than assume "
                    "one). The gun traces 1000 uu from the "
                    "sender's own camera, so a prop outside that reach was not shot -- naming it is "
                    "enumeration, not a sale.",
                    senderSlot, artifact.c_str(), coop::element::OutcomeName(sub.outcome),
                    sub.distUU, sub.reachUU);
            return;
        }
    }

    // A part of the base computer is not sold: its destroy for a guest is refused (remote_prop), so it would stand after it
    // was paid for. Read off the host's own copy. [dev] sale: the parts drill's red arm leaves the test out.
    if (coop::named_child::IsNamedKey(ue_wrap::prop::GetInteractableKeyString(prop)) && !coop::named_child::Red("sale")) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NotSellable))
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=a-part-of-the-base-computer", senderSlot,
                    artifact.c_str());
        return;
    }

    // A prop another player holds, hooks, throws or has reserved is not sold: it would end in his hands, or be taken and
    // paid for. MTA's server checks the claimant before it acts (CGame.cpp:3152).
    // The coinsale drill's heldsale red: the sale is made whoever holds the prop.
    static const bool s_heldOff = coop::config::ResolveFlag(coop::config_registry::rows::coinsale_held_off);
    if (const coop::prop_hold::Holder holder = coop::prop_hold::WhoHolds(prop, senderSlot);
        holder != coop::prop_hold::Holder::None && !s_heldOff) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::Held))
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=held (%s)", senderSlot, artifact.c_str(),
                    coop::prop_hold::HolderWhy(holder));
        return;
    }

    // The consumption guard: was this exact artifact already minted for?
    {
        auto it = g_sold.find(artifact);
        if (it != g_sold.end() && it->second.Get() == prop) {
            const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::AlreadySold);
            if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=already-sold. This prop "
                    "was already minted for and its destroy has not yet removed it. A replayed or "
                    "duplicated sale mints nothing.", senderSlot, artifact.c_str());
            return;
        }
    }

    // The hold was announced ahead of this ask on the one ordered lane; an owed state is applied now.
    coop::hand_item::ApplyOwedNow(*s, senderSlot);
    if (!coop::hand_item::HeldClassIs(senderSlot, kGunClassName)) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NoGun))
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=no-coingun-in-hand (the hand holds '%ls')",
                    senderSlot, artifact.c_str(), coop::hand_item::HeldClass(senderSlot).c_str());
        return;
    }
    void* gun = SendersGun(senderSlot);
    if (!gun) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal))
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=no-mirror-of-the-held-gun", senderSlot,
                    artifact.c_str());
        return;
    }

    // Price it from our own copy.
    if (!g_sellObjectFn || !g_libCdo) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sellObject-unresolved",
                senderSlot, artifact.c_str());
        return;
    }
    const std::wstring propNameStr = ue_wrap::prop::GetPropNameString(prop);
    const R::FName propName = ue_wrap::fname_utils::StringToFName(propNameStr);
    // The coinsale drill's refused arm: every sale a client asks is refused, the store's answer.
    static const bool s_refuseAll = coop::config::ResolveFlag(coop::config_registry::rows::coinsale_refuse_all);
    if (s_refuseAll && !g_refusalLifted) {
        if (Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NotSellable))
            UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=the drill's row", senderSlot, artifact.c_str());
        return;
    }

    ue_wrap::ParamFrame f(g_sellObjectFn);
    if (!f.valid()) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sellObject-frame-invalid",
                senderSlot, artifact.c_str());
        return;
    }
    f.Set<R::FName>(L"object", propName);
    f.Set<bool>(L"onlyShop", true);              // the GUN passes TRUE -- match it exactly
    f.Set<void*>(L"objectToSell", prop);
    f.Set<void*>(L"__WorldContext", prop);
    if (!ue_wrap::Call(g_libCdo, f)) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sellObject-dispatch-failed",
                senderSlot, artifact.c_str());
        return;
    }
    const int32_t points = f.Get<int32_t>(L"Points");
    const bool    sold   = f.Get<bool>(L"sold");
    if (!sold) {
        // An ordinary answer: the store takes no prop priced below its floor (every loose-garbage row prices
        // at 1), and a client's shot asks before anything has priced the prop.
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::NotSellable);
        if (logIt) UE_LOGI("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=not-sellable (sellObject said "
                "sold=0 for name='%ls'). The prop stands.", senderSlot, artifact.c_str(), propNameStr.c_str());
        return;
    }
    // The sold prop's name on the wire, read before the mint touches it.
    const coop::remote_prop::JudgedEnding ending = coop::remote_prop::ReadEnding(prop);

    // Mint through the game's own verb. `comp` is the sold prop's static mesh: sell casts it and
    // derives the spawn location from it.
    if (g_offPropMesh < 0) g_offPropMesh = R::FindPropertyOffset(R::ClassOf(prop), L"StaticMesh");
    void* meshComp = (g_offPropMesh >= 0)
        ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(prop) + g_offPropMesh)
        : nullptr;
    if (!g_sellFn) g_sellFn = R::FindDispatchFunction(R::ClassOf(gun), L"sell", nullptr);   // cached
    void* sellFn = g_sellFn;
    if (!sellFn) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sell-unresolved", senderSlot,
                artifact.c_str());
        return;
    }
    ue_wrap::ParamFrame sf(sellFn);
    if (!sf.valid()) {
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGW("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sell-frame-invalid",
                senderSlot, artifact.c_str());
        return;
    }
    sf.Set<int32_t>(L"Index", points);           // `Index` is the price
    sf.Set<void*>(L"comp", meshComp);
    g_mint = Mint{};
    if (g_finishSpawnFn) ue_wrap::ufunction_hook::SetArmed(g_finishSpawnFn, &OnFinishSpawnPost, true);
    const bool ok = ue_wrap::Call(gun, sf);
    if (g_finishSpawnFn) ue_wrap::ufunction_hook::SetArmed(g_finishSpawnFn, &OnFinishSpawnPost, false);
    if (!ok) {
        // The dispatch failed, so nothing was minted: the artifact is not consumed, and the seller
        // is not told it sold.
        const bool logIt = Refuse(s, senderSlot, p.seq, coop::net::CoinGunResultCode::HostInternal);
        if (logIt) UE_LOGE("coingun[host]: REFUSED slot=%u artifact='%ls' -- REASON=sell-dispatch-failed "
                "(gun=%p comp=%p price=%d). No coins were minted and the artifact is NOT consumed.",
                senderSlot, artifact.c_str(), gun, meshComp, points);
        return;
    }
    g_sold[artifact].Set(prop);      // consumed
    // A mint not seen whole (the coins' points short of the price) says nothing about its colour.
    const bool allBronze = g_mint.sum == points && g_mint.bronze;
    SendResult(s, senderSlot, p.seq, coop::net::CoinGunResultCode::Sold, points, allBronze);

    // The arbiter consumes what it paid for. The sold prop's destroy lives in the gun's ubergraph right
    // after the sell call, not inside sell, so it runs here, in the native order, on the host's own prop,
    // and its destroy goes to every peer, the seller too, whose copy stands until then. What the guard
    // covers is the failed destroy: minted, and still resolvable.
    if (!coop::remote_prop::EndJudged(*s, ending, senderSlot, coop::net::PropActFamily::Use))
        UE_LOGE("coingun[host]: the sold prop '%ls' stands after its sale", artifact.c_str());

    // The coins the mint spawns are caught by the world-actor enumerator's Func thunk and enrolled
    // by world_actor_sync, which allocates each eid and broadcasts the spawn; nothing here enrolls
    // anything.
    UE_LOGI("coingun[host]: SOLD slot=%u #%u artifact='%ls' (resolved by %ls) name='%ls' price=%d allBronze=%d -> "
            "minted via gun=%p comp=%p. Coins are HOST-OWNED; whoever's body trips one credits the host.",
            senderSlot, p.seq, artifact.c_str(), how, propNameStr.c_str(), points, allBronze ? 1 : 0, gun, meshComp);
}

void LiftSaleRefusal() { g_refusalLifted = true; }

namespace internal {

void InstallArbiter() {
    // Called from the sale lane's Install inside its throttle, one tick in 125: a class or object that
    // is absent is a whole-array walk per try.
    if (!g_libCdo)        g_libCdo        = R::FindClassDefaultObject(L"lib_C");
    if (!g_sellObjectFn && g_libCdo)
        g_sellObjectFn = R::FindFunction(R::ClassOf(g_libCdo), L"sellObject");
    if (g_mintHookTried) return;
    const ue_wrap::facts::Resolved finishSpawn = ue_wrap::facts::Resolve(kRowFinishSpawningActor);
    if (!finishSpawn) return;
    g_mintHookTried = true;   // one attempt, the refusal said once
    if (ue_wrap::ufunction_hook::InstallPostHook(finishSpawn, &OnFinishSpawnPost, false))
        g_finishSpawnFn = finishSpawn.Fn();
    else
        UE_LOGE("coingun[host]: FinishSpawningActor POST install FAILED -- no mint is seen, so no guest's sale "
                "progresses the bronze achievement");
}

bool ArbiterResolved() { return g_sellObjectFn != nullptr && g_mintHookTried; }

void OnDisconnectArbiter() {
    UE_LOGI("coingun[arbiter]: SESSION SUMMARY -- salesRefused=%llu soldSet=%zu",
            g_salesRefused.load(std::memory_order_relaxed), g_sold.size());
    // Every world-scoped thing goes; the resolved class, function and CDO pointers are not
    // world-scoped and stay.
    g_sold.clear();
    g_malformed = 0;
    for (int i = 0; i < g_budget.size(); ++i) g_budget[i].Reset();
    for (int i = 0; i < g_tooFastReplies.size(); ++i) g_tooFastReplies[i].Reset();
    g_refusalLifted = false;
}

void SweepSoldSet() {
    // Erase consumed artifacts whose prop has died, the guard's lifetime: a CachedObjRef reads dead
    // as null, the world moving on included. Normally none or one entry, since the arbiter destroys
    // the prop itself.
    if (g_sold.empty()) return;
    size_t dropped = 0;
    for (auto it = g_sold.begin(); it != g_sold.end();) {
        if (it->second.Get() == nullptr) { it = g_sold.erase(it); ++dropped; }
        else                             { ++it; }
    }
    if (dropped)
        UE_LOGI("coingun[sold-set]: swept %zu consumed artifact(s) whose prop is gone (%zu still "
                "live)", dropped, g_sold.size());
}

}  // namespace internal
}  // namespace coop::coingun_sync
