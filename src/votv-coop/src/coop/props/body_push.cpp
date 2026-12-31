// coop/props/body_push.cpp -- see coop/props/body_push.h.

#include "coop/props/body_push.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/throw_bounds.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_hold_claim.h"
#include "coop/props/prop_syncer.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/walk_timer.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop::props::body_push {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
using ue_wrap::FRotator;
using ue_wrap::FVector;
using Clock = std::chrono::steady_clock;

constexpr float kTouchCm = 150.f;   // a push's prop, from this player's body
constexpr float kMoveCm = 3.f;      // a move between two reads
constexpr float kTurnDeg = 3.f;     // a turn between two reads
constexpr float kCarryCm = 500.f;   // a driven vehicle this near a moved prop carries it: the vehicle's lane moved it
constexpr size_t kListCap = 64;
constexpr auto kListEvery = std::chrono::seconds(1);
constexpr auto kReadEvery = std::chrono::milliseconds(100);
// The props kept to watch, from this player's body: what a player at the pawn's top speed covers in the one second between two
// list refreshes, and the touch distance on top, so a runner reaches no prop the list did not already hold.
static_assert(kListEvery == std::chrono::seconds(1), "kListCm assumes a one second refresh");
constexpr float kListCm = coop::net::throw_bounds::kPawnTopSpeedCmS + kTouchCm;

struct Watched {
    ue_wrap::CachedObjRef ref;
    FVector loc{};
    FRotator rot{};
    float nearestCm2 = 0.f;   // the squared distance to this player's body when listed: what the cap cuts by
    bool rebase = false;      // a write of this peer's own moved it: the next read re-anchors and is no push (Rebase)
};
std::vector<Watched> g_list;
// The props whose row ended awake beside a player, by element id (MarkBeside). Empty costs the tick nothing.
struct Mark {
    ue_wrap::CachedObjRef ref;
    FVector loc{};
    FRotator rot{};
    bool rebase = true;   // the next read takes the pose as the anchor: a new mark, or a pose this peer did not move
};
std::unordered_map<uint32_t, Mark> g_marks;
// The prop classes, found again only when the class set changes, as the food and roomba lanes keep theirs.
std::vector<void*> g_classes;
uint64_t g_classVersion = ~0ull;
Clock::time_point g_nextList{}, g_nextRead{};
uint32_t g_pushes = 0;
uint64_t g_cut = 0;   // the refreshes that found more props in reach than the list holds
uint32_t g_falls = 0; // the marked props that moved down

// Why a move of a prop, within this player's reach or a marked one's, was not taken as a push: counted per reason and said
// at the first three and each doubling, so a push that opened no claim or row names the test that stopped it.
enum class Skip : uint8_t { NotPushable, Parked, ClaimNotSent, Driven, Capped, NotCoasted, kCount };
constexpr const char* kSkipName[] = {"not a prop this lane pushes (unkeyed, held, a vehicle's or on one)",
                                     "a stream moves the copy", "no claim was sent (held off, open or refused)",
                                     "a row already streams it", "the coast cap is reached", "the coast opened no row"};
uint32_t g_skips[static_cast<size_t>(Skip::kCount)] = {};

void NoteSkip(Skip why, void* actor) {
    uint32_t& n = g_skips[static_cast<size_t>(why)];
    ++n;
    if (n <= 3 || (n & (n - 1)) == 0)
        UE_LOGI("body_push: a move of '%ls' %p was not taken as a push: %s (#%u)",
                R::ClassNameOf(actor).c_str(), actor, kSkipName[static_cast<size_t>(why)], n);
}

// This peer's own player's body: the only one a push is read from. A push is the pusher's own contact on the pusher's own peer
// (MTA's push is the local player's contact, CClientGame.cpp:4712-4733); a puppet's contact on the peer that shows it is not
// claimed, so the wrong peer never syncs the prop.
struct Body {
    FVector at{};
    bool have = false;
};

void ReadBody(Body& b) {
    void* me = coop::players::Registry::Get().Local();
    b.have = me && E::TryGetRootLocationRaw(me, b.at);
}

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

// The squared distance from `at` to this peer's own body; large when it is not read.
float BodyCm2(const Body& b, const FVector& at) { return b.have ? Dist2(at, b.at) : 1.0e18f; }

struct ListCtx {
    const Body* body;
    std::vector<Watched>* out;
    void* world;
};

void EachProp(void* ctx, void* obj, int32_t) {
    auto* c = static_cast<ListCtx*>(ctx);
    if (ue_wrap::world_identity::WorldOf(obj) != c->world) return;   // another world's, and the class default objects
    FVector loc{};
    FRotator rot{};
    if (!E::TryGetRootPoseRaw(obj, loc, rot)) return;
    const float near2 = BodyCm2(*c->body, loc);
    if (near2 > kListCm * kListCm) return;
    Watched w;
    w.ref.Set(obj);
    w.loc = loc;
    w.rot = rot;
    w.nearestCm2 = near2;
    c->out->push_back(w);
}

void RefreshClasses() {
    const uint64_t version = ue_wrap::object_index::ClassSetVersion();
    if (version == g_classVersion) return;
    g_classVersion = version;
    g_classes.clear();
    ue_wrap::object_index::ForEachClass(
        [](void*, void* cls, void*) {
            if (ue_wrap::prop::IsClassDescendantOfProp(cls)) g_classes.push_back(cls);
        },
        nullptr);
}

struct AtvCtx {
    FVector at;
    bool carried = false;
};

void EachAtv(void* ctx, void* atv, int32_t) {
    auto* c = static_cast<AtvCtx*>(ctx);
    FVector root{};
    FRotator rot{};
    if (c->carried || !ue_wrap::atv::IsDriven(atv) || !ue_wrap::atv::GetRootTransform(atv, root, rot)) return;
    if (Dist2(root, c->at) <= kCarryCm * kCarryCm) c->carried = true;
}

// A prop this lane may push: a keyed prop under the one-holder rule, not an ATV (its own lane), nobody holding it, and
// nothing a vehicle carries. A kerfur's or a hand's carry attaches the prop, which the raw pose read never serves, so it
// never reaches here attached; a prop on a driven ATV's bed moves with it and is the vehicle lane's.
bool Pushable(void* actor, const FVector& at) {
    if (!ue_wrap::prop::IsDescendantOfProp(actor) || !coop::prop_hold_claim::IsArbitrated(actor)) return false;
    if (ue_wrap::atv::IsAtv(actor) || coop::prop_drive_host::InAHand(actor)) return false;
    ue_wrap::ScopedWalkTimer walk{"body_push:atvs"};
    AtvCtx atvs{at};
    ue_wrap::atv::ForEachAtv(&EachAtv, &atvs);
    return !atvs.carried;
}

// A prop that moved more down than sideways fell: a hand let go of it, it was born in the air, a shelf gave way. Gravity
// moved it and no body did, and the host's own coasts (a let-go's, a birth's) carry that fall.
bool Fell(const FVector& from, const FVector& to) {
    const float dx = to.X - from.X, dy = to.Y - from.Y, dz = to.Z - from.Z;
    return dz < 0.f && dz * dz > dx * dx + dy * dy;
}

bool Moved(const FVector& from, const FRotator& fromRot, const FVector& to, const FRotator& toRot) {
    return Dist2(to, from) > kMoveCm * kMoveCm || ue_wrap::engine::RotatorAngleDeg(toRot, fromRot) > kTurnDeg;
}

// The body-push drill's host red arm: a push is seen and never streamed by the host. Resolved once.
bool PushOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::body_push_off);
    return off;
}

// The body-push drill's client red arm: this client's push sends no claim, so each body moves its own copy. Resolved once.
bool ClaimOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::body_push_claim_off);
    return off;
}

// The nearest kListCap of the props in reach, as the list: said when the cap cuts, at the first three and each doubling.
void KeepNearest(std::vector<Watched>& fresh) {
    if (fresh.size() <= kListCap) return;
    std::nth_element(fresh.begin(), fresh.begin() + kListCap, fresh.end(),
                     [](const Watched& a, const Watched& b) { return a.nearestCm2 < b.nearestCm2; });
    const uint64_t n = ++g_cut;
    if (n <= 3 || (n & (n - 1)) == 0)
        UE_LOGI("body_push: %zu props within %.0f cm of a body, watching the nearest %zu; cut %llu time(s) this session",
                fresh.size(), kListCm, kListCap, static_cast<unsigned long long>(n));
    fresh.resize(kListCap);
}

// The push itself: the host coasts the prop, a client claims its syncing. A prop a row already streams has its source, and a
// client's claim for it is judged by prop_syncer_host::OnClaim, which takes a row that only coasts.
void TakeAsPush(bool isHost, void* actor, const FVector& at) {
    if (isHost) {
        if (coop::prop_drive_host::IsDriven(actor)) { NoteSkip(Skip::Driven, actor); return; }
        if (!Pushable(actor, at)) { NoteSkip(Skip::NotPushable, actor); return; }
        if (PushOff()) return;
        if (coop::prop_drive_host::CoastCapReached(actor, "body push")) { NoteSkip(Skip::Capped, actor); return; }
        if (!coop::prop_drive_host::Coast(actor, "body push", coop::prop_drive_host::CoastCause::BodyPush)) {
            NoteSkip(Skip::NotCoasted, actor);
            return;
        }
        ++g_pushes;
        if (g_pushes == 1 || (g_pushes % 50) == 0)
            UE_LOGI("body_push: a body pushed '%ls' %p -- the host coasts it (#%u)", R::ClassNameOf(actor).c_str(), actor,
                    g_pushes);
    } else {
        // This client's own player walked into it: the player who bumps an unsynced prop syncs it (MTA's push, the
        // server's CUnoccupiedVehicleSync.cpp:476-509); the host judges the claim.
        if (!Pushable(actor, at)) { NoteSkip(Skip::NotPushable, actor); return; }
        if (coop::prop_drive_stream::IsParked(actor)) { NoteSkip(Skip::Parked, actor); return; }
        if (ClaimOff()) return;
        if (!coop::prop_syncer::Claim(actor, coop::net::PropSyncReason::BodyPush)) {
            NoteSkip(Skip::ClaimNotSent, actor);   // held off, open or refused
            return;
        }
        ++g_pushes;
        if (g_pushes == 1 || (g_pushes % 50) == 0)
            UE_LOGI("body_push: this player pushed '%ls' %p -- this peer syncs it (#%u)", R::ClassNameOf(actor).c_str(),
                    actor, g_pushes);
    }
}

// Each mark read once. A sleeping body wakes when the player's body that touched it leaves, so sleep drops a mark only
// with no player beside the prop.
void ReadMarks(bool isHost) {
    for (auto it = g_marks.begin(); it != g_marks.end();) {
        Mark& m = it->second;
        void* const actor = m.ref.Get();
        FVector loc{};
        FRotator rot{};
        if (!actor || !E::TryGetRootPoseRaw(actor, loc, rot)) {
            it = g_marks.erase(it);
            continue;
        }
        if (isHost ? coop::prop_drive_host::IsDriven(actor) : coop::prop_drive_stream::IsParked(actor)) {
            m.rebase = true;   // a row moves it, not its own body
        } else if (m.rebase) {
            m.loc = loc;
            m.rot = rot;
            m.rebase = false;
        } else if (Moved(m.loc, m.rot, loc, rot)) {
            const bool fell = Fell(m.loc, loc);
            const uint32_t eid = it->first;
            it = g_marks.erase(it);
            if (!fell) continue;
            const uint32_t n = ++g_falls;
            if (n <= 3 || (n & (n - 1)) == 0)
                UE_LOGI("body_push: '%ls' eid=%u that ended beside a player moved down (#%u)", R::ClassNameOf(actor).c_str(),
                        eid, n);
            TakeAsPush(isHost, actor, loc);
            continue;
        } else if (E::ReadActorRootBodyAwake(actor) == 0 && !PlayerBeside(actor, loc)) {
            it = g_marks.erase(it);
            continue;
        }
        ++it;
    }
}

void OnWorldChange() noexcept { g_marks.clear(); }

}  // namespace

void Tick(coop::net::Session& s, bool isHost) {
    UE_ASSERT_GAME_THREAD("body_push::Tick");
    if (!s.connected()) return;
    Body body;
    bool read = false;
    const Clock::time_point now = Clock::now();
    if (now >= g_nextList) {
        g_nextList = now + kListEvery;
        void* world = ue_wrap::world_identity::CurrentWorld();
        if (world) {
            ue_wrap::ScopedWalkTimer walk{"body_push:list"};
            ReadBody(body);
            read = true;
            RefreshClasses();
            std::vector<Watched> fresh;
            ListCtx ctx{&body, &fresh, world};
            for (void* cls : g_classes) ue_wrap::object_index::ForEachInstance(cls, &EachProp, &ctx);
            KeepNearest(fresh);
            // Keep the last read of a prop already watched, so a move across the refresh is not lost.
            for (Watched& f : fresh)
                for (const Watched& old : g_list)
                    if (old.ref.Raw() == f.ref.Raw()) {
                        f.loc = old.loc;
                        f.rot = old.rot;
                        f.rebase = old.rebase;
                    }
            g_list.swap(fresh);
        }
    }
    // A poll, under the rule's own exception: native code announces a body's push and none of our seams sees it. MTA keys
    // the push on the engine's collision between the vehicle and the local player (the client's CClientGame.cpp:4712-4733).
    // Here, with a box dropped on the pushed prop as a known hit and its body's hit-notify flag
    // read on, ReceiveHit counted 0 on the prop and on both pawns (an event its class does not implement never reaches
    // ProcessEvent: docs/coop-dispatch-visibility.md), prop_C's own hit handler counted 0 (the game binds it to the actor's
    // hit event only while its own distance-sleep flag is set, never beside a player), OnComponentHit is a multicast no seam of
    // ours sees, and NotifyHit is native. The body-push drill's HITS lines carry the counts.
    if (now < g_nextRead) return;
    g_nextRead = now + kReadEvery;
    if (!g_marks.empty()) ReadMarks(isHost);
    if (!read) ReadBody(body);
    for (Watched& w : g_list) {
        void* actor = w.ref.Get();
        FVector loc{};
        FRotator rot{};
        if (!actor || !E::TryGetRootPoseRaw(actor, loc, rot)) continue;
        // This peer's own write put the prop here (an End, a correction snap): the pose is the new anchor, no push.
        if (w.rebase) {
            w.loc = loc;
            w.rot = rot;
            w.rebase = false;
            continue;
        }
        // The move is from an anchor, not from the last read: a prop slid at under 3 cm per read (a heavy one a pawn shoves)
        // would otherwise never be a push. The anchor follows a prop that no body is near and is re-set by each move read.
        const bool moved = Moved(w.loc, w.rot, loc, rot);
        const bool fell = moved && Fell(w.loc, loc);
        if (moved || BodyCm2(body, loc) > kTouchCm * kTouchCm) {
            w.loc = loc;
            w.rot = rot;
        }
        if (!moved || fell) continue;
        if (BodyCm2(body, loc) > kTouchCm * kTouchCm) continue;   // this peer's own body alone pushes
        TakeAsPush(isHost, actor, loc);
    }
}

void MarkBeside(uint32_t eid, void* actor) {
    UE_ASSERT_GAME_THREAD("body_push::MarkBeside");
    static const bool s_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    if (!s_listening) return;
    Mark& m = g_marks[eid];
    m.ref.Set(actor);
    m.rebase = true;
}

bool PlayerBeside(void* actor, const FVector& at) {
    UE_ASSERT_GAME_THREAD("body_push::PlayerBeside");
    namespace PL = coop::players;
    PL::Registry& players = PL::Registry::Get();
    Body body;
    ReadBody(body);
    bool beside = false;
    if (BodyCm2(body, at) <= kTouchCm * kTouchCm) {
        bool lying = false, dead = false;
        beside = E::ReadMainPlayerRagdollState(players.Local(), lying, dead) && !lying && !dead;
    }
    for (uint8_t slot = 0; !beside && slot < PL::kMaxPeers; ++slot) {
        coop::RemotePlayer* const peer = players.Puppet(slot);
        if (!peer || !peer->valid() || !peer->HasPose()) continue;
        if (players.LifeOf(slot) != PL::PuppetLife::Alive || peer->IsRagdollDisplayed()) continue;
        Body puppet;
        puppet.have = E::TryGetRootLocationRaw(peer->GetActor(), puppet.at);
        beside = BodyCm2(puppet, at) <= kTouchCm * kTouchCm;
    }
    return beside && Pushable(actor, at);
}

void Rebase(void* actor) {
    for (auto& row : g_marks)
        if (row.second.ref.Raw() == actor) row.second.rebase = true;
    for (Watched& w : g_list)
        if (w.ref.Raw() == actor) {
            w.rebase = true;
            return;
        }
}

void OnDisconnect() {
    if (g_pushes) UE_LOGI("body_push: session end -- %u pushes taken", g_pushes);
    g_pushes = 0;
    g_cut = 0;
    g_falls = 0;
    for (uint32_t& n : g_skips) n = 0;
    g_marks.clear();
    g_list.clear();
    g_classes.clear();
    g_classVersion = ~0ull;
    g_nextList = g_nextRead = Clock::time_point{};
}

}  // namespace coop::props::body_push
