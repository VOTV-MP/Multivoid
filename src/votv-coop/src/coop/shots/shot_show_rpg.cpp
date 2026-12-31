// coop/shots/shot_show_rpg.cpp -- see shot_show_rpg.h.

#include "shot_show_rpg.h"

#include "coop/dev/rpg_guidance_drill.h"
#include "coop/dev/rpg_hardening_drill.h"
#include "coop/net/net_clock.h"
#include "coop/net/peer_lag.h"
#include "coop/shots/shot_copies.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_ring.h"
#include "coop/shots/shot_rows.h"
#include "coop/shots/shot_show.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/rpg.h"

#include <cstring>

namespace coop::shots::show::rpg_cues {
namespace {

// The host cannot authorize more simultaneous shots for one shooter than fit in its judging ring.
Record g_records[players::kMaxPeers][ring::kCap];
bool g_fullSaid[players::kMaxPeers]{};

bool Available(const Record& record, uint64_t now) {
    const auto retention = FindRow(kRpgRow)->maxLifeMs + static_cast<uint64_t>(net::peer_lag::kRetransmitSlackMs);
    return record.cue.shotSeq == 0 || now - record.seenMs > retention;
}

}  // namespace

Record* Find(uint8_t shooter, uint16_t seq, uint64_t now) {
    for (Record& record : g_records[shooter])
        if (record.cue.shotSeq == seq && !Available(record, now)) return &record;
    return nullptr;
}

Record* Remember(const net::ShotCuePayload& cue, uint64_t now) {
    if (Record* record = Find(cue.slot, cue.shotSeq, now)) return record;
    Record* settled = nullptr;
    for (Record& record : g_records[cue.slot]) {
        if (Available(record, now)) return &(record = Record{cue, {}, now, 0, false});
        if (record.spent && (!settled || record.seenMs < settled->seenMs)) settled = &record;
    }
    // A UDP pose without a record cannot create an actor. Reuse a terminal slot before refusing a new cue.
    if (settled) return &(*settled = Record{cue, {}, now, 0, false});
    if (!g_fullSaid[cue.slot]) {
        g_fullSaid[cue.slot] = true;
        UE_LOGW("shots: RPG cue history full shooter=%u", unsigned(cue.slot));
    }
    return nullptr;
}

void Clear(int shooter) {
    for (Record& record : g_records[shooter]) record = {};
    g_fullSaid[shooter] = false;
}

void ClearAll() {
    for (int slot = 0; slot < players::kMaxPeers; ++slot) Clear(slot);
}

}  // namespace coop::shots::show::rpg_cues

namespace coop::shots::show {
namespace {

namespace H = dev::rpg_hardening_drill;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// A pose whose copy failed waits this long before it makes a new one, so a move or a turn-off that keeps failing costs one
// spawn a second per rocket, not one a pose.
constexpr uint64_t kRetryMs = 1000;

void BackOff(rpg_cues::Record& record, uint64_t now) {
    if (!H::Red(H::Fault::Backoff)) record.retryAtMs = now + kRetryMs;  // [dev] the red: the next pose spawns again
}

bool Move(void* actor, const FVector& pos, const FRotator& rot, uint16_t seq) {
    return !H::FailMove(seq) && ue_wrap::rpg::MoveRocketCopy(actor, pos, rot);
}

void SayMoveFailed(const net::ShotCuePayload& cue) {
    static uint32_t failures = 0;
    if (++failures == 1 || failures % 100 == 0)
        UE_LOGW("shots: RPG pose could not move its copy, shooter=%u seq=%u (#%u)", static_cast<unsigned>(cue.slot),
                static_cast<unsigned>(cue.shotSeq), failures);
}

// The rocket's copy at the cue's pose. A copy turned off at its spawn stays off: nothing but this lane writes it, so its
// flags are read again only when a move fails, and the move is then tried once more. A copy that still does not move, or
// will not turn off, ends, and its record waits kRetryMs before a pose makes it again.
void Place(rpg_cues::Record* record, const net::ShotCuePayload& cue, bool recovering) {
    const Row& row = *FindRow(kRpgRow);
    const uint64_t now = net::NowMs();
    bool held = false;
    void* actor = copies::RpgActor(cue.slot, cue.shotSeq, &held);
    if (!actor) {
        if (held) copies::EndRpg(cue.slot, cue.shotSeq, copies::kWhyGone);
        if (!recovering) {
            copies::Spawn(cue, row);
            return;
        }
        if (H::Red(H::Fault::Recovery) || !record || now < record->retryAtMs) return;
        if (!copies::Spawn(cue, row)) BackOff(*record, now);
        return;
    }
    copies::Posed(cue.slot, cue.shotSeq);
    if (copies::KinematicOff()) return;
    const FVector pos{cue.origin[0], cue.origin[1], cue.origin[2]};
    const FRotator rot{cue.end[0], cue.end[1], cue.end[2]};
    if (!dev::rpg_guidance_drill::Red() && !Move(actor, pos, rot, cue.shotSeq)) {
        const char* step = H::Red(H::Fault::CopyFlags) ? nullptr : copies::TurnOff(actor);  // [dev] the red: no re-check
        if (step || !Move(actor, pos, rot, cue.shotSeq)) {
            if (step) {
                ++detail::MutCounters().showUnsafe;
                copies::Failed(cue, row.shotClass, step);
            } else {
                SayMoveFailed(cue);
            }
            copies::EndRpg(cue.slot, cue.shotSeq, copies::kWhyGone);
            if (record) BackOff(*record, now);
            return;
        }
    }
    if (dev::rpg_guidance_drill::Measuring())
        dev::rpg_guidance_drill::ObserveRocket(actor, cue.shotSeq, cue.rpgSample,
                                              (cue.flags & net::kShotCueRpgReplay) != 0, pos, rot);
}

}  // namespace

bool PlayRpg(const net::ShotCuePayload& p) {
    auto* record = rpg_cues::Remember(p, net::NowMs());
    if (p.flags & net::kShotCueSpent) {
        if (record) record->spent = true;
        return copies::EndBySpent(p.slot, p.shotSeq);
    }
    if (!record) return false;
    if (record->spent) return true;
    if (p.flags & net::kShotCueRpgReplay) {
        if (record->sample.Advance(p.rpgSample)) Place(record, p, false);
    } else {
        bool held = false;
        copies::RpgActor(p.slot, p.shotSeq, &held);
        if (!held) copies::Spawn(p, *FindRow(kRpgRow));
    }
    return true;  // The cue is retained even if its actor could not be made.
}

// A copy is set to each sample and not interpolated. Samples come at the send rate, near a frame apart, and a SPENT ends
// the copy the moment it lands, so a window of interpolation would show the rocket behind its own blast. MTA interpolates
// vehicles (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientVehicle.cpp:3716-3775), sent about ten times a second.
void ApplyRpgPose(uint8_t shooter, uint32_t sample, const net::RpgRocketPose& pose) {
    if (copies::KinematicOff()) return;
    if (dev::rpg_guidance_drill::Measuring() && dev::rpg_guidance_drill::HoldForSpent(shooter, sample, pose))
        return;
    auto* record = rpg_cues::Find(shooter, pose.shotSeq, net::NowMs());
    if (!record || record->spent) return;
    if (!record->sample.Advance(sample) && !H::Red(H::Fault::ReplayOrder)) return;
    net::ShotCuePayload cue = record->cue;
    cue.flags &= net::kShotCueAlt;
    cue.rpgSample = sample;
    std::memcpy(cue.origin, pose.pos, sizeof(cue.origin));
    std::memcpy(cue.end, pose.rot, sizeof(cue.end));
    Place(record, cue, true);
}

void* RpgCopyForDrill(uint8_t shooter, uint16_t seq) { return copies::RpgActor(shooter, seq); }

void OnRpgShooterLeft(int slot) {
    rpg_cues::Clear(slot);
    copies::EndRpgOf(slot, copies::kWhyEnd);
}

}  // namespace coop::shots::show
