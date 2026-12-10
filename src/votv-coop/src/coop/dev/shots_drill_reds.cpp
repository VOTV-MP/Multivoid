// coop/dev/shots_drill_reds.cpp -- see coop/dev/shots_drill.h. The judge's reds: a forged ShotReport, and what the host's
// counters say of it. A red knob turns ONE rule of the host off (config_registry_rows_dev_shots.inc); the arm makes that
// rule's absence a different count: the report the rule refuses is refused with the rule's reason (green) or judged (the
// knob on). The reports go on the session's own send: the lane's outbox sends only what a real gun's fire body made.
//   not_holder   a report of the sticky launcher's row from a shooter whose hand holds nothing: the judge's holder check
//                refuses it with "gun not held" (shots_holder_off judges it).
//   impact_over  a report of the pistol's row, the pistol held and aimed, whose one entry carries an impulse of 1e9: the
//                receive boundary refuses it with "hit entry impact out of range" (shots_impact_bound_off lets it reach the
//                judge, which judges the report).
//   forged_key   a report of the pistol's row from a shooter holding nothing (refused "gun not held"), then a ShotHit that
//                names the refused shot with one entry against the host's creature: refused "shot refused"
//                (shots_refused_key_off lets the entry through, and the host applies it).
//   extra_hits   a report of the pistol's row, the pistol held, with one entry more than the row counts, all against the
//                host's creature: the first is applied, the others refused "hits over the shot" (shots_hitsleft_off applies
//                them too). The two hit arms read the judge's ENTRY counters (coop/shots/shot_counters.h).

#include "shots_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_rows.h"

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
// hosted_rate's reports: one more than the Erie row's bucket (burst 2) holds.
constexpr int kRateReports = 3;
// hosted_wall's origin lies this far under the shooter's eye: within the row's reach (400 cm) and behind the floor it stands on.
constexpr float kWallDropCm = 300.f;
// The element id the forged entry names: one no element holds, so a report that reaches the judge cannot strike anything.
constexpr uint32_t kForgedTarget = 0x7FFFFFFEu;
// The forged entry's impulse: past the receive boundary's bound of 1e7.
constexpr float kForgedImpact = 1e9f;
// What a hit arm's entry claims of the creature it strikes: a hit of one point at the creature's place.
constexpr float kForgedDamage = 1.f;

coop::net::ShotHitEntry EntryAt(uint32_t eid, const Vec& at) {
    coop::net::ShotHitEntry e{};
    e.targetEid = eid;
    e.count = 1;
    e.damage = kForgedDamage;
    e.hitLoc[0] = at.X; e.hitLoc[1] = at.Y; e.hitLoc[2] = at.Z;
    return e;
}

}  // namespace

bool SendForged(coop::net::Session& s, const Spec& sp, const Vec& origin, const Vec& end, uint32_t targetEid) {
    coop::net::ShotReportPayload p{};
    p.row = sp.rowId;
    p.shotSeq = kForgedSeq;
    // hosted_dir: the aim reported is the opposite of the one the shooter looks along; hosted_wall: the origin reported is
    // 3 m under the shooter's eye, inside reach and behind the floor. Each is the single fault its arm's reason names.
    Vec at = end;
    Vec from = origin;
    if (sp.arm == Arm::HostedDir || sp.arm == Arm::HostedEffectDir) at = {2.f * origin.X - end.X, 2.f * origin.Y - end.Y, 2.f * origin.Z - end.Z};
    if (sp.arm == Arm::HostedWall) from.Z -= kWallDropCm;
    p.origin[0] = from.X; p.origin[1] = from.Y; p.origin[2] = from.Z;
    p.end[0] = at.X; p.end[1] = at.Y; p.end[2] = at.Z;
    const float dx = at.X - origin.X, dy = at.Y - origin.Y, dz = at.Z - origin.Z;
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
    } else if (sp.arm == Arm::ExtraHits) {
        // One entry more than the row counts in all, each of a single hit: the judge must stop at the row's total.
        const SH::Row* row = SH::FindRow(sp.rowId);
        const uint8_t  n = static_cast<uint8_t>((row ? row->hitsPerShot : 1) + 1);
        for (uint8_t i = 0; i < n && i < coop::net::kShotReportMaxHits; ++i) p.hits[p.nHits++] = EntryAt(targetEid, end);
        bytes += sizeof(coop::net::ShotHitEntry) * p.nHits;
    }
    if (sp.arm == Arm::HostedRate) {
        // hosted_rate: three reports of the Erie hold's row from an empty hand, the row's bucket holding two. The bucket's token
        // is taken before the holder is asked, so the first two are refused 'gun not held' and the third 'rate'.
        // Sent in one tick, so the three reach the judge's queue together and the bucket sees them back to back.
        for (int i = 0; i < kRateReports; ++i) {
            p.shotSeq = static_cast<uint16_t>(kForgedSeq + i);
            if (!s.SendReliable(coop::net::ReliableKind::ShotReport, &p, static_cast<int>(bytes))) return false;
        }
        return true;
    }
    if (!s.SendReliable(coop::net::ReliableKind::ShotReport, &p, static_cast<int>(bytes))) return false;
    if (sp.arm != Arm::ForgedKey) return true;
    // The same tick, so the report is queued before the hit that names it: the entry reaches a refused shot's ring entry.
    coop::net::ShotHitPayload h{};
    h.shotSeq = kForgedSeq;
    h.nHits = 1;
    h.hits[0] = EntryAt(targetEid, end);
    return s.SendReliable(coop::net::ReliableKind::ShotHit, &h,
                          static_cast<int>(offsetof(coop::net::ShotHitPayload, hits) + sizeof(coop::net::ShotHitEntry)));
}

Forged ForgedOutcome(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    const uint64_t judged = now.judged - base.judged;
    if (judged) {
        std::snprintf(text, n, "the host judged a report it must refuse as '%s' (judged=%llu)", sp.refuses,
                      static_cast<unsigned long long>(judged));
        return Forged::Judged;
    }
    if (now.refused == base.refused) return Forged::Waiting;
    // The bucket's arm decides once every report has its verdict: the first two are refused for the holder, the third for 'rate'.
    if (sp.arm == Arm::HostedRate && now.refused - base.refused < static_cast<uint64_t>(kRateReports)) return Forged::Waiting;
    if (SH::RefusedFor(now, sp.refuses) > SH::RefusedFor(base, sp.refuses)) return Forged::Refused;
    std::snprintf(text, n, "the report was refused for '%s', wanted '%s'", RisenReason(now, base), sp.refuses);
    return Forged::WrongReason;
}

// The first entry-refusal reason of the host's lane that rose since `base`, for a line.
static const char* RisenEntryReason(const SH::LaneCounters& now, const SH::LaneCounters& base) {
    for (size_t i = 0; i < now.nEntryReasons; ++i)
        if (now.entryReasons[i].why && now.entryReasons[i].n > SH::EntryRefusedFor(base, now.entryReasons[i].why))
            return now.entryReasons[i].why;
    return "?";
}

Entries EntriesOutcome(const Spec& sp, const SH::LaneCounters& now, const SH::LaneCounters& base, char* text, size_t n) {
    const unsigned long long applied = now.entriesApplied - base.entriesApplied;
    const unsigned long long refused = now.entriesRefused - base.entriesRefused;
    const unsigned long long forReason = SH::EntryRefusedFor(now, sp.entryReason) - SH::EntryRefusedFor(base, sp.entryReason);
    // The forged_key entry is one and none may be applied; the extra_hits entries are one more than the row counts, of which
    // exactly the row's total may be: a surplus applied is decided at once, the rest when every entry has its verdict.
    const SH::Row* row = SH::FindRow(sp.rowId);
    const unsigned long long allowed = sp.arm == Arm::ForgedKey ? 0 : (row ? row->hitsPerShot : 1);
    const unsigned long long forged  = sp.arm == Arm::ForgedKey ? 1 : allowed + 1;
    if (applied > allowed) {
        std::snprintf(text, n, "the host applied %llu entry(ies) of a shot that allows %llu (the entry's refusal '%s' did not hold)",
                      applied, allowed, sp.entryReason);
        return Entries::Applied;
    }
    if (applied + refused < forged) return Entries::Waiting;
    if (applied == allowed && forReason == forged - allowed) return Entries::Held;
    std::snprintf(text, n, "the entries were refused for '%s' (applied=%llu refused=%llu), wanted '%s' for %llu of them",
                  RisenEntryReason(now, base), applied, refused, sp.entryReason, forged - allowed);
    return Entries::WrongReason;
}

}  // namespace coop::dev::shots_drill::detail
