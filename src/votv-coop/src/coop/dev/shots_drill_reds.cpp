// coop/dev/shots_drill_reds.cpp -- see coop/dev/shots_drill.h. The judge's reds: a forged ShotReport, and what the host's
// counters say of it. A red knob turns ONE rule of the host off (config_registry_rows_dev_shots.inc); the arm makes that
// rule's absence a different count: the report the rule refuses is refused with the rule's reason (green) or judged (the
// knob on). The reports go on the session's own send, as the hostile drill's explosion family sends its own, since the
// lane's outbox only ever sends what a real gun's fire body made.
//   not_holder   a report of the sticky launcher's row from a shooter whose hand holds nothing: the judge's holder check
//                refuses it with "gun not held" (shots_holder_off judges it).
//   impact_over  a report of the pistol's row, the pistol held and aimed, whose one entry carries an impulse of 1e9: the
//                receive boundary refuses it with "hit entry impact out of range" (shots_impact_bound_off lets it reach the
//                judge, which judges the report).

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/shots/shot_counters.h"

#include "ue_wrap/core/types.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace coop::dev::shots_drill::detail {

namespace SH = coop::shots;
using Vec = ue_wrap::FVector;

namespace {

// A shot number the shooter's own fire bodies never reach: these arms fire no gun.
constexpr uint16_t kForgedSeq = 4000;
// The element id the forged entry names: one no element holds, so a report that reaches the judge cannot strike anything.
constexpr uint32_t kForgedTarget = 0x7FFFFFFEu;
// The forged entry's impulse: past the receive boundary's bound of 1e7.
constexpr float kForgedImpact = 1e9f;

}  // namespace

bool SendForged(coop::net::Session& s, const Spec& sp, const Vec& origin, const Vec& end) {
    coop::net::ShotReportPayload p{};
    p.row = sp.rowId;
    p.shotSeq = kForgedSeq;
    p.origin[0] = origin.X; p.origin[1] = origin.Y; p.origin[2] = origin.Z;
    p.end[0] = end.X; p.end[1] = end.Y; p.end[2] = end.Z;
    const float dx = end.X - origin.X, dy = end.Y - origin.Y, dz = end.Z - origin.Z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (len > 1.f) {
        p.dir[0] = dx / len; p.dir[1] = dy / len; p.dir[2] = dz / len;
    } else {
        p.dir[2] = 1.f;  // a shot with no length (a launcher's) has no direction to carry: straight up is a unit vector
    }
    size_t bytes = offsetof(coop::net::ShotReportPayload, hits);
    if (sp.arm == Arm::ImpactOver) {
        coop::net::ShotHitEntry& e = p.hits[0];
        e.targetEid = kForgedTarget;
        e.count = 1;
        e.damage = 1.f;
        e.hitLoc[0] = end.X; e.hitLoc[1] = end.Y; e.hitLoc[2] = end.Z;
        e.impact[0] = kForgedImpact;
        p.nHits = 1;
        bytes += sizeof(coop::net::ShotHitEntry);
    }
    return s.SendReliable(coop::net::ReliableKind::ShotReport, &p, static_cast<int>(bytes));
}

Forged ForgedOutcome(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    const uint64_t judged = now.judged - base.judged;
    if (judged) {
        std::snprintf(text, n, "the host judged a report it must refuse as '%s' (judged=%llu)", sp.refuses,
                      static_cast<unsigned long long>(judged));
        return Forged::Judged;
    }
    if (now.refused == base.refused) return Forged::Waiting;
    if (SH::RefusedFor(now, sp.refuses) > SH::RefusedFor(base, sp.refuses)) return Forged::Refused;
    std::snprintf(text, n, "the report was refused for '%s', wanted '%s'", RisenReason(now, base), sp.refuses);
    return Forged::WrongReason;
}

}  // namespace coop::dev::shots_drill::detail
