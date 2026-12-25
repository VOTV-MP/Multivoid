// coop/element/quiescence_drain.cpp -- the join-window order owner (see the header): the
// deferred queues the join window arms (save-time twins, host-vacate twins, position
// corrections, destroy-before-load) and the fixed-order drain that applies them at load-tail
// quiescence and on the steady-state trigger. The kerfur retire and the identity re-bind are
// mechanisms in their own modules that the sequence calls.

#include "coop/element/quiescence_drain.h"

#include "coop/creatures/kerfur_reconcile.h"   // SweepReconcileSaveTimeKerfurs, HasPendingRetire
#include "coop/element/bind_wait.h"            // GiveUp: a pile that never found its native
#include "coop/element/registry.h"             // Registry
#include "coop/props/copy_lock.h"              // HoldAtRest: a corrected part of the computer
#include "coop/props/prop_element_tracker.h"   // IsBoundMirrorNative, InPurgeEpisode
#include "coop/props/remote_prop.h"            // TryApplyDestroy, KeyToWString, IsActorUnderAnyDrive
#include "coop/props/prop_drive_stream.h"      // IsParked: a prop the host's driven stream owns
#include "coop/props/prop_stick_sync.h"        // ConvergeStuck, a wall-attach copy's stuck state
#include "coop/props/prop_wire_parity.h"       // ConvergeFrozenSleep, a keyed prop's corrected state
#include "coop/props/join_membership_sweep.h"  // HasLoadTailQuiesced
#include "coop/props/save_identity_bind.h"     // BindUnboundReCreates
#include "coop/player/players_registry.h"      // Local
#include "coop/props/pile_spawn_bind.h"  // AdoptOwnNative (the shared bind primitive)
#include "coop/props/save_time_retire_util.h"  // FindExactMatch, UnmarkAndDestroy
#include "coop/config/config.h"           // ResolveFlag
#include "coop/dev/pile_defer_drill.h"     // [dev] the pile deferral drill's give-up count
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>   // memcmp
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::element::quiescence_drain {
namespace {

namespace R = ue_wrap::reflection;

// The deferred queues: armed by event handlers, drained by the sequence.

// Save-time twin destroys that missed at the world-ready snapshot burst because the moved
// pile's native at the save-time key had not loaded yet. Keyed by host eid; retried by the
// sweep once the late native is present.
struct PendingTwin {
    float   x, y, z;     // the save-time key (the native@old position to destroy)
    uint8_t chipType;
    int     unresolvedPasses = 0;  // held or unmatched passes; dropped at kMaxTwinPasses
    bool    hostVacate = false;    // armed from a host PropSnapPos: retired on the host's word
    bool    wantClump  = false;    // the form of the native this key names (a host-vacate twin takes either)
};
std::unordered_map<uint32_t, PendingTwin> g_pendingSaveTimeTwin;
// A host-vacate twin matches the stale native by position alone: whatever chipPile lingers at
// the vacated spot is the stale copy, whatever its type.
constexpr uint8_t kAnyChipType = 0xFF;

// The dup probe (the pile_dup_probe row): a read-only per-twin diagnostic that says why a twin's
// exact match missed, distinguishing a clean miss (no unbound native at the old position), a
// co-located ambiguity, and a native bound to the wrong eid, which the unbound-only candidate
// set excludes and no retire path can otherwise see.
bool DupProbeOn() {
    static const bool s_on = coop::config::ResolveFlag(::coop::config_registry::rows::pile_dup_probe);
    return s_on;
}
// A twin retires when its eid is confirmed moved: the element's bound native lives farther than
// this from the twin's save position (a real host move is metres; a same-spot re-bind is about
// zero). (50 cm) squared.
constexpr float kTwinMovedThresholdCm2 = 2500.f;
// An unconfirmed or unmatched twin is kept at most this many passes (about 10 s at the 250 ms
// debounce), long enough for a moved pile's new native to arrive and bind; then it is dropped,
// leaving the old copy rather than pinning the reconcile forever.
constexpr int kMaxTwinPasses = 40;

// A join-window position correction (PropSnapPos) for a save-authoritative chipPile the host
// moved while our reliable channel was not ready. Armed on receipt, applied at the quiescence
// sweep once the bind has registered the native; keyed by host eid, the latest wins. Bounded: a
// correction whose eid never binds must not retry forever, since a pinned HasPendingWork runs
// the full-array reconcile at 4 Hz in perpetuity. The identity re-bind is what makes the eid
// bindable; the cap is the terminalisation. `physFlags` is the host's state for a keyed prop
// (without kLiveState for a pile, or for a re-arm that has no state to give).
struct PendingPosCorrection {
    float x, y, z, pitch, yaw, roll;
    uint8_t physFlags = 0;
    int unresolvedPasses = 0;
    bool hasRot = true;   // false: a position alone, and the actor keeps its own facing
    // The host's drive context when it read the pose; hasCtx false for a re-arm from the identity map,
    // which carries none and is judged as before.
    uint8_t driveGen = 0;
    bool driveOpen = false;
    bool hasCtx = true;
};
std::unordered_map<uint32_t, PendingPosCorrection> g_pendingPosCorrection;
constexpr int kMaxPosCorrectionPasses = 40;  // about 10 s at the 250 ms debounce

// Destroy-before-load: PropDestroys that arrived before this peer loaded the doomed prop.
// Armed by the destroy handler only during the load tail, applied at the quiescence sweep after
// the re-bind. Bounded: the defer is a load-tail bridge, and an entry that cannot resolve within
// kMaxDeferApplies post-quiescence passes is dropped, since by then the target never loaded
// here; a forever retry pinned HasPendingWork and ran the reconcile at 4 Hz.
struct PendingDestroy {
    coop::net::PropDestroyPayload payload;
    int failedApplies = 0;  // post-quiescence apply attempts that still found no target
    int notYetPasses = 0;   // passes the prop key index could not answer for its key
};
std::vector<PendingDestroy> g_pendingDestroy;
constexpr int kMaxDeferApplies = 8;  // about 2 s at the 250 ms debounce
// A pass the key index cannot answer spends no attempt, up to this many: about 6 s at the debounce, past the
// index's 5 s bound on a prop still loading. Beyond it every pass is an attempt, so the entry still leaves.
// MTA has no deferred destroy to budget: its client drops a remove naming no element it holds
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:4297-4306), since the server minted
// the id and sent the element before it.
constexpr int kMaxNotYetPasses = 24;

// Trigger timing for the steady-state reconcile.

// The debounce: a stale twin should go promptly (a grabbed save-pile's ghost must not linger),
// but the GUObjectArray is not re-walked every tick. 250 ms is under human-visible and bounds
// the walk rate. Game thread only, so a plain static.
constexpr auto kSteadyReconcileDebounce = std::chrono::milliseconds(250);
std::chrono::steady_clock::time_point g_lastSteadyReconcile{};

// The post-purge re-bind window. A mass purge (engine GC during a save-transfer join) reaps the
// bound save natives and the game re-creates them unbound; the join one-shot often fires during
// the purge, so for this window after the purge clears the reconcile runs on the debounce and
// re-binds the re-created natives.
constexpr auto kPostPurgeWindow = std::chrono::seconds(6);
std::chrono::steady_clock::time_point g_lastPurgeAt{};

// The drain steps, called only by RunReconcile, in sequence.

// Giving up on a pending row is a terminal answer, so it says which one. An eid that is BOUND
// simply keeps the actor it has and loses a twin it no longer needs. An eid that is UNBOUND ends
// the join with no actor at all: the host has a pile this client will not see until a later join
// re-expresses it. Nothing is materialised in its place, because the only position the row
// carries is the stale save-time key and the host may have moved or removed the pile since --
// inventing one there would be a second divergence on top of the first. A convert held for the eid is
// the exception: it carries the host's own current pose and form, so it still lands (below).
void NoteGaveUp(uint32_t eid, const PendingTwin& p, void* bound) {
    if (bound) {
        UE_LOGI("[PILE-1C] twin eid=%u dropped after %d pass(es) -- E keeps its actor; the twin at "
                "(%.1f,%.1f,%.1f) never resolved", eid, p.unresolvedPasses, p.x, p.y, p.z);
        return;
    }
    if (bind_wait::Holds(eid, static_cast<uint16_t>(coop::net::ReliableKind::PropConvert))) {
        UE_LOGW("[PILE-1C] eid=%u GIVEN UP after %d pass(es) with NO native at its save-time key "
                "(%.1f,%.1f,%.1f) -- a held convert replays, and the host's pile lands from it", eid,
                p.unresolvedPasses, p.x, p.y, p.z);
    } else {
        UE_LOGW("[PILE-1C] eid=%u GIVEN UP after %d pass(es) with NO actor -- no native ever appeared at "
                "its save-time key (%.1f,%.1f,%.1f), so this pile is absent on this client until a later "
                "join re-expresses it", eid, p.unresolvedPasses, p.x, p.y, p.z);
    }
    coop::dev::pile_defer_drill::NoteGivenUp(eid);   // [dev] the pile deferral drill's count
    // The held converts carry the host's real pose and form: they replay at the next Pump on the unbound path
    // (queued, since this runs inside the sweep's walk of the pending map). Anything else held is dropped.
    bind_wait::GiveUpReplayHeld(eid, "no native appeared at the save-time key");
}

int SweepReconcileSaveTimeTwins() {
    if (g_pendingSaveTimeTwin.empty()) return 0;
    const size_t pendingN = g_pendingSaveTimeTwin.size();

    // A fresh walk of the live unbound native trash actors, piles and clumps, the candidate twins: the world-ready
    // index predates these async loads, and stored internal indices go stale across a purge. A
    // bound native is the mirror, never a twin.
    struct LiveNative { void* actor; int32_t idx; float x, y, z; uint8_t chipType; bool isClump; };
    std::vector<LiveNative> natives;
    // The probe's parallel census of bound chipPile natives and their eids: a native at the old
    // position bound to another eid is the wrong-eid residual, excluded from the candidates, and
    // this census is the only way to observe it. Empty when the probe is off.
    struct BoundNative { void* actor; float x, y, z; uint32_t eid; };
    std::vector<BoundNative> boundChip;
    const bool probe = DupProbeOn();
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLive(o)) continue;
        const bool isClump = ue_wrap::prop::IsGarbageClump(o);
        if (!isClump && !ue_wrap::prop::IsChipPile(o)) continue;        // a trash entity's two resting forms
        if (R::NameStartsWith(R::NameOf(o), L"Default__")) continue;   // CDO
        if (coop::prop_element_tracker::IsBoundMirrorNative(o)) {
            ue_wrap::FVector bl{};
            if (probe && ue_wrap::engine::TryGetActorLocation(o, bl)) {   // no read, no probe row
                // Registry::EidForActor covers mirrors and locals; a locals-only reverse would
                // label every bound mirror as wrong-eid.
                boundChip.push_back({o, bl.X, bl.Y, bl.Z,
                    static_cast<uint32_t>(coop::element::Registry::Get().EidForActor(o))});
            }
            continue;  // bound native is the mirror, not a twin
        }
        ue_wrap::FVector loc{};
        if (!ue_wrap::engine::TryGetActorLocation(o, loc)) continue;   // no read, no twin candidate
        natives.push_back({o, R::InternalIndexOf(o), loc.X, loc.Y, loc.Z, ue_wrap::prop::GetChipType(o), isClump});
    }

    // The per-eid decision. Matched and confirmed: retire, no cap (positive evidence: the element
    // is bound to a live actor, the host's word for a vacate twin, bound far for an event twin).
    // Matched and unconfirmed: hold, bounded by kMaxTwinPasses, since the candidate may be the
    // element's own purge re-create, which the identity re-bind in step 2 of this pass claims. A
    // miss: a premise-dead drop or a bounded hold. Never retire without per-eid evidence: a
    // retire-on-count arm once destroyed an element's only re-create one step before the re-bind
    // could claim it.
    std::vector<bool> consumedFlags(natives.size(), false);
    std::vector<uint32_t> resolvedEids;  // erase from the pending map (retired OR dropped-after-N)
    int confirmedRetired = 0, held = 0, lateBound = 0;
    for (auto& [eid, p] : g_pendingSaveTimeTwin) {
        const ue_wrap::FVector key{p.x, p.y, p.z};
        int idx = coop::save_time_retire_util::FindExactMatch(
            natives, consumedFlags, key,
            [&p](const LiveNative& nv) {
                // A host-vacate twin is whatever stale copy sits at the vacated key, of either form;
                // any other key names a native of one form.
                if (!p.hostVacate && nv.isClump != p.wantClump) return false;
                return p.chipType == kAnyChipType || nv.chipType == p.chipType;
            });
        // The element's current binding, checked with IsLiveByIndex, never raw IsLive: an
        // element-held pointer may be freed memory after a purge, and IsLive on freed memory
        // misreads.
        void* bound     = nullptr;
        float boundD2   = -1.f;
        bool  boundRead = true;
        if (coop::element::Element* el =
                coop::element::Registry::Get().Get(static_cast<coop::element::ElementId>(eid))) {
            if (void* a = el->GetActor(); a && R::IsLiveByIndex(a, el->GetInternalIdx())) {
                bound = a;
                ue_wrap::FVector bl{};
                boundRead = ue_wrap::engine::TryGetActorLocation(a, bl);
                if (boundRead) {
                    const float ddx = bl.X - p.x, ddy = bl.Y - p.y, ddz = bl.Z - p.z;
                    boundD2 = ddx * ddx + ddy * ddy + ddz * ddz;
                }
            }
        }
        // An event twin whose bound actor's location cannot be read has neither the move evidence
        // its retire needs nor the unbound state a bind needs, so the pass holds the eid, bounded
        // like any hold. A host-vacate twin retires on the binding alone, read or not.
        if (!boundRead && !p.hostVacate) {
            if (++p.unresolvedPasses >= kMaxTwinPasses) { resolvedEids.push_back(eid); NoteGaveUp(eid, p, bound); }
            ++held;
            continue;
        }
        // A host-vacate twin retires only while the element is bound to a live actor. Unbound, the
        // native at the old position may be the element's own purge re-create, its only expression
        // (re-creates spawn at the game's save position, never at the new one), and retiring it
        // would orphan the eid: hold, bounded, until the re-bind claims it and the correction snaps
        // it. An event twin still needs the positive move evidence.
        const bool confirmed = p.hostVacate ? (bound != nullptr)
                                            : (bound && boundD2 > kTwinMovedThresholdCm2);
        // A dead premise: an event twin whose eid is bound at the twin key can never confirm (the
        // host put the pile back, or the move never took). Dropped now rather than burning
        // kMaxTwinPasses of walk and log.
        if (!p.hostVacate && bound && boundD2 >= 0.f && boundD2 <= kTwinMovedThresholdCm2) {
            if (idx >= 0) {
                // An unbound native also sits at the key while the element is bound there:
                // co-located ambiguity, left alone, since a retire needs positive per-eid evidence.
                UE_LOGI("[PILE-1C] twin eid=%u dropped -- E is bound AT the twin key (premise dead) but an "
                        "unbound native also sits there (co-located ambiguity; not retiring)", eid);
            }
            resolvedEids.push_back(eid);
            continue;
        }
        if (idx >= 0) {
            if (confirmed) {
                consumedFlags[idx] = true;
                coop::save_time_retire_util::UnmarkAndDestroy(natives[idx].actor);  // per-eid evidence -> no cap
                resolvedEids.push_back(eid);
                ++confirmedRetired;
            } else if (!bound) {
                // The eid owns no actor and an unbound native sits exactly at its key: that native
                // IS the element's expression. The join burst ran before the client's async load
                // tail reached this pile, or a purge re-created it at the save position, and either
                // way the answer is to bind it rather than to keep holding a mirror-less eid. The
                // host's own position correction snaps it afterwards if the pile has since moved.
                consumedFlags[idx] = true;
                coop::pile_spawn_bind::AdoptOwnNative(natives[idx].actor, eid, /*senderSlot=*/0,
                                                      p.hostVacate ? "load tail, host-vacate key" : "load tail");
                resolvedEids.push_back(eid);
                ++lateBound;
            } else {
                // Hold, the candidate not consumed: it is likely the element's own re-create, which
                // step 2 of this pass claims. Bounded.
                if (++p.unresolvedPasses >= kMaxTwinPasses) { resolvedEids.push_back(eid); NoteGaveUp(eid, p, bound); }
                ++held;
            }
        } else {
            // The probe: why the exact match missed (clean, ambiguous, or bound to the wrong eid).
            if (probe) {
                auto near = [&](float x, float y, float z, float r) {
                    const float dx = x - p.x, dy = y - p.y, dz = z - p.z; return dx*dx+dy*dy+dz*dz <= r*r;
                };
                int u1 = 0, u30 = 0;
                for (const LiveNative& nv : natives) { if (near(nv.x,nv.y,nv.z,1.f)) ++u1; else if (near(nv.x,nv.y,nv.z,30.f)) ++u30; }
                int bWrong = 0, bSame = 0; uint32_t wrongEid = 0; float wrongD = 0.f;
                for (const BoundNative& bn : boundChip) {
                    if (!near(bn.x,bn.y,bn.z,30.f)) continue;
                    const float dx = bn.x-p.x, dy = bn.y-p.y, dz = bn.z-p.z; const float d = std::sqrt(dx*dx+dy*dy+dz*dz);
                    if (bn.eid == eid) ++bSame;
                    else { ++bWrong; if (wrongEid == 0) { wrongEid = bn.eid; wrongD = d; } }
                }
                const float eDist = (bound && boundD2 >= 0.f) ? std::sqrt(boundD2) : -1.f;
                void* const eActor = bound;  // IsLiveByIndex-validated above (raw IsLive misread freed memory)
                UE_LOGI("[DUP-PROBE] eid=%u %s @old=(%.1f,%.1f,%.1f) FindExactMatch=MISS pass=%d | UNBOUND@old: "
                        "%d<1cm %d<30cm | BOUND@old<30cm: %d wrong-eid (first eid=%u d=%.1fcm) + %d same-eid | "
                        "E.bound=%p d_from_old=%.1fcm  --> %s",
                        eid, p.hostVacate ? "[host-vacate]" : "[event-twin]", p.x, p.y, p.z, p.unresolvedPasses,
                        u1, u30, bWrong, wrongEid, wrongD, bSame, eActor, eDist,
                        bWrong ? "BOUND-TO-WRONG-EID residual (the predicted GC tail)"
                               : (u1 ? "unbound-present-but-unmatched(?)"
                                     : (u30 ? "unbound near but >1cm off (fuzzy)" : "CLEAN (no orphan @old)")));
            }
            if (++p.unresolvedPasses >= kMaxTwinPasses) {
                resolvedEids.push_back(eid);  // no native@old ever materialized here -> stop retrying (FPS-pin guard)
                NoteGaveUp(eid, p, bound);
            }
        }
    }

    for (uint32_t e : resolvedEids) g_pendingSaveTimeTwin.erase(e);
    UE_LOGI("[PILE-1C] sweep-reconcile -- %zu pending twin(s): %d confirmed-moved retired (per-eid, no cap), "
            "%d bound LATE (the load tail's native adopted by an eid that owned none), "
            "%d HELD (unconfirmed -- kept bounded for a later confirmed pass), %zu still pending",
            pendingN, confirmedRetired, lateBound, held, g_pendingSaveTimeTwin.size());
    return confirmedRetired;
}

void ApplyPendingDestroys() {
    if (g_pendingDestroy.empty()) return;
    // Post-quiescence only (OnTick gates on HasLoadTailQuiesced), so a target that will ever load
    // has loaded, and BindUnboundReCreates ran earlier in this pass. An entry that still cannot
    // resolve after a small grace never will, and is dropped: a deferred destroy kept forever pins
    // HasPendingWork and the full-array reconcile.
    for (auto it = g_pendingDestroy.begin(); it != g_pendingDestroy.end(); ) {
        const coop::remote_prop::DestroyApply r = coop::remote_prop::TryApplyDestroy(it->payload);
        if (r == coop::remote_prop::DestroyApply::Applied) {
            UE_LOGI("[DESTROY-DEFER] CLIENT applied deferred destroy eid=%u -- target finally loaded -> destroyed "
                    "(out-of-order destroy reconciled; no dup)", it->payload.elementId);
            it = g_pendingDestroy.erase(it);
        } else if (r == coop::remote_prop::DestroyApply::NotYet && ++it->notYetPasses <= kMaxNotYetPasses) {
            ++it;  // the key index cannot answer yet: no attempt spent
        } else if (++it->failedApplies >= kMaxDeferApplies) {
            UE_LOGI("[DESTROY-DEFER] CLIENT dropping unresolvable deferred destroy eid=%u after %d post-quiescence "
                    "attempt(s) -- target never loaded here (host-only / already-gone); a load-tail bridge does "
                    "not outlive the load tail (FPS pin guard)", it->payload.elementId, it->failedApplies);
            it = g_pendingDestroy.erase(it);
        } else {
            ++it;  // target still not loaded -- retry next drain (within the grace)
        }
    }
}

}  // namespace

// The arm entry points: event handlers capture here and never apply.

void ArmPendingSaveTimeTwin(coop::element::ElementId eid, const ue_wrap::FVector& savePos, uint8_t chipType,
                            bool wantClump) {
    if (eid == 0u || eid == coop::element::kInvalidId) return;
    // The host's word supersedes the inference in both arm orders: ArmHostVacateTwin overwrites an
    // event twin, and an event arm landing after the PropSnapPos must not downgrade the vacate twin
    // back to a guess.
    if (auto it = g_pendingSaveTimeTwin.find(static_cast<uint32_t>(eid));
        it != g_pendingSaveTimeTwin.end() && it->second.hostVacate)
        return;
    // Record the save-time key for the post-quiescence sweep; no bracket index is needed, since the
    // sweep walks the GUObjectArray fresh and matches the key through the shared kernel. Idempotent
    // per eid; the latest spawn miss or stale-twin retire wins.
    PendingTwin twin{savePos.X, savePos.Y, savePos.Z, chipType};
    twin.wantClump = wantClump;
    g_pendingSaveTimeTwin[static_cast<uint32_t>(eid)] = twin;
    UE_LOGI("[PILE-09] CLIENT armed pending save-time twin eid=%u key=(%.1f,%.1f,%.1f) chipType=%u form=%s "
            "(world-ready-miss or late-row pile -> sweep retires the stale native@old at quiescence)",
            static_cast<unsigned>(eid), savePos.X, savePos.Y, savePos.Z, static_cast<unsigned>(chipType),
            wantClump ? "clump" : "pile");
}

void ArmHostVacateTwin(coop::element::ElementId eid, const ue_wrap::FVector& oldPos) {
    if (eid == 0u || eid == coop::element::kInvalidId) return;
    // The host's PropSnapPos said the element moved off oldPos, so that position is vacated on the
    // host's authority: a wildcard-type twin, retired without the position-confirm guess.
    // Overwrites any event-armed twin for the eid. Idempotent.
    g_pendingSaveTimeTwin[static_cast<uint32_t>(eid)] =
        PendingTwin{oldPos.X, oldPos.Y, oldPos.Z, kAnyChipType, 0, /*hostVacate=*/true};
    UE_LOGI("[PILE-B3] CLIENT armed HOST-VACATE twin eid=%u @old=(%.1f,%.1f,%.1f) -- host authoritatively moved E "
            "@new; the sweep retires whatever save-loaded native@old lingers here",
            static_cast<unsigned>(eid), oldPos.X, oldPos.Y, oldPos.Z);
}

void ArmPendingPosCorrection(coop::element::ElementId eid,
                             const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot, uint8_t physFlags,
                             uint8_t driveGen, bool driveOpen) {
    PendingPosCorrection c{loc.X, loc.Y, loc.Z, rot.Pitch, rot.Yaw, rot.Roll, physFlags};
    c.driveGen  = driveGen;
    c.driveOpen = driveOpen;
    c.hasCtx    = true;
    g_pendingPosCorrection[static_cast<uint32_t>(eid)] = c;
    UE_LOGI("[PILE-B3] CLIENT armed pos-correction eid=%u host=(%.1f,%.1f,%.1f) flags=0x%02x gen=%u open=%u -- a "
            "save-authoritative entity the host moved in-window; snap the bound native at quiescence",
            static_cast<unsigned>(eid), loc.X, loc.Y, loc.Z, static_cast<unsigned>(physFlags),
            static_cast<unsigned>(driveGen), static_cast<unsigned>(driveOpen));
}

void SupersedePosCorrection(coop::element::ElementId eid, const char* by) {
    const auto it = g_pendingPosCorrection.find(static_cast<uint32_t>(eid));
    if (it == g_pendingPosCorrection.end()) return;
    UE_LOGI("[PILE-B3] CLIENT pos-correction eid=%u host=(%.1f,%.1f,%.1f) superseded by %s -- a newer pose "
            "of this prop landed after the arm; not applied",
            static_cast<unsigned>(eid), it->second.x, it->second.y, it->second.z, by);
    g_pendingPosCorrection.erase(it);
}

void ApplyPendingPosCorrections() {
    if (g_pendingPosCorrection.empty()) return;  // game-thread only (the event_feed drain / the sweep), by contract
    // The local player, resolved once for the settled-skip below. A cold path.
    void* localPlayer = coop::players::Registry::Get().Local();
    for (auto it = g_pendingPosCorrection.begin(); it != g_pendingPosCorrection.end(); ) {
        const uint32_t eid = it->first;
        PendingPosCorrection& c = it->second;
        coop::element::Element* el = coop::element::Registry::Get().Get(eid);
        void* actor = el ? el->GetActor() : nullptr;
        // IsLiveByIndex, never raw IsLive: a purge frees the bound actor's memory while the row
        // lingers, and raw IsLive on the freed pointer can read true and snap freed memory.
        if (!actor || !el || !R::IsLiveByIndex(actor, el->GetInternalIdx())) {
            // Not bound yet: retry next drain, bounded. An eid that never becomes bindable must not
            // pin HasPendingWork; the identity re-bind is the primary fix, this the backstop,
            // dropped with a warning so a recurrence is visible.
            if (++c.unresolvedPasses >= kMaxPosCorrectionPasses) {
                UE_LOGW("[PILE-B3] CLIENT dropping pos-correction eid=%u host=(%.1f,%.1f,%.1f) after %d "
                        "post-quiescence passes -- eid never bound a live native (re-bind found no candidate); "
                        "accepting the divergence rather than pinning the 4 Hz drain (FPS-pin guard)",
                        eid, c.x, c.y, c.z, c.unresolvedPasses);
                it = g_pendingPosCorrection.erase(it);
                continue;
            }
            ++it;
            continue;
        }
        // A drive end newer than the context this correction was read under landed here after the arm:
        // the end's pose is the newer one, so this is dropped, ahead of the held/driven deferral below.
        if (c.hasCtx && coop::prop_drive_stream::IsCorrectionStale(eid, c.driveGen, c.driveOpen)) {
            UE_LOGI("[PILE-B3] CLIENT pos-correction eid=%u gen=%u open=%u superseded -- a drive end newer than "
                    "it landed after the arm; not applied",
                    eid, static_cast<unsigned>(c.driveGen), static_cast<unsigned>(c.driveOpen));
            it = g_pendingPosCorrection.erase(it);
            continue;
        }
        // Settled re-validation: the actor is live, but a grab or convert may have landed between
        // the arm and this apply, in which case the eid now renders as a carried clump or a held
        // prop, and SetActorLocation would fling the carried body to a ghost position. A picked-up
        // rock is already destroyed, so the liveness check drops it; this is the pile and clump
        // guard. Deferred under the shared bound, so a transient grab still gets its correction
        // after release; dropped with a warning if it stays held past the cap.
        if ((localPlayer && ue_wrap::engine::IsMainPlayerGrabbing(localPlayer, actor)) ||
            coop::remote_prop::IsActorUnderAnyDrive(actor) || coop::prop_drive_stream::IsParked(actor)) {
            if (++c.unresolvedPasses >= kMaxPosCorrectionPasses) {
                UE_LOGW("[PILE-B3] CLIENT dropping pos-correction eid=%u -- actor stayed HELD/driven for %d "
                        "passes (a grab/convert owns its position now); accepting the divergence over fighting "
                        "the carry (snapping a carried clump would fling it to a ghost pos)",
                        eid, c.unresolvedPasses);
                it = g_pendingPosCorrection.erase(it);
                continue;
            }
            ++it;
            continue;
        }
        const ue_wrap::FVector  loc{c.x, c.y, c.z};
        const ue_wrap::FRotator rot{c.pitch, c.yaw, c.roll};
        // A save-loaded chipPile native rests at Static mobility, where SetActorLocation silently
        // does nothing (the call returns true and the actor never moves), so the root is forced
        // Movable first. Kerfurs never needed this, since an NPC is Movable.
        coop::prop_wire_parity::NoteCorrection(actor, loc, "snap-pos");
        ue_wrap::engine::SetActorRootMovable(actor);
        ue_wrap::engine::SetActorLocation(actor, loc);
        if (c.hasRot) ue_wrap::engine::SetActorRotation(actor, rot);
        // Then the host's stuck state, static, frozen and sleep, where it moved a keyed prop through a verb
        // that changed them: the extinguisher it took off a mount is not frozen at its new place, and
        // a sign it pried off its wall is not stuck there.
        // A prop the host pried in the join window moves and takes this path too, but it also has its prop row (every keyed
        // prop does), which carries the pry bit and the joints to its copy (prop_pry_sync::ConvergePried, in OnSpawn), so
        // this correction, whose message has no field for them, converges none.
        coop::prop_stick_sync::ConvergeStuck(actor, c.physFlags);
        coop::prop_wire_parity::ConvergeStatic(actor, c.physFlags);
        coop::prop_wire_parity::ConvergeFrozenSleep(actor, c.physFlags);
        coop::copy_lock::HoldAtRest(actor);   // the correction took a lock off: a client's part of the computer is held again
        ue_wrap::FVector got{};
        if (!ue_wrap::engine::TryGetActorLocation(actor, got)) {
            UE_LOGW("[PILE-B3] CLIENT pos-correction APPLIED eid=%u host=(%.1f,%.1f,%.1f) -- the location "
                    "read-back failed, so the drift is unknown", static_cast<unsigned>(eid), c.x, c.y, c.z);
            it = g_pendingPosCorrection.erase(it);
            continue;
        }
        const float dx = got.X - c.x, dy = got.Y - c.y, dz = got.Z - c.z;
        UE_LOGI("[PILE-B3] CLIENT pos-correction APPLIED eid=%u applied=(%.1f,%.1f,%.1f) host=(%.1f,%.1f,%.1f) "
                "drift=%.2fcm -- join-window moved pile snapped to host pos (forced-Movable then teleport; "
                "drift~0 confirms the snap took -- no interaction needed)",
                static_cast<unsigned>(eid), got.X, got.Y, got.Z, c.x, c.y, c.z,
                std::sqrt(dx * dx + dy * dy + dz * dz));
        it = g_pendingPosCorrection.erase(it);
    }
}

void EnsurePosCorrection(coop::element::ElementId eid, const ue_wrap::FVector& loc) {
    // Arm if absent: when the identity re-bind claims a purge re-create at the save position for an
    // eid whose host position is elsewhere, the actor must still be snapped. Usually the original
    // PropSnapPos correction is still pending; when it already applied before the churn, re-arm
    // from the identity map's host position. An armed correction keeps its fresher, host-sent
    // rotation; a re-armed one is a position alone, so the actor keeps its facing and its state.
    const auto key = static_cast<uint32_t>(eid);
    if (g_pendingPosCorrection.count(key) > 0) return;
    PendingPosCorrection c{loc.X, loc.Y, loc.Z, 0.f, 0.f, 0.f, /*physFlags=*/0};
    c.hasRot = false;
    c.hasCtx = false;
    g_pendingPosCorrection[key] = c;
    UE_LOGI("[PILE-B3] CLIENT armed pos-correction eid=%u host=(%.1f,%.1f,%.1f) position only -- the identity "
            "re-bind's save-position re-create, snapped at quiescence with its own facing kept",
            static_cast<unsigned>(eid), loc.X, loc.Y, loc.Z);
}

void CancelPendingSaveTimeTwin(coop::element::ElementId eid) {
    // The re-bind just bound the native at the twin's key to the element itself, so the stale-copy
    // premise is dead (exactly one native there, and it is the element; the co-located case never
    // re-binds). Without the cancel the twin would burn kMaxTwinPasses of walk and log, since the
    // native it would retire is now bound and excluded from the candidates.
    if (g_pendingSaveTimeTwin.erase(static_cast<uint32_t>(eid)) > 0)
        UE_LOGI("[PILE-1C] twin eid=%u CANCELLED -- the identity re-bind claimed the native at the twin key as "
                "E's own re-create (no stale copy exists)", static_cast<unsigned>(eid));
}

void ArmPendingDestroy(const coop::net::PropDestroyPayload& payload) {
    for (const PendingDestroy& p : g_pendingDestroy)
        if (p.payload.elementId == payload.elementId &&
            std::memcmp(&p.payload.key, &payload.key, sizeof(payload.key)) == 0)
            return;  // already queued
    g_pendingDestroy.push_back({payload, 0});
    UE_LOGI("[DESTROY-DEFER] CLIENT armed deferred destroy key='%ls' eid=%u -- arrived before the target loaded; "
            "the drain-edge applies it post-bind at quiescence (destroy-before-load order fix)",
            coop::remote_prop::KeyToWString(payload.key).c_str(), payload.elementId);
}

namespace {
// The wire key's meaningful bytes, capped as KeyToWString caps them.
size_t WireKeyLen(const coop::net::WireKey& k) { return k.len < 31 ? k.len : 31; }
bool WireKeyKeyed(const coop::net::WireKey& k) {
    const size_t n = WireKeyLen(k);
    return n != 0 && !(n == 4 && std::memcmp(k.data, "None", 4) == 0);
}
bool WireKeySame(const coop::net::WireKey& a, const coop::net::WireKey& b) {
    const size_t n = WireKeyLen(a);
    return n == WireKeyLen(b) && std::memcmp(a.data, b.data, n) == 0;
}
}  // namespace

namespace internal {
bool RetireMatches(const coop::net::PropDestroyPayload& pending, const coop::net::PropSpawnPayload& spawn) {
    // A destroy that names an element is the death of that element: only a spawn of the same
    // element is a re-creation of it. A key-only destroy (no element named) is retired by the
    // same key.
    if (pending.elementId != 0) return spawn.elementId == pending.elementId;
    return WireKeyKeyed(spawn.key) && WireKeyKeyed(pending.key) && WireKeySame(pending.key, spawn.key);
}
}  // namespace internal

void RetirePendingDestroyFor(const coop::net::PropSpawnPayload& spawn) {
    if (g_pendingDestroy.empty()) return;
    for (auto it = g_pendingDestroy.begin(); it != g_pendingDestroy.end(); ) {
        if (!internal::RetireMatches(it->payload, spawn)) {
            ++it;
            continue;
        }
        UE_LOGI("[DESTROY-DEFER] CLIENT retired deferred destroy key='%ls' eid=%u -- a later spawn of the "
                "same identity arrived (newer on the same lane)",
                coop::remote_prop::KeyToWString(it->payload.key).c_str(), it->payload.elementId);
        it = g_pendingDestroy.erase(it);
    }
}

// HasPendingWork, the sequence, the triggers, Reset.

// The ghost-sweep arm, set by the events that can strand an identity-less native chipPile on
// the client (a re-bind displacing a live native; a use-press landing on an unbound native) and
// consumed by RunReconcile, whose step 2 retires every such ghost in one pass. A bool, not a
// queue: the pass re-derives the ghost set itself.
static bool g_ghostSweepArmed = false;

void ArmGhostSweep() {
    if (!g_ghostSweepArmed)
        UE_LOGI("quiescence_drain: GHOST-SWEEP armed -- a native chipPile may have been stranded "
                "identity-less (displaced by a rebind / hit by an E-press unbound); the next "
                "reconcile pass adjudicates ALL of them at once");
    g_ghostSweepArmed = true;
}

bool HasPendingWork() {
    return !g_pendingSaveTimeTwin.empty() || !g_pendingPosCorrection.empty() || !g_pendingDestroy.empty() ||
           coop::kerfur_reconcile::HasPendingRetire() || g_ghostSweepArmed;
}

void RunReconcile() {
    // Order matters: the twin destroy and the kerfur retire around the re-bind, the deferred
    // destroy after the bind so its target resolves, and the position correction last, since it
    // resolves the now-bound eid. Each step is bounded to armed work, so an idle pass is cheap. At
    // the join quiescence edge the sequence runs before the membership doom sweep, so a re-run
    // converge-claims the re-creates that raced their wire expression, and doom judges last; the
    // orphan census lives at the sweep's tail in join_membership_sweep.cpp for the same reason.
    SweepReconcileSaveTimeTwins();                               // 1: bind or retire the native chipPile at the old position
    bool ghostDrained = true;
    coop::save_identity_bind::BindUnboundReCreates(&ghostDrained);  // 2: re-bind unbound natives, then retire the identity-less ghosts
    // The arm is consumed only when the tail drained: a capped pass or a valve abort keeps the
    // sweep armed, so the next pass finishes the ghost set instead of stranding it.
    if (ghostDrained) g_ghostSweepArmed = false;
    else UE_LOGI("quiescence_drain: GHOST-SWEEP kept armed (retire tail capped/valved this pass)");
    coop::kerfur_reconcile::SweepReconcileSaveTimeKerfurs();     // 3: retire the stale kerfur off-prop
    ApplyPendingDestroys();                                      // 4: destroys that raced the bind, applied post-bind
    ApplyPendingPosCorrections();                               // 5: snap the window-moved piles
}

void OnTick() {
    // The steady-state trigger: only after the join load tail has drained (before that the join
    // one-shot owns the reconcile and a mid-load native set is not trustworthy), only with armed
    // work, and only on the debounce edge.
    const auto now = std::chrono::steady_clock::now();
    // The purge is recorded before the quiescence gate: the join-window mass purge happens during
    // the load tail, so a gated record would never open the post-purge window. Acting stays
    // post-quiescence.
    const bool purging = coop::prop_element_tracker::InPurgeEpisode();
    if (purging) g_lastPurgeAt = now;
    if (!coop::join_membership_sweep::HasLoadTailQuiesced()) return;
    const bool postPurge = g_lastPurgeAt.time_since_epoch().count() != 0 && !purging &&
                           (now - g_lastPurgeAt) < kPostPurgeWindow;
    // Run with armed work or inside the post-purge window; otherwise no GUObjectArray walk.
    if (!HasPendingWork() && !postPurge) return;
    if (now - g_lastSteadyReconcile < kSteadyReconcileDebounce) return;
    g_lastSteadyReconcile = now;
    UE_LOGI("quiescence_drain: steady-state reconcile (%s past quiescence)",
            postPurge ? "post-purge window -- re-binding GC-churned natives (variant-1)"
                      : "pending twin/b3/destroy/kerfur work -- armed after the join sweep");
    RunReconcile();
}

void Reset() {
    // Session teardown only: the queues survive a bracket close, since they drain at quiescence or
    // in steady state, and the per-bracket index in pile_spawn_bind resets separately. An item
    // unresolved at teardown is a target that never loaded this session.
    g_pendingSaveTimeTwin.clear();
    g_ghostSweepArmed = false;  // the pending ghost adjudication goes too
    if (!g_pendingPosCorrection.empty())
        UE_LOGI("[PILE-B3] session teardown dropping %zu undrained pos-correction(s) -- target never bound this "
                "session (benign at teardown)", g_pendingPosCorrection.size());
    g_pendingPosCorrection.clear();
    if (!g_pendingDestroy.empty())
        UE_LOGI("[DESTROY-DEFER] session teardown dropping %zu unresolved deferred destroy(s) -- target never "
                "loaded here (host-removed before our copy materialized; benign)", g_pendingDestroy.size());
    g_pendingDestroy.clear();
}

}  // namespace coop::element::quiescence_drain
