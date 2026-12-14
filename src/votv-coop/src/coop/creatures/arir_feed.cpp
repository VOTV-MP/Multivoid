// coop/creatures/arir_feed.cpp -- see coop/creatures/arir_feed.h.

#include "coop/creatures/arir_feed.h"

#include "coop/config/config.h"
#include "coop/creatures/class_memo.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <string>

namespace coop::arir_feed {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowPickup, "arir_feed", L"npc_arirFollower_C", L"pickup", Declared);
UE_FACT_FN(kRowForceDrop, "arir_feed", L"mainPlayer_C", L"forceDrop", Declared);
UE_FACT_FN(kRowGraph, "arir_feed", L"npc_arirFollower_C", L"ExecuteUbergraph_npc_arirFollower", Declared);
constexpr int kPickupTag = 0x41524650;     // 'ARFP'
constexpr int kForceDropTag = 0x41524644;  // 'ARFD'
constexpr int kGraphTag = 0x41524647;      // 'ARFG'
// A puppet this near the follower is lent its hand: the mug's overlap is a 1 m sphere on the follower's centre against
// the player's capsule, whose centre can stand its radius further off.
constexpr float kLendCm = 200.f;
constexpr const wchar_t* kFollowerClass = L"npc_arirFollower_C";
constexpr const wchar_t* kFoodBase = L"prop_food_C";
constexpr float kFoodRiseCm = 50.f;        // the food is spawned this far above the puppet's centre, in its hands' reach

std::atomic<N::Session*> g_session{nullptr};
bool g_pickupWatched = false, g_dropWatched = false, g_graphWatched = false;
Counters g_counters;

bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Client;
}

bool IsHost() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == N::Role::Host;
}

// [dev] the arir drill's reds (config_registry_rows_dev_arir.inc). take: no hand is lent, so the follower punches a
// puppet that holds a food and the punch becomes the feed, the slap and its run included. copy: a follower copy's
// pickup, forceDrop and hit on this client's player run as the game wrote them.
bool TakeOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::arir_take_off);
    return s;
}
bool CopyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::arir_copy_off);
    return s;
}

// mainPlayer_C's two fields the lane writes on a puppet, their offsets kept per class.
R::InstanceOffset g_holdOff{L"holding_actor"};
R::InstanceOffset g_droppedOff{L"droppedItem"};
coop::creatures::ClassMemo g_followerClasses;

void** FieldAt(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<void**>(static_cast<char*>(obj) + off) : nullptr;
}

// The slot whose puppet is `body`, or 0.
uint8_t SlotOfPuppet(void* body) {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        if (rp && rp->actor() == body) return slot;
    }
    return 0;
}

// HOST: the held food of slot `slot`, spent and spawned at its puppet (in its hands' reach); the owner is told to empty its
// hand. Null when the hand holds no food or its hold is spent.
void* SpendFood(uint8_t slot, std::wstring& held) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !coop::hand_item::HeldClassIsA(slot, kFoodBase)) return nullptr;
    held = coop::hand_item::HeldClass(slot);
    bool unread = false;
    if (!coop::hand_spend::SpendA(slot, kFoodBase, [](const std::wstring&, uint32_t& uses) { uses = 1; return true; }, unread)) {
        UE_LOGI("arir_feed: slot %u's %ls has no hold left to give", slot, held.c_str());
        return nullptr;
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp ? rp->actor() : nullptr;
    ue_wrap::FVector at{};
    if (!body || !E::TryGetActorLocation(body, at)) return nullptr;
    at.Z += kFoodRiseCm;
    void* cls = ue_wrap::object_index::ClassByName(held.c_str());
    if (!cls) cls = R::FindClass(held.c_str());
    void* const food = cls ? E::SpawnActor(cls, at) : nullptr;
    N::EventCuePayload p{};
    p.cueId = kCueArirAte;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    s->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    return food;
}

// HOST: the follower's mug is the resume of a half-second Delay in its event graph: a sphere overlap of 1 m, the first
// mainPlayer_C in it, IsValid(holding_actor), then forceDrop and pickup (the take) or the punch. The resume is the
// graph's call that enters with no Blueprint caller (a latent action resumes it through ProcessEvent; the tick and the
// events enter from their own stubs). At its PRE, each client puppet within kLendCm of this follower whose owner holds a
// food holds that hand's display mirror in its holding_actor, so the graph takes its take branch as in single player;
// the POST of the same call puts the hold back. The follower's other Delay (its walk) resumes the same way and reads no
// puppet's hold.
struct Lent {
    void* body = nullptr;
    void* mirror = nullptr;
};
Lent g_lent[N::kMaxPeers];
void* g_lentBy = nullptr;   // the follower whose resume lent the hands, while that call runs
int g_lentDepth = 0;

void PutBack() {
    for (Lent& l : g_lent) {
        void** const hold = l.body && R::IsLive(l.body) ? FieldAt(l.body, g_holdOff) : nullptr;
        if (hold && *hold == l.mirror) *hold = nullptr;
        l = Lent{};
    }
    g_lentBy = nullptr;
    g_lentDepth = 0;
}

sg::Verdict OnGraphPre(const sg::Call& c) {
    if (c.tag != kGraphTag || c.callerObject || g_lentBy || !IsHost() || TakeOff() || !IsFollower(c.object))
        return sg::Verdict::Run;
    ue_wrap::FVector f{};
    if (!E::TryGetActorLocation(c.object, f)) return sg::Verdict::Run;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
        void* const body = rp && rp->valid() ? rp->actor() : nullptr;
        ue_wrap::FVector at{};
        if (!body || !E::TryGetActorLocation(body, at)) continue;
        const float dx = f.X - at.X, dy = f.Y - at.Y, dz = f.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz > kLendCm * kLendCm || !coop::hand_item::HeldClassIsA(slot, kFoodBase)) continue;
        void* const mirror = coop::hand_item::MirrorActorForSlot(slot);
        void** const hold = mirror && R::IsLive(mirror) ? FieldAt(body, g_holdOff) : nullptr;
        if (!hold || *hold) continue;   // it holds something already: leave it
        *hold = mirror;
        g_lent[slot] = Lent{body, mirror};
        g_lentBy = c.object;
        g_lentDepth = c.depth;
    }
    return sg::Verdict::Run;
}

void OnGraphPost(const sg::Call& c) {
    if (c.tag == kGraphTag && g_lentBy && c.object == g_lentBy && c.depth == g_lentDepth) PutBack();
}

// CLIENT: a follower copy's pickup takes what its own player's forceDrop left; the host's follower is the one that eats.
sg::Verdict OnPickupPre(const sg::Call& c) {
    if (c.tag != kPickupTag || !IsClient() || c.fromOurCode || CopyOff()) return sg::Verdict::Run;
    if (++g_counters.copyRefused <= 3) UE_LOGI("arir_feed: this client's follower copy's pickup refused -- the host's eats");
    return sg::Verdict::Cancel;
}

// A puppet's forceDrop would drop this machine's own hand (its body reads the save slot's hold); a follower copy's
// forceDrop of this client's player would rob it on its own. HOST: a follower's forceDrop of a puppet whose hand is lent
// (OnGraphPre) is its take: the owner's food goes into the puppet's droppedItem, which the follower's next call hands to
// its own pickup.
sg::Verdict OnForceDropPre(const sg::Call& c) {
    if (c.tag != kForceDropTag || !c.object) return sg::Verdict::Run;
    coop::players::Registry& reg = coop::players::Registry::Get();
    const bool puppet = reg.IsPuppet(c.object);
    if (puppet && IsHost() && IsFollower(c.callerObject)) {
        const uint8_t slot = SlotOfPuppet(c.object);
        std::wstring held;
        void* const food = slot ? SpendFood(slot, held) : nullptr;
        void** const dropped = FieldAt(c.object, g_droppedOff);
        if (food && dropped) {
            *dropped = food;
            ++g_counters.takes;
            UE_LOGI("arir_feed: the follower takes slot %u's %ls from its hand, as in single player -- its hand emptied", slot,
                    held.c_str());
        }
        return sg::Verdict::Cancel;
    }
    const bool robbed = !puppet && IsClient() && reg.IsLocal(c.object) && IsFollower(c.callerObject);
    if (!puppet && !robbed) return sg::Verdict::Run;
    if (robbed && CopyOff()) {
        ++g_counters.copyDropsRun;
        UE_LOGI("arir_feed: a follower copy's forceDrop of this player runs here (arir_copy_off)");
        return sg::Verdict::Run;
    }
    if (robbed) ++g_counters.copyRefused;
    static uint32_t s_refused = 0;
    if (++s_refused <= 3)
        UE_LOGI("arir_feed: forceDrop refused on %s", puppet ? "a peer's puppet" : "this player, by a follower copy");
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || (g_pickupWatched && g_dropWatched && g_graphWatched)) return;
    if (!g_graphWatched && (g_graphWatched = sg::WatchName(kRowGraph, kGraphTag, &OnGraphPre, &OnGraphPost)))
        UE_LOGI("arir_feed: the hunting Ariral's mug is watched");
    if (!g_pickupWatched && (g_pickupWatched = sg::WatchName(kRowPickup, kPickupTag, &OnPickupPre, nullptr)))
        UE_LOGI("arir_feed: the hunting Ariral's pickup is watched");
    if (!g_dropWatched && (g_dropWatched = sg::WatchName(kRowForceDrop, kForceDropTag, &OnForceDropPre, nullptr)))
        UE_LOGI("arir_feed: a player's forceDrop is watched");
}

void OnDisconnect() {
    if (g_counters.takes) UE_LOGI("arir_feed: session end -- %u take(s) from a client's hand", g_counters.takes);
    PutBack();
}

bool IsFollower(void* actor) {
    return g_followerClasses.Of(actor, [](void* cls) {
        int hops = 0;
        for (; cls && hops < 6; cls = R::SuperStructOf(cls), ++hops)
            if (R::ToString(R::NameOf(cls)) == kFollowerClass) return true;
        return false;
    });
}

bool HostFeed(void* follower, uint8_t slot) {
    if (!IsHost() || !IsFollower(follower)) return false;
    std::wstring held;
    void* const food = SpendFood(slot, held);
    if (!food) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(follower), L"pickup"));
    const bool ran = f.valid() && f.Set<void*>(L"inputpin", food) && ue_wrap::Call(follower, f);
    const bool took = ran && f.Get<bool>(L"newparam");
    bool anim = false;
    if (took) {
        ue_wrap::ParamFrame a(R::FindDispatchFunctionCached(R::ClassOf(follower), L"pickupAnimm"));
        anim = a.valid() && ue_wrap::Call(follower, a);
    }
    ++g_counters.punchFeeds;
    UE_LOGI("arir_feed: the follower's punch on slot %u became its feed of %ls (pickup=%d took=%d anim=%d), its hand emptied",
            slot, held.c_str(), ran ? 1 : 0, took ? 1 : 0, anim ? 1 : 0);
    return true;
}

bool RefuseCopyHit(void* caller, void* victim) {
    if (!caller || coop::player_hit::InApply() || !IsClient()) return false;
    if (!coop::players::Registry::Get().IsLocal(victim) || !IsFollower(caller)) return false;
    if (CopyOff()) {
        ++g_counters.copyHitsRun;
        return false;
    }
    if (++g_counters.copyRefused <= 3) UE_LOGI("arir_feed: the follower copy's own hit on this player refused -- the host's lands");
    return true;
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueArirAte) return false;
    if (!IsClient()) return true;
    void* const me = coop::players::Registry::Get().Local();
    const bool emptied = me && ue_wrap::inventory::WriteHeldItem(L"None", nullptr) && E::CallMainPlayerUpdateHold(me);
    ++g_counters.ate;
    UE_LOGI("arir_feed: the host's follower ate what this player held -- its hand emptied (ok=%d)", emptied ? 1 : 0);
    return true;
}

const Counters& GetCounters() { return g_counters; }

}  // namespace coop::arir_feed
