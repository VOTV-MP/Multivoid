// coop/dev/shots_drill_effect.cpp -- see coop/dev/shots_drill.h. What the effect arms (hosted_cook, hosted_zerog, hosted_disint,
// coop/shots/shot_effect.h) judge on a client: the mirror of the prop the host staged, the shooter's own refused effect, and the
// watcher's look.

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/component_template.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::shots_drill::detail {

namespace SH = coop::shots;
namespace E  = ue_wrap::engine;
using Vec = ue_wrap::FVector;

namespace {

unsigned long long U(uint64_t v) { return static_cast<unsigned long long>(v); }

}  // namespace

// The element id the host named for the arm's staged target, 0 until its line is seen.
static uint32_t TargetEid(const Spec& sp) {
    std::string rest;
    if (!coop::dev::drill_chat::SeenRestOf(HostTargetPrefix(sp), &rest)) return 0;
    return static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
}

void* PropMirrorOf(const Spec& sp) {
    const uint32_t eid = TargetEid(sp);
    return eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)) : nullptr;
}

// An effect arm's target as the shooter aims at it: the centre of the mirror's bounds, read once the mirror is bound.
bool FindPropTarget(const Spec& sp, Vec& aim, uint32_t& eid) {
    void* actor = PropMirrorOf(sp);
    Vec   origin{}, extent{};
    if (!actor || !E::GetActorBounds(actor, true, origin, extent)) return false;
    aim = origin;
    eid = TargetEid(sp);
    return true;
}

// What an effect arm's own use did on this client, read when the host is done: its own effect was refused once per use (counted
// per row), and the mirror of the target holds none of the row's component. Null when sound, else the FAIL's text.
// The kavotia's and the Igetis's arm: the shooter drew the beam its cancelled body would have drawn, once a shot, on its own gun.
const char* EffectShooterFault(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    if ((sp.arm == Arm::Kavotia || sp.arm == Arm::Igetis) && now.beamsOwn - base.beamsOwn != static_cast<uint64_t>(sp.shots)) {
        std::snprintf(text, n, "the shooter drew %llu beam(s) on its own gun for %d shot(s)", U(now.beamsOwn - base.beamsOwn), sp.shots);
        return text;
    }
    const SH::Row* row = SH::FindRow(sp.rowId);
    if (!row || row->hosted != SH::HostedMode::Effect || !row->effect || sp.refuses || sp.rowId >= SH::kRowIdSpace) return nullptr;
    const uint64_t refused = now.effectRefusedBy[sp.rowId] - base.effectRefusedBy[sp.rowId];
    if (refused < static_cast<uint64_t>(sp.shots)) {
        std::snprintf(text, n, "the item's own effect was refused %llu time(s) for %d use(s), one at least per use wanted", U(refused), sp.shots);
        return text;
    }
    void* mirror = sp.targetClass ? PropMirrorOf(sp) : nullptr;
    if (row->effect->kind == SH::EffectKind::AddComponent && mirror &&
        ue_wrap::component_template::Has(mirror, row->effect->componentClass) == ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "the target's mirror here carries %ls: the item's own add ran", row->effect->componentClass);
        return text;
    }
    return nullptr;
}

// An effect row with a look (the zero-g gun's): the look follows the cue on the one stream, and the copy takes the emitter alone,
// never the component (a copy follows the host's stream).
// The kavotia's and the Igetis's arm: the watcher draws the beam on the shooter's hand mirror, once a cue; its cues are all played.
LookState EffectLookCheck(const Spec& sp, const SH::LaneCounters& c, const SH::LaneCounters& b, char* text, size_t n) {
    if ((sp.arm == Arm::Kavotia || sp.arm == Arm::Igetis) && c.beamsMirror - b.beamsMirror != static_cast<uint64_t>(sp.shots)) {
        std::snprintf(text, n, "%llu beam(s) were drawn on the shooter's mirror for %d shot(s)", U(c.beamsMirror - b.beamsMirror), sp.shots);
        return LookState::Fail;
    }
    const SH::Row* effectRow = SH::FindRow(sp.rowId);
    if (!effectRow || effectRow->hosted != SH::HostedMode::Effect || !effectRow->effect || !effectRow->effect->lookEmitter)
        return LookState::Ok;
    const uint64_t shots = static_cast<uint64_t>(sp.shots);
    if (c.effectLookDropped > b.effectLookDropped) {
        std::snprintf(text, n, "%llu look(s) were dropped here (%s)", U(c.effectLookDropped - b.effectLookDropped),
                      c.effectLookDropWhy ? c.effectLookDropWhy : "?");
        return LookState::Fail;
    }
    if (c.effectLookTaken - b.effectLookTaken < shots) return LookState::Wait;
    void* mirror = PropMirrorOf(sp);
    if (mirror && ue_wrap::component_template::Has(mirror, effectRow->effect->componentClass) ==
                      ue_wrap::component_template::Presence::Present) {
        std::snprintf(text, n, "this copy carries %ls: the look must be the emitter alone", effectRow->effect->componentClass);
        return LookState::Fail;
    }
    return LookState::Ok;
}

Track EffectPoseCheck(const Spec& sp, PoseTrack& t, char* text, size_t n) {
    if (sp.arm != Arm::HostedZerog) return Track::Ok;
    // Every tick: this peer's mirror's place goes into the ring, the last kPoseWindow of them kept (the oldest overwritten).
    const Clock::time_point now = Clock::now();
    if (void* mirror = PropMirrorOf(sp)) {
        Vec here{};
        if (E::TryGetActorLocation(mirror, here)) {
            PoseSample& s = t.ring[t.head];
            s.at   = now;
            s.p[0] = here.X, s.p[1] = here.Y, s.p[2] = here.Z;
            t.head = (t.head + 1) % kPoseRing;
            if (t.n < kPoseRing) ++t.n;
        }
    }
    while (t.seen < kPoseSamples) {
        std::string rest;
        if (!coop::dev::drill_chat::SeenRestOf(HostPosePrefix(sp, t.seen), &rest)) return Track::Wait;
        float       at3[3] = {};
        const char* cursor = rest.c_str();
        bool        readable = true;
        for (float& v : at3) {
            char* end = nullptr;
            v = std::strtof(cursor, &end);
            if (end == cursor) readable = false;
            cursor = end;
        }
        if (!readable) {
            std::snprintf(text, n, "the host's place line '%s' is unreadable", rest.c_str());
            return Track::Fail;
        }
        // The closest of the mirror's places over the window to the host's.
        const PoseSample* best = nullptr;
        float             apart = 0.f;
        for (int i = 0; i < t.n; ++i) {
            const PoseSample& s = t.ring[i];
            if (now - s.at > kPoseWindow) continue;
            const float dx = s.p[0] - at3[0], dy = s.p[1] - at3[1], dz = s.p[2] - at3[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!best || d < apart) best = &s, apart = d;
        }
        if (!best) return Track::Wait;
        Info("watcher pose sample %d: the closest mirror place is %.0f cm from the host's target (bound %.0f)", t.seen, apart,
             kTrackBoundCm);
        if (apart > kTrackBoundCm) {
            std::snprintf(text, n, "the mirror's closest place is %.0f cm from the host's target at sample %d (bound %.0f)", apart,
                          t.seen, kTrackBoundCm);
            return Track::Fail;
        }
        if (t.seen == 0) {
            for (int k = 0; k < 3; ++k) t.host0[k] = at3[k], t.mirror0[k] = best->p[k];
        } else {
            // What the target moved between the two samples, host against mirror: a copy that does not follow the stream stays.
            float off2 = 0.f;
            for (int k = 0; k < 3; ++k) {
                const float m = (best->p[k] - t.mirror0[k]) - (at3[k] - t.host0[k]);
                off2 += m * m;
            }
            const float off = std::sqrt(off2);
            Info("watcher pose sample %d: the mirror moved %.0f cm differently from the host's target since sample 0", t.seen, off);
            if (off > kTrackBoundCm) {
                std::snprintf(text, n, "the mirror moved %.0f cm differently from the host's target between the samples (bound %.0f)",
                              off, kTrackBoundCm);
                return Track::Fail;
            }
        }
        ++t.seen;
    }
    return Track::Ok;
}

Track EffectShotReady(const Spec& sp, Clock::time_point& since, char* text, size_t n) {
    if (sp.arm != Arm::HostedZerog) return Track::Ok;
    if (since == Clock::time_point{}) since = Clock::now();
    void* const mirror = PropMirrorOf(sp);
    if (mirror && E::IsComponentSimulatingPhysics(E::RootComponentOf(mirror))) {
        Info("shooter arm=%s: the target's copy simulates after %lld ms of waiting", sp.name,
             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count()));
        return Track::Ok;
    }
    if (!Past(since, kStepBound)) return Track::Wait;
    std::snprintf(text, n, "the target's copy %s within the bound, so the gun's own condition (the hit component simulates) never held",
                  mirror ? "never simulated" : "never bound");
    return Track::Fail;
}

Track EffectCookedCheck(const Spec& sp, uint32_t cookedEid, char* text, size_t n) {
    if (sp.arm != Arm::HostedCook) return Track::Ok;
    if (!cookedEid) {
        std::snprintf(text, n, "the host's DONE names no cooked prop");
        return Track::Fail;
    }
    return coop::element::LivePropActor(static_cast<coop::element::ElementId>(cookedEid)) ? Track::Ok : Track::Wait;
}

}  // namespace coop::dev::shots_drill::detail
