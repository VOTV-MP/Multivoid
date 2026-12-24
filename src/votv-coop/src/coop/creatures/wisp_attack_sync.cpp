// coop/creatures/wisp_attack_sync.cpp -- see coop/creatures/wisp_attack_sync.h.

#include "coop/creatures/wisp_attack_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors/NpcMirrors/WaMirrors
#include "coop/element/npc.h"
#include "coop/element/player.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/creatures/npc_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/creatures/wisp_grab_hold.h"
#include "coop/creatures/wisp_tear_mirror.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/actors/wisp.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::wisp_attack_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E = ue_wrap::engine;

// The tear length: the victim ragdolls and the wisp goes this long after the grab, so the tear
// animation plays first. Host-decided; carried in the grab.
constexpr uint32_t kKillDelayMs = 3500;

std::atomic<coop::net::Session*> g_session{nullptr};

std::atomic<bool> g_watchTried{false};

// The two questions the wisp's graph asks about player 0 whoever its target is. canReach gates both the capture and the
// grab's commit; scanForActors re-picks the nearest once a second. Both are answered here while a client is the target.
UE_FACT_FN(kRowCanReach, "wisp_attack_sync", L"killerwisp_C", L"canReach", Declared);
UE_FACT_FN(kRowScan, "wisp_attack_sync", L"killerwisp_C", L"scanForActors", Declared);
constexpr int kReachTag = 1, kScanTag = 2;

std::unordered_set<uint32_t> g_relayed;  // wisp eids whose grab was already relayed
// The grab window: until the deadline the host lifts the wisp, the native kill's signature rise; the pose stream carries
// the lift to every peer, and the attached victim and the held puppet ride. Then the wisp goes.
// The entry holds the actor, not only its eid: the last guest's leave drains the elements, and the wisp still has to go.
struct GrabWindow { ue_wrap::CachedObjRef wisp; uint32_t eid; uint8_t victimSlot; uint64_t deadlineMs; uint64_t lastLiftMs; };
std::vector<GrabWindow> g_grabWindows;
Counters g_counts;  // [dev] what Read() answers; no session's end clears it

// A victim is no candidate again until kTakenMs after its grab: the tear, the game's own ten seconds of death, and some
// twenty awake, a start on a wisp near its bed. A time and not its life: a wisp's kill leaves the health its pose carries
// above 0, so the host does not see that death.
uint64_t g_takenUntil[coop::players::kMaxPeers] = {};
constexpr uint64_t kTakenMs = 35000;

// The aggro selector, the host-authoritative owner of the wisp's Target. While at least one
// player candidate (the host pawn or a live puppet) is inside the native acquire radius and
// visible, we own the wisp's target: a uniform random pick among the eligible (the blueprint's
// own nearest pick made the host the perpetual victim), sticky (the victim is held while it
// stays valid and in range, re-rolled only on death, leaving or going out of range). A target
// written into the field moves nothing: only the blueprint's own scan starts the walk, and it
// starts none for a target already set, so each write is followed by the blueprint's moveToTarg.
// With no eligible player the native scan owns the target, so the kerfur and hound hunting is
// preserved. A documented divergence: natively a kerfur closer than any player would win the
// nearest pick; the selector prefers players whenever one is eligible, since the killer wisp
// is the player-hunting event creature and fairness among players is the point.
struct Aggro { uint8_t slot; void* actor; int32_t idx; void* wisp; };
std::unordered_map<uint32_t, Aggro> g_aggro;

// The two-stage close: the native capture fires at contact, not at the arm radius. Relaying at
// the arm radius killed the victim from 5 m away; now the radius-and-line-of-sight edge only
// arms a closing window, the wisp keeps chasing (its move-to acceptance is a few units) and
// the grab fires at contact, or at the hover timeout with the line of sight re-verified, so a
// blocked hover never kills through a wall; it re-arms when the victim is visible again. The
// closing entry doubles as the arm-edge memory.
struct Closing { void* victim; int32_t victimIdx; uint64_t armedAtMs; };
std::unordered_map<uint32_t, Closing> g_closing;

constexpr float    kAcquireRadius  = 5000.f;  // native scanForActors radius
constexpr float    kKeepRadius     = 5500.f;  // stickiness hysteresis (re-roll past this)
constexpr float    kContactRadius  = 200.f;   // fire the synthetic grab at contact-ish
constexpr uint64_t kCloseTimeoutMs = 2500;    // hovering-wisp fallback -> fire anyway (LOS-gated)
constexpr float    kLiftCmPerSec   = 150.f;   // grab-window rise (~5 m over the 3.5 s tear)
constexpr float    kLiftMaxStepCm  = 50.f;    // per-tick cap (a hitch must not teleport it)

int UniformPick(int n) {
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_int_distribution<int> d(0, n - 1);
    return d(rng);
}

// The NPC-victim death-watch, game thread only. A wisp kills a kerfur or hound through the
// NPC's own damage and death chain, which self-destroys through a virtual call invisible to
// ProcessEvent, so the NPC destroy observer never fires and the mirror would survive as a
// ghost on clients. When a wisp closes on a tracked NPC target its eid is enrolled here; the
// discharge polls liveness and, on death, runs the idempotent NPC destroy body, so the mirror
// despawns. Keyed by victim eid; the actor and index snapshot plus an identity re-check guard
// against pointer recycling.
struct NpcWatch { void* actor; int32_t idx; uint64_t deadlineMs; };
std::unordered_map<uint32_t, NpcWatch> g_npcKillWatch;
constexpr uint64_t kNpcWatchWindowMs = 6000;  // watch a closed-on NPC for death up to 6s, else drop

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// [dev] The wisp_hunt_drill's reds: the graph asks about player 0 as it does alone; a written target is not walked to.
bool AnswerOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::wisp_answer_off);
    return off;
}
bool MoveOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::wisp_move_off);
    return off;
}
int g_firstPick = -1;  // [dev] the slot the next pick takes when it is a candidate, -1 for the roll

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == coop::net::Role::Host;
}

// Whether `wisp`'s graph may not take the host now: this lane's pick is a client, or, with no pick, its target is a puppet
// or a host who is no candidate yet.
bool HostNotItsPrey(void* wisp) {
    for (const auto& [eid, a] : g_aggro)
        if (a.wisp == wisp) return a.slot != coop::players::kPeerIdHost;
    auto& reg = coop::players::Registry::Get();
    ue_wrap::wisp::State st;
    if (!ue_wrap::wisp::ReadState(wisp, st) || !st.target) return false;
    return reg.IsPuppet(st.target) || (reg.IsLocal(st.target) && NowMs() < g_takenUntil[coop::players::kPeerIdHost]);
}

// HOST: canReach traces to player 0 for any player target, so a wisp on a client captured, and then grabbed the host who
// stood near. Then the answer is no: the graph never captures, and this lane closes on the client itself.
sg::Verdict OnCanReachPre(const sg::Call& call) {
    if (!call.object || !call.locals || !IsHost() || AnswerOff() || !HostNotItsPrey(call.object)) return sg::Verdict::Run;
    static void* sFn = nullptr;
    static int32_t sRetOff = -1;
    if (call.function != sFn) {
        sFn = call.function;
        sRetOff = R::FindParamOffset(call.function, L"ReturnValue");
    }
    if (sRetOff < 0) return sg::Verdict::Run;
    *(call.locals + sRetOff) = 0;
    if (call.result) *static_cast<uint8_t*>(call.result) = 0;
    return sg::Verdict::Cancel;
}

// HOST: the scan's whole work is the target and the walk to it, which this lane owns while it holds a pick.
sg::Verdict OnScanPre(const sg::Call& call) {
    if (!call.object || !IsHost() || MoveOff()) return sg::Verdict::Run;
    for (const auto& [eid, a] : g_aggro)
        if (a.wisp == call.object) return sg::Verdict::Cancel;
    return sg::Verdict::Run;
}

// Whether the player of `slot` lives: the host's own by its health and the game's dead flag, a client by its puppet.
bool SlotAlive(uint8_t slot) {
    auto& reg = coop::players::Registry::Get();
    if (slot != coop::players::kPeerIdHost) return reg.LifeOf(slot) == coop::players::PuppetLife::Alive;
    float health = 0.f;
    bool ragdoll = false, dead = false;
    return ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) && health > 0.f &&
           !(E::ReadMainPlayerRagdollState(reg.Local(), ragdoll, dead) && dead);
}

// Whether slot `slot` can be hunted: alive, and not a victim of the last kTakenMs.
bool Huntable(uint8_t slot) {
    return slot < coop::players::kMaxPeers && NowMs() >= g_takenUntil[slot] && SlotAlive(slot);
}

using coop::element::NpcMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// Relay one client-victim grab: the grab to the victim slot, the tear to all, the tear run on
// the host's own wisp, and the window in which it is lifted and after which it goes.
void RelayGrab(coop::net::Session* s, void* wispActor, uint32_t wispEid, void* victimActor) {
    const uint8_t victimSlot = coop::players::Registry::Get().PeerIdOfActor(victimActor);
    if (victimSlot == coop::players::kPeerIdUnknown || victimSlot == coop::players::kPeerIdHost) {
        UE_LOGW("wisp_attack: victim puppet has no client slot (slot=%u) -- not relaying", victimSlot);
        return;
    }
    coop::element::Player* victimEl = coop::players::Registry::Get().GetPlayerElement(victimSlot);
    if (!victimEl) {
        UE_LOGW("wisp_attack: no Player Element for victim slot %u -- not relaying", victimSlot);
        return;
    }
    const uint32_t victimEid = static_cast<uint32_t>(victimEl->GetId());

    coop::net::WispGrabPayload g{};
    g.victimElementId = victimEid;
    g.wispElementId   = wispEid;
    g.killDelayMs     = kKillDelayMs;
    s->SendReliableToSlot(victimSlot, coop::net::ReliableKind::WispGrab, &g, sizeof(g));

    coop::net::WispTearPayload t{};
    t.wispElementId = wispEid;
    t.victimSlot    = victimSlot;
    s->SendReliable(coop::net::ReliableKind::WispTear, &t, sizeof(t));

    // The host does not receive its own broadcast: run the tear on its own wisp directly, and hold
    // the victim's puppet at the socket (third peers do the same on the tear message).
    coop::wisp_tear_mirror::PlayTearOnWisp(wispActor, victimSlot);
    coop::wisp_grab_hold::EngagePuppet(wispEid, victimSlot);

    const uint64_t now = NowMs();
    ue_wrap::CachedObjRef wisp;
    wisp.Set(wispActor);
    g_grabWindows.push_back({wisp, wispEid, victimSlot, now + kKillDelayMs, now});
    ++g_counts.grabsRelayed;
    g_takenUntil[victimSlot] = now + kTakenMs;
    UE_LOGI("wisp_attack: RELAYED grab -- wispEid=%u victimSlot=%u victimEid=%u (WispGrab->slot, "
            "WispTear->all, local tear+hold, lift armed, the wisp goes in %ums)",
            wispEid, victimSlot, victimEid, kKillDelayMs);
}

void DischargeGrabWindows() {
    if (g_grabWindows.empty()) return;
    const uint64_t now = NowMs();
    for (size_t i = 0; i < g_grabWindows.size();) {
        void* const actor = g_grabWindows[i].wisp.Get();   // null once this wisp is gone
        if (now < g_grabWindows[i].deadlineMs) {
            // The grab window still open: lift the wisp, the native kill's signature rise. The pose
            // stream mirrors it everywhere; the attached victim and the held puppet ride the socket
            // up with it. Scaled by elapsed time and step-capped.
            if (actor) {
                const uint64_t last = g_grabWindows[i].lastLiftMs;
                float dz = kLiftCmPerSec * static_cast<float>(now - last) * 0.001f;
                if (dz > kLiftMaxStepCm) dz = kLiftMaxStepCm;
                ue_wrap::FVector loc{};
                if (dz > 0.f && E::TryGetActorLocation(actor, loc)) {   // unread: no lift this tick
                    loc.Z += dz;
                    E::SetActorLocation(actor, loc);
                }
                g_grabWindows[i].lastLiftMs = now;
            }
            ++i;
            continue;
        }
        // The hunt is over: the wisp goes, and its destroy takes every peer's copy, with which each hold of the victim ends.
        if (actor) {
            UE_LOGI("wisp_attack: wisp eid=%u finished its hunt and goes", g_grabWindows[i].eid);
            E::DestroyActor(actor);
            ++g_counts.despawns;
        }
        g_grabWindows.erase(g_grabWindows.begin() + i);
    }
}

// Enrol (or refresh) a wisp-targeted NPC for the death-watch. Snapshot the actor and its
// internal index, so a later death is detectable even after the pointer is collected.
void EnrollNpcKillWatch(uint32_t npcEid, void* npcActor) {
    const uint64_t deadline = NowMs() + kNpcWatchWindowMs;
    auto it = g_npcKillWatch.find(npcEid);
    if (it != g_npcKillWatch.end()) { it->second.deadlineMs = deadline; return; }  // refresh window
    g_npcKillWatch[npcEid] = NpcWatch{npcActor, R::InternalIndexOf(npcActor), deadline};
    UE_LOGI("wisp_attack: watching NPC eid=%u (a wisp closed on it) for a wisp-kill death", npcEid);
}

// Poll the watched NPCs; mirror the death of any that died (the self-destroy the observer
// cannot see), and drop survivors at their deadline.
void DischargeNpcKillWatch() {
    if (g_npcKillWatch.empty()) return;
    const uint64_t now = NowMs();
    for (auto it = g_npcKillWatch.begin(); it != g_npcKillWatch.end();) {
        const uint32_t eid = it->first;
        NpcWatch& w = it->second;
        // The identity re-check: the map must still bind this actor to this eid. If it does not,
        // the element was already drained (a visible destroy beat us, or the eid recycled), so drop
        // the watch. The lookup uses the actor as a key only.
        if (static_cast<uint32_t>(coop::npc_sync::GetNpcIdForActor(w.actor)) != eid) {
            it = g_npcKillWatch.erase(it);
            continue;
        }
        if (R::IsLiveByIndex(w.actor, w.idx)) {
            if (now >= w.deadlineMs) { it = g_npcKillWatch.erase(it); continue; }  // survived the window
            ++it;
            continue;  // still alive -- keep watching
        }
        // Dead and still mapped to our eid: the wisp killed it. Broadcast the destroy.
        coop::npc_sync::SyncDestroyedNpcActor(w.actor);
        UE_LOGI("wisp_attack: NPC victim eid=%u died (wisp kill, BP-internal self-destroy) -- "
                "mirrored EntityDestroy so the kerfur/fossilhound mirror despawns", eid);
        it = g_npcKillWatch.erase(it);
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried.exchange(true, std::memory_order_acq_rel)) return;
    // A name watch registers at the call, and a refusal is final for this game build: one attempt, said once.
    const bool reach = sg::WatchName(kRowCanReach, kReachTag, &OnCanReachPre, nullptr);
    const bool scan = sg::WatchName(kRowScan, kScanTag, &OnScanPre, nullptr);
    if (reach && scan) UE_LOGI("wisp_attack: the wisp's reach and scan are watched");
    else UE_LOGE("wisp_attack: the gate took no watch on the wisp's reach (%d) or scan (%d) -- a wisp on a client can grab the "
                 "host", reach ? 1 : 0, scan ? 1 : 0);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) {
        DischargeGrabWindows();   // a host alone: the open windows still end
        return;
    }
    // Walk the host's tracked NPC Elements, a small set, not the object array, and find the
    // killer wisps.
    std::vector<coop::element::Npc*> npcs;
    NpcMirrors().Snapshot(npcs);
    std::unordered_set<uint32_t> liveWispEids;

    for (coop::element::Npc* npc : npcs) {
        if (!npc) continue;
        void* actor = npc->LiveActor();  // slot-validated
        if (!actor || !ue_wrap::wisp::IsKillerWisp(actor)) continue;
        const uint32_t eid = static_cast<uint32_t>(coop::npc_sync::GetNpcIdForActor(actor));
        if (eid == 0 || eid == static_cast<uint32_t>(coop::element::kInvalidId)) continue;
        liveWispEids.insert(eid);

        ue_wrap::wisp::State st;
        if (!ue_wrap::wisp::ReadState(actor, st)) continue;
        void* victim = st.target;
        auto& reg = coop::players::Registry::Get();

        // The graph's kill of the host is a finished hunt too: the wisp goes once its grab is over. The host is no other
        // wisp's candidate until it is up again.
        if (st.killed && !st.grab) {
            g_takenUntil[coop::players::kPeerIdHost] = NowMs() + kTakenMs;
            UE_LOGI("wisp_attack: wisp eid=%u killed the host and goes", eid);
            E::DestroyActor(actor);
            continue;
        }

        // The aggro selector, one owner (see its state comment). Hands off our relayed grab window and the graph's own
        // grab or try-grab of the host, whose target must not be yanked mid-choreography.
        const bool midSequence = g_relayed.count(eid) != 0 || st.killed || st.grab || st.tryGrab;
        if (!st.harmless && !midSequence) {
            auto ait = g_aggro.find(eid);
            bool haveValid = false;
            if (ait != g_aggro.end()) {
                Aggro& a = ait->second;
                const bool live = a.actor && R::IsLiveByIndex(a.actor, a.idx);
                const bool identity = live && (a.slot == coop::players::kPeerIdHost
                                                   ? reg.IsLocal(a.actor)
                                                   : reg.PeerIdOfActor(a.actor) == a.slot);
                if (identity && Huntable(a.slot) && ue_wrap::wisp::DistanceTo(actor, a.actor) <= kKeepRadius) {
                    haveValid = true;  // stickiness: hold the victim
                } else {
                    g_aggro.erase(ait);  // died / left / out of range -> re-roll below
                    ue_wrap::wisp::WriteTarget(actor, nullptr);  // else the graph keeps walking to it
                    ue_wrap::wisp::Walk(actor);
                    victim = st.target = nullptr;
                }
            }
            if (!haveValid) {
                struct Cand { uint8_t slot; void* a; };
                Cand cands[coop::players::kMaxPeers + 1];
                int n = 0;
                void* hostPawn = reg.Local();
                if (hostPawn && R::IsLive(hostPawn) && Huntable(coop::players::kPeerIdHost) &&
                    ue_wrap::wisp::DistanceTo(actor, hostPawn) <= kAcquireRadius &&
                    ue_wrap::wisp::CanReach(actor, hostPawn))
                    cands[n++] = {coop::players::kPeerIdHost, hostPawn};
                for (uint8_t s2 = 0; s2 < coop::players::kMaxPeers; ++s2) {
                    coop::RemotePlayer* rp = reg.Puppet(s2);
                    if (!rp || !rp->valid() || !Huntable(s2)) continue;
                    void* pa = rp->GetActor();
                    if (!pa || !R::IsLive(pa)) continue;
                    if (ue_wrap::wisp::DistanceTo(actor, pa) > kAcquireRadius) continue;
                    if (!ue_wrap::wisp::CanReach(actor, pa)) continue;
                    cands[n++] = {s2, pa};
                }
                if (n > 0) {
                    int at = UniformPick(n);
                    for (int i = 0; g_firstPick >= 0 && i < n; ++i)
                        if (cands[i].slot == g_firstPick) { at = i; g_firstPick = -1; }
                    const Cand& c = cands[at];
                    g_aggro[eid] = Aggro{c.slot, c.a, R::InternalIndexOf(c.a), actor};
                    haveValid = true;
                    UE_LOGI("wisp_aggro: wisp eid=%u picked victim slot=%u (%d eligible; "
                            "uniform random + sticky)", eid, c.slot, n);
                }
            }
            if (haveValid) {
                // The blueprint lets a target go 10 s after each walk began, so the write and the walk come again then.
                Aggro& a = g_aggro.find(eid)->second;
                if (st.target != a.actor) {
                    ue_wrap::wisp::WriteTarget(actor, a.actor);
                    if (!MoveOff()) ue_wrap::wisp::MoveToTarget(actor);
                }
                victim = a.actor;  // downstream classification sees OUR pick this tick
            }
        }

        // Classify the wisp's victim: the selector's pick, or the blueprint's own target when no
        // player is eligible. The blueprint chases any of the host pawn, a puppet, a kerfur or a
        // hound, but only grabs and kills player 0, the host; the missing effect is synthesised
        // against the real victim.
        // A puppet the graph's own scan found with no pick of ours is one that is no candidate (a body, one just woken): it is
        // no NPC, and it is not closed on.
        const bool isPuppet = victim && reg.IsPuppet(victim);
        const bool pickedPuppet = isPuppet && g_aggro.count(eid) != 0;
        const uint32_t npcVictimEid =
            (victim && !isPuppet && !reg.IsLocal(victim))
                ? static_cast<uint32_t>(coop::npc_sync::GetNpcIdForActor(victim))
                : static_cast<uint32_t>(coop::element::kInvalidId);
        const bool isNpcVictim = npcVictimEid != static_cast<uint32_t>(coop::element::kInvalidId);

        // The wisp is in lethal range of its victim, the blueprint's grab radius, evaluated against
        // the actual victim rather than the host's pawn. The liveness check is required before the
        // dereference: the blueprint does not null its target the frame the target dies, so a
        // dead-but-referenced pointer would fault in the range or enrol reads (the classification
        // above is map-key-only). The liveness primitive is SEH-firewalled, safe on a freed
        // pointer.
        const bool inRange = victim && R::IsLive(victim) && !st.harmless &&
                             ue_wrap::wisp::InGrabRange(actor, victim);

        // An NPC victim: a wisp closing on a kerfur or hound will kill it through its own
        // blueprint. Watch the eid, so the blueprint-internal self-destroy is mirrored.
        if (isNpcVictim && inRange) EnrollNpcKillWatch(npcVictimEid, victim);

        // A puppet victim: the two-stage close (arm at the radius with line of sight, swoop, fire
        // at contact).
        if (pickedPuppet) {
            const bool relayed = g_relayed.count(eid) != 0;
            auto cit = g_closing.find(eid);
            if (cit == g_closing.end()) {
                // The arm edge: in the blueprint's grab radius and visible, the native grab arm's
                // own line-of-sight gate; distance alone was a wall-through divergence.
                if (!relayed && inRange && ue_wrap::wisp::CanReach(actor, victim)) {
                    g_closing[eid] = Closing{victim, R::InternalIndexOf(victim), NowMs()};
                    UE_LOGI("wisp_attack: CLOSING -- wispEid=%u armed (550u + LOS), swooping to "
                            "%.0fu (timeout %llu ms)",
                            eid, kContactRadius, static_cast<unsigned long long>(kCloseTimeoutMs));
                }
            } else {
                Closing& c = cit->second;
                if (victim != c.victim || !R::IsLiveByIndex(c.victim, c.victimIdx)) {
                    g_closing.erase(cit);  // victim changed/died mid-close -> re-arm fresh
                } else {
                    const float d = ue_wrap::wisp::DistanceTo(actor, victim);
                    const bool timeout = (NowMs() - c.armedAtMs) >= kCloseTimeoutMs;
                    if (d <= kContactRadius || timeout) {
                        if (ue_wrap::wisp::CanReach(actor, victim)) {
                            // Relay once a window; the victim is no candidate for kTakenMs.
                            if (!relayed) { RelayGrab(s, actor, eid, victim); g_relayed.insert(eid); }
                            UE_LOGI("wisp_attack: CONTACT%s -- wispEid=%u d=%.0f -> grab fired",
                                    timeout ? " (timeout)" : "", eid, d);
                            g_closing.erase(cit);
                        } else if (timeout) {
                            // A blocked hover at the timeout: never kill through a wall. Drop the
                            // window; it re-arms when the victim is visible again.
                            UE_LOGI("wisp_attack: closing TIMEOUT with LOS blocked -- wispEid=%u "
                                    "re-arms when visible", eid);
                            g_closing.erase(cit);
                        }
                        // Contact but blocked (a thin floor between): keep closing, retry next
                        // tick.
                    }
                }
            }
        } else {
            g_closing.erase(eid);  // victim no longer a puppet -> drop any stale window
        }
    }

    DischargeGrabWindows();
    DischargeNpcKillWatch();  // mirror any wisp-killed NPC's BP-internal self-destroy

    // Drop state for wisps that despawned, no longer tracked, so a recycled eid starts clean.
    for (auto it = g_aggro.begin(); it != g_aggro.end();)
        it = liveWispEids.count(it->first) ? std::next(it) : g_aggro.erase(it);
    for (auto it = g_closing.begin(); it != g_closing.end();)
        it = liveWispEids.count(it->first) ? std::next(it) : g_closing.erase(it);
    for (auto it = g_relayed.begin(); it != g_relayed.end();)
        it = liveWispEids.count(*it) ? std::next(it) : g_relayed.erase(it);
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_aggro.clear();
    g_closing.clear();
    g_relayed.clear();
    // A host whose last guest left lives on, and a wisp still holding that guest goes at its deadline.
    if (edge == coop::subsystems::DisconnectEdge::SessionEnd) g_grabWindows.clear();
    for (uint64_t& until : g_takenUntil) until = 0;
    g_firstPick = -1;
    g_npcKillWatch.clear();
}

void DevPickFirst(uint8_t slot) { g_firstPick = slot; }

bool HoldsSlot(uint8_t slot) {
    for (const GrabWindow& w : g_grabWindows)
        if (w.victimSlot == slot) return true;
    return false;
}

Counters Read() { return g_counts; }

}  // namespace coop::wisp_attack_sync
