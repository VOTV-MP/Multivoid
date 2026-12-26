// coop/items/hook_sync.cpp -- the owner half, the mirrors and the brain-park. The handoff at the
// anchor is hook_anchor.cpp; see the header for the authority split both halves share.

#include "coop/items/hook_sync.h"

#include "coop/dev/end_red.h"                 // [dev] end_drill's mute of the end handler
#include "coop/element/death_seam.h"          // an own hook's and a mirror's end of play
#include "coop/items/hook_anchor.h"
#include "coop/items/hook_constraint.h"       // the tie lives on the host: bites, breaks
#include "coop/items/hook_retrieve.h"        // an anchored hook taken back with the use key
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"           // WireKeyFromString: the bite descriptor
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/slot_mask.h"
#include "coop/props/prop_element_tracker.h"  // GetPropElementIdForActor: the host's own eid
#include "coop/props/remote_prop.h"           // ResolveMirrorEidByActor: the eid a client's copy carries

#include "ue_wrap/actors/hook.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include "hook_sync_detail.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::hook_sync {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace H  = ue_wrap::hook;
namespace PR = ue_wrap::prop;

// hook_C::ReceiveTick, the seam the lane cancels a mirror's Blueprint body at. ONE registration covers every Kind: hook_C is the
// only one of the four classes that declares ReceiveTick, so they share its UFunction, and it must be resolved on hook_C because
// FindFunction is exact-owner. A cancel and not a tick disable alone: the tick registers inside FinishSpawningActor and a disable
// can only land after it, and one frame of that body on a mirror writes the VIEWING peer's own movement velocity toward someone
// else's hook and flips them into a fall; a quiet hook also costs eight component-location dispatches a frame.
UE_FACT_FN(kRowReceiveTick, "hook_sync", L"hook_C", L"ReceiveTick", Declared);

namespace detail {
namespace {
std::atomic<coop::net::Session*> g_session{nullptr};
std::vector<Owned>               g_owned;
std::unordered_map<Key, Mirror>  g_mirrors;
std::vector<void*>               g_mirrorActors;
}  // namespace

coop::net::Session*              Session()      { return g_session.load(std::memory_order_acquire); }
std::vector<Owned>&              OwnedHooks()   { return g_owned; }
std::unordered_map<Key, Mirror>& Mirrors()      { return g_mirrors; }
std::vector<void*>&              MirrorActors() { return g_mirrorActors; }

void SetSession(coop::net::Session* s) { g_session.store(s, std::memory_order_release); }

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void NoteMirrorActor(void* actor, bool add) {
    if (!actor) return;
    for (size_t i = 0; i < g_mirrorActors.size(); ++i) {
        if (g_mirrorActors[i] != actor) continue;
        if (!add) g_mirrorActors.erase(g_mirrorActors.begin() + static_cast<ptrdiff_t>(i));
        return;  // already present when adding: the index is a set
    }
    if (add) g_mirrorActors.push_back(actor);
}

bool AttachTailToSlotBody(void* mirror, uint8_t slot) {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    void* body = rp ? rp->GetActor() : nullptr;
    if (!body) return false;
    return H::AttachTailTo(mirror, body);
}

}  // namespace detail

using namespace detail;

namespace {

// The driver's own beat. The POLL is per-hook and slower than this -- see kPollFlyingMs below.
constexpr uint64_t kDriverMs    = 50;
// Reading a hook's head is two ProcessEvent dispatches, so the poll is gated and the gate's clock
// bumps whether or not anything was sent. atv_sync carries a comment about what happens when it
// does not: bumped only on a send, a quiet entity's clock stays stale and the gate then runs its
// dispatches at the pump rate. 20 Hz in flight -- about a second, and the only phase where the head
// moves fast -- and 4 Hz otherwise, which is owner_entity_sync's own cadence.
constexpr uint64_t kPollFlyingMs = 50;
constexpr uint64_t kPollRestMs   = 250;
// The re-announce IS the late-joiner delivery, so it has to be shorter than the thing it delivers.
// owner_entity_sync uses 10 s for an entity that lives for minutes; a hook's flight is about a
// second, so a hook could be born and die inside one of those gaps.
constexpr uint64_t kKeepaliveMs  = 2000;
// A player has one activeHook, but a committed hook stays in the table until the host answers and
// they can fire again immediately, so the local table needs a bound too.
constexpr size_t   kMaxOwned     = 8;
// THE WIRE-DRIVEN BOUND, and the one that matters. Mirrors() takes a new (slot, seq) from any peer
// and spawns a real actor for it, so without a per-sender cap one peer walking `seq` freezes every
// other peer -- and HookState is relayed, so it reaches them all. The owner-entity lane closed
// exactly this hole on its own receive path; this lane copied its send-side cap and needed both.
constexpr size_t   kMaxMirrorsPerSlot = 16;
// HOST: a bite the host could not yet reproduce -- the prop or the owner's puppet not here -- is
// asked again on the owner's later states, throttled, and given up on with one line. Twenty tries
// at the keepalive's 2 s is the window a joining owner's world needs; a bite unresolved past it
// names a prop this host does not have.
constexpr uint64_t kBiteRetryMs  = 500;
constexpr uint8_t  kMaxBiteTries = 20;

constexpr float kMoveEpsUU  = 2.0f;
constexpr float kAngEpsDeg  = 1.0f;
constexpr float kDistEps    = 1.0f;

uint16_t g_nextSeq = 0;
bool     g_parkInstalled = false;
bool     g_parkRefused   = false;   // the interceptor table refused: NO mirrors, for the session
void*    g_parkedTickFn  = nullptr; // the UFunction the registration was made on: what the unregister names
uint64_t g_lastDriverMs  = 0;
bool     g_saidOwnedFull = false;   // one line, not one per driver tick
coop::players::SlotMask g_saidSlotFull;   // one line per slot

bool Finite3(float a, float b, float c) {
    return std::isfinite(a) && std::isfinite(b) && std::isfinite(c);
}
bool InWorld(float a, float b, float c) {
    return std::fabs(a) <= coop::net::kMaxCoord && std::fabs(b) <= coop::net::kMaxCoord &&
           std::fabs(c) <= coop::net::kMaxCoord;
}

// ---- the brain-park -----------------------------------------------------------------------------
//
// Cancels the Blueprint tick body for OUR mirrors only. Every peer holds its own real hooks and
// other peers' mirrors in the same class at the same time, so the gate is per-ACTOR, never
// per-role. What one frame of that body does to a viewer is write their own movement velocity
// toward someone else's hook and kick them into a fall.
bool OnHookReceiveTickPre(void* self, void* /*params*/) {
    for (void* a : MirrorActors())
        if (a == self) return true;   // cancel
    return false;
}

// The bite descriptor: what the head is tied to, so the HOST can build this hook's constraint on
// its own copy of it (coop/items/hook_constraint). Only a keyed actor can be named across peers;
// a wall or the landscape has no key and needs no host constraint, since a tie to one pulls
// nothing but this player. Built once per bitten actor: the key, the component name and the
// element id hold for as long as the head does, so a later send is a pointer compare and a
// liveness read. The actor is answered by its own reference once seen; a pointer seen for the
// first time is probed bare, once.
void RefreshBite(Owned& o, void* hookActor, const H::State& st, coop::net::Session& s) {
    H::Bite b{};
    if (!st.attachedA || !H::ReadBite(hookActor, b) || !b.actor || !b.component) {
        o.biteActor = nullptr;
        o.biteRef.Reset();
        o.biteValid = false;
        return;
    }
    if (b.actor == o.biteActor) {
        if (!o.biteRef.Alive()) o.biteValid = false;   // the prop died under the head
        return;
    }
    o.biteActor = b.actor;
    o.biteValid = false;
    if (!R::IsLive(b.actor)) { o.biteRef.Reset(); return; }
    o.biteRef.Set(b.actor);
    std::wstring key = PR::GetInteractableKeyString(b.actor);
    if (key.empty() || key == L"None") key = PR::GetActorSaveKeyString(b.actor);
    if (key.empty() || key == L"None") return;   // keyless: world geometry
    coop::net::WireKeyFromString(key, o.biteKey);
    coop::net::WireKeyFromString(R::ToString(R::NameOf(b.component)), o.biteComponent);
    const coop::element::ElementId eid =
        s.role() == coop::net::Role::Host
            ? coop::prop_element_tracker::GetPropElementIdForActor(b.actor)
            : coop::remote_prop::ResolveMirrorEidByActor(b.actor);
    o.biteEid   = (eid == coop::element::kInvalidId) ? 0u : static_cast<uint32_t>(eid);
    o.biteValid = true;
    UE_LOGI("hook_sync: OWN seq=%u bit '%ls' (%ls, eid %u, %s) -- named on the wire so the host "
            "ties it", (unsigned)o.seq, key.c_str(), R::ToString(R::NameOf(b.component)).c_str(),
            o.biteEid, b.thrown ? "thrown" : "planted");
}

void SendState(Owned& o, const H::State& st, void* hookActor) {
    auto* s = Session();
    if (!s) return;
    coop::net::HookStatePayload p{};
    p.seq     = o.seq;
    p.classId = static_cast<uint8_t>(o.kind);
    p.ax = st.aLoc.X; p.ay = st.aLoc.Y; p.az = st.aLoc.Z;
    p.aPitch = st.aRot.Pitch; p.aYaw = st.aRot.Yaw; p.aRoll = st.aRot.Roll;
    p.dist = st.dist;
    RefreshBite(o, hookActor, st, *s);
    if (o.biteValid) {
        H::Bite b{};
        H::ReadBite(hookActor, b);
        p.biteKey       = o.biteKey;
        p.biteComponent = o.biteComponent;
        p.biteEid       = o.biteEid;
        p.blx = b.localHead.X; p.bly = b.localHead.Y; p.blz = b.localHead.Z;
        // attach_a faces the hook down the surface normal, and the head then rides what it bit,
        // so the actor's forward is the negated normal for as long as the bite holds.
        const ue_wrap::FVector fwd = E::GetActorForwardVector(hookActor);
        p.bnx = -fwd.X; p.bny = -fwd.Y; p.bnz = -fwd.Z;
        p.flags = static_cast<uint8_t>(coop::net::kHookStateBitten |
                                       (b.thrown ? coop::net::kHookStateThrown : 0));
    }
    s->SendReliable(coop::net::ReliableKind::HookState, &p, sizeof(p));
}

// Row `i` of an own hook that has ended: its death is announced to the peers whose world is up, if there are any,
// and the row goes. A guest still loading holds no copy. False when none of them got the send: the row stays.
bool DropOwned(size_t i) {
    auto* s = Session();
    const bool told = s && s->connected() && s->AnyWorldReadyPeer();
    coop::net::HookDestroyPayload d{};
    d.seq = OwnedHooks()[i].seq;
    if (told && !s->SendReliable(coop::net::ReliableKind::HookDestroy, &d, sizeof(d))) return false;
    UE_LOGI("hook_sync: OWN seq=%u died -- %s", (unsigned)d.seq,
            told ? "destroy announced" : "forgotten, no peer holds it");
    OwnedHooks().erase(OwnedHooks().begin() + static_cast<ptrdiff_t>(i));
    g_saidOwnedFull = false;
    return true;
}

// The end of play of a hook_C or a class beneath it, handed out by the death seam's drain: a mirror leaves the
// table and the park's index, an own hook is announced dead. A mirror this lane destroys itself is out of the
// table by then.
void OnHookEnd(const coop::element::death_seam::ActorEnd& end) {
    namespace ER = coop::dev::end_red;
    if (ER::Armed() && ER::Is(ER::Red::Hook, end.actor)) return;   // [dev] end_drill's control
    for (auto it = Mirrors().begin(); it != Mirrors().end(); ++it) {
        if (it->second.ref.Raw() != end.actor || it->second.ref.Idx() != end.actorIndex) continue;
        NoteMirrorActor(end.actor, false);
        Mirrors().erase(it);
        return;
    }
    for (size_t i = 0; i < OwnedHooks().size(); ++i) {
        Owned& o = OwnedHooks()[i];
        if (o.ended || o.ref.Raw() != end.actor || o.ref.Idx() != end.actorIndex) continue;
        // A lost destroy is a permanent ghost, so a refused one stays and the driver sends it again.
        if (!DropOwned(i)) o.ended = true;
        return;
    }
}

// The phase never leaves this machine: it decides WHEN the owner sends, and a display mirror
// renders the same whatever phase it is in.
uint8_t PhaseOf(const H::State& s) {
    return static_cast<uint8_t>((s.thrown ? 1 : 0) | (s.attachedA ? 2 : 0) |
                                (s.playerHooked ? 4 : 0));
}

bool Changed(const H::State& a, const H::State& b) {
    if (PhaseOf(a) != PhaseOf(b)) return true;
    if (std::fabs(a.dist - b.dist) > kDistEps) return true;
    if (std::fabs(a.aLoc.X - b.aLoc.X) > kMoveEpsUU) return true;
    if (std::fabs(a.aLoc.Y - b.aLoc.Y) > kMoveEpsUU) return true;
    if (std::fabs(a.aLoc.Z - b.aLoc.Z) > kMoveEpsUU) return true;
    if (std::fabs(a.aRot.Pitch - b.aRot.Pitch) > kAngEpsDeg) return true;
    if (std::fabs(a.aRot.Yaw   - b.aRot.Yaw)   > kAngEpsDeg) return true;
    if (std::fabs(a.aRot.Roll  - b.aRot.Roll)  > kAngEpsDeg) return true;
    return false;
}

bool AlreadyOwned(void* actor) {
    for (const auto& o : OwnedHooks())
        if (o.ref.Raw() == actor) return true;
    return false;
}

void TickOwner(uint64_t now) {
    void* local = coop::players::Registry::Get().Local();
    if (!local) return;

    // The field outlives its hook by two real paths: prop_hook_C returns without clearing it when
    // the hook is already invalid, and attach_a/attach_b destroy the hook on their reject set
    // without telling the player. It names a hook marked for death until the next garbage collection,
    // which clears a player's reference to one, so what the field names is never freed memory and the
    // liveness probe below may read it.
    void* ah = H::ActiveHookOf(local);
    const bool known = ah && AlreadyOwned(ah);
    if (ah && !known && !R::IsLive(ah)) ah = nullptr;

    if (ah && !known && H::KindOf(ah) != H::Kind::Count) {
        if (OwnedHooks().size() >= kMaxOwned) {
            if (!g_saidOwnedFull) {
                g_saidOwnedFull = true;
                UE_LOGW("hook_sync: %zu owned hooks already tracked -- not taking another. Said "
                        "once; the condition persists while the player holds an untracked hook.",
                        OwnedHooks().size());
            }
        } else {
            Owned o;
            o.ref.Set(ah);
            o.seq  = ++g_nextSeq ? g_nextSeq : ++g_nextSeq;  // seq 0 is not a legal identity
            o.kind = H::KindOf(ah);
            OwnedHooks().push_back(o);
            g_saidOwnedFull = false;
            UE_LOGI("hook_sync: OWN seq=%u kind=%u actor=%p -- tracking",
                    o.seq, (unsigned)o.kind, ah);
        }
    }

    for (size_t i = 0; i < OwnedHooks().size();) {
        Owned& o = OwnedHooks()[i];
        if (o.ended) {   // no state is left to send: only its death
            if (!DropOwned(i)) ++i;
            continue;
        }
        void* a = o.ref.Get();
        if (!a) { ++i; continue; }          // nothing is read off a dead actor; its end of play drops the row
        if (o.committed) { ++i; continue; }  // handed to the host; it answers with HookAnchored

        const uint64_t period = o.last.thrown ? kPollFlyingMs : kPollRestMs;
        if (now - o.lastPollMs < period) { ++i; continue; }
        o.lastPollMs = now;   // unconditional, whether or not anything is sent

        H::State st{};
        if (!H::ReadState(a, st)) { ++i; continue; }

        // The game let go of it. Anchored (both ends bitten) is the handoff; anything else is a
        // hook that is about to die, which its end of play will tell.
        if (a != ah && st.attachedA && st.attachedB) {
            const coop::hook_anchor::CommitResult r =
                coop::hook_anchor::SendCommit(o.seq, o.kind, a);
            if (r == coop::hook_anchor::CommitResult::AdoptedLocally) {
                // The host IS the arbiter, so there is no round trip: the row moves to the adopted
                // table in the same breath instead of waiting for an answer a host never sends
                // itself. Without this a host-fired hook never hands over at all.
                OwnedHooks().erase(OwnedHooks().begin() + static_cast<ptrdiff_t>(i));
                g_saidOwnedFull = false;
                continue;
            }
            if (r == coop::hook_anchor::CommitResult::Sent) {
                o.committed = true;
                UE_LOGI("hook_sync: OWN seq=%u anchored -- commit sent, waiting for the host", o.seq);
            }
            ++i;
            continue;
        }

        if (Changed(st, o.last) || now - o.lastSendMs >= kKeepaliveMs) {
            SendState(o, st, a);
            o.last       = st;
            o.lastSendMs = now;
        }
        ++i;
    }
}

size_t MirrorsForSlot(uint8_t slot) {
    size_t n = 0;
    for (const auto& kv : Mirrors())
        if (SlotOf(kv.first) == slot) ++n;
    return n;
}

}  // namespace

namespace detail {

void* InstallMirror(Key key, H::Kind kind, const ue_wrap::FVector& aLoc,
                    const ue_wrap::FRotator& aRot, bool anchored) {
    // NO PARK, NO MIRRORS. The interceptor facility's own header says a guard that cannot register
    // fails in the direction of a mirror the authority still owns -- which here is a hook that
    // reels the viewing peer's own player. An invisible hook is the state before this lane existed;
    // a ticking one is worse than that.
    if (g_parkRefused || !g_parkInstalled) return nullptr;

    DropMirror(key);
    void* m = H::SpawnMirror(kind, aLoc, aRot);
    if (!m) return nullptr;
    Mirror row;
    row.ref.Set(m);
    row.kind     = kind;
    row.anchored = anchored;
    Mirrors()[key] = row;
    NoteMirrorActor(m, true);
    return m;
}

void DropMirror(Key key) {
    auto it = Mirrors().find(key);
    if (it == Mirrors().end()) return;
    void* a = it->second.ref.Get();
    NoteMirrorActor(it->second.ref.Raw(), false);
    Mirrors().erase(it);
    if (a) E::DestroyActor(a);
}

bool DropOwnedBySeq(uint16_t seq) {
    for (size_t i = 0; i < OwnedHooks().size(); ++i) {
        if (OwnedHooks()[i].seq != seq) continue;
        if (void* a = OwnedHooks()[i].ref.Get()) E::DestroyActor(a);
        OwnedHooks().erase(OwnedHooks().begin() + static_cast<ptrdiff_t>(i));
        g_saidOwnedFull = false;
        return true;
    }
    return false;
}

}  // namespace detail

void Install(coop::net::Session* session) {
    if (!GT::IsGameThread()) return;
    detail::SetSession(session);
    coop::hook_anchor::Install(session);
    coop::hook_retrieve::Install(session);
    coop::hook_constraint::Install(session);
    detail::RegisterWorldHooksScan();
    // hook_C's end of play covers its subclasses, hook_flesh_C and rope_C. Asked again until it is taken.
    namespace DS = coop::element::death_seam;
    static bool s_endsHeard = false;
    if (!s_endsHeard) s_endsHeard = DS::Install() && DS::SubscribeClass(L"hook_C", &OnHookEnd);
    if (g_parkInstalled || g_parkRefused) return;
    if (!H::EnsureResolved()) return;  // retried from Tick while the class loads
    const ue_wrap::facts::Resolved tickFn = ue_wrap::facts::Resolve(kRowReceiveTick);
    if (!tickFn) return;
    if (!GT::RegisterInterceptor(tickFn, &OnHookReceiveTickPre)) {
        g_parkRefused = true;
        UE_LOGE("hook_sync: RegisterInterceptor(hook_C::ReceiveTick) FAILED -- the interceptor "
                "table is full. The lane will create NO mirrors this session: an unparked mirror "
                "reels the viewing peer's own player and kicks them into a fall, which is worse "
                "than a hook nobody else can see.");
        return;
    }
    g_parkInstalled = true;
    g_parkedTickFn = tickFn.Fn();
    UE_LOGI("hook_sync: installed -- hook_C::ReceiveTick PRE-interceptor (per-actor mirror gate)");
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = detail::Session();
    if (!s || !s->connected()) return;
    const uint64_t now = detail::NowMs();
    if (now - g_lastDriverMs < kDriverMs) return;
    g_lastDriverMs = now;

    if (!g_parkInstalled && !g_parkRefused) Install(s);
    // Before this lane's own resolve gate: the watch needs the hook class names and the gate's name
    // resolve, not the member table.
    if (!H::EnsureResolved()) return;

    TickOwner(now);
    coop::hook_anchor::SweepAssemblies(now);
    if (s->role() == coop::net::Role::Host) detail::TickPropClaims();
}

void OnStateMsg(const coop::net::HookStatePayload& p, int senderPeerSlot) {
    if (!GT::IsGameThread()) return;
    // A posted receiver can drain AFTER the teardown has run, and an actor spawned then lingers
    // into single-player -- the one thing the teardown exists to prevent.
    auto* s = detail::Session();
    if (!s || !s->connected()) return;
    if (senderPeerSlot < 0 || senderPeerSlot >= coop::players::kMaxPeers) return;
    if (p.seq == 0) return;                                   // not a legal identity
    if (p.classId >= static_cast<uint8_t>(H::Kind::Count)) return;
    if (!Finite3(p.ax, p.ay, p.az) || !InWorld(p.ax, p.ay, p.az)) return;
    if (!Finite3(p.aPitch, p.aYaw, p.aRoll)) return;
    if (!std::isfinite(p.dist) || p.dist < 0.f || p.dist > coop::net::kMaxCoord) return;
    if ((p.flags & coop::net::kHookStateBitten) &&
        (!Finite3(p.blx, p.bly, p.blz) || !Finite3(p.bnx, p.bny, p.bnz))) return;
    if (senderPeerSlot == coop::players::Registry::Get().LocalPeerId()) return;  // never our own
    if (!H::EnsureResolved()) return;

    const uint8_t slot = static_cast<uint8_t>(senderPeerSlot);
    // The owner-phase space only. An anchored hook is the host's, and a former owner's stale or
    // forged state must not drive or replace it.
    const Key key = MakeKey(slot, p.seq, /*anchored=*/false);
    const ue_wrap::FVector  loc{p.ax, p.ay, p.az};
    const ue_wrap::FRotator rot{p.aPitch, p.aYaw, p.aRoll};

    auto it = Mirrors().find(key);
    if (it == Mirrors().end() || !it->second.ref.Alive()) {
        if (MirrorsForSlot(slot) >= kMaxMirrorsPerSlot) {
            if (!g_saidSlotFull.Has(slot)) {
                g_saidSlotFull.Set(slot);
                UE_LOGW("hook_sync: slot %u is at the %zu-mirror ceiling -- refusing to spawn "
                        "another. One peer must not be able to walk its sequence and make every "
                        "other peer spawn actors.", (unsigned)slot, kMaxMirrorsPerSlot);
            }
            return;
        }
        void* m = InstallMirror(key, static_cast<H::Kind>(p.classId), loc, rot, /*anchored=*/false);
        if (!m) return;
        H::DriveMirror(m, loc, rot, p.dist);
        it = Mirrors().find(key);
        if (it == Mirrors().end()) return;
        it->second.tailAttached = AttachTailToSlotBody(m, slot);
    }
    Mirror& row = it->second;
    row.biteEid = (p.flags & coop::net::kHookStateBitten) ? p.biteEid : 0u;
    void* m = row.ref.Get();
    if (!m) return;

    // HOST: the owner named what its head bit, so this mirror gets the game's own constraint
    // against the host's copy of it -- and from then on derives its head pose from that actor.
    if (s->role() == coop::net::Role::Host && !row.bitten &&
        (p.flags & coop::net::kHookStateBitten) && row.biteTries < kMaxBiteTries) {
        const uint64_t now = detail::NowMs();
        if (now >= row.nextBiteMs) {
            row.nextBiteMs = now + kBiteRetryMs;
            const coop::hook_constraint::BiteResult r =
                coop::hook_constraint::BiteMirror(m, slot, p);
            if (r == coop::hook_constraint::BiteResult::Tied) {
                row.bitten = true;
            } else if (r == coop::hook_constraint::BiteResult::Refused) {
                row.biteTries = kMaxBiteTries;
                UE_LOGW("hook_sync: slot %u seq %u -- the bite could not be reproduced here; the "
                        "mirror stays wire-driven and the prop it bit is not streamed for it",
                        (unsigned)slot, (unsigned)p.seq);
            } else if (++row.biteTries == kMaxBiteTries) {
                UE_LOGW("hook_sync: slot %u seq %u -- the bitten actor never resolved on this host "
                        "in %u tries; the mirror stays wire-driven", (unsigned)slot,
                        (unsigned)p.seq, (unsigned)kMaxBiteTries);
            }
            // attach_a destroys the hook it runs on for its reject set, as it would the owner's
            // own; the row goes with it and the owner's next state builds a fresh mirror.
            if (!row.ref.Alive()) {
                NoteMirrorActor(row.ref.Raw(), false);
                Mirrors().erase(it);
                return;
            }
        }
    }
    if (row.bitten) {
        // The head rides what it bit and the tail is on the owner's puppet: attach_a did both.
        // Only the reel still crosses.
        H::SetMirrorLength(m, p.dist);
        return;
    }
    H::DriveMirror(m, loc, rot, p.dist);
    // The retry an earlier draft only claimed: a puppet that had not spawned when the mirror was
    // built leaves the cable's far end on the mirror's own root, and the update branch drove the
    // head and never looked again.
    if (!row.tailAttached) row.tailAttached = AttachTailToSlotBody(m, slot);
}

void OnDestroyMsg(const coop::net::HookDestroyPayload& p, int senderPeerSlot) {
    if (!GT::IsGameThread()) return;
    if (senderPeerSlot < 0 || senderPeerSlot >= coop::players::kMaxPeers) return;
    if (p.seq == 0) return;

    // Only the HOST (transport slot 0) may speak for another slot. Without the second half of this
    // term any peer could name any other and delete its hooks on every machine -- the sibling
    // owner-entity lane carries the same guard for the same reason, and this lane lost half of it
    // on the way across.
    uint8_t slot = static_cast<uint8_t>(senderPeerSlot);
    if (p.originSlot != 0 && senderPeerSlot == 0) slot = p.originSlot;
    if (slot >= coop::players::kMaxPeers) return;

    DropMirror(MakeKey(slot, p.seq, /*anchored=*/false));  // the owner-phase space: an anchored hook ends by HookRetrieve

    // And if the hook it names is OURS, the local actor goes with it. This is what makes the
    // host's refusal of a commit mean something: without it the owner keeps a real hook that every
    // other peer has dropped, which is precisely the ghost the refusal is meant to prevent.
    if (slot == coop::players::Registry::Get().LocalPeerId()) {
        if (DropOwnedBySeq(p.seq)) {
            UE_LOGW("hook_sync: the host retired our own hook seq=%u -- the local actor went with "
                    "it, so nobody is left holding a hook the others cannot see", (unsigned)p.seq);
        }
    }
}

bool HasMirrorFrom(int ownerSlot, bool tied) {
    if (!GT::IsGameThread() || ownerSlot < 0 || ownerSlot >= coop::players::kMaxPeers) return false;
    for (const auto& kv : Mirrors()) {
        if (SlotOf(kv.first) != static_cast<uint8_t>(ownerSlot) || !kv.second.ref.Alive()) continue;
        if (!tied || kv.second.bitten) return true;
    }
    return false;
}

uint32_t BittenEidFrom(int ownerSlot) {
    if (!GT::IsGameThread() || ownerSlot < 0 || ownerSlot >= coop::players::kMaxPeers) return 0;
    for (const auto& kv : Mirrors()) {
        if (SlotOf(kv.first) != static_cast<uint8_t>(ownerSlot) || !kv.second.ref.Alive()) continue;
        if (kv.second.biteEid != 0) return kv.second.biteEid;
    }
    return 0;
}

void OnPeerLeftSlot(int slot) {
    if (!GT::IsGameThread() || slot < 0 || slot >= coop::players::kMaxPeers) return;
    size_t dropped = 0;
    for (auto it = Mirrors().begin(); it != Mirrors().end();) {
        // Anchored rows belong to the HOST now. A peer leaving has nothing to do with them, and
        // dropping them here would delete a hook that is in the host's save. They live in their own
        // key space, so the slot this peer frees cannot collide with them either.
        if (SlotOf(it->first) != static_cast<uint8_t>(slot) || IsAnchored(it->first)) { ++it; continue; }
        void* a = it->second.ref.Get();
        NoteMirrorActor(it->second.ref.Raw(), false);
        it = Mirrors().erase(it);
        if (a) E::DestroyActor(a);
        ++dropped;
    }
    g_saidSlotFull.Clear(slot);
    coop::hook_anchor::OnPeerLeftSlot(slot);
    coop::hook_retrieve::OnPeerLeftSlot(slot);
    if (dropped) UE_LOGI("hook_sync: slot %d left -- %zu owner-phase mirrors dropped", slot, dropped);
}

void OnDisconnect() {
    // The containers are cleared whatever thread this is. Leaving them loaded carries a dead
    // session's rows into the next one, and a half-cleared state is worse than either end of it.
    const bool gt = GT::IsGameThread();
    if (gt) {
        for (auto& kv : Mirrors())
            if (void* a = kv.second.ref.Get()) E::DestroyActor(a);
    } else {
        UE_LOGW("hook_sync: OnDisconnect off the game thread -- the rows are cleared, but the "
                "mirror actors cannot be destroyed from here and will linger");
    }
    Mirrors().clear();
    MirrorActors().clear();
    OwnedHooks().clear();
    detail::ResetPropClaims();
    g_saidOwnedFull = false;
    g_saidSlotFull.ClearAll();

    // THE PARK AND THE WRAPPER GO BACK TOO. A Blueprint class dies on world unload and its address
    // can be recycled, so a registration left against one would have the table judging whatever
    // takes that address next -- and worse, the installed flag would still be true, so Install
    // could not re-register for the next world while InstallMirror's refusal guard went on passing.
    // The sibling device lanes return their interceptors for exactly this reason.
    if (gt && g_parkInstalled && g_parkedTickFn) GT::UnregisterInterceptor(g_parkedTickFn, &OnHookReceiveTickPre);
    g_parkedTickFn = nullptr;
    g_parkInstalled = false;
    g_parkRefused   = false;

    coop::hook_anchor::OnDisconnect();
    coop::hook_retrieve::OnDisconnect();
    coop::hook_constraint::OnDisconnect();
    detail::SetSession(nullptr);
}

namespace dev {
uint16_t OwnedSeq(const void* actor) {
    for (const auto& o : OwnedHooks())
        if (actor && o.ref.Raw() == actor) return o.seq;
    return 0;
}
bool OwnedPending(uint16_t seq) {
    for (const auto& o : OwnedHooks())
        if (o.seq == seq) return o.ended;
    return false;
}
size_t OwnedCount() { return OwnedHooks().size(); }
void DropOwnedRow(uint16_t seq) {
    for (size_t i = 0; i < OwnedHooks().size(); ++i) {
        if (OwnedHooks()[i].seq != seq) continue;
        if (!DropOwned(i)) OwnedHooks()[i].ended = true;
        return;
    }
}
void* MirrorActor(int ownerSlot, uint16_t seq) {
    const auto it = Mirrors().find(detail::MakeKey(static_cast<uint8_t>(ownerSlot), seq));
    return it != Mirrors().end() ? it->second.ref.Get() : nullptr;
}
bool MirrorHeld(int ownerSlot, uint16_t seq) {
    return Mirrors().count(detail::MakeKey(static_cast<uint8_t>(ownerSlot), seq)) != 0;
}
bool ParkHolds(const void* actor) {
    for (const void* parked : detail::MirrorActors())
        if (parked == actor) return true;
    return false;
}
}  // namespace dev

}  // namespace coop::hook_sync
